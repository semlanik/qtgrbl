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
#include <cmath>

Q_STATIC_LOGGING_CATEGORY(DigitDisplay, "qtgrbl.digitdisplay", QtWarningMsg)

DigitalNumberDisplayImpl::DigitalNumberDisplayImpl()
{
}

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

void DigitalNumberDisplayImpl::setDecimalValue(int newDecimalValue)
{
    if (m_decimalValue == newDecimalValue)
        return;
    m_decimalValue = newDecimalValue;
    emit decimalValueChanged();
}

void DigitalNumberDisplayImpl::setIntegerValue(int newIntegerValue)
{
    if (m_integerValue == newIntegerValue)
        return;
    m_integerValue = newIntegerValue;
    emit integerValueChanged();
}

void DigitalNumberDisplayImpl::setCalculatedBefore(int newCalculatedBefore)
{
    if (m_calculatedBefore == newCalculatedBefore)
        return;
    m_calculatedBefore = newCalculatedBefore;
    emit calculatedBeforeChanged();
}

void DigitalNumberDisplayImpl::setCalculatedAfter(int newCalculatedAfter)
{
    if (m_calculatedAfter == newCalculatedAfter)
        return;
    m_calculatedAfter = newCalculatedAfter;
    emit calculatedAfterChanged();
}

void DigitalNumberDisplayImpl::setFits(bool newFits)
{
    if (m_fits == newFits)
        return;
    m_fits = newFits;
    emit fitsChanged();
}

void DigitalNumberDisplayImpl::setNegative(bool newNegative)
{
    if (m_negative == newNegative)
        return;
    m_negative = newNegative;
    emit negativeChanged();
}

void DigitalNumberDisplayImpl::recalculate()
{
    // QML pads with (before - calculatedBefore) characters while fits is
    // true: never let it see new counts with a stale fits. Turning false is
    // announced before the counts change, turning true after.
    auto invalid = [this] {
        setFits(false);
        setNegative(false);
        setIntegerValue(0);
        setDecimalValue(0);
        setCalculatedBefore(-1);
        setCalculatedAfter(-1);
    };
    // Both components are stored as int. Bound precision before formatting,
    // and let checked decimal parsing reject values outside that storage range.
    if (!m_value || !std::isfinite(*m_value) || m_before < 1 || m_before > 10 || m_after < 1
        || m_after > 9) {
        invalid();
        return;
    }
    const auto text = QByteArray::number(std::abs(*m_value), 'f', m_after);
    const auto point = text.indexOf('.');
    if (point <= 0) {
        invalid();
        return;
    }
    bool integerOk = false, decimalOk = false;
    const int integer = text.first(point).toInt(&integerOk);
    const int decimal = text.sliced(point + 1).toInt(&decimalOk);
    if (!integerOk || !decimalOk) {
        invalid();
        return;
    }
    int decimalDigits = 1;
    for (int remaining = decimal; remaining >= 10; remaining /= 10)
        ++decimalDigits;
    const bool fits = int(point) <= m_before && decimalDigits <= m_after;
    const bool negative = *m_value < 0 && (integer != 0 || decimal != 0);
    if (!fits)
        setFits(false);
    // A minus sign takes the padding's first cell: drop it while it may still
    // be short, add it once the counts are set.
    if (!negative)
        setNegative(false);
    setIntegerValue(integer);
    setDecimalValue(decimal);
    setCalculatedBefore(int(point));
    setCalculatedAfter(decimalDigits);
    if (negative)
        setNegative(true);
    if (fits)
        setFits(true);

    qCDebug(DigitDisplay) << *this;
}

QDebug operator<<(QDebug debug, const DigitalNumberDisplayImpl &data)
{
    const QDebugStateSaver save(debug);
    debug.nospace().noquote();
    debug << "DigitalNumberDisplayImpl(value: " << data.m_value << ", before: " << data.m_before
          << ", after: " << data.m_after << ", decimalValue: " << data.m_decimalValue
          << ", integerValue: " << data.m_integerValue
          << ", calculatedBefore: " << data.m_calculatedBefore
          << ", calculatedAfter: " << data.m_calculatedAfter << ", fits: " << data.m_fits << ")";
    return debug;
}
