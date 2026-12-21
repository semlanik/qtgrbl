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

#include "grblheightmapstore.h"

#include "grblnumeric.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <cmath>
#include <limits>

namespace QtGrbl {
namespace {
// The messages keep the translation context they had in GrblProbeController.
QString translated(const char *text)
{
    return QCoreApplication::translate("QtGrbl::GrblProbeController", text);
}
} // namespace

bool saveHeightMap(const QString &path, const StoredHeightMap &stored, QString *error)
{
    const auto &map = stored.map;
    const auto size = map.size();
    const auto rect = map.rect();
    QJsonArray heights;
    QJsonArray offset;
    for (int row = 0; row < size.rows; ++row)
        for (int column = 0; column < size.columns; ++column)
            heights.append(map.value(column, row));
    for (double value : stored.context.offset)
        offset.append(value);
    QJsonObject data{
        { "version",          1                                },
        { "units",            "mm"                             },
        { "columns",          size.columns                     },
        { "rows",             size.rows                        },
        { "x",                rect.x()                         },
        { "y",                rect.y()                         },
        { "width",            rect.width()                     },
        { "height",           rect.height()                    },
        { "referenceZ",       stored.referenceZ                },
        { "workOffset",       offset                           },
        { "coordinateSystem", stored.context.coordinateSystem  },
        { "reportScale",      stored.context.reportScale       },
        { "heights",          heights                          }
    };
    if (stored.zero) {
        const auto &zero = *stored.zero;
        data.insert("zero", QJsonObject{
            { "coordinateSystem", zero.coordinateSystem },
            { "machineZ",         zero.machineZ         },
            { "machineX",         zero.machineXY.x()    },
            { "machineY",         zero.machineXY.y()    }
        });
    }
    QSaveFile file(path);
    const auto bytes = QJsonDocument(data).toJson();
    if (!file.open(QFile::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        *error = translated(QT_TRANSLATE_NOOP("QtGrbl::GrblProbeController",
                                              "Unable to save height map: %1"))
                         .arg(file.errorString());
        return false;
    }
    return true;
}

bool loadHeightMap(const QString &path, StoredHeightMap *stored, QString *error)
{
    QFile file(path);
    if (!file.open(QFile::ReadOnly) || file.size() > 64 * 1024 * 1024) {
        *error = translated(QT_TRANSLATE_NOOP("QtGrbl::GrblProbeController",
                             "Unable to read map file or file too large"));
        return false;
    }
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(file.readAll(), &parseError);
    const auto data = document.object();
    auto numberIn = [](const QJsonObject &object, const char *key) {
        const auto v = object.value(key);
        return v.isDouble() ? v.toDouble() : std::numeric_limits<double>::quiet_NaN();
    };
    auto number = [&](const char *key) { return numberIn(data, key); };
    auto invalid = [&] {
        *error = translated(QT_TRANSLATE_NOOP("QtGrbl::GrblProbeController",
                                              "Invalid/incomplete height-map file"));
        return false;
    };
    // 54-59, or 591-593 for G59.1-G59.3 (grblHAL), as MachineSnapshot keeps it: a system
    // Numeric::wcsWord() has a word for. The range check comes first so the cast is defined.
    auto validWcs = [](double v) {
        return std::isfinite(v) && std::floor(v) == v && v >= 54 && v <= 593
               && !Numeric::wcsWord(int(v)).isEmpty();
    };
    const double columns = number("columns");
    const double rows = number("rows");
    const double wcs = number("coordinateSystem");
    if (parseError.error != QJsonParseError::NoError || !document.isObject()
        || number("version") != 1 || data.value("units") != "mm" || !std::isfinite(columns)
        || !std::isfinite(rows) || columns < 2 || rows < 2 || columns > HeightMap::MaximumVertices
        || rows > HeightMap::MaximumVertices || std::floor(columns) != columns
        || std::floor(rows) != rows || !validWcs(wcs))
        return invalid();
    HeightMap candidate;
    if (!candidate.setRect({ number("x"), number("y"), number("width"), number("height") })
        || !candidate.setSize({ int(columns), int(rows) }))
        return invalid();
    const auto heights = data.value("heights").toArray();
    const auto offset = data.value("workOffset").toArray();
    const double reference = number("referenceZ");
    const double scale = number("reportScale");
    if (heights.size() != int(columns) * int(rows) || offset.size() != 3
        || Numeric::format(reference).isEmpty() || Numeric::format(candidate.rect().x()).isEmpty()
        || Numeric::format(candidate.rect().y()).isEmpty()
        || Numeric::format(candidate.rect().right()).isEmpty()
        || Numeric::format(candidate.rect().bottom()).isEmpty() || (scale != 1 && scale != 25.4))
        return invalid();
    MachineSnapshot context;
    context.coordinateSystem = int(wcs);
    context.reportScale = scale;
    for (int i = 0; i < 3; ++i) {
        if (!offset[i].isDouble() || Numeric::format(offset[i].toDouble()).isEmpty())
            return invalid();
        context.offset[i] = offset[i].toDouble();
    }
    std::optional<ProbeZeroReference> zero;
    if (data.contains("zero")) {
        const auto value = data.value("zero");
        if (!value.isObject())
            return invalid();
        const auto object = value.toObject();
        const double coordinateSystem = numberIn(object, "coordinateSystem");
        const double machineZ = numberIn(object, "machineZ");
        const double machineX = numberIn(object, "machineX");
        const double machineY = numberIn(object, "machineY");
        if (!validWcs(coordinateSystem) || Numeric::format(machineZ).isEmpty()
            || Numeric::format(machineX).isEmpty() || Numeric::format(machineY).isEmpty())
            return invalid();
        zero = ProbeZeroReference{ int(coordinateSystem), machineZ, { machineX, machineY } };
    }
    for (int i = 0; i < heights.size(); ++i)
        if (!heights[i].isDouble() || Numeric::format(heights[i].toDouble()).isEmpty()
            || !candidate.setVertexHeight(i % int(columns), i / int(columns),
                                          heights[i].toDouble()))
            return invalid();
    if (!candidate.isValid())
        return invalid();
    stored->map = std::move(candidate);
    stored->context = context;
    stored->referenceZ = reference;
    stored->zero = zero;
    return true;
}

} // namespace QtGrbl
