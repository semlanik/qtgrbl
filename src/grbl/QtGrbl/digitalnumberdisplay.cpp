/*
 * MIT License
 *
 * Copyright (c) 2025 Alexey Edelev <semlanik@gmail.com>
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

#include "digitalnumberdisplay.h"

#include <QByteArray>
#include <QLoggingCategory>
#include <algorithm>
#include <cmath>

Q_STATIC_LOGGING_CATEGORY(DigitDisplay, "qtgrbl.digitdisplay", QtWarningMsg)

void DigitalNumberDisplayImpl::setValue(qreal newValue)
{
    if (m_value && qFuzzyCompare(*m_value, newValue))
        return;
    m_value = newValue;
    emit valueChanged();

    recalculate();
}

void DigitalNumberDisplayImpl::setBefore(int newBefore)
{
    if (m_before == newBefore)
        return;
    m_before = newBefore;
    emit beforeChanged();

    recalculate();
}

void DigitalNumberDisplayImpl::setAfter(int newAfter)
{
    if (m_after == newAfter)
        return;
    m_after = newAfter;
    emit afterChanged();

    recalculate();
}

void DigitalNumberDisplayImpl::recalculate()
{
    QString integerText;
    QString decimalText;
    bool fits = false;
    // A double holds about 15 significant digits: wider fields would show
    // noise, and a huge precision would only cost memory.
    if (m_value && std::isfinite(*m_value) && m_before >= 1 && m_before <= 10 && m_after >= 1
        && m_after <= 9) {
        const auto text = QByteArray::number(std::abs(*m_value), 'f', m_after);
        const auto point = text.indexOf('.');
        if (point > 0 && point <= m_before) {
            const auto integer = text.first(point);
            const auto decimal = text.sliced(point + 1);
            // Below zero once rounded: -0.0001 shows as 0.000, without a sign.
            const bool negative = *m_value < 0
                && std::any_of(text.cbegin(), text.cend(), [](char c) { return c >= '1' && c <= '9'; });
            // The sign takes one cell; blank cells fill up to `before` digits.
            const auto blankCells = (negative ? 0 : 1) + m_before - int(point);
            integerText = QString(blankCells * SpacingSize, u' ')
                + (negative ? QStringLiteral("-") : QString()) + QString::fromLatin1(integer)
                + u'.';
            decimalText = QString::fromLatin1(decimal);
            fits = true;
        }
    }
    if (integerText == m_integerText && decimalText == m_decimalText && fits == m_fits)
        return;
    m_integerText = integerText;
    m_decimalText = decimalText;
    m_fits = fits;
    emit textChanged();
    qCDebug(DigitDisplay) << *this;
}

QDebug operator<<(QDebug debug, const DigitalNumberDisplayImpl &data)
{
    const QDebugStateSaver save(debug);
    debug.nospace().noquote();
    debug << "DigitalNumberDisplayImpl(value: " << data.m_value << ", before: " << data.m_before
          << ", after: " << data.m_after << ", integerText: \"" << data.m_integerText
          << "\", decimalText: \"" << data.m_decimalText << "\", fits: " << data.m_fits << ")";
    return debug;
}
