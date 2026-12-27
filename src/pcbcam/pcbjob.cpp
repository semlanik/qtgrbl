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

#include "pcbjob.h"

#include "boardoutline.h"
#include "excellonparser.h"
#include "gcodewriter.h"
#include "gerberparser.h"
#include "toolpaths.h"
#include "translation.h"

#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <exception>

namespace PcbCam {
namespace {

constexpr qint64 MaximumFileSize = 32 * 1024 * 1024;
// What the app streams as one job (GrblMaximumJobLines and its file size limit).
constexpr qsizetype MaximumJobLines = 200000;

QString number(double value)
{
    QString result = QString::number(value, 'f', 4);
    while (result.endsWith(u'0'))
        result.chop(1);
    if (result.endsWith(u'.'))
        result.chop(1);
    return result == QLatin1StringView("-0") ? QStringLiteral("0") : result;
}

QPointF toOutput(const Point64 &point)
{
    return QPointF(toMm(point.x), toMm(point.y));
}

QList<Polyline> closedLines(const Paths64 &paths)
{
    QList<Polyline> lines;
    for (const Path64 &path : paths) {
        Polyline line;
        line.reserve(qsizetype(path.size()) + 1);
        for (const Point64 &point : path)
            line.append(toOutput(point));
        if (!line.isEmpty())
            line.append(line.first());
        lines.append(line);
    }
    return lines;
}

QList<Polyline> cutLines(const QList<Cut> &cuts)
{
    QList<Polyline> lines;
    for (const Cut &cut : cuts) {
        Polyline line;
        for (const Vec3 &p : cut) {
            // The laps of an outline lie on top of each other: one is enough.
            const QPointF next(p.x, p.y);
            if (line.size() > 1 && next == line.first()) {
                line.append(next);
                break;
            }
            if (line.isEmpty() || line.last() != next)
                line.append(next);
        }
        lines.append(line);
    }
    return lines;
}

// The points' bounding box; QRectF::united() ignores empty rectangles, so by hand.
class Extents
{
public:
    void add(QPointF point)
    {
        if (m_empty) {
            m_min = point;
            m_max = point;
            m_empty = false;
            return;
        }
        m_min = QPointF(std::min(m_min.x(), point.x()), std::min(m_min.y(), point.y()));
        m_max = QPointF(std::max(m_max.x(), point.x()), std::max(m_max.y(), point.y()));
    }
    QRectF rect() const { return QRectF(m_min, m_max); }

private:
    QPointF m_min;
    QPointF m_max;
    bool m_empty = true;
};

// Board coordinates of the files to the output's: the frame's lower left corner is the zero,
// the back is mirrored within the frame.
struct Frame
{
    Rect64 box;
    bool mirrored = false;

    Point64 map(const Point64 &p) const
    {
        const Nm x = mirrored ? box.right - p.x : p.x - box.left;
        return point(x, p.y - box.top);
    }
    Paths64 map(const Paths64 &paths) const
    {
        return mirrored ? translate(mirror(paths, 0), box.right, -box.top)
                        : translate(paths, -box.left, -box.top);
    }
};

constexpr double Rounding = 1e-9;
constexpr double DiameterTolerance = 0.01; // mm between a hole and its tool
constexpr double KeysPerMm = 10000;

// A hole size in steps of 0.1 um, what the file names show.
Nm sizeKey(Nm diameter)
{
    return (diameter + 50) / 100;
}

Nm sizeKey(double diameter)
{
    return std::llround(diameter * KeysPerMm);
}

class Job
{
public:
    Job(const Sources &sources, const Options &options, const std::atomic_bool *cancel)
        : m_sources(sources), m_options(options), m_cancel(cancel)
    {
    }

    Result run()
    {
        if (!m_options.previewOnly)
            m_result.diagnostics = validate(m_options);
        if (!failed() && !cancelled())
            read();
        if (!failed() && !cancelled())
            place();
        if (!m_options.previewOnly)
            convert();
        if (cancelled())
            return { };
        if (failed())
            m_result.files.clear();
        return std::move(m_result);
    }

