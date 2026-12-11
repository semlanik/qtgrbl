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

#pragma once

#include <QObject>
#include <QtQmlIntegration>
#include <optional>

// The text of an LCD readout: the value rounded to `after` decimals, with
// the integer part padded to `before` digit cells (plus one for the sign).
// DigitalNumberDisplay.qml shows these strings as they are.
class DigitalNumberDisplayImpl : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(qreal value READ value WRITE setValue NOTIFY valueChanged FINAL)
    Q_PROPERTY(int before READ before WRITE setBefore NOTIFY beforeChanged FINAL)
    Q_PROPERTY(int after READ after WRITE setAfter NOTIFY afterChanged FINAL)
    // Spaces per digit cell in the LCD font: blank cells and the sign's cell.
    Q_PROPERTY(int spacingSize READ spacingSize CONSTANT FINAL)

    // "   -12." and "250": padding, sign (below zero once rounded), digits.
    // Empty while the value does not fit.
    Q_PROPERTY(QString integerText READ integerText NOTIFY textChanged FINAL)
    Q_PROPERTY(QString decimalText READ decimalText NOTIFY textChanged FINAL)
    Q_PROPERTY(bool fits READ fits NOTIFY textChanged FINAL)
public:
    static constexpr int SpacingSize = 4;

    qreal value() const { return m_value.value_or(0); }
    int before() const { return m_before; }
    int after() const { return m_after; }
    int spacingSize() const { return SpacingSize; }
    QString integerText() const { return m_integerText; }
    QString decimalText() const { return m_decimalText; }
    bool fits() const { return m_fits; }

    void setValue(qreal newValue);
    void setBefore(int newBefore);
    void setAfter(int newAfter);

    friend QDebug operator<<(QDebug debug, const DigitalNumberDisplayImpl &data);
signals:
    void valueChanged();
    void beforeChanged();
    void afterChanged();
    void textChanged();

private:
    void recalculate();

    std::optional<qreal> m_value;
    int m_before = 3;
    int m_after = 3;
    QString m_integerText;
    QString m_decimalText;
    bool m_fits = false;
};
