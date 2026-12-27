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

#include "gerberparser.h"

#include "aperture.h"
#include "gerberdrawing.h"
#include "gerberlexer.h"
#include "translation.h"

#include <QHash>
#include <QRegularExpression>

#include <cmath>
#include <optional>

namespace PcbCam {
namespace {

using Error = std::optional<QString>;

constexpr int FirstAperture = 10;

// Reads one command from left to right.
class Reader
{
public:
    explicit Reader(QByteArrayView text) : m_text(text) { }

    bool atEnd() const { return m_at == m_text.size(); }
    bool take(char letter)
    {
        if (atEnd() || m_text.at(m_at) != letter)
            return false;
        ++m_at;
        return true;
    }
    // At most 12 digits; nothing without any.
    std::optional<qint64> number(bool mayHaveSign)
    {
        const bool negative = mayHaveSign && take('-');
        if (mayHaveSign && !negative)
            take('+');
        qint64 value = 0;
        int digits = 0;
        for (; !atEnd() && m_text.at(m_at) >= '0' && m_text.at(m_at) <= '9'; ++m_at) {
            if (++digits > 12)
                return std::nullopt;
            value = value * 10 + (m_text.at(m_at) - '0');
        }
        if (digits == 0)
            return std::nullopt;
        return negative ? -value : value;
    }

private:
    QByteArrayView m_text;
    qsizetype m_at = 0;
};

class Parser
{
public:
    // One command; a text is an error.
    Error command(const GerberBlock &block)
    {
        return block.extended ? extended(block) : words(block);
    }
    bool ended() const { return m_ended; }
    GerberImage take()
    {
        GerberImage image = m_drawing.take();
        image.fileFunction = m_fileFunction;
        return image;
    }

private:
    enum class Mode { Line, Clockwise, CounterClockwise };

    static QString unknown(const QByteArray &text)
    {
        return Tr::tr("Unknown command: %1").arg(QString::fromLatin1(text.left(40)));
    }
    static QString unsupported(const QByteArray &text)
    {
        return Tr::tr("%1 is not supported.").arg(QString::fromLatin1(text.left(40)));
    }

    // ---- Between '%'
    Error extended(const GerberBlock &block)
    {
        const QByteArray &text = block.text;
        if (!block.first) {
            if (m_macro.isEmpty())
                return unknown(text);
            m_macros[m_macro].append(text);
            return std::nullopt;
        }
        m_macro.clear();
        if (text.startsWith("TF"))
            return fileAttribute(text);
        if (text.startsWith("TA") || text.startsWith("TO") || text.startsWith("TD")
            || text.startsWith("IN") || text.startsWith("LN") || text == "IPPOS" || text == "OFA0B0"
            || text == "LMN") {
            return std::nullopt;
        }
        if (text.startsWith("FS"))
            return format(text);
        if (text.startsWith("MO"))
            return unit(text);
        if (text.startsWith("AD"))
            return defineAperture(text);
        if (text.startsWith("AM"))
            return beginMacro(text);
        if (text == "LPD" || text == "LPC") {
            m_drawing.setDark(text == "LPD");
            return std::nullopt;
        }
        if (text.startsWith("LR") || text.startsWith("LS")) {
            bool ok = false;
            const double value = text.sliced(2).toDouble(&ok);
            if (ok && value == (text.startsWith("LR") ? 0 : 1))
                return std::nullopt;
        }
        return unsupported(text);
    }

    Error fileAttribute(const QByteArray &text)
    {
        constexpr QByteArrayView Function("TF.FileFunction,");
        if (text.startsWith(Function))
            m_fileFunction = QString::fromLatin1(text.sliced(Function.size()));
        else if (text.startsWith("TF.FilePolarity,Negative"))
            return Tr::tr("Files of negative polarity are not supported.");
        return std::nullopt;
    }

    Error format(const QByteArray &text)
    {
        static const QRegularExpression pattern(QStringLiteral("^FSLAX([1-6][1-6])Y\\1$"));
        const QRegularExpressionMatch match = pattern.match(QString::fromLatin1(text));
        if (!match.hasMatch())
            return unsupported(text);
        m_decimals = match.captured(1).toInt() % 10;
        return std::nullopt;
    }

