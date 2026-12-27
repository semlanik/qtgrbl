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

#include <QMap>
#include <QString>

#include <vector>

// The tools of the toolkit (design 2026-12-27): plain values, any thread. Lengths are mm, angles
// degrees.
namespace QtGrbl {

enum class ToolType { None, VBit, EndMill, Drill };

// "vbit", "endmill", "drill", as the file and the dialogs have them; empty and None otherwise.
QString toolTypeName(ToolType type);
ToolType toolTypeFromName(const QString &name);

struct ToolParameter
{
    const char *code; // "BT"; what the drawing's marker says
    const char *label; // English, translated in the context "Toolkit"
    const char *unit; // "mm", "°" or ""
    double minimum = 0;
    double maximum = 0;
    bool whole = false;
    bool marker = true; // it has a place in the drawing
};

struct Tool
{
    QString id; // a UUID; empty: never saved
    ToolType type = ToolType::None;
    QString name;
    bool milling = false;
    bool drilling = false;
    QMap<QString, double> values; // by code; a value not entered is absent
};

// The codes. In the order of the dialog, with their limits:
//   V-bit:    BT 0 to 5, BA 5 to 150, SD, OL, FL
//   end mill: CD 0.1 to 10, CL, SD, OL, FL
//   drill:    CD 0.05 to 20, BA 60 to 180, CL, SD, OL
//   CL 0.1 to 200, SD 0.5 to 25, OL 5 to 300, FL 1 to 12 (whole, no marker)
// Labels: BT "Bit tip", BA "Bit angle" (drill: "Point angle"), CD "Cutting diameter" (drill:
// "Drill diameter"), CL "Cutting length", SD "Shank", OL "Overall length", FL "Flutes".
namespace ToolCode {
inline constexpr QLatin1StringView Tip("BT");
inline constexpr QLatin1StringView Angle("BA");
inline constexpr QLatin1StringView Diameter("CD");
inline constexpr QLatin1StringView CuttingLength("CL");
inline constexpr QLatin1StringView Shank("SD");
inline constexpr QLatin1StringView OverallLength("OL");
inline constexpr QLatin1StringView Flutes("FL");
} // namespace ToolCode

// Empty for None.
const std::vector<ToolParameter> &toolParameters(ToolType type);
// What keeps the tool from being saved: code to translated message; "type" when none is chosen,
// "marks" when it is suitable for nothing (a drill: not for drilling, whatever its milling mark
// says). Values are all there, finite, within the limits and whole
// where the table says so;
// BT < SD, CL < OL, and a V-bit's cone is lower than OL.
// Empty: the tool is valid.
QMap<QString, QString> toolProblems(const Tool &tool);
// The size notation of the trade, as on a bit's box: "V-bit D4*60°*0.1*50L*3F" (SD, BA, BT, OL, FL),
// "End mill D1*4*D3.175*38L*2F" (CD, CL, SD, OL, FL), "Drill D0.65*118°*10*D3.175*38L" (CD, BA, CL,
// SD, OL). A number that is missing or not finite is left out; empty without any.
QString suggestedToolName(const Tool &tool);
// The tool with the suitability marks its type starts with.
Tool withStartMarks(Tool tool);
// As it is stored: a drill is never for milling, values of other types are dropped, the name is
// trimmed and an empty one is the suggested one.
Tool normalizedTool(Tool tool);
// The hole it makes at the board's surface: its cutting diameter; for a V-bit, what the cone
// has at this depth, at most the shank. 0 for None, while a number it needs is
// missing, for a V-bit angle not between 0 and 180, and for a depth below 0 or not finite.
double drilledDiameter(const Tool &tool, double depth);
// Its CL, or the height of a V-bit's cone. 0 in the same cases.
double cuttingLength(const Tool &tool);
// "BT 0.1 mm · BA 60° · SD 4 mm · OL 50 mm · 3 flutes"; what is not entered is left out. The flutes are
// translate("Toolkit", "%n flute(s)", nullptr, n).
QString toolSummary(const Tool &tool);
// By type, size (V-bits: BA, then BT), name and id.
bool toolLess(const Tool &a, const Tool &b);

} // namespace QtGrbl
