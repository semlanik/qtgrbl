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

#include "machinebackendhost.h"

// Wave 0 stub (contract only); plan task I7 implements the wiring.

namespace QtGrbl {

MachineBackendHost::MachineBackendHost(QObject *parent) : QObject(parent) { }

MachineBackendHost::~MachineBackendHost() = default;

void MachineBackendHost::setFacades(GrblEngine *engine, GrblConnection *connection,
                                    GrblConsole *console)
{
    m_engine = engine;
    m_connection = connection;
    m_console = console;
}

void MachineBackendHost::start(std::unique_ptr<MachineBackend> backend, bool)
{
    m_backend = std::move(backend);
}

bool MachineBackendHost::replace(std::unique_ptr<MachineBackend>)
{
    return false;
}

void MachineBackendHost::shutdown() { }

void MachineBackendHost::attachAll() { }

void MachineBackendHost::detachAll() { }

} // namespace QtGrbl
