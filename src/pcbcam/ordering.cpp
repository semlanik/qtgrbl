/*
 * MIT License
 *
 * Copyright (c) 2026 Alexey Edelev <semlanik@gmail.com>
 *
 * This file is part of QtGrbl project https://github.com/semlanik/qtgrbl
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this
 * software and associated documentation files (the "Software"), to deal in the Software
 * without restriction, including without limitation the rights to use, copy, modify,
 * merge, publish, distribute, sublicense, and/or sell copies of the Software, and
 * to permit persons to whom the Software is furnished to do so, subject to the following
 * conditions:
 *
 * The above copyright notice and this permission notice shall be included in all copies
 * or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
 * PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE
 * FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
 * OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

#include "toolpaths.h"

#include <algorithm>
#include <limits>
#include <vector>

namespace PcbCam {
namespace {

struct Entry
{
    Point64 at;
    qsizetype item = 0;
    size_t vertex = 0;
};

// A k-d tree that entries are removed from. A range [low, high) of m_entries is a subtree: its
// middle entry divides the rest by X or, on every other level, by Y.
class NearestSearch
{
public:
    explicit NearestSearch(std::vector<Entry> entries)
        : m_entries(std::move(entries)), m_left(m_entries.size()), m_removed(m_entries.size())
    {
        build(0, m_entries.size(), true);
    }

    const std::vector<Entry> &entries() const { return m_entries; }

    // The index of the nearest entry left; there must be one.
    size_t nearest(const Point64 &from) const
    {
        Best best;
        search(0, m_entries.size(), true, from, best);
        return best.index;
    }

    void remove(size_t index)
    {
        m_removed[index] = true;
        size_t low = 0;
        size_t high = m_entries.size();
        while (true) {
            const size_t middle = low + (high - low) / 2;
            --m_left[middle];
            if (middle == index)
                return;
            (index < middle ? high : low) = index < middle ? middle : middle + 1;
        }
    }

private:
    struct Best
    {
        size_t index = 0;
        double distance = std::numeric_limits<double>::infinity(); // squared
    };

    static Nm coordinate(const Point64 &point, bool byX) { return byX ? point.x : point.y; }

    void build(size_t low, size_t high, bool byX)
    {
        if (low == high)
            return;
        const size_t middle = low + (high - low) / 2;
        const auto begin = m_entries.begin();
        std::nth_element(begin + low, begin + middle, begin + high,
                         [byX](const Entry &a, const Entry &b) {
                             return coordinate(a.at, byX) < coordinate(b.at, byX);
                         });
        m_left[middle] = high - low;
        build(low, middle, !byX);
        build(middle + 1, high, !byX);
    }

    void search(size_t low, size_t high, bool byX, const Point64 &from, Best &best) const
    {
        const size_t middle = low + (high - low) / 2;
        if (low == high || m_left[middle] == 0)
            return;
        const Point64 &at = m_entries[middle].at;
        if (!m_removed[middle]) {
            const double dx = double(at.x) - double(from.x);
            const double dy = double(at.y) - double(from.y);
            const double distance = dx * dx + dy * dy;
            if (distance < best.distance)
                best = { middle, distance };
        }
        const double toDivide = double(coordinate(from, byX)) - double(coordinate(at, byX));
        const auto searchLower = [&] { search(low, middle, !byX, from, best); };
        const auto searchUpper = [&] { search(middle + 1, high, !byX, from, best); };
        if (toDivide < 0)
            searchLower();
        else
            searchUpper();
        // The other side only if something nearer can be there.
        if (toDivide * toDivide < best.distance) {
            if (toDivide < 0)
                searchUpper();
            else
                searchLower();
        }
    }

    std::vector<Entry> m_entries;
    std::vector<size_t> m_left; // entries not removed in the subtree with this middle
    std::vector<bool> m_removed;
};

} // namespace

QList<Path64> orderNearest(QList<Path64> loops, Point64 start)
{
    loops.removeIf([](const Path64 &loop) { return loop.empty(); });
    std::vector<Entry> entries;
    for (qsizetype item = 0; item < loops.size(); ++item) {
        for (size_t vertex = 0; vertex < loops.at(item).size(); ++vertex)
            entries.push_back({ loops.at(item)[vertex], item, vertex });
    }
    NearestSearch search(std::move(entries));
    std::vector<std::vector<size_t>> entriesOf(size_t(loops.size()));
    for (size_t i = 0; i < search.entries().size(); ++i)
        entriesOf[size_t(search.entries()[i].item)].push_back(i);

    QList<Path64> ordered;
    ordered.reserve(loops.size());
    Point64 current = start;
    while (ordered.size() < loops.size()) {
        const Entry &found = search.entries()[search.nearest(current)];
        Path64 &loop = loops[found.item];
        std::rotate(loop.begin(), loop.begin() + std::ptrdiff_t(found.vertex), loop.end());
        ordered.append(std::move(loop));
        for (const size_t entry : entriesOf[size_t(found.item)])
            search.remove(entry);
        current = found.at; // a closed loop ends where it began
    }
    return ordered;
}

QList<Point64> orderNearest(QList<Point64> points, Point64 start)
{
    std::vector<Entry> entries;
    entries.reserve(size_t(points.size()));
    for (qsizetype item = 0; item < points.size(); ++item)
        entries.push_back({ points.at(item), item, 0 });
    NearestSearch search(std::move(entries));

    QList<Point64> ordered;
    ordered.reserve(points.size());
    Point64 current = start;
    while (ordered.size() < points.size()) {
        const size_t found = search.nearest(current);
        current = search.entries()[found].at;
        ordered.append(current);
        search.remove(found);
    }
    return ordered;
}

} // namespace PcbCam
