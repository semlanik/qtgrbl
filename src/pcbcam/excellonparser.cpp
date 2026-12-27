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

#include "excellonparser.h"

#include "translation.h"

#include <QHash>
#include <QRegularExpression>

#include <cmath>
#include <utility>

namespace PcbCam {
namespace {

using Error = std::optional<QString>;

constexpr double MaximumDiameter = 100; // mm
// As many as one job may have lines.
constexpr qsizetype MaximumHoles = 200000;
// Of a command: some patterns below take time by the square of the length.
constexpr qsizetype MaximumLineLength = 1000;

// How coordinates without a decimal point are read.
struct IntegerFormat
{
    int whole = 0; // digits; 0: not known
    int decimals = 0;
    bool padRight = false; // trailing zeros were left out
};

class Parser
{
public:
    // Handles one trimmed line; a text is an error.
    Error line(const QString &text, int number)
    {
        if (text.isEmpty())
            return std::nullopt;
        if (text.startsWith(u';'))
            return comment(text);
        if (text.size() > MaximumLineLength)
            return unknown(text);
        if (text == QLatin1StringView("M30") || text == QLatin1StringView("M00")) {
            m_ended = true;
            return std::nullopt;
        }
        if (text == QLatin1StringView("%") || text == QLatin1StringView("M95")) {
            m_header = false;
            return std::nullopt;
        }
        for (const char *ignored : { "M48", "FMAT,2", "G90", "G05", "ICI,OFF" }) {
            if (text == QLatin1StringView(ignored))
                return std::nullopt;
        }
        if (text == QLatin1StringView("M71"))
            return setUnit(1);
        if (text == QLatin1StringView("M72"))
            return setUnit(25.4);
        if (text.startsWith(QLatin1StringView("METRIC"))
            || text.startsWith(QLatin1StringView("INCH")))
            return unit(text);
        if (text.startsWith(u'T'))
            return tool(text);
        if (!m_header && (text.startsWith(u'X') || text.startsWith(u'Y')))
            return hole(text, number);
        static const QRegularExpression routing(QStringLiteral("^(G0[0-3]|G91|M1[5-7]|R[0-9])"));
        if (routing.match(text).hasMatch())
            return Tr::tr("Routing, repeats and incremental coordinates are not supported.");
        return unknown(text);
    }

    bool ended() const { return m_ended; }
    QList<Hole> takeHoles() { return std::move(m_holes); }

private:
    static QString unknown(const QString &text)
    {
        return Tr::tr("Unknown command: %1").arg(text.left(40));
    }

    Error comment(const QString &text)
    {
        static const QRegularExpression
            format(QStringLiteral("^;\\s*FILE_FORMAT=([1-6]):([1-6])$"));
        const QRegularExpressionMatch match = format.match(text);
        if (match.hasMatch()) {
            m_format.whole = match.captured(1).toInt();
            m_format.decimals = match.captured(2).toInt();
        }
        return std::nullopt;
    }

    // One unit per file: what was read before a change could mean either.
    Error setUnit(double mm)
    {
        if (m_unitMm != 0 && m_unitMm != mm)
            return Tr::tr("The unit changes within the file.");
        m_unitMm = mm;
        return std::nullopt;
    }

    Error unit(const QString &text)
    {
        static const QRegularExpression
            pattern(QStringLiteral("^(METRIC|INCH)(?:,(LZ|TZ))?(?:,0+\\.0+)?$"));
        const QRegularExpressionMatch match = pattern.match(text);
        if (!match.hasMatch())
            return unknown(text);
        // LZ: leading zeros are kept, so trailing ones are missing.
        if (match.hasCaptured(2))
            m_format.padRight = match.captured(2) == QLatin1StringView("LZ");
        return setUnit(match.captured(1) == QLatin1StringView("INCH") ? 25.4 : 1);
    }

