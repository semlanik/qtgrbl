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

#include "machine/grbldialect.h"
#include "qmlsingletonebase.h"

class GrblAlarmCodeMapper : public QObject
{
    Q_OBJECT
public:
    GrblAlarmCodeMapper(QObject *parent = nullptr);

    static GrblAlarmCodeMapper *instance()
    {
        static GrblAlarmCodeMapper instance;
        return &instance;
    }

    Q_INVOKABLE QString getString(int errorCode) const;
    Q_INVOKABLE QString getDetails(int errorCode) const;

    // The texts: the dialect's own (GRBL 1.1's while none is set), then the connection's
    // enumerated ones ($EA), then "Unknown alarm".
    void setDialect(const QtGrbl::GrblDialect *dialect);
    void setDescriptions(const QtGrbl::CodeDescriptions &descriptions);
    void clearDescriptions();

signals:
    // The texts changed (dialect, descriptions or language): read them again.
    void changed();

private:
    std::optional<QtGrbl::CodeText> text(int code) const;

    const QtGrbl::GrblDialect *m_dialect = nullptr;
    QtGrbl::CodeDescriptions m_descriptions;
};

class QmlGrblAlarmCodeMapper : public QmlSingletoneBase<GrblAlarmCodeMapper>
{
    Q_GADGET
    QML_FOREIGN(GrblAlarmCodeMapper)
    QML_SINGLETON
    QML_NAMED_ELEMENT(GrblAlarmCodeMapper)
};
