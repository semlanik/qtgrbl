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

#include "optionfields.h"

#include <algorithm>
#include <cmath>

namespace PcbCam {
namespace {

// Far outside every limit, so validate() still refuses it.
int toWhole(double value)
{
    return std::isfinite(value) ? int(std::lround(std::clamp(value, -1e6, 1e6))) : -1000000;
}

} // namespace

const std::vector<OptionField> &optionFields()
{
    static const std::vector<OptionField> fields = {
        { "tip",                "Isolation bit: tip diameter, mm",                            false,
         [](const Options &option) -> double { return option.isolation.tipDiameter; },
         [](Options &option, double value) { option.isolation.tipDiameter = value; }     },
        { "angle",              "Isolation bit: full angle, degrees; 0: a straight cutter",   false,
         [](const Options &option) -> double { return option.isolation.angle; },
         [](Options &option, double value) { option.isolation.angle = value; }           },
        { "depth",              "Isolation depth, mm",                                        false,
         [](const Options &option) -> double { return option.isolation.depth; },
         [](Options &option, double value) { option.isolation.depth = value; }           },
        { "passes",             "Isolation passes, 1 to 20",                                  true,
         [](const Options &option) -> double { return option.isolation.passes; },
         [](Options &option, double value) { option.isolation.passes = toWhole(value); } },
        { "overlap",            "Overlap of the isolation passes, 0 to 0.9 of the cut width", false,
         [](const Options &option) -> double { return option.isolation.overlap; },
         [](Options &option, double value) { option.isolation.overlap = value; }         },
        { "isolation-feed",     "Isolation feed, mm/min",                                     false,
         [](const Options &option) -> double { return option.isolation.feed; },
         [](Options &option, double value) { option.isolation.feed = value; }            },
        { "isolation-plunge",   "Isolation plunge feed, mm/min",                              false,
         [](const Options &option) -> double { return option.isolation.plungeFeed; },
         [](Options &option, double value) { option.isolation.plungeFeed = value; }      },
        { "isolation-speed",    "Isolation spindle speed; 0 leaves the spindle alone",        false,
         [](const Options &option) -> double { return option.isolation.spindle; },
         [](Options &option, double value) { option.isolation.spindle = value; }         },
        { "drill-breakthrough", "Drilling below the board, mm",                               false,
         [](const Options &option) -> double { return option.drill.breakthrough; },
         [](Options &option, double value) { option.drill.breakthrough = value; }        },
        { "peck",               "Depth of one peck, mm",                                      false,
         [](const Options &option) -> double { return option.drill.peck; },
         [](Options &option, double value) { option.drill.peck = value; }                },
        { "drill-feed",         "Drilling feed, mm/min",                                      false,
         [](const Options &option) -> double { return option.drill.feed; },
         [](Options &option, double value) { option.drill.feed = value; }                },
        { "drill-speed",        "Drilling spindle speed",                                     false,
         [](const Options &option) -> double { return option.drill.spindle; },
         [](Options &option, double value) { option.drill.spindle = value; }             },
        { "cutter",             "Outline cutter diameter, mm",                                false,
         [](const Options &option) -> double { return option.outline.cutter; },
         [](Options &option, double value) { option.outline.cutter = value; }            },
        { "cut-breakthrough",   "Outline cut below the board, mm",                            false,
         [](const Options &option) -> double { return option.outline.breakthrough; },
         [](Options &option, double value) { option.outline.breakthrough = value; }      },
        { "step",               "Depth of one lap of the outline, mm",                        false,
         [](const Options &option) -> double { return option.outline.step; },
         [](Options &option, double value) { option.outline.step = value; }              },
        { "tabs",               "Tabs per contour, 0 to 50",                                  true,
         [](const Options &option) -> double { return option.outline.tabs; },
         [](Options &option, double value) { option.outline.tabs = toWhole(value); }     },
        { "tab-width",          "Width of a tab, mm",                                         false,
         [](const Options &option) -> double { return option.outline.tabWidth; },
         [](Options &option, double value) { option.outline.tabWidth = value; }          },
        { "tab-height",         "Material a tab keeps above the board's bottom, mm",          false,
         [](const Options &option) -> double { return option.outline.tabHeight; },
         [](Options &option, double value) { option.outline.tabHeight = value; }         },
        { "cut-feed",           "Outline feed, mm/min",                                       false,
         [](const Options &option) -> double { return option.outline.feed; },
         [](Options &option, double value) { option.outline.feed = value; }              },
        { "cut-plunge",         "Outline plunge feed, mm/min",                                false,
         [](const Options &option) -> double { return option.outline.plungeFeed; },
         [](Options &option, double value) { option.outline.plungeFeed = value; }        },
        { "cut-speed",          "Outline spindle speed",                                      false,
         [](const Options &option) -> double { return option.outline.spindle; },
         [](Options &option, double value) { option.outline.spindle = value; }           },
        { "board-thickness",    "Board thickness, mm",                                        false,
         [](const Options &option) -> double { return option.boardThickness; },
         [](Options &option, double value) { option.boardThickness = value; }            },
        { "safe-z",             "Height of the travel moves, mm",                             false,
         [](const Options &option) -> double { return option.safeZ; },
         [](Options &option, double value) { option.safeZ = value; }                     },
        { "spin-up",            "Wait after starting the spindle, s",                         false,
         [](const Options &option) -> double { return option.spinUpSeconds; },
         [](Options &option, double value) { option.spinUpSeconds = value; }             },
    };
    return fields;
}

} // namespace PcbCam