    Error unit(const QByteArray &text)
    {
        if (text == "MOMM")
            m_unitMm = 1;
        else if (text == "MOIN")
            m_unitMm = 25.4;
        else
            return unknown(text);
        return std::nullopt;
    }

    Error beginMacro(const QByteArray &text)
    {
        m_macro = text.sliced(2);
        if (m_macro.isEmpty())
            return unknown(text);
        m_macros[m_macro].clear();
        return std::nullopt;
    }

    Error defineAperture(const QByteArray &text)
    {
        static const QRegularExpression
            pattern(QStringLiteral("^ADD([0-9]{1,9})([A-Za-z_.$][A-Za-z0-9_.$-]*)(?:,(.+))?$"));
        const QRegularExpressionMatch match = pattern.match(QString::fromLatin1(text));
        if (!match.hasMatch())
            return unknown(text);
        const int number = match.captured(1).toInt();
        if (number < FirstAperture)
            return unknown(text);
        if (m_apertures.contains(number))
            return Tr::tr("Aperture D%1 is defined twice.").arg(number);
        if (m_unitMm == 0)
            return Tr::tr("The unit (MO) is missing.");
        QList<double> parameters;
        if (match.hasCaptured(3)) {
            for (const QString &field : match.captured(3).split(u'X')) {
                bool ok = false;
                parameters.append(field.toDouble(&ok));
                if (!ok || !std::isfinite(parameters.last()))
                    return unknown(text);
            }
        }

        const QByteArray name = match.captured(2).toLatin1();
        Parsed<Aperture> aperture;
        if (name == "C" || name == "R" || name == "O" || name == "P") {
            for (qsizetype i = 0; i < parameters.size(); ++i) {
                // Of a polygon the number of vertices and the rotation are no lengths.
                if (name != "P" || i == 0 || i == 3)
                    parameters[i] *= m_unitMm;
            }
            aperture = standardAperture(name.front(), parameters);
        } else if (m_macros.contains(name)) {
            aperture = macroAperture(m_macros.value(name), parameters, m_unitMm);
        } else {
            return Tr::tr("The aperture macro %1 is not defined.").arg(QString::fromLatin1(name));
        }
        if (aperture.error)
            return aperture.error->message;
        m_apertures.insert(number, aperture.value);
        return std::nullopt;
    }

    // ---- Everything else: G codes, coordinates and an operation
    Error words(const GerberBlock &block)
    {
        const QByteArray &text = block.text;
        if (text == "M02" || text == "M2" || text == "M00") {
            m_ended = true;
            return m_drawing.inRegion() ? Error(Tr::tr("A region is not closed.")) : std::nullopt;
        }
        Reader reader(text);
        while (reader.take('G')) {
            const std::optional<qint64> code = reader.number(false);
            if (!code)
                return unknown(text);
            if (*code == 4)
                return std::nullopt; // a comment
            if (const Error error = general(*code, text))
                return error;
        }
        if (reader.atEnd())
            return std::nullopt;

        Point64 target = m_at;
        Point64 centre = m_at; // I and J are measured from the current point
        bool placed = false;
        const std::pair<char, Nm *> coordinates[] = {
            { 'X', &target.x },
            { 'Y', &target.y },
            { 'I', &centre.x },
            { 'J', &centre.y }
        };
        for (const auto &[letter, value] : coordinates) {
            if (!reader.take(letter))
                continue;
            placed = true;
            const std::optional<qint64> number = reader.number(true);
            if (!number)
                return unknown(text);
            if (m_decimals < 0 || m_unitMm == 0)
                return Tr::tr("Coordinates come before the format and the unit.");
            const double mm = double(*number) * m_unitMm / std::pow(10, m_decimals);
            if (std::abs(mm) > toMm(MaximumCoordinate))
                return Tr::tr("A coordinate is beyond 2 m.");
            *value = toNm(mm) + (value == &centre.x || value == &centre.y ? *value : 0);
        }
        if (!reader.take('D'))
            return unknown(text);
        const std::optional<qint64> code = reader.number(false);
        if (!code || !reader.atEnd())
            return unknown(text);
        if (*code >= FirstAperture) {
            if (placed)
                return unknown(text);
            const auto found = *code < 1000000000 ? m_apertures.constFind(int(*code))
                                                  : m_apertures.constEnd();
            if (found == m_apertures.constEnd())
                return Tr::tr("Aperture D%1 is not defined.").arg(*code);
            m_aperture = *found;
            return std::nullopt;
        }
        return operation(int(*code), target, centre, block);
    }

