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

#include "grblerrorcodemapper.h"

#include "grbllanguage.h"
#include "machine/grblcodetexts.h"

#include <QCoreApplication>

GrblErrorCodeMapper::GrblErrorCodeMapper(QObject *parent) : QObject(parent)
{
    // The texts are translated when read.
    connect(QtGrbl::GrblLanguage::instance(), &QtGrbl::GrblLanguage::languageChanged, this,
            &GrblErrorCodeMapper::changed);
}

std::optional<QtGrbl::CodeText> GrblErrorCodeMapper::text(int code) const
{
    auto own = m_dialect ? m_dialect->errorText(code) : QtGrbl::grblErrorText(code);
    if (own)
        return own;
    const auto described = m_descriptions.constFind(code);
    if (described != m_descriptions.constEnd())
        return *described;
    return std::nullopt;
}

QString GrblErrorCodeMapper::getString(int errorCode) const
{
    if (const auto found = text(errorCode))
        return found->message;
    return QCoreApplication::translate("GrblErrorCodeMapper", "Unknown error");
}

QString GrblErrorCodeMapper::getDetails(int errorCode) const
{
    if (const auto found = text(errorCode))
        return found->details;
    return QCoreApplication::translate("GrblErrorCodeMapper",
                                       "Error %1 is not described by GRBL 1.1. See the "
                                       "controller firmware documentation.")
        .arg(errorCode);
}

void GrblErrorCodeMapper::setDialect(const QtGrbl::GrblDialect *dialect)
{
    if (m_dialect == dialect)
        return;
    m_dialect = dialect;
    emit changed();
}

void GrblErrorCodeMapper::setDescriptions(const QtGrbl::CodeDescriptions &descriptions)
{
    m_descriptions = descriptions;
    emit changed();
}

void GrblErrorCodeMapper::clearDescriptions()
{
    if (m_descriptions.isEmpty())
        return;
    m_descriptions.clear();
    emit changed();
}
