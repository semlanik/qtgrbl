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

#pragma once

#include "machinebackend.h"

#include <QObject>
#include <QThread>

#include <memory>

namespace QtGrbl {

class GrblConnection;
class GrblConsole;
class GrblEngine;

// Owns the machine backend and the hardware thread it runs in, and wires the GUI-side
// facades to it (design §4). main.cpp creates one; tests may create their own without a
// thread (the backend then stays in the caller's thread).
class MachineBackendHost : public QObject
{
    Q_OBJECT
public:
    explicit MachineBackendHost(QObject *parent = nullptr);
    ~MachineBackendHost() override;

    // The facades to attach to every backend; call before start().
    void setFacades(GrblEngine *engine, GrblConnection *connection, GrblConsole *console);
    // Attaches the facades to backend; with threaded, moves it to a new "grbl" thread.
    void start(std::unique_ptr<MachineBackend> backend, bool threaded = true);
    // Replaces the backend while disconnected (false, nothing changed, otherwise).
    bool replace(std::unique_ptr<MachineBackend> backend);
    // aboutToQuit: the engine's shutdown (the backend leaves the machine safe and closes the
    // port), then the backend comes back to this thread and the thread is joined.
    void shutdown();

    MachineBackend *backend() const { return m_backend.get(); }

private:
    void attachAll();
    void detachAll();

    GrblEngine *m_engine = nullptr;
    GrblConnection *m_connection = nullptr;
    GrblConsole *m_console = nullptr;
    std::unique_ptr<MachineBackend> m_backend;
    std::unique_ptr<QThread> m_thread;
};

} // namespace QtGrbl
