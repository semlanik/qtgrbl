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

#include "grblgcodecompensator.h"
#include "../machine/grblparsers.h"
#include "qtgrblcommon.h"

#include <QCoreApplication>

#include <QRegularExpression>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <vector>

namespace QtGrbl {
namespace {
using Numeric::Position;
struct Word
{
    char letter;
    double value;
};

bool words(const QByteArray &raw, std::vector<Word> &result, QString &error)
{
    QByteArray clean;
    bool comment = false;
    for (char c : raw) {
        if (c == ';' && !comment)
            break;
        if (c == '(') {
            if (comment) {
                error = QCoreApplication::translate("GCodeCompensator", "Nested comment");
                return false;
            }
            comment = true;
        } else if (c == ')') {
            if (!comment) {
                error = QCoreApplication::translate("GCodeCompensator", "Unmatched comment");
                return false;
            }
            comment = false;
        } else if (!comment && !std::isspace(static_cast<unsigned char>(c))) {
            clean += c;
        }
    }
    if (comment) {
        error = QCoreApplication::translate("GCodeCompensator", "Unterminated comment");
        return false;
    }
    if (clean == "%" || clean.isEmpty())
        return true;
    const QString text = QString::fromLatin1(clean).toUpper();
    static const QRegularExpression token("([A-Z])([+-]?(?:[0-9]+(?:\\.[0-9]*)?|\\.[0-9]+))");
    qsizetype offset = 0;
    while (offset < text.size()) {
        const auto match = token.match(text, offset, QRegularExpression::NormalMatch,
                                       QRegularExpression::AnchorAtOffsetMatchOption);
        if (!match.hasMatch()) {
            error = QCoreApplication::translate("GCodeCompensator",
                                                "Malformed/unsupported G-code word near %1")
                        .arg(text.mid(offset));
            return false;
        }
        bool ok = false;
        const double value = match.captured(2).toDouble(&ok);
        if (!ok || !std::isfinite(value) || std::abs(value) > 1e9) {
            error = QCoreApplication::translate("GCodeCompensator", "Invalid/out-of-range number");
            return false;
        }
        result.push_back({ match.captured(1).at(0).toLatin1(), value });
        offset = match.capturedEnd();
    }
    return true;
}

// The coordinate system a G code selects (54-59, 591-593 for G59.1-G59.3, as
// MachineSnapshot::coordinateSystem), or 0 if it selects none. G54-G59 exist
// on every GRBL; G59.1-G59.3 (grblHAL) only when the rules' G table has them.
int coordinateSystem(double code, const JobRules &rules)
{
    if (code >= 54 && code <= 59 && code == int(code))
        return int(code);
    const double tenths = std::round(code * 10);
    if (!(std::abs(code * 10 - tenths) < 1e-6) || !(tenths >= 591 && tenths <= 593))
        return 0;
    const int system = int(tenths);
    return rules.gModalGroups.contains(system) ? system : 0;
}

double distance(const Position &a, const Position &b)
{
    return std::hypot(std::hypot(a[0] - b[0], a[1] - b[1]), a[2] - b[2]);
}
Position along(const Position &a, const Position &b, double t)
{
    if (t == 1)
        return b;
    return { a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t };
}
} // namespace

bool GCodeCompensator::transform(const QByteArray &program, const HeightMap &map,
                                 const MachineSnapshot &initial, const Options &opt,
                                 QByteArrayList &output, QString &error,
                                 QList<int> *sourceLines)
{
    output.clear();
    error.clear();
    auto fail = [&](const QString &message) {
        output.clear();
        if (sourceLines)
            sourceLines->clear();
        error = message;
        return false;
    };
    if (!map.isValid() || !initial.ready() || !Numeric::finite(initial.position)
        || !std::isfinite(opt.referenceZ) || !std::isfinite(opt.maximumSegmentLength)
        || opt.maximumSegmentLength < 0.001 || !std::isfinite(opt.chordTolerance)
        || opt.chordTolerance < 0.000001 || opt.maximumOutputLines < 1) {
        return fail(QCoreApplication::
                        translate("GCodeCompensator",
                                  "Invalid map, machine snapshot or compensation limits"));
    }
    if (!opt.start && !map.contains(initial.position[0], initial.position[1])) {
        return fail(QCoreApplication::translate("GCodeCompensator",
                                                "Current XY position is outside the probed area; "
                                                "move inside before starting"));
    }
    // Resume (design §5.3): the tail starts from the nominal state the file had reached.
    if (opt.start) {
        const auto &start = *opt.start;
        const bool known = start.known[0] && start.known[1] && start.known[2];
        if (!known || !Numeric::finite(start.position) || start.motion < 0 || start.frameUnknown
            || start.programEnded || start.coordinateSystem != initial.coordinateSystem) {
            return fail(QCoreApplication::translate("GCodeCompensator",
                                                    "The resume state is not fully known"));
        }
        if (!map.contains(start.position[0], start.position[1])) {
            return fail(QCoreApplication::translate("GCodeCompensator",
                                                    "The resume position is outside the "
                                                    "probed area"));
        }
    }
    QByteArrayList generated;
    QList<int> generatedSources;
    int sourceLine = 0;
    auto append = [&](const QByteArray &line) {
        if (line.isEmpty())
            return true;
        if (GrblParsers::jobLineRefused(line, grblLine(line), opt.rules)
            || generated.size() >= opt.maximumOutputLines)
            return false;
        generated.append(line);
        generatedSources.append(sourceLine);
        return true;
    };
    if (!append("G21 G90 G94"))
        return fail(QCoreApplication::translate("GCodeCompensator", "Output budget exceeded"));
    auto compensate = [&](const Position &p) {
        Position q = p;
        q[2] += map.interpolateBilinear(p[0], p[1]) - opt.referenceZ;
        return q;
    };
    Position position = opt.start ? opt.start->position : initial.position;
    if (!opt.start)
        position[2] -= map.interpolateBilinear(position[0], position[1]) - opt.referenceZ;
    double unit = initial.unitScale;
    double feed = initial.feed;
    bool incremental = initial.incremental;
    bool inverse = initial.inverseTime;
    int motion = initial.motion;
    int plane = initial.plane;
    if (opt.start) {
        // Already nominal (no map height to take off); its own modes.
        unit = opt.start->inches ? 25.4 : 1;
        feed = opt.start->feed;
        incremental = opt.start->relative;
        inverse = opt.start->inverseTime;
        motion = opt.start->motion;
        plane = opt.start->plane;
    }
    bool ended = false;
    int lineNumber = 0;
    for (const auto &raw : grblLines(program)) {
        ++lineNumber;
        sourceLine = lineNumber;
        auto lineFail = [&](const QString &message) {
            return fail(QCoreApplication::translate("GCodeCompensator", "Line %1: %2")
                            .arg(lineNumber)
                            .arg(message));
        };
        std::vector<Word> tokens;
        QString parseError;
        if (!words(raw, tokens, parseError))
            return lineFail(parseError);
        if (tokens.empty())
            continue;
        if (ended) {
            return lineFail(QCoreApplication::
                                translate("GCodeCompensator",
                                          "Commands after end of program are not supported"));
        }
        std::array<double, 26> values{ };
        std::array<bool, 26> present{ };
        std::vector<double> gcodes;
        QByteArray before;
        QByteArray after;
        // M3/M4/M5, S and T: on a motion block GRBL applies them with that
        // block (in laser mode without a stop); a line of their own syncs
        // first. They go on the first compensated segment.
        QByteArray spindle;
        bool dwell = false;
        bool feedModeChanged = false;
        int groupMask = 0;
        auto group = [&](int mask) {
            if (groupMask & mask)
                return false;
            groupMask |= mask;
            return true;
        };
        for (const auto &word : tokens) {
            if (word.letter == 'G') {
                gcodes.push_back(word.value);
                continue;
            }
            const int index = word.letter - 'A';
            // M words can coexist if they belong to different GRBL modal groups.
            if (word.letter == 'M') {
                int code = int(word.value);
                if (code != word.value) {
                    return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                                "Fractional M code"));
                }
                int mask = (code == 3 || code == 4 || code == 5) ? 256
                    : (code == 7 || code == 8 || code == 9)      ? 512
                                                                 : 1024;
                if (!group(mask)) {
                    return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                                "Conflicting M codes"));
                }
                if (code == 0 || code == 1 || code == 2 || code == 30) {
                    after += " M" + QByteArray::number(code);
                    if (code == 2 || code == 30)
                        ended = true;
                } else if (code == 3 || code == 4 || code == 5) {
                    spindle += " M" + QByteArray::number(code);
                } else if (code == 7 || code == 8 || code == 9) {
                    before += " M" + QByteArray::number(code);
                } else {
                    return lineFail(QCoreApplication::translate(
                        "GCodeCompensator", "Unsupported M code while compensation is enabled"));
                }
                continue;
            }
            if (present[index])
                return lineFail(QCoreApplication::translate("GCodeCompensator", "Repeated word"));
            present[index] = true;
            values[index] = word.value;
            if (QByteArray("XYZIJKRFSPTN").indexOf(word.letter) < 0) {
                return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                            "Unsupported word"));
            }
        }
        for (double code : gcodes) {
            int mask = 0;
            if (code == 0 || code == 1 || code == 2 || code == 3 || code == 80) {
                mask = 1;
                motion = int(code);
            } else if (code == 17 || code == 18 || code == 19) {
                mask = 2;
                plane = int(code);
            } else if (code == 20 || code == 21) {
                mask = 4;
                unit = code == 20 ? 25.4 : 1;
            } else if (code == 90 || code == 91) {
                mask = 8;
                incremental = code == 91;
            } else if (code == 93 || code == 94) {
                mask = 16;
                bool next = code == 93;
                feedModeChanged = next != inverse;
                inverse = next;
            } else if (code == 4) {
                mask = 32;
                dwell = true;
            } else if (const int system = coordinateSystem(code, opt.rules);
                       system != 0 && system == initial.coordinateSystem) {
                // Selecting the active system again changes nothing; any other
                // would move the map away from the surface it was probed on.
                mask = 64;
            } else if (code == 40 || code == 61
                       || code == 91.1) { /* Already canonical/no-op in GRBL. */
            } else if (code == 49) {
                // G49 would change the sampled coordinate frame when TLO is active.
                // Snapshot offsets include TLO, so reject this ref change conservatively.
                if (initial.toolLengthOffset != 0) {
                    return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                                "Tool length changes (G49) require "
                                                                "compensation disabled"));
                }
            } else {
                return lineFail(QCoreApplication::
                                    translate("GCodeCompensator",
                                              "Unsupported motion or coordinate-system change G%1")
                                        .arg(code));
            }
            if (mask && !group(mask)) {
                return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                            "Conflicting G codes"));
            }
        }
        auto has = [&](char c) { return present[c - 'A']; };
        auto val = [&](char c) { return values[c - 'A']; };
        if (has('F')) {
            feed = val('F') * (inverse ? 1 : unit);
            if (!(feed > 0)) {
                return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                            "Feed must be positive"));
            }
        } else if (feedModeChanged) {
            feed = 0;
        }
        for (char c : { 'S', 'T' })
            if (has(c)) {
                if (val(c) < 0 || (c == 'T' && (val(c) != int(val(c)) || val(c) > 255))) {
                    return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                                "Invalid spindle/tool word"));
                }
                // T is an integer and syncs nothing (gcode.c): it goes on the
                // line before the move, so it does not lengthen the segment.
                if (c == 'T') {
                    before += " T" + QByteArray::number(int(val(c)));
                    continue;
                }
                spindle += ' ';
                spindle += c;
                spindle += Numeric::format(val(c));
            }
        if (has('N') && (val('N') < 0 || val('N') != int(val('N'))))
            return lineFail(QCoreApplication::translate("GCodeCompensator", "Invalid line number"));
        const bool axes = has('X') || has('Y') || has('Z');
        const bool arcWords = has('I') || has('J') || has('K') || has('R');
        if (dwell) {
            if (axes || arcWords || !has('P') || val('P') < 0)
                return lineFail(QCoreApplication::translate("GCodeCompensator", "Invalid dwell"));
            before += " G4 P" + Numeric::format(val('P'));
        } else if (has('P')) {
            return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                        "P is only supported for G4 dwell"));
        }
        const bool moving = !dwell && (axes || arcWords);
        if (!moving)
            before += std::exchange(spindle, { });
        if (!append(before.trimmed())) {
            return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                        "Output line/budget limit exceeded"));
        }
        if (!dwell && (motion == 2 || motion == 3) && ((groupMask & 1) || arcWords) && !axes) {
            return lineFail(QCoreApplication::
                                translate("GCodeCompensator",
                                          "An arc requires a target axis in its selected plane"));
        }
        if (moving) {
            if (motion != 0 && motion != 1 && motion != 2 && motion != 3) {
                return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                            "No supported motion mode"));
            }
            if ((motion == 0 || motion == 1) && arcWords) {
                return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                            "Arc words on a linear move"));
            }
            if (motion != 0 && (!(feed > 0) || (inverse && !has('F')))) {
                return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                            "Missing feed rate"));
            }
            Position target = position;
            for (int axis = 0; axis < 3; ++axis)
                if (has("XYZ"[axis])) {
                    const double coordinate = val("XYZ"[axis]) * unit;
                    target[axis] = incremental ? position[axis] + coordinate : coordinate;
                }
            if (!Numeric::finite(target)) {
                return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                            "Nonfinite target"));
            }
            std::vector<Position> points;
            auto addPoint = [&](const Position &point) {
                if (!Numeric::finite(point) || !map.contains(point[0], point[1])
                    || points.size() + size_t(generated.size()) >= size_t(opt.maximumOutputLines))
                    return false;
                points.push_back(point);
                return true;
            };
            std::function<bool(const Position &, const Position &, int)> refine;
            refine = [&](const Position &a, const Position &b, int depth) {
                if (depth > 30 || !map.contains(a[0], a[1]) || !map.contains(b[0], b[1]))
                    return false;
                const Position middle = along(a, b, 0.5);
                const Position ca = compensate(a);
                const Position cb = compensate(b);
                const Position cm = compensate(middle);
                if (!Numeric::finite(ca) || !Numeric::finite(cb) || !Numeric::finite(cm))
                    return false;
                if (distance(ca, cb) > opt.maximumSegmentLength
                    || std::abs(cm[2] - (ca[2] * 0.5 + cb[2] * 0.5)) > opt.chordTolerance * 0.5) {
                    return refine(a, middle, depth + 1) && refine(middle, b, depth + 1);
                }
                return addPoint(cb);
            };
            auto line = [&](const Position &a, const Position &b) {
                if (!map.contains(a[0], a[1]) || !map.contains(b[0], b[1]))
                    return false;
                std::vector<double> breaks{ 0, 1 };
                const auto grid = map.size();
                const auto rect = map.rect();
                for (int axis = 0; axis < 2; ++axis) {
                    const double delta = b[axis] - a[axis];
                    if (delta == 0)
                        continue;
                    int count = axis == 0 ? grid.columns : grid.rows;
                    double origin = axis == 0 ? rect.x() : rect.y();
                    double extent = axis == 0 ? rect.width() : rect.height();
                    for (int i = 1; i < count - 1; ++i) {
                        const double t = (origin + extent * (double(i) / (count - 1)) - a[axis])
                            / delta;
                        if (t > 0 && t < 1)
                            breaks.push_back(t);
                    }
                }
                std::sort(breaks.begin(), breaks.end());
                breaks.erase(std::unique(breaks.begin(), breaks.end()), breaks.end());
                for (size_t i = 1; i < breaks.size(); ++i)
                    if (!refine(along(a, b, breaks[i - 1]), along(a, b, breaks[i]), 0))
                        return false;
                return true;
            };
            if (motion == 0 || motion == 1) {
                if (!line(position, target)) {
                    return lineFail(QCoreApplication::translate(
                        "GCodeCompensator",
                        "Move outside map or subdivision/output budget exceeded"));
                }
            } else {
                const int u = plane == 17 ? 0 : plane == 18 ? 2 : 1;
                const int v = plane == 17 ? 1 : plane == 18 ? 0 : 2;
                const int w = 3 - u - v;
                if (!has("XYZ"[u]) && !has("XYZ"[v])) {
                    return lineFail(QCoreApplication::
                                        translate("GCodeCompensator",
                                                  "Arc has no target axis in selected plane"));
                }
                const char cu = "IJK"[u];
                const char cv = "IJK"[v];
                if (has("IJK"[w]) || (has('R') && (has(cu) || has(cv)))) {
                    return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                                "Invalid arc center words"));
                }
                double centerU = 0;
                double centerV = 0;
                double radius = 0;
                double startAngle = 0;
                double sweep = 0;
                // GRBL accepts an end radius slightly off the start radius and
                // ends at the target; blend between them so no chord jumps.
                double endRadius = 0;
                bool clockwise = motion == 2;
                if (has('R')) {
                    radius = std::abs(val('R') * unit);
                    endRadius = radius;
                    const double du = target[u] - position[u];
                    const double dv = target[v] - position[v];
                    const double chord = std::hypot(du, dv);
                    if (!(radius > 0) || !(chord > 0) || chord > 2 * radius) {
                        return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                                    "Impossible R arc"));
                    }
                    const double h = std::sqrt(std::max(0.0,
                                                        (radius - chord * 0.5)
                                                            * (radius + chord * 0.5)));
                    // GRBL picks the side from the direction and the sign of R
                    // (gcode.c), not from the sweep: a tiny arc whose sweep
                    // wraps to a full turn keeps the center GRBL chose.
                    const double sign = (clockwise != (val('R') < 0)) ? -1.0 : 1.0;
                    centerU = position[u] + du * 0.5 - sign * dv * h / chord;
                    centerV = position[v] + dv * 0.5 + sign * du * h / chord;
                    startAngle = std::atan2(position[v] - centerV, position[u] - centerU);
                    sweep = Numeric::sweepAngle(position[u] - centerU, position[v] - centerV,
                                                target[u] - centerU, target[v] - centerV,
                                                clockwise);
                } else {
                    if (!has(cu) && !has(cv)) {
                        return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                                    "Arc has no center"));
                    }
                    centerU = position[u] + (has(cu) ? val(cu) * unit : 0);
                    centerV = position[v] + (has(cv) ? val(cv) * unit : 0);
                    radius = std::hypot(position[u] - centerU, position[v] - centerV);
                    endRadius = std::hypot(target[u] - centerU, target[v] - centerV);
                    if (!(radius > 0)
                        || std::abs(radius - endRadius) > std::max(0.002, radius * 0.0001)) {
                        return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                                    "Arc radii disagree"));
                    }
                    startAngle = std::atan2(position[v] - centerV, position[u] - centerU);
                    sweep = Numeric::sweepAngle(position[u] - centerU, position[v] - centerV,
                                                target[u] - centerU, target[v] - centerV,
                                                clockwise);
                }
                // Check analytic circle extrema, including short excursions between
                // tessellation points, before accepting any chord approximation.
                for (int quadrant = 0; quadrant < 4; ++quadrant) {
                    const double angle = quadrant * Numeric::Pi / 2;
                    double travelled = clockwise ? startAngle - angle : angle - startAngle;
                    travelled = std::fmod(travelled, 2 * Numeric::Pi);
                    if (travelled < 0)
                        travelled += 2 * Numeric::Pi;
                    if (travelled <= std::abs(sweep) + 1e-14) {
                        Position extreme = along(position, target,
                                                 std::clamp(travelled / std::abs(sweep), 0.0, 1.0));
                        const double outer = std::max(radius, endRadius); // Conservative.
                        extreme[u] = centerU + outer * std::cos(angle);
                        extreme[v] = centerV + outer * std::sin(angle);
                        if (!map.contains(extreme[0], extreme[1])) {
                            return lineFail(QCoreApplication::
                                                translate("GCodeCompensator",
                                                          "Arc leaves the probed area"));
                        }
                    }
                }
                // The path written blends the radius from start to end (GRBL
                // itself rotates the start radius and jumps to the target):
                // bound it by the larger radius and the change between them.
                const double outer = std::max(radius, endRadius);
                const double dr = std::abs(endRadius - radius);
                const double ratio = opt.chordTolerance * 0.5 / outer;
                const double angleStep = std::min(Numeric::Pi / 8,
                                                  ratio < 1e-8 ? std::sqrt(8 * ratio)
                                                               : 2
                                                          * std::acos(std::clamp(1 - ratio, -1.0,
                                                                                 1.0)));
                const double length = std::hypot(outer * std::abs(sweep) + dr,
                                                 target[w] - position[w]);
                const double count = std::ceil(std::max(std::abs(sweep) / angleStep,
                                                        length / opt.maximumSegmentLength));
                if (!std::isfinite(count) || count > opt.maximumOutputLines || count < 1) {
                    return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                                "Arc exceeds subdivision budget"));
                }
                const int segments = int(count);
                auto arcPoint = [&](double t) {
                    Position p = along(position, target, t);
                    if (t > 0 && t < 1) {
                        const double angle = startAngle + sweep * t;
                        const double r = radius + (endRadius - radius) * t;
                        p[u] = centerU + r * std::cos(angle);
                        p[v] = centerV + r * std::sin(angle);
                    }
                    return p;
                };
                std::vector<double> cuts{ 0, 1 };
                for (int i = 1; i < segments; ++i)
                    cuts.push_back(double(i) / segments);
                auto angleCut = [&](double angle) {
                    double travelled = clockwise ? startAngle - angle : angle - startAngle;
                    travelled = std::fmod(travelled, 2 * Numeric::Pi);
                    if (travelled < 0)
                        travelled += 2 * Numeric::Pi;
                    const double t = travelled / std::abs(sweep);
                    if (t > 0 && t < 1)
                        cuts.push_back(t);
                };
                // Every interval must stay in one bilinear cell. Otherwise a
                // narrow ridge between samples could evade a midpoint test.
                const auto grid = map.size();
                const auto rect = map.rect();
                std::vector<std::pair<int, double>> blended; // Lines to search.
                for (int axis = 0; axis < 2; ++axis) {
                    const int n = axis == 0 ? grid.columns : grid.rows;
                    const double origin = axis == 0 ? rect.x() : rect.y();
                    const double extent = axis == 0 ? rect.width() : rect.height();
                    for (int i = 1; i < n - 1; ++i) {
                        const double boundary = origin + extent * (double(i) / (n - 1));
                        if (axis == w) {
                            const double delta = target[w] - position[w];
                            const double t = delta == 0 ? -1 : (boundary - position[w]) / delta;
                            if (t > 0 && t < 1)
                                cuts.push_back(t);
                        } else {
                            for (const double r : { radius, endRadius }) {
                                const double ratio =
                                        (boundary - (axis == u ? centerU : centerV)) / r;
                                if (ratio >= -1 && ratio <= 1) {
                                    if (axis == u) {
                                        const double angle = std::acos(ratio);
                                        angleCut(angle);
                                        angleCut(-angle);
                                    } else {
                                        const double angle = std::asin(ratio);
                                        angleCut(angle);
                                        angleCut(Numeric::Pi - angle);
                                    }
                                }
                                if (dr == 0)
                                    break;
                            }
                            if (dr > 0)
                                blended.push_back({ axis, boundary });
                        }
                    }
                }
                // With a blended radius the crossings lie between those of the
                // two circles: find each where the side of the line changes.
                if (!blended.empty()) {
                    std::vector<double> samples = cuts;
                    // Sample the extrema of r(t) cos(theta) and r(t) sin(theta)
                    // so a grazing excursion past a grid line cannot sit wholly
                    // inside one sample interval with the same sign at both ends.
                    const double shift = std::atan2(endRadius - radius,
                                                    (radius + endRadius) * 0.5 * sweep);
                    for (int k = 0; k < 4; ++k) {
                        const double angle = shift + k * (Numeric::Pi / 2);
                        double travelled = clockwise ? startAngle - angle : angle - startAngle;
                        travelled = std::fmod(travelled, 2 * Numeric::Pi);
                        if (travelled < 0)
                            travelled += 2 * Numeric::Pi;
                        const double t = travelled / std::abs(sweep);
                        if (t > 0 && t < 1)
                            samples.push_back(t);
                    }
                    std::sort(samples.begin(), samples.end());
                    samples.erase(std::unique(samples.begin(), samples.end()), samples.end());
                    for (const auto &[axis, boundary] : blended) {
                        const auto side = [&](double t) { return arcPoint(t)[axis] - boundary; };
                        for (size_t i = 1; i < samples.size(); ++i) {
                            double a = samples[i - 1];
                            double b = samples[i];
                            double fa = side(a);
                            const double fb = side(b);
                            if (fa == 0) {
                                if (a > 0 && a < 1)
                                    cuts.push_back(a);
                                continue;
                            }
                            if (fb == 0 || (fa < 0) == (fb < 0))
                                continue;
                            for (int step = 0; step < 60 && b - a > 1e-15; ++step) {
                                const double m = a + (b - a) / 2;
                                const double fm = side(m);
                                if ((fm < 0) == (fa < 0)) {
                                    a = m;
                                    fa = fm;
                                } else {
                                    b = m;
                                }
                            }
                            cuts.push_back(a + (b - a) / 2);
                        }
                    }
                }
                if (cuts.size() > size_t(opt.maximumOutputLines)) {
                    return lineFail(QCoreApplication::
                                        translate("GCodeCompensator",
                                                  "Arc grid crossings exceed output budget"));
                }
                std::sort(cuts.begin(), cuts.end());
                cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
                std::function<bool(double, double, int)> refineArc;
                refineArc = [&](double ta, double tb, int depth) {
                    if (depth > 30)
                        return false;
                    const auto a = arcPoint(ta);
                    const auto b = arcPoint(tb);
                    const auto mid = arcPoint(ta + (tb - ta) / 2);
                    const auto ca = compensate(a);
                    const auto cb = compensate(b);
                    const auto cm = compensate(mid);
                    if (!Numeric::finite(ca) || !Numeric::finite(cb) || !Numeric::finite(cm))
                        return false;
                    const int column = std::clamp(int((mid[0] - rect.x()) / rect.width()
                                                      * (grid.columns - 1)),
                                                  0, grid.columns - 2);
                    const int row = std::clamp(int((mid[1] - rect.y()) / rect.height()
                                                   * (grid.rows - 1)),
                                               0, grid.rows - 2);
                    const double dx = rect.width() / (grid.columns - 1);
                    const double dy = rect.height() / (grid.rows - 1);
                    const double h00 = map.value(column, row);
                    const double h10 = map.value(column + 1, row);
                    const double h01 = map.value(column, row + 1);
                    const double h11 = map.value(column + 1, row + 1);
                    const double sx = std::max(std::abs(h10 - h00), std::abs(h11 - h01)) / dx;
                    const double sy = std::max(std::abs(h01 - h00), std::abs(h11 - h10)) / dy;
                    const double cross = std::abs((h11 - h10) - (h01 - h00)) / dx / dy;
                    // |p'| <= |dr| + R |sweep|, |p''| <= 2 |dr| |sweep| + R sweep^2.
                    const double circleFirst = outer * std::abs(sweep) + dr;
                    const double circleSecond = outer * sweep * sweep + 2 * dr * std::abs(sweep);
                    const double firstX = w == 0 ? std::abs(target[0] - position[0]) : circleFirst;
                    const double firstY = w == 1 ? std::abs(target[1] - position[1]) : circleFirst;
                    const double secondX = w == 0 ? 0 : circleSecond;
                    const double secondY = w == 1 ? 0 : circleSecond;
                    const double secondZ = (w == 2 ? 0 : circleSecond) + sx * secondX + sy * secondY
                        + 2 * cross * firstX * firstY;
                    const double bound = std::hypot(std::hypot(secondX, secondY), secondZ)
                        * (tb - ta) * (tb - ta) / 8;
                    if (!std::isfinite(bound))
                        return false;
                    if (distance(ca, cb) > opt.maximumSegmentLength
                        || bound > opt.chordTolerance * 0.5
                        || distance(cm, along(ca, cb, 0.5)) > opt.chordTolerance * 0.5) {
                        const double t = ta + (tb - ta) / 2;
                        return refineArc(ta, t, depth + 1) && refineArc(t, tb, depth + 1);
                    }
                    return addPoint(cb);
                };
                for (size_t i = 1; i < cuts.size(); ++i)
                    if (!refineArc(cuts[i - 1], cuts[i], 0)) {
                        return lineFail(QCoreApplication::translate(
                            "GCodeCompensator", "Arc outside map or subdivision budget exceeded"));
                    }
            }
            // Tiny coincident grid/arc cuts can differ by a few ULPs. Do not
            // emit identical rounded positions or divide their tiny lengths into
            // inverse-time feeds. Nominal state remains unrounded below.
            std::vector<Position> distinct;
            auto formatted = [](const Position &p) {
                return std::array<QByteArray, 3>{ Numeric::format(p[0]), Numeric::format(p[1]),
                                                  Numeric::format(p[2]) };
            };
            // A cut a hair from the endpoint (a grid line 1e-5 mm before it)
            // would make a tiny segment whose G93 feed explodes: merge steps
            // shorter than minimumStep into their neighbour, keeping the end.
            const Position start = compensate(position);
            double minimumStep = 1e-4; // mm
            if (inverse && motion != 0) {
                // A segment's G93 feed is F * total / its length: keep it
                // within 1e8 (a tenth of what can be written).
                double rawLength = 0;
                Position from = start;
                for (const auto &point : points) {
                    rawLength += distance(from, point);
                    from = point;
                }
                minimumStep = std::max(minimumStep, feed * rawLength / 1e8);
            }
            const auto startText = formatted(start);
            auto previousText = startText;
            for (size_t i = 0; i < points.size(); ++i) {
                const auto &point = points[i];
                const auto text = formatted(point);
                if (text[0].isEmpty() || text[1].isEmpty() || text[2].isEmpty()) {
                    return lineFail(QCoreApplication::
                                        translate("GCodeCompensator",
                                                  "Compensated coordinate out of range"));
                }
                if (text == previousText)
                    continue;
                const bool last = i + 1 == points.size();
                const Position &kept = distinct.empty() ? start : distinct.back();
                if (distance(kept, point) < minimumStep) {
                    if (!last)
                        continue;
                    // The end replaces the short interior points before it,
                    // and never repeats one as written.
                    while (!distinct.empty()
                           && (distance(distinct.back(), point) < minimumStep
                               || formatted(distinct.back()) == text)) {
                        distinct.pop_back();
                    }
                    if (distinct.empty() && text == startText)
                        continue;
                }
                distinct.push_back(point);
                previousText = text;
            }
            points = std::move(distinct);
            double totalLength = 0;
            Position previous = compensate(position);
            for (const auto &point : points) {
                totalLength += distance(previous, point);
                previous = point;
            }
            if (!std::isfinite(totalLength)) {
                return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                            "Nonfinite path length"));
            }
            if (!append(inverse && motion != 0 ? "G93" : "G94")) {
                return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                            "Output budget exceeded"));
            }
            previous = compensate(position);
            for (const auto &point : points) {
                QByteArray command = motion == 0 ? "G0" : "G1";
                for (int i = 0; i < 3; ++i) {
                    const auto number = Numeric::format(point[i]);
                    if (number.isEmpty()) {
                        return lineFail(QCoreApplication::
                                            translate("GCodeCompensator",
                                                      "Compensated coordinate out of range"));
                    }
                    command += ' ';
                    command += "XYZ"[i];
                    command += number;
                }
                if (motion != 0) {
                    const double segmentLength = distance(previous, point);
                    double f = inverse
                        ? (segmentLength > 0 && totalLength > 0 ? feed * totalLength / segmentLength
                                                                : feed)
                        : feed;
                    const auto text = Numeric::format(f);
                    if (text.isEmpty() || text == "0.000000") {
                        return lineFail(QCoreApplication::
                                            translate("GCodeCompensator",
                                                      "Compensated feed out of range"));
                    }
                    command += " F" + text;
                }
                command += std::exchange(spindle, { });
                if (!append(command)) {
                    return lineFail(QCoreApplication::
                                        translate("GCodeCompensator",
                                                  "Output line/budget limit exceeded"));
                }
                previous = point;
            }
            // A move too short to emit a segment still sets the spindle, in
            // the line's motion mode: under G0 a laser-mode M3 is disabled.
            if (!spindle.isEmpty()) {
                QByteArray command = motion == 0 ? "G0" : "G1";
                if (motion != 0) {
                    const auto text = Numeric::format(feed);
                    if (text.isEmpty() || text == "0.000000") {
                        return lineFail(QCoreApplication::
                                            translate("GCodeCompensator",
                                                      "Compensated feed out of range"));
                    }
                    command += " F" + text;
                }
                if (!append(command + std::exchange(spindle, { }))) {
                    return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                                "Output budget exceeded"));
                }
            }
            position = target;
        }
        // Output is in mm. Program end resets distance, feed mode, plane and
        // motion but not the units (gcode.c), so give an inch program its G20 back.
        if (unit != 1 && (after.contains(" M2") || after.contains(" M30")))
            after.prepend(" G20");
        if (!append(after.trimmed())) {
            return lineFail(QCoreApplication::translate("GCodeCompensator",
                                                        "Output budget exceeded"));
        }
    }
    // Restore the final source units/distance/feed mode for later interactive use.
    // After M2/M30 (which reset all of these but the units, restored above)
    // append nothing past program end.
    sourceLine = 0;
    if (!ended) {
        // G1 needs a positive feed on GRBL (error:22); without one (G93
        // zeroes it after each block), or one too small or large to write,
        // restore G0. G38.x from the snapshot is no mode to restore either.
        const auto feedText = Numeric::format(inverse ? feed : feed / unit);
        const bool hasFeed = feed > 0 && !feedText.isEmpty() && feedText != "0.000000";
        QByteArray restore = (unit == 1 ? QByteArray("G21") : QByteArray("G20"))
            + (incremental ? " G91" : " G90") + (inverse ? " G93" : " G94") + " G"
            + QByteArray::number(plane)
            + ((motion == 2 || motion == 3)
                       ? QByteArray{ }
                       : " G"
                               + QByteArray::number((motion == 1 && !hasFeed) || motion >= 380
                                                            ? 0
                                                            : motion));
        if (hasFeed)
            restore += " F" + feedText;
        if (!append(restore))
            return fail(QCoreApplication::translate("GCodeCompensator", "Output budget exceeded"));
    }
    output = std::move(generated);
    if (sourceLines)
        *sourceLines = std::move(generatedSources);
    return true;
}
} // namespace QtGrbl