    // The keys of the hole sizes.
    QList<Nm> sizes()
    {
        readDrills();
        QSet<Nm> sizes;
        for (const auto &[path, holes] : std::as_const(m_holes)) {
            for (const Hole &hole : holes)
                sizes.insert(sizeKey(hole.diameter));
        }
        if (cancelled())
            return { };
        QList<Nm> sorted(sizes.begin(), sizes.end());
        std::sort(sorted.begin(), sorted.end());
        return sorted;
    }

private:
    void convert()
    {
        if (!failed() && !cancelled())
            isolation();
        if (!failed() && !cancelled())
            drilling();
        if (!failed() && !cancelled())
            contours();
    }
    bool cancelled() const { return m_cancel && m_cancel->load(std::memory_order_relaxed); }
    bool failed() const
    {
        return std::any_of(m_result.diagnostics.begin(), m_result.diagnostics.end(),
                           [](const Diagnostic &diagnostic) {
                               return diagnostic.severity == Diagnostic::Severity::Error;
                           });
    }
    void report(Diagnostic::Severity severity, const QString &message, const QString &file = { },
                int line = 0, std::optional<QPointF> at = std::nullopt)
    {
        m_result.diagnostics.append(Diagnostic{ severity, message, file, line, at });
    }
    void error(const QString &message, const QString &file = { }, int line = 0)
    {
        report(Diagnostic::Severity::Error, message, file, line);
    }

    std::optional<QByteArray> contents(const QString &path)
    {
        // Before open(): opening a FIFO would wait for a writer.
        const QFileInfo info(path);
        if (info.exists() && !info.isFile()) {
            error(Tr::tr("Not a regular file."), path);
            return std::nullopt;
        }
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            error(Tr::tr("Unable to read: %1").arg(file.errorString()), path);
            return std::nullopt;
        }
        // One byte more than allowed, so that a file growing meanwhile is caught as well.
        const QByteArray data = file.size() > MaximumFileSize ? QByteArray()
                                                              : file.read(MaximumFileSize + 1);
        if (file.size() > MaximumFileSize || data.size() > MaximumFileSize) {
            error(Tr::tr("The file is larger than 32 MiB."), path);
            return std::nullopt;
        }
        if (file.error() != QFileDevice::NoError) {
            error(Tr::tr("Unable to read: %1").arg(file.errorString()), path);
            return std::nullopt;
        }
        return data;
    }

    std::optional<GerberImage> gerber(const QString &path)
    {
        const std::optional<QByteArray> data = contents(path);
        if (!data)
            return std::nullopt;
        Parsed<GerberImage> parsed = parseGerber(*data, m_cancel);
        if (parsed.error) {
            error(parsed.error->message, path, parsed.error->line);
            return std::nullopt;
        }
        return std::move(parsed.value);
    }

    void read()
    {
        if (m_sources.copper.isEmpty()) {
            error(Tr::tr("No copper file is given."));
            return;
        }
        if (const std::optional<GerberImage> image = gerber(m_sources.copper)) {
            m_copper = image->copper;
            if (m_copper.empty() && !cancelled())
                error(Tr::tr("The file has no copper."), m_sources.copper);
            const bool front = m_sources.side == Side::Front;
            if (image->fileFunction.startsWith(QLatin1StringView("Copper"))
                && image->fileFunction.contains(front ? QLatin1StringView(",Bot")
                                                      : QLatin1StringView(",Top"))) {
                report(Diagnostic::Severity::Warning,
                       front ? Tr::tr("This is the copper of the back, used as the front.")
                             : Tr::tr("This is the copper of the front, used as the back."),
                       m_sources.copper);
            }
        }
        if (!m_sources.outline.isEmpty() && !cancelled()) {
            if (const std::optional<GerberImage> image = gerber(m_sources.outline)) {
                const OutlineResult outline = boardOutline(image->strokes);
                if (outline.error && !cancelled()) {
                    // No frame yet: the place is given as the file has it.
                    error(Tr::tr("%1 Near X%2 Y%3 in the file.")
                              .arg(*outline.error, number(toMm(outline.at.x)),
                                   number(toMm(outline.at.y))),
                          m_sources.outline);
                }
                m_outline = outline.outline;
            }
        }
        readDrills();
    }

    void readDrills()
    {
        for (const QString &path : m_sources.drills) {
            if (cancelled())
                return;
            const std::optional<QByteArray> data = contents(path);
            if (!data)
                continue;
            const Parsed<QList<Hole>> parsed = parseExcellon(*data, m_cancel);
            if (parsed.error)
                error(parsed.error->message, path, parsed.error->line);
            else
                m_holes.append({ path, parsed.value });
        }
    }

    void place()
    {
        Frame frame;
        frame.box = bounds(m_outline.outer.empty() ? m_copper : m_outline.outer);
        frame.mirrored = m_sources.side == Side::Back;
        m_result.board = QRectF(0, 0, toMm(frame.box.right - frame.box.left),
                                toMm(frame.box.bottom - frame.box.top));
        m_copper = frame.map(m_copper);
        m_outline.outer = frame.map(m_outline.outer);
        m_outline.cutouts = frame.map(m_outline.cutouts);
        for (auto &[path, holes] : m_holes) {
            for (Hole &hole : holes) {
                hole.at = frame.map(hole.at);
                m_result.preview.holes.append({ toOutput(hole.at), toMm(hole.diameter) });
            }
        }
        m_result.preview.copper = closedLines(m_copper);
    }

