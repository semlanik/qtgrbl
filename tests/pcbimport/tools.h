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

#include "toolkit.h"

// Tools as the toolkit dialog saves them; each returns the id.
namespace TestTools {

inline QString add(QtGrbl::Toolkit &toolkit, const QString &type, bool milling, bool drilling,
                   const QVariantMap &values, const QString &name = { })
{
    return toolkit.save({
        { "type",     type     },
        { "name",     name     },
        { "milling",  milling  },
        { "drilling", drilling },
        { "values",   values   }
    });
}

inline QString vbit(QtGrbl::Toolkit &toolkit, double tip = 0.1, double angle = 60,
                    bool drilling = false, double shank = 4)
{
    return add(toolkit, "vbit", true, drilling,
               {
                   { "BT", tip   },
                   { "BA", angle },
                   { "SD", shank },
                   { "OL", 50    },
                   { "FL", 3     }
    });
}

inline QString endMill(QtGrbl::Toolkit &toolkit, double diameter = 1, bool milling = true,
                       bool drilling = false, double length = 4)
{
    return add(toolkit, "endmill", milling, drilling,
               {
                   { "CD", diameter },
                   { "CL", length   },
                   { "SD", 3.175    },
                   { "OL", 38       },
                   { "FL", 2        }
    });
}

inline QString drill(QtGrbl::Toolkit &toolkit, double diameter = 0.65, double length = 10)
{
    return add(toolkit, "drill", false, true,
               {
                   { "CD", diameter },
                   { "BA", 118      },
                   { "CL", length   },
                   { "SD", 3.175    },
                   { "OL", 38       }
    });
}

} // namespace TestTools
