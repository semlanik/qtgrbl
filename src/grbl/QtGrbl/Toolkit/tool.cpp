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

#include "tool.h"

#include <QCoreApplication>

#include <algorithm>
#include <array>
#include <cmath>

namespace QtGrbl {

namespace {

struct TypeName
{
    ToolType type;
    QLatin1StringView name;
};
constexpr std::array<TypeName, 3> TypeNames{
    {
     { ToolType::VBit, QLatin1StringView("vbit") },
     { ToolType::EndMill, QLatin1StringView("endmill") },
     { ToolType::Drill, QLatin1StringView("drill") },
     }
};

constexpr double HalfDegree = 3.14159265358979323846 / 360; // of a full angle, in radians

QString number(double value)
{
    QString result = QString::number(value, 'f', 4);
    if (result.contains(u'.')) {
        while (result.endsWith(QLatin1Char('0')))
            result.chop(1);
        if (result.endsWith(QLatin1Char('.')))
            result.chop(1);
    }
    return result;
}

bool finite(const Tool &tool, const QLatin1StringView code)
{
    const auto it = tool.values.constFind(code);
    return it != tool.values.constEnd() && std::isfinite(it.value());
}

bool validAngle(const Tool &tool)
{
    const double angle = tool.values.value(ToolCode::Angle);
    return angle > 0 && angle < 180;
}

double coneLength(const Tool &tool)
{
    const double tip = tool.values.value(ToolCode::Tip);
    const double shank = tool.values.value(ToolCode::Shank);
    const double angle = tool.values.value(ToolCode::Angle);
    return (shank - tip) / (2 * std::tan(angle * HalfDegree));
}

} // namespace

QString toolTypeName(ToolType type)
{
    for (const TypeName &known : TypeNames) {
        if (known.type == type)
            return known.name;
    }
    return { };
}

ToolType toolTypeFromName(const QString &name)
{
    for (const TypeName &known : TypeNames) {
        if (known.name == name)
            return known.type;
    }
    return ToolType::None;
}

const std::vector<ToolParameter> &toolParameters(ToolType type)
{
    static const std::vector<ToolParameter> none;
    static const std::vector<ToolParameter> vbit = {
        { ToolCode::Tip.data(), QT_TRANSLATE_NOOP("Toolkit", "Bit tip"), "mm", 0, 5 },
        { ToolCode::Angle.data(), QT_TRANSLATE_NOOP("Toolkit", "Bit angle"), "°", 5, 150 },
        { ToolCode::Shank.data(), QT_TRANSLATE_NOOP("Toolkit", "Shank"), "mm", 0.5, 25 },
        { ToolCode::OverallLength.data(), QT_TRANSLATE_NOOP("Toolkit", "Overall length"), "mm", 5,
         300 },
        { ToolCode::Flutes.data(), QT_TRANSLATE_NOOP("Toolkit", "Flutes"), "", 1, 12, true, false },
    };
    static const std::vector<ToolParameter> endMill = {
        { ToolCode::Diameter.data(), QT_TRANSLATE_NOOP("Toolkit", "Cutting diameter"), "mm", 0.1,
         10 },
        { ToolCode::CuttingLength.data(), QT_TRANSLATE_NOOP("Toolkit", "Cutting length"), "mm", 0.1,
         200 },
        { ToolCode::Shank.data(), QT_TRANSLATE_NOOP("Toolkit", "Shank"), "mm", 0.5, 25 },
        { ToolCode::OverallLength.data(), QT_TRANSLATE_NOOP("Toolkit", "Overall length"), "mm", 5,
         300 },
        { ToolCode::Flutes.data(), QT_TRANSLATE_NOOP("Toolkit", "Flutes"), "", 1, 12, true, false },
    };
    static const std::vector<ToolParameter> drill = {
        { ToolCode::Diameter.data(),      QT_TRANSLATE_NOOP("Toolkit", "Drill diameter"), "mm", 0.05,
         20                                                                                               },
        { ToolCode::Angle.data(),         QT_TRANSLATE_NOOP("Toolkit", "Point angle"),    "°",  60,   180 },
        { ToolCode::CuttingLength.data(), QT_TRANSLATE_NOOP("Toolkit", "Cutting length"), "mm", 0.1,
         200                                                                                              },
        { ToolCode::Shank.data(),         QT_TRANSLATE_NOOP("Toolkit", "Shank"),          "mm", 0.5,  25  },
        { ToolCode::OverallLength.data(), QT_TRANSLATE_NOOP("Toolkit", "Overall length"), "mm", 5,
         300                                                                                              },
    };

    switch (type) {
    case ToolType::VBit:
        return vbit;
    case ToolType::EndMill:
        return endMill;
    case ToolType::Drill:
        return drill;
    case ToolType::None:
        return none;
    }
    return none;
}

QMap<QString, QString> toolProblems(const Tool &tool)
{
    QMap<QString, QString> problems;
    if (tool.type == ToolType::None) {
        problems.insert(QStringLiteral("type"),
                        QCoreApplication::translate("Toolkit", "Choose a type."));
        return problems;
    }
    if (!tool.drilling && (tool.type == ToolType::Drill || !tool.milling)) {
        problems.insert(QStringLiteral("marks"),
                        QCoreApplication::translate("Toolkit", "Choose at least one use."));
    }

    const auto &parameters = toolParameters(tool.type);
    for (const auto &parameter : parameters) {
        const QString code = QString::fromLatin1(parameter.code);
        const auto it = tool.values.constFind(code);
        if (it == tool.values.constEnd()) {
            problems.insert(code, QCoreApplication::translate("Toolkit", "Enter a number."));
            continue;
        }
        const double value = it.value();
        if (!std::isfinite(value) || value < parameter.minimum || value > parameter.maximum) {
            problems.insert(code,
                            QCoreApplication::translate("Toolkit", "%1 to %2")
                                .arg(number(parameter.minimum))
                                .arg(number(parameter.maximum)));
            continue;
        }
        if (parameter.whole && std::trunc(value) != value)
            problems.insert(code, QCoreApplication::translate("Toolkit", "Enter a whole number."));
    }

    // Each check needs only the numbers it compares: the others may not be entered yet.
    const auto good = [&](QLatin1StringView code) { return !problems.contains(code); };
    const double overall = tool.values.value(ToolCode::OverallLength);
    if (tool.type == ToolType::VBit) {
        const bool cone = good(ToolCode::Tip) && good(ToolCode::Angle) && good(ToolCode::Shank)
            && good(ToolCode::OverallLength);
        if (cone && coneLength(tool) >= overall) {
            problems.insert(ToolCode::OverallLength,
                            QCoreApplication::translate("Toolkit",
                                                        "The cone is longer than the tool."));
        }
        if (good(ToolCode::Tip) && good(ToolCode::Shank)
            && tool.values.value(ToolCode::Tip) >= tool.values.value(ToolCode::Shank)) {
            problems.insert(ToolCode::Tip,
                            QCoreApplication::translate("Toolkit", "Must be less than the shank."));
        }
    } else if (good(ToolCode::CuttingLength) && good(ToolCode::OverallLength)
               && tool.values.value(ToolCode::CuttingLength) >= overall) {
        problems.insert(ToolCode::CuttingLength,
                        QCoreApplication::translate("Toolkit",
                                                    "Must be less than the overall length."));
    }
    return problems;
}

QString suggestedToolName(const Tool &tool)
{
    QStringList parts;
    QString typeName;

    const auto add = [&](QLatin1StringView prefix, QLatin1StringView code, const QString &suffix) {
        if (finite(tool, code))
            parts.append(prefix + number(tool.values.value(code)) + suffix);
    };

    switch (tool.type) {
    case ToolType::VBit:
        typeName = QLatin1StringView("V-bit ");
        add(QLatin1StringView("D"), ToolCode::Shank, QString());
        add(QLatin1StringView(""), ToolCode::Angle, QString::fromUtf8("°"));
        add(QLatin1StringView(""), ToolCode::Tip, QString());
        add(QLatin1StringView(""), ToolCode::OverallLength, QLatin1StringView("L"));
        add(QLatin1StringView(""), ToolCode::Flutes, QLatin1StringView("F"));
        break;
    case ToolType::EndMill:
        typeName = QLatin1StringView("End mill ");
        add(QLatin1StringView("D"), ToolCode::Diameter, QString());
        add(QLatin1StringView(""), ToolCode::CuttingLength, QString());
        add(QLatin1StringView("D"), ToolCode::Shank, QString());
        add(QLatin1StringView(""), ToolCode::OverallLength, QLatin1StringView("L"));
        add(QLatin1StringView(""), ToolCode::Flutes, QLatin1StringView("F"));
        break;
    case ToolType::Drill:
        typeName = QLatin1StringView("Drill ");
        add(QLatin1StringView("D"), ToolCode::Diameter, QString());
        add(QLatin1StringView(""), ToolCode::Angle, QString::fromUtf8("°"));
        add(QLatin1StringView(""), ToolCode::CuttingLength, QString());
        add(QLatin1StringView("D"), ToolCode::Shank, QString());
        add(QLatin1StringView(""), ToolCode::OverallLength, QLatin1StringView("L"));
        break;
    case ToolType::None:
        return { };
    }

    return parts.isEmpty() ? QString() : typeName + parts.join(u'*');
}

Tool withStartMarks(Tool tool)
{
    tool.milling = tool.type != ToolType::Drill && tool.type != ToolType::None;
    tool.drilling = tool.type == ToolType::Drill;
    return tool;
}

Tool normalizedTool(Tool tool)
{
    if (tool.type == ToolType::Drill)
        tool.milling = false;
    if (tool.type == ToolType::None) {
        tool.values.clear();
    } else {
        const auto &parameters = toolParameters(tool.type);
        for (auto it = tool.values.begin(); it != tool.values.end();) {
            const bool found = std::any_of(parameters.begin(), parameters.end(),
                                           [&](const ToolParameter &parameter) {
                                               return it.key() == QLatin1StringView(parameter.code);
                                           });
            if (!found)
                it = tool.values.erase(it);
            else
                ++it;
        }
    }
    tool.name = tool.name.trimmed();
    if (tool.name.isEmpty())
        tool.name = suggestedToolName(tool);
    return tool;
}

double drilledDiameter(const Tool &tool, double depth)
{
    if (tool.type == ToolType::None || !std::isfinite(depth) || depth < 0)
        return 0;
    if (tool.type == ToolType::VBit) {
        if (!finite(tool, ToolCode::Tip) || !finite(tool, ToolCode::Angle)
            || !finite(tool, ToolCode::Shank) || !validAngle(tool))
            return 0;
        const double tip = tool.values.value(ToolCode::Tip);
        const double shank = tool.values.value(ToolCode::Shank);
        const double angle = tool.values.value(ToolCode::Angle);
        const double diameter = tip + 2 * depth * std::tan(angle * HalfDegree);
        return std::min(diameter, shank);
    }
    if (tool.type == ToolType::EndMill || tool.type == ToolType::Drill) {
        if (!finite(tool, ToolCode::Diameter))
            return 0;
        return tool.values.value(ToolCode::Diameter);
    }
    return 0;
}

double cuttingLength(const Tool &tool)
{
    if (tool.type == ToolType::VBit) {
        if (!finite(tool, ToolCode::Tip) || !finite(tool, ToolCode::Angle)
            || !finite(tool, ToolCode::Shank) || !validAngle(tool))
            return 0;
        return coneLength(tool);
    }
    if (tool.type == ToolType::EndMill || tool.type == ToolType::Drill) {
        if (!finite(tool, ToolCode::CuttingLength))
            return 0;
        return tool.values.value(ToolCode::CuttingLength);
    }
    return 0;
}

QString toolSummary(const Tool &tool)
{
    QStringList parts;
    for (const auto &parameter : toolParameters(tool.type)) {
        const QString code = QString::fromLatin1(parameter.code);
        const auto it = tool.values.constFind(code);
        if (it == tool.values.constEnd())
            continue;
        if (parameter.whole) {
            parts << QCoreApplication::translate("Toolkit", "%n flute(s)", nullptr,
                                                 int(it.value()));
        } else {
            QString part = code + u' ' + number(it.value());
            const QString unit = QString::fromUtf8(parameter.unit);
            part += unit == QLatin1StringView("mm")
                ? u' ' + QCoreApplication::translate("Toolkit", "mm")
                : unit;
            parts << part;
        }
    }
    return parts.join(QString::fromUtf8(" · "));
}

bool toolLess(const Tool &a, const Tool &b)
{
    if (a.type != b.type)
        return static_cast<int>(a.type) < static_cast<int>(b.type);
    if (a.type == ToolType::VBit) {
        const double aa = a.values.value(ToolCode::Angle);
        const double ba = b.values.value(ToolCode::Angle);
        if (aa != ba)
            return aa < ba;
        const double at = a.values.value(ToolCode::Tip);
        const double bt = b.values.value(ToolCode::Tip);
        if (at != bt)
            return at < bt;
    } else {
        const double ad = a.values.value(ToolCode::Diameter);
        const double bd = b.values.value(ToolCode::Diameter);
        if (ad != bd)
            return ad < bd;
    }
    if (a.name != b.name)
        return a.name < b.name;
    return a.id < b.id;
}

} // namespace QtGrbl