    void isolation()
    {
        const IsolationOptions &options = m_options.isolation;
        checkLength(Tr::tr("Isolation"), options.cuttingLength, options.depth);
        CutResult result = isolate(m_copper, options, m_cancel);
        m_result.diagnostics += result.diagnostics;
        if (failed() || cancelled())
            return;
        m_result.diagnostics += narrowGaps(m_copper, options, m_cancel);
        m_result.preview.isolation = cutLines(result.cuts);
        QString tool = number(options.tipDiameter) + QLatin1StringView(" mm");
        if (options.angle > 0)
            tool += QLatin1StringView(", ") + number(options.angle) + QLatin1StringView(" deg");
        addCuts(QStringLiteral("isolation"), tool, options.tipDiameter, options.depth, result.cuts,
                options.feed, options.plungeFeed, options.spindle);
    }

    void contours()
    {
        if (m_outline.outer.empty())
            return;
        const OutlineOptions &options = m_options.outline;
        checkLength(Tr::tr("Outline"), options.cuttingLength,
                    m_options.boardThickness + options.breakthrough);
        CutResult result = cutOut(m_outline, options, m_options.boardThickness, m_cancel);
        m_result.diagnostics += result.diagnostics;
        if (failed() || cancelled())
            return;
        m_result.preview.outline = cutLines(result.cuts);
        addCuts(QStringLiteral("outline"), number(options.cutter) + QLatin1StringView(" mm"),
                options.cutter, m_options.boardThickness + options.breakthrough, result.cuts,
                options.feed, options.plungeFeed, options.spindle);
    }

    void drilling()
    {
        struct Drill
        {
            double diameter = 0;
            QList<Point64> places;
            QSet<std::pair<Nm, Nm>> known; // the places again, to find one
        };
        QMap<Nm, Drill> drills; // by sizeKey()
        for (const auto &[path, holes] : std::as_const(m_holes)) {
            const Hole *outside = nullptr;
            int count = 0;
            for (const Hole &hole : holes) {
                if (cancelled())
                    return;
                Drill &drill = drills[sizeKey(hole.diameter)];
                drill.diameter = toMm(hole.diameter);
                const std::pair place(hole.at.x, hole.at.y);
                if (!drill.known.contains(place)) {
                    drill.known.insert(place);
                    drill.places.append(hole.at);
                }
                if (!onBoard(hole.at)) {
                    ++count;
                    if (!outside)
                        outside = &hole;
                }
            }
            if (outside) {
                report(Diagnostic::Severity::Warning,
                       Tr::tr("%1 of %2 holes lie outside the board: were the files plotted with "
                              "the "
                              "same origin?")
                           .arg(count)
                           .arg(holes.size()),
                       path, outside->line, toOutput(outside->at));
            }
        }
        const DrillOptions &options = m_options.drill;
        const double depth = m_options.boardThickness + options.breakthrough;
        QMap<Nm, DrillTool> tools;
        for (const DrillTool &tool : options.tools)
            tools.insert(sizeKey(tool.hole), tool);
        for (auto entry = drills.cbegin(); entry != drills.cend(); ++entry) {
            if (cancelled())
                return;
            const Drill &drill = entry.value();
            double diameter = drill.diameter;
            QString tool = number(diameter) + QLatin1StringView(" mm");
            if (!options.tools.isEmpty()) {
                const auto chosen = tools.constFind(entry.key());
                if (chosen == tools.cend()) {
                    error(Tr::tr("No tool is given for the %1 mm holes.").arg(number(diameter)));
                    continue;
                }
                checkDrill(*chosen, depth);
                diameter = chosen->diameter;
                tool = chosen->description.isEmpty() ? number(diameter) + QLatin1StringView(" mm")
                                                     : chosen->description;
                tool += QLatin1StringView("\nHole: ") + number(drill.diameter)
                    + QLatin1StringView(" mm");
            }
            QList<QPointF> places;
            Extents extents;
            for (const Point64 &place : orderNearest(drill.places, point(0, 0))) {
                places.append(toOutput(place));
                extents.add(places.last());
            }
            const QString size = number(drill.diameter) + QLatin1StringView("mm");
            const ProgramSettings settings = program(QLatin1StringView("drill ") + size, tool,
                                                     depth, extents.rect(), options.feed,
                                                     options.feed, options.spindle);
            addFile(QLatin1StringView("drill-") + size,
                    writeDrills(places, depth, options.peck, settings), extents.rect(), diameter);
        }
    }