    Error general(qint64 code, const QByteArray &text)
    {
        switch (code) {
        case 1:
            m_mode = Mode::Line;
            break;
        case 2:
            m_mode = Mode::Clockwise;
            break;
        case 3:
            m_mode = Mode::CounterClockwise;
            break;
        case 36:
            if (m_drawing.inRegion())
                return unknown(text);
            m_drawing.beginRegion();
            break;
        case 37:
            if (!m_drawing.inRegion())
                return unknown(text);
            m_drawing.endRegion();
            break;
        case 54:
        case 55:
        case 90:
            break;
        case 70:
            m_unitMm = 25.4;
            break;
        case 71:
            m_unitMm = 1;
            break;
        case 74:
            m_multiQuadrant = false;
            break;
        case 75:
            m_multiQuadrant = true;
            break;
        default:
            return unsupported("G" + QByteArray::number(code));
        }
        return std::nullopt;
    }

    Error operation(int code, const Point64 &target, const Point64 &centre,
                    const GerberBlock &block)
    {
        const Point64 from = m_at;
        const bool inRegion = m_drawing.inRegion();
        if (code == 2) {
            m_at = target;
            if (inRegion)
                m_drawing.moveInRegion(target);
            return std::nullopt;
        }
        if ((code != 1 && code != 3) || (code == 3 && inRegion))
            return unknown(block.text);
        if (!inRegion && !m_aperture)
            return Tr::tr("No aperture is selected.");
        m_at = target;
        if (code == 3)
            return m_drawing.flash(*m_aperture, target);

        const bool straight = m_mode == Mode::Line;
        Path64 path = { from, target };
        if (!straight) {
            if (!m_multiQuadrant)
                return Tr::tr("Arcs need G75.");
            const std::optional<Path64> chords = arc(from, target, centre,
                                                     m_mode == Mode::Clockwise);
            if (!chords)
                return Tr::tr("The two radii of an arc differ.");
            path = *chords;
        }
        if (inRegion)
            return m_drawing.drawInRegion(path);
        return m_drawing.draw(*m_aperture, path, straight, block.line);
    }

    GerberDrawing m_drawing;
    double m_unitMm = 0; // 0: not known
    int m_decimals = -1; // -1: not known
    QHash<int, Aperture> m_apertures;
    std::optional<Aperture> m_aperture; // the selected one
    QHash<QByteArray, QByteArrayList> m_macros;
    QByteArray m_macro; // the one whose body is being read
    Point64 m_at{ 0, 0 };
    Mode m_mode = Mode::Line;
    bool m_multiQuadrant = false;
    bool m_ended = false;
    QString m_fileFunction;
};

} // namespace

Parsed<GerberImage> parseGerber(const QByteArray &data, const std::atomic_bool *cancel)
{
    const Parsed<QList<GerberBlock>> blocks = gerberBlocks(data);
    if (blocks.error)
        return { { }, blocks.error };

    int line = 0;
    try {
        Parser parser;
        for (const GerberBlock &block : blocks.value) {
            if (cancel && cancel->load(std::memory_order_relaxed))
                return { };
            line = block.line;
            if (const Error error = parser.command(block))
                return {
                    { },
                    ParseError{ *error, line }
                };
            if (parser.ended())
                return { parser.take(), std::nullopt };
        }
    } catch (const std::exception &) {
        return {
            { },
            ParseError{ Tr::tr("The drawing has too many points."), line }
        };
    }
    return {
        { },
        ParseError{ Tr::tr("The file is cut short: M02 is missing."), line }
    };
}

} // namespace PcbCam
