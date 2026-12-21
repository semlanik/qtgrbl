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

#include "../grblconnection.h"
#include "../grblconsole.h"
#include "../grblengine.h"
#include "backendselection.h"

namespace QtGrbl {

namespace {

// Runs call in object's thread and waits for it: at once when it is this one.
template<typename Call>
void runIn(QObject *object, Call &&call)
{
    QMetaObject::invokeMethod(object, std::forward<Call>(call),
                              object->thread() == QThread::currentThread()
                                      ? Qt::DirectConnection
                                      : Qt::BlockingQueuedConnection);
}

// Brings backend back to this thread, then ends and joins thread (if any).
void joinThread(std::unique_ptr<QThread> &thread, MachineBackend *backend)
{
    if (!thread)
        return;
    if (backend) {
        auto *main = QThread::currentThread();
        runIn(backend, [backend, main] { backend->moveToThread(main); });
    }
    thread->quit();
    thread->wait();
    thread.reset();
}

} // namespace

MachineBackendHost::MachineBackendHost(QObject *parent) : QObject(parent) { }

// Without shutdown(): the backend is not asked to leave the machine safe, but
// the facades stop following it and its thread ends before it is deleted.
MachineBackendHost::~MachineBackendHost()
{
    detachAll();
    joinThread(m_thread, m_backend.get());
}

void MachineBackendHost::setFacades(GrblEngine *engine, GrblConnection *connection,
                                    GrblConsole *console)
{
    m_engine = engine;
    m_connection = connection;
    m_console = console;
}

void MachineBackendHost::start(std::unique_ptr<MachineBackend> backend, bool threaded)
{
    Q_ASSERT(!m_backend);
    m_backend = std::move(backend);
    if (!m_backend)
        return;
    // The facades read the backend's state while it is still in this thread.
    attachAll();
    if (!threaded)
        return;
    m_thread = std::make_unique<QThread>();
    m_thread->setObjectName(QStringLiteral("grbl"));
    m_backend->moveToThread(m_thread.get());
    m_thread->start();
}

bool MachineBackendHost::replace(std::unique_ptr<MachineBackend> backend)
{
    if (!backend)
        return false;
    if (m_backend) {
        bool connected = false;
        auto *current = m_backend.get();
        runIn(current, [current, &connected] { connected = current->isConnected(); });
        if (connected)
            return false;
        detachAll();
        // Deleted in its own thread, once its queued work is done.
        m_backend.release()->deleteLater();
    }
    m_backend = std::move(backend);
    attachAll();
    if (m_thread)
        m_backend->moveToThread(m_thread.get());
    return true;
}

void MachineBackendHost::shutdown()
{
    if (!m_backend)
        return;
    // The event loop is about to end: wait for the backend to leave the
    // machine safe and close the port.
    auto *backend = m_backend.get();
    runIn(backend, [backend] { backend->shutdown(); });
    joinThread(m_thread, backend);
    // The backend's last signals (a job's interruption) are queued for the facades now.
    if (m_engine)
        m_engine->shutdownFacade();
}

void MachineBackendHost::attachAll()
{
    auto *backend = m_backend.get();
    // The engine first: it attaches the probe controller to the backend's session, and
    // hears the settings and capabilities that following the selection's choice brings.
    if (m_engine)
        m_engine->attach(backend);
    if (m_connection)
        m_connection->attach(backend);
    if (m_console)
        m_console->attach(backend);
    BackendSelection::instance()->attach(backend);
}

void MachineBackendHost::detachAll()
{
    BackendSelection::instance()->detach();
    if (m_console)
        m_console->detach();
    if (m_connection)
        m_connection->detach();
    if (m_engine)
        m_engine->detach();
}

} // namespace QtGrbl
