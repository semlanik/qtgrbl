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

#include "machinebackendregistry.h"

#include "grblfamilybackend.h"


namespace QtGrbl::MachineBackendRegistry {

QList<DialectChoice> choices()
{
    return { { QStringLiteral("auto"), QStringLiteral("Auto") },
             { QStringLiteral("grbl"), QStringLiteral("GRBL") },
             { QStringLiteral("grblhal"), QStringLiteral("grblHAL") } };
}

std::unique_ptr<MachineBackend> create(const QString &familyId)
{
    if (familyId == QLatin1StringView("grbl-family"))
        return std::make_unique<GrblFamilyBackend>();
    return nullptr;
}

} // namespace QtGrbl::MachineBackendRegistry