    void checkDrill(const DrillTool &tool, double depth)
    {
        const QString hole = number(tool.hole);
        if (std::abs(tool.diameter - tool.hole) > DiameterTolerance + Rounding) {
            report(Diagnostic::Severity::Warning,
                   Tr::tr("The %1 mm holes are drilled with %2 mm.")
                       .arg(hole, number(tool.diameter)));
        }
        checkLength(Tr::tr("Drilling %1 mm").arg(hole), tool.cuttingLength, depth);
    }

    // Deeper than the cutting edges reach, the shank rubs.
    void checkLength(const QString &operation, double cuttingLength, double depth)
    {
        if (cuttingLength > 0 && depth > cuttingLength + Rounding) {
            report(Diagnostic::Severity::Warning,
                   Tr::tr("%1: the cutting length of the tool is %2 mm, the depth %3 mm.")
                       .arg(operation, number(cuttingLength), number(depth)));
        }
    }

    bool onBoard(const Point64 &place) const
    {
        const auto inside = [&](const Path64 &path) {
            return Clipper2Lib::PointInPolygon(place, path)
                == Clipper2Lib::PointInPolygonResult::IsInside;
        };
        if (m_outline.outer.empty())
            return m_result.board.contains(toOutput(place));
        return std::any_of(m_outline.outer.begin(), m_outline.outer.end(), inside);
    }

    ProgramSettings program(const QString &what, const QString &tool, double depth,
                            const QRectF &extents, double feed, double plungeFeed,
                            double spindle) const
    {
        ProgramSettings settings;
        settings.title = QStringLiteral("%1 %2\nTool: %3\nDepth: %4 mm\nExtents: X%5..%6 Y%7..%8")
                             .arg(baseName(), what, tool, number(depth), number(extents.left()),
                                  number(extents.right()), number(extents.top()),
                                  number(extents.bottom()));
        settings.safeZ = m_options.safeZ;
        settings.spinUpSeconds = m_options.spinUpSeconds;
        settings.spindle = spindle;
        settings.feed = feed;
        settings.plungeFeed = plungeFeed;
        return settings;
    }

    void addCuts(const QString &what, const QString &tool, double toolDiameter, double depth,
                 const QList<Cut> &cuts, double feed, double plungeFeed, double spindle)
    {
        Extents extents;
        for (const Cut &cut : cuts) {
            for (const Vec3 &p : cut)
                extents.add(QPointF(p.x, p.y));
        }
        addFile(what,
                writeCuts(cuts,
                          program(what, tool, depth, extents.rect(), feed, plungeFeed, spindle)),
                extents.rect(), toolDiameter);
    }

    void addFile(const QString &what, const QByteArray &gcode, const QRectF &extents,
                 double toolDiameter)
    {
        if (gcode.isEmpty())
            return;
        const QString name = baseName() + u'-' + what + QLatin1StringView(".nc");
        if (gcode.size() > MaximumFileSize || gcode.count('\n') > MaximumJobLines) {
            error(Tr::tr("%1 would be longer than one job may be (%2 lines).")
                      .arg(name)
                      .arg(MaximumJobLines));
            return;
        }
        m_result.files.append(OutputFile{ name, gcode, extents, toolDiameter });
    }

    QString baseName() const { return QFileInfo(m_sources.copper).completeBaseName(); }

    const Sources &m_sources;
    const Options &m_options;
    const std::atomic_bool *m_cancel;
    Paths64 m_copper;
    Outline m_outline;
    QList<QPair<QString, QList<Hole>>> m_holes; // per drill file
    Result m_result;
};

} // namespace

QList<double> holeSizes(const QStringList &drills, const std::atomic_bool *cancel)
{
    try {
        Sources sources;
        sources.drills = drills;
        const Options options;
        QList<double> sizes;
        for (const Nm key : Job(sources, options, cancel).sizes())
            sizes.append(double(key) / KeysPerMm);
        return sizes;
    } catch (const std::exception &) {
        return { };
    }
}

Result generate(const Sources &sources, const Options &options, const std::atomic_bool *cancel)
{
    try {
        return Job(sources, options, cancel).run();
    } catch (const std::exception &) {
        Result result;
        result.diagnostics.append(Diagnostic{ Diagnostic::Severity::Error,
                                              Tr::tr("The board is too complex to convert."),
                                              { },
                                              0,
                                              std::nullopt });
        return result;
    }
}

} // namespace PcbCam