    Error tool(const QString &text)
    {
        static const QRegularExpression pattern(QStringLiteral(
            "^T([0-9]{1,9})(?:C([0-9]+\\.?[0-9]*|\\.[0-9]+))?(?:[A-Z][0-9]+\\.?[0-9]*)*$"));
        const QRegularExpressionMatch match = pattern.match(text);
        if (!match.hasMatch())
            return unknown(text);
        const int number = match.captured(1).toInt();
        if (match.hasCaptured(2)) {
            if (m_unitMm == 0)
                return Tr::tr("The unit (METRIC or INCH) is missing.");
            const double diameter = match.captured(2).toDouble() * m_unitMm;
            if (!(diameter > 0 && diameter <= MaximumDiameter) || toNm(diameter) == 0)
                return Tr::tr("The tool's diameter must be above 0 and at most 100 mm.");
            m_tools.insert(number, toNm(diameter));
        }
        if (m_header)
            return std::nullopt;
        if (number != 0 && !m_tools.contains(number))
            return Tr::tr("Tool T%1 is not defined.").arg(number);
        m_tool = number; // T0: none
        return std::nullopt;
    }

    Error hole(const QString &text, int number)
    {
        if (text.contains(QLatin1StringView("G85")))
            return Tr::tr("Slots are not supported.");
        static const QRegularExpression
            pattern(QStringLiteral("^(?:X([-+]?[0-9.]+))?(?:Y([-+]?[0-9.]+))?$"));
        const QRegularExpressionMatch match = pattern.match(text);
        if (!match.hasMatch())
            return unknown(text);
        if (m_unitMm == 0)
            return Tr::tr("The unit (METRIC or INCH) is missing.");
        if (!m_tools.contains(m_tool))
            return Tr::tr("No tool is selected.");
        // A coordinate left out keeps its last value.
        for (const auto &[group, value] : { std::pair(1, &m_at.x), std::pair(2, &m_at.y) }) {
            if (!match.hasCaptured(group))
                continue;
            const QString digits = match.captured(group);
            if (!digits.contains(u'.') && m_format.whole == 0)
                return Tr::tr("Coordinates without a decimal point need a FILE_FORMAT comment.");
            const std::optional<double> mm = coordinate(digits);
            if (!mm || std::abs(*mm) > toMm(MaximumCoordinate))
                return Tr::tr("Invalid coordinate: %1").arg(digits.left(40));
            *value = toNm(*mm);
        }
        if (m_holes.size() == MaximumHoles)
            return Tr::tr("The file has too many holes.");
        m_holes.append(Hole{ m_at, m_tools.value(m_tool), number });
        return std::nullopt;
    }

    // In mm.
    std::optional<double> coordinate(QString text) const
    {
        bool ok = false;
        if (text.contains(u'.')) {
            const double value = text.toDouble(&ok) * m_unitMm;
            return ok && std::isfinite(value) ? std::optional(value) : std::nullopt;
        }
        const bool negative = text.startsWith(u'-');
        if (negative || text.startsWith(u'+'))
            text.remove(0, 1);
        const int width = m_format.whole + m_format.decimals;
        if (text.isEmpty() || text.size() > width)
            return std::nullopt;
        if (m_format.padRight)
            text = text.leftJustified(width, u'0');
        const double value = double(text.toLongLong(&ok)) / std::pow(10, m_format.decimals);
        return ok ? std::optional((negative ? -value : value) * m_unitMm) : std::nullopt;
    }

    double m_unitMm = 0; // 0: not known
    IntegerFormat m_format;
    QHash<int, Nm> m_tools; // diameters
    int m_tool = 0;
    Point64 m_at{ 0, 0 };
    bool m_header = true;
    bool m_ended = false;
    QList<Hole> m_holes;
};

} // namespace

Parsed<QList<Hole>> parseExcellon(const QByteArray &data, const std::atomic_bool *cancel)
{
    Parser parser;
    int number = 0;
    for (qsizetype start = 0; start < data.size() && !parser.ended();) {
        if (cancel && cancel->load(std::memory_order_relaxed))
            return { };
        qsizetype end = start;
        while (end < data.size() && data.at(end) != '\n' && data.at(end) != '\r')
            ++end;
        ++number;
        const QByteArrayView text = QByteArrayView(data).sliced(start, end - start).trimmed();
        if (const Error error = parser.line(QString::fromLatin1(text), number))
            return {
                { },
                ParseError{ *error, number }
            };
        start = end + 1;
        if (end + 1 < data.size() && data.at(end) == '\r' && data.at(end + 1) == '\n')
            ++start;
    }
    if (!parser.ended())
        return {
            { },
            ParseError{ Tr::tr("The file is cut short: M30 is missing."), number }
        };
    return { parser.takeHoles(), std::nullopt };
}

} // namespace PcbCam
