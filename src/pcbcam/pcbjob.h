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

#pragma once

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <atomic>
#include <optional>

// Gerber/Excellon to GRBL G-code (design 2026-12-26). Pure functions: any thread, no machine
// access, no exceptions. Lengths are millimetres, feeds mm/min.
namespace PcbCam {

enum class Side { Front, Back };

struct Diagnostic
{
    enum class Severity { Warning, Error };
    Severity severity = Severity::Error;
    QString message; // translated
    QString file; // empty if not about one input
    int line = 0; // 1-based, 0 if none
    std::optional<QPointF> at; // output coordinates
};

struct Sources
{
    QString copper;
    QString outline; // may be empty
    QStringList drills;
    Side side = Side::Front;
};

struct IsolationOptions
{
    double tipDiameter = 0.1;
    double angle = 30; // full V angle, degrees; 0 = straight cutter
    double depth = 0.05;
    double cuttingLength = 0; // 0: not checked
    int passes = 1;
    double overlap = 0.25; // of the cut width
    double feed = 100;
    double plungeFeed = 50;
    double spindle = 10000;
};

// The tool that makes the holes of one size.
struct DrillTool
{
    double hole = 0; // as holeSizes() gives it
    double diameter = 0;
    double cuttingLength = 0; // 0: not checked
    QString description; // ASCII, for the header; empty: the diameter
};

struct DrillOptions
{
    // One per hole size, or none at all: each hole then has a drill of its own size.
    QList<DrillTool> tools;
    double breakthrough = 0.3;
    double peck = 0.6;
    double feed = 50;
    double spindle = 10000;
};

struct OutlineOptions
{
    double cutter = 1.0;
    double cuttingLength = 0; // 0: not checked
    double breakthrough = 0.2;
    double step = 0.4;
    int tabs = 4;
    double tabWidth = 2.0;
    double tabHeight = 0.5; // material left above the board's bottom face
    double feed = 100;
    double plungeFeed = 50;
    double spindle = 10000;
};

struct Options
{
    IsolationOptions isolation;
    DrillOptions drill;
    OutlineOptions outline;
    double boardThickness = 1.6;
    double safeZ = 2;
    double spinUpSeconds = 2;
    // Reads and places the files only: the preview's copper and holes, no G-code.
    bool previewOnly = false;
};

struct OutputFile
{
    // <copper>-isolation.nc, <copper>-drill-<diameter>mm.nc or <copper>-outline.nc, in this
    // order; <copper> is the copper file's name without its last suffix.
    QString name;
    // Its header has the comments "Tool: 0.65 mm" (isolation: "Tool: 0.1 mm, 30 deg"),
    // with DrillOptions::tools also "Hole: 0.65 mm"; "Depth: 1.9 mm" and "Extents: X<from>..<to> Y<from>..<to>", each on its own line.
    QByteArray gcode;
    QRectF extents;
    double toolDiameter = 0;
};

using Polyline = QList<QPointF>;

struct Preview
{
    QList<Polyline> copper;
    QList<Polyline> isolation;
    QList<Polyline> outline;
    QList<QPair<QPointF, double>> holes; // centre, diameter
};

struct Result
{
    QList<OutputFile> files; // empty if any diagnostic is an Error
    QList<Diagnostic> diagnostics;
    Preview preview;
    QRectF board;
};

// The option limits of design §6.0; generate() checks them first.
QList<Diagnostic> validate(const Options &options);
// The hole sizes of these files as the file names show them, rising. A file that cannot be read
// has none: generate() reports it.
QList<double> holeSizes(const QStringList &drills, const std::atomic_bool *cancel);
// Width of the isolation cut at its depth: tip + 2 * depth * tan(angle / 2). With a cuttingLength
// the cone ends there, so a deeper cut is not wider.
double cutWidth(const IsolationOptions &options);
// cancel may be null; a cancelled run returns an empty result.
Result generate(const Sources &sources, const Options &options, const std::atomic_bool *cancel);

} // namespace PcbCam
