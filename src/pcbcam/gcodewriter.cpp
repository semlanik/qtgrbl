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

#include "gcodewriter.h"

namespace {

QByteArray number(double value)
{
    QByteArray text = QByteArray::number(value, 'f', 4);
    while (text.endsWith('0'))
        text.chop(1);
    if (text.endsWith('.'))
        text.chop(1);
    if (text == "-0")
        text = "0";
    return text;
}

QByteArray comment(const QString &text)
{
    QString safe;
    safe.reserve(text.size());
    for (const QChar ch : text) {
        const ushort code = ch.unicode();
        if (code < ' ' || code > '~')
            continue;
        if (ch == '(' || ch == ')' || ch == '$' || ch == '%' || ch == '!' || ch == '?' || ch == '~'
            || ch == ';')
            continue;
        safe.append(ch);
    }
    // GRBL takes 79 characters a line, the brackets included.
    return "(" + safe.trimmed().left(77).trimmed().toLatin1() + ")";
}

void appendLine(QByteArray &program, const QByteArray &line)
{
    program.append(line);
    program.append('\n');
}

QByteArray header(const PcbCam::ProgramSettings &settings)
{
    // The comments are never translated: the file is ASCII.
    QByteArray program;
    const QStringList titleLines = settings.title.split('\n');
    for (const QString &line : titleLines)
        appendLine(program, comment(line));
    appendLine(program,
               comment(QStringLiteral("Work zero X0 Y0: lower left corner of the board, Z0: its "
                                      "top")));
    appendLine(program, "G21 G90 G94 G17");
    appendLine(program, "G0 Z" + number(settings.safeZ));
    if (settings.spindle > 0) {
        appendLine(program, "M3 S" + number(settings.spindle));
        if (settings.spinUpSeconds > 0)
            appendLine(program, "G4 P" + number(settings.spinUpSeconds));
    }
    return program;
}

} // namespace

namespace PcbCam {

QByteArray writeCuts(const QList<Cut> &cuts, const ProgramSettings &settings)
{
    QByteArray program = header(settings);
    bool wroteCut = false;
    bool haveFeed = false;
    double lastFeed = 0;
    QByteArray lastX;
    QByteArray lastY;
    QByteArray lastZ;

    for (const Cut &cut : cuts) {
        if (cut.isEmpty())
            continue;
        wroteCut = true;

        const Vec3 first = cut.first();
        lastX = number(first.x);
        lastY = number(first.y);
        lastZ = number(first.z);
        appendLine(program, "G0 X" + lastX + " Y" + lastY);
        appendLine(program, "G1 Z" + lastZ + " F" + number(settings.plungeFeed));
        lastFeed = settings.plungeFeed;
        haveFeed = true;

        for (qsizetype i = 1; i < cut.size(); ++i) {
            const Vec3 &point = cut[i];
            const QByteArray x = number(point.x);
            const QByteArray y = number(point.y);
            const QByteArray z = number(point.z);
            const bool sameXY = x == lastX && y == lastY;
            const bool sameZ = z == lastZ;

            if (sameXY) {
                if (!sameZ) {
                    if (point.z < cut[i - 1].z) {
                        QByteArray line = "G1 Z" + z;
                        if (!haveFeed || lastFeed != settings.plungeFeed) {
                            line += " F" + number(settings.plungeFeed);
                            lastFeed = settings.plungeFeed;
                            haveFeed = true;
                        }
                        appendLine(program, line);
                    } else {
                        appendLine(program, "G1 Z" + z);
                    }
                }
            } else {
                QByteArray line = "G1 X" + x + " Y" + y;
                if (!sameZ)
                    line += " Z" + z;
                if (!haveFeed || lastFeed != settings.feed) {
                    line += " F" + number(settings.feed);
                    lastFeed = settings.feed;
                    haveFeed = true;
                }
                appendLine(program, line);
            }

            lastX = x;
            lastY = y;
            lastZ = z;
        }

        appendLine(program, "G0 Z" + number(settings.safeZ));
    }

    if (!wroteCut)
        return { };

    if (settings.spindle > 0)
        appendLine(program, "M5");
    return program;
}

QByteArray writeDrills(const QList<QPointF> &holes, double depth, double peck,
                       const ProgramSettings &settings)
{
    if (holes.isEmpty())
        return { };

    QByteArray program = header(settings);
    for (const QPointF &hole : holes) {
        appendLine(program, "G0 X" + number(hole.x()) + " Y" + number(hole.y()));
        double done = 0;
        while (done < depth - 1e-9) {
            const double target = qMin(done + peck, depth);
            if (done > 0 && done > 0.2)
                appendLine(program, "G0 Z" + number(-(done - 0.2)));
            appendLine(program, "G1 Z" + number(-target) + " F" + number(settings.feed));
            appendLine(program, "G0 Z" + number(settings.safeZ));
            done = target;
        }
    }

    if (settings.spindle > 0)
        appendLine(program, "M5");
    return program;
}

} // namespace PcbCam
