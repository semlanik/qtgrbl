/*
 * MIT License
 *
 * Copyright (c) 2020 Alexey Edelev <semlanik@gmail.com>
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

#include "grblengine.h"

#include "ProbeControl/grblgcodecompensator.h"
#include "grblgcodestate.h"
#include "grbllanguage.h"
#include "grblserial.h"
#include "grblstatus.h"
#include <QDir>
#include <QStandardPaths>

#include <QFile>
#include <QTimer>
#include <QUrl>

#include <QDebug>

namespace {
// 5Hz according to recomendation:
// https://github.com/gnea/grbl/wiki/Grbl-v1.1-Interface#status-reporting
constexpr int StatusUpdateInterval = 200;
}

using namespace QtGrbl;

GrblEngine::GrblEngine(QObject *parent)
    : QObject(parent), m_gcodeState(std::make_unique<GrblGCodeState>()),
      m_grblStatus(std::make_unique<GrblStatus>()),
      m_settings(std::make_unique<GrblSettingsModel>()),
      m_settingsProxy(std::make_unique<GrblSettingsSortingModel>()),
      m_jog(std::make_unique<GrblJogController>(m_settings.get(), this))
{
    m_settingsProxy->setSourceModel(m_settings.get());
    m_settingsProxy->sort(0, Qt::AscendingOrder);
    // Model text is translated when read: re-announce it in the new language.
    connect(GrblLanguage::instance(), &GrblLanguage::languageChanged, this, [this] {
        m_gcodeState->retranslate();
        m_grblStatus->retranslate();
        m_settings->retranslate();
    });
    initStatusUpdates();
    m_probe = std::make_unique<GrblProbeController>();
    m_operationTimeout.setSingleShot(true);
    connect(&m_operationTimeout, &QTimer::timeout, this,
            [this] { abortOperation(tr("Controller response timed out")); });
    connect(m_probe.get(), &GrblProbeController::commandRequested, this,
            [this](const QByteArray &command) {
                if (m_operation == Operation::Probe && m_serialEngine) {
                    m_sessionCommands = true;
                    m_serialEngine->sendOwnedCommand(this, command);
                }
            });
    connect(m_probe.get(), &GrblProbeController::abortRequested, this,
            [this] { abortOperation(m_probe->error()); });
    connect(m_probe.get(), &GrblProbeController::completed, this, [this] {
        const auto path = automaticMapPath();
        if (!QDir().mkpath(QFileInfo(path).absolutePath())
            || !m_probe->save(QUrl::fromLocalFile(path)))
            setError(tr("Map is available in memory but automatic saving failed: %1")
                         .arg(m_probe->error()));
        finishOperation();
    });
    const auto path = automaticMapPath();
    if (QFile::exists(path))
        m_probe->load(QUrl::fromLocalFile(path));
}

GrblEngine::~GrblEngine()
{
    if (busy())
        abortOperation(tr("Engine shutting down"));
}

void GrblEngine::initStatusUpdates()
{
    m_statusTimer.setInterval(StatusUpdateInterval);
    m_statusTimer.setSingleShot(false);
    connect(&m_statusTimer, &QTimer::timeout, this,
            [this] { emit sendCommand(QByteArray("?"), CommandPriority::Realtime); });
}

void GrblEngine::setFilePath(const QString &fileUrl)
{
    if (busy()) {
        setError(tr("Wait for the current operation before selecting a file"));
        return;
    }
    QString filePath = QUrl(fileUrl).toLocalFile();
    m_file.close();
    m_file.setFileName("");
    if (!QFile::exists(filePath)) {
        qCritical() << "File doesn't exists" << filePath;
        emit filePathChanged();
        return;
    }

    m_file.setFileName(filePath);
    if (!m_file.open(QFile::ReadOnly)) {
        qCritical() << "Unable to open file" << filePath;
        m_file.setFileName("");
        emit filePathChanged();
        return;
    }
    emit filePathChanged();
}

void GrblEngine::resetState()
{
    m_grblStatus->clear();
    m_gcodeState->clear();
}

void GrblEngine::applySettings()
{
    const auto settings = m_settings->serialize(QtGrbl::GrblSettingsModel::SerializeMode::Changed);
    for (auto it = settings.cbegin(); it != settings.cend(); ++it)
        emit sendCommand(*it, CommandPriority::Back);
    emit sendCommand("$$", CommandPriority::Back);
    qDebug() << "Apply settings: " << settings;
}

void GrblEngine::saveSettings(const QUrl &fileUrl) const
{
    qDebug() << "Save settings to" << fileUrl;
    if (!fileUrl.isLocalFile()) {
        // TODO: show error message
        qDebug() << "Only local files are supported.";
        return;
    }

    QFile settingFile(fileUrl.path());
    if (!settingFile.open(QFile::WriteOnly)) {
        // TODO: show error message
        qDebug() << "Unable to open file to write settings" << settingFile.fileName();
        return;
    }
    const auto settings = m_settings->serialize();
    settingFile.write(settings.join("\r\n"));
}

void GrblEngine::start()
{
    beginOperation(Operation::StartFile);
}
void GrblEngine::startProbing()
{
    beginOperation(Operation::StartProbe);
}
void GrblEngine::cancelOperation()
{
    if (busy())
        abortOperation(tr("Operation cancelled"));
}
void GrblEngine::setError(const QString &error)
{
    if (m_error != error) {
        m_error = error;
        emit errorChanged();
    }
}
QString GrblEngine::automaticMapPath() const
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/heightmap.json";
}
void GrblEngine::beginOperation(Operation operation)
{
    if (busy()) {
        setError(tr("An operation is already active"));
        return;
    }
    if (operation == Operation::StartFile && !m_file.isOpen()) {
        setError(tr("Select a G-code file first"));
        return;
    }
    if (!m_serialEngine || !m_serialEngine->acquire(this)) {
        setError(tr("Connect to an idle controller with an empty command queue first"));
        return;
    }
    setError({ });
    m_operation = operation;
    m_snapshot = { };
    m_queryStep = 0;
    m_waitingForStatus = false;
    m_sessionCommands = false;
    m_job.clear();
    m_jobIndex = 0;
    emit busyChanged();
    emit jobProgressChanged();
    m_operationTimeout.start(10000);
    m_serialEngine->sendOwnedCommand(this, "$$");
}
void GrblEngine::receiveOperationResponse(const QByteArray &response)
{
    if (!busy())
        return;
    const auto line = response.trimmed();
    if (line.startsWith("ALARM:") || line.startsWith("error:") || line.startsWith("Grbl ")) {
        abortOperation(tr("Controller interrupted the operation: %1")
                           .arg(QString::fromLatin1(line)));
        return;
    }
    if (m_operation == Operation::StartProbe || m_operation == Operation::StartFile) {
        QString error;
        if (!m_snapshot.consume(response, &error)) {
            abortOperation(error);
            return;
        }
        if (m_waitingForStatus && line.startsWith('<')) {
            if (!m_snapshot.ready()) {
                abortOperation(tr("A complete, idle machine snapshot is required"));
                return;
            }
            prepareOperation();
        }
    } else if (m_operation == Operation::Probe)
        m_probe->receiveResponse(response);
    else if (m_operation == Operation::Finish && line.startsWith("<Idle|"))
        finishOperation();
}
void GrblEngine::commandFinished(const QByteArray &command, bool success)
{
    if (!busy()) {
        // A G-code line may change modal state (units, plane, offsets...). '$'
        // lines do not, and excluding them keeps $G and jogs from re-triggering.
        const auto line = command.trimmed();
        if (success && !line.isEmpty() && !line.startsWith('$'))
            refreshGCodeState();
        return;
    }
    if (!success) {
        abortOperation(tr("Controller rejected a command: %1")
                           .arg(QString::fromLatin1(command.trimmed())));
        return;
    }
    if (m_operation == Operation::StartProbe || m_operation == Operation::StartFile) {
        const QByteArrayList queries{ "$$", "$G", "$#" };
        if (m_queryStep >= queries.size() || command.trimmed() != queries[m_queryStep]) {
            abortOperation(tr("Unexpected acknowledgement while acquiring machine state"));
            return;
        }
        if (++m_queryStep < queries.size())
            m_serialEngine->sendOwnedCommand(this, queries[m_queryStep]);
        else {
            m_waitingForStatus = true;
            m_serialEngine->sendCommand(QByteArray("?"), CommandPriority::Realtime);
        }
    } else if (m_operation == Operation::Probe)
        m_probe->commandFinished(command, success);
    else if (m_operation == Operation::Stream) {
        if (m_jobIndex >= m_job.size() || command.trimmed() != m_job[m_jobIndex]) {
            abortOperation(tr("Unexpected acknowledgement while streaming"));
            return;
        }
        ++m_jobIndex;
        emit jobProgressChanged();
        sendNextLine();
    }
}
void GrblEngine::prepareOperation()
{
    m_operationTimeout.stop();
    if (m_operation == Operation::StartProbe) {
        m_operation = Operation::Probe;
        if (!m_probe->begin(m_snapshot))
            abortOperation(m_probe->error());
        return;
    }
    if (m_file.size() > 32 * 1024 * 1024 || !m_file.seek(0)) {
        abortOperation(tr("G-code file is too large or cannot be rewound"));
        return;
    }
    const auto program = m_file.readAll();
    if (m_file.error() != QFile::NoError) {
        abortOperation(tr("Unable to read G-code file"));
        return;
    }
    if (m_probe->enabled()) {
        if (!m_probe->matches(m_snapshot)) {
            abortOperation(tr("Stored map belongs to a different work offset; probe again or "
                              "select the matching frame"));
            return;
        }
        GCodeCompensator::Options options;
        options.referenceZ = m_probe->referenceZ();
        options.maximumSegmentLength = m_probe->maximumSegmentLength();
        QString error;
        if (!GCodeCompensator::transform(program, m_probe->map(), m_snapshot, options, m_job,
                                         error)) {
            abortOperation(error);
            return;
        }
    } else {
        for (auto line : program.split('\n')) {
            line = line.trimmed();
            if (line.isEmpty() || line == "%" || line.startsWith(';'))
                continue;
            // Strip standalone parenthesized comments, which receive no serial acknowledgement.
            if (line.startsWith('(') && line.endsWith(')') && line.count('(') == 1
                && line.count(')') == 1)
                continue;
            if (line.size() + 1 > GrblMaxCommandLineSize || line.contains('\0')
                || m_job.size() >= 200000) {
                abortOperation(tr("G-code line/output size limit exceeded"));
                return;
            }
            m_job.append(line);
        }
    }
    m_operation = Operation::Stream;
    subscribeStatusUpdate();
    sendNextLine();
}
void GrblEngine::sendNextLine()
{
    m_operationTimeout.start(300000);
    if (m_jobIndex < m_job.size()) {
        m_sessionCommands = true;
        m_serialEngine->sendOwnedCommand(this, m_job[m_jobIndex]);
    } else {
        // GRBL ok means accepted, not motion complete. Keep ownership until Idle.
        m_operation = Operation::Finish;
        m_serialEngine->sendCommand(QByteArray("?"), CommandPriority::Realtime);
    }
}
void GrblEngine::finishOperation()
{
    m_operationTimeout.stop();
    m_operation = Operation::None;
    if (m_serialEngine)
        m_serialEngine->release(this);
    emit busyChanged();
    emit operationCompleted();
}
void GrblEngine::abortOperation(const QString &reason)
{
    if (!busy())
        return;
    const bool mayBeMoving = m_sessionCommands;
    m_operation = Operation::None;
    m_operationTimeout.stop();
    if (m_probe->busy())
        m_probe->abort(reason);
    // A preflight rejection must not silently turn the next Start into an
    // uncompensated job. Disable only when an interrupted session could move.
    if (mayBeMoving)
        m_probe->setEnabled(false);
    setError(reason);
    if (m_serialEngine) {
        // An in-flight query still owns its eventual ok, even after cancellation.
        // Keep that acknowledgement paired; clear motion only when issuing reset.
        m_serialEngine->discardPendingCommands(!mayBeMoving);
        if (mayBeMoving && m_serialEngine->isConnected()) {
            m_serialEngine->sendCommand(QByteArray("!"), CommandPriority::Realtime);
            m_serialEngine->sendCommand(QByteArray("\x18"), CommandPriority::Realtime);
            m_serialEngine->setStatus(GrblSerial::Status::Unknown);
        }
        m_serialEngine->release(this);
    }
    emit busyChanged();
}

void GrblEngine::home()
{
    if (m_serialEngine.isNull()) {
        qCritical() << "Unable to reset the current position to zero, serial engine is null";
        return;
    }
    emit sendCommand(QByteArray("$H"), CommandPriority::Back);
}

void GrblEngine::resetToZero()
{
    if (m_serialEngine.isNull()) {
        qCritical() << "Unable to reset the current position to zero, serial engine is null";
        return;
    }

    emit sendCommand(QByteArray("G92 X0 Y0 Z0"), CommandPriority::Back);
}

void GrblEngine::attach(GrblSerial *serialEngine)
{
    if (!m_serialEngine.isNull()) {
        qCritical() << "Already attached to serial engine";
        return;
    }

    m_serialEngine = serialEngine;
    connect(this, qOverload<const QByteArray &, QtGrbl::CommandPriority>(&GrblEngine::sendCommand),
            m_serialEngine,
            qOverload<const QByteArray &, QtGrbl::CommandPriority>(&GrblSerial::sendCommand));
    connect(this,
            qOverload<const QByteArrayList &, QtGrbl::CommandPriority>(&GrblEngine::sendCommand),
            m_serialEngine,
            qOverload<QByteArrayList, QtGrbl::CommandPriority>(&GrblSerial::sendCommand));
    connect(m_serialEngine, &GrblSerial::commandFinished, this, &GrblEngine::commandFinished);
    connect(m_serialEngine, &GrblSerial::isConnectedChanged, this, [this] {
        if (!m_serialEngine->isConnected()) {
            abortOperation(tr("Serial port disconnected"));
            m_probe->setEnabled(false);
        }
    });
    connect(m_serialEngine, &GrblSerial::queueCleared, this, [this] {
        if (busy())
            abortOperation(tr("Command queue cleared"));
    });
    connect(m_serialEngine, &GrblSerial::responseReceived, this,
            [this](const QByteArray &response) {
                if (response.startsWith("Grbl ") || response.startsWith("ALARM:"))
                    m_probe->setEnabled(false);
                receiveOperationResponse(response);
                if (response.startsWith("Grbl ")) {
                    // A reset restores GRBL's default modal state. GrblSerial clears its
                    // queue for the welcome line after this signal, so query afterwards.
                    QMetaObject::
                        invokeMethod(this, [this] { refreshGCodeState(); }, Qt::QueuedConnection);
                }
                if (response.startsWith(GCodeStatePrefix)) {
                    m_gcodeState->parseRawData(response);
                } else if (response.startsWith(GrblStatusPrefix)) {
                    m_grblStatus->parseRawData(response);
                } else if (response.startsWith('$')) {
                    if (!m_settings->parseItemData(response))
                        qDebug() << "Unknown setting received" << response;
                }
            });
}

void GrblEngine::hold()
{
    if (m_serialEngine.isNull()) {
        qCritical() << "Unable to hold, serial engine is null";
        return;
    }
    m_operationTimeout.stop();
    emit sendCommand(QByteArray("!"), CommandPriority::Realtime);
}

void GrblEngine::resume()
{
    if (m_serialEngine.isNull()) {
        qCritical() << "Unable to resume, serial engine is null";
        return;
    }
    emit sendCommand(QByteArray("~"), CommandPriority::Realtime);
    if (busy())
        m_operationTimeout.start(300000);
    subscribeStatusUpdate();
}

void GrblEngine::stop()
{
    if (m_serialEngine.isNull()) {
        qCritical() << "Unable to stop, serial engine is null";
        return;
    }
    if (busy()) {
        abortOperation(tr("Operation stopped"));
        return;
    }
    m_serialEngine->clearCommandQueue();
    emit sendCommand(QByteArrayList() << "M5" << "M0", CommandPriority::Front);
}

void GrblEngine::returnToZero()
{
    if (m_serialEngine.isNull()) {
        qCritical() << "Unable to resume, serial engine is null";
        return;
    }
    emit sendCommand(QByteArrayList() << "G90" << "G0 Z5" << "G0 Y0 X0" << "G0 Z0",
                     CommandPriority::Front);
}

void GrblEngine::reset()
{
    if (busy())
        abortOperation(tr("Controller reset"));
    m_probe->setEnabled(false);
    emit sendCommand(QByteArray("\x18"), CommandPriority::Realtime);
}

void GrblEngine::resetAlarm()
{
    emit sendCommand(QByteArray("$X"), CommandPriority::Front);
}

void GrblEngine::updateGCodeState()
{
    m_gcodeState->clear();
    emit sendCommand(QByteArray("$G"), CommandPriority::Front);
}

void GrblEngine::refreshGCodeState()
{
    // Keep the displayed state until the reply replaces it.
    if (!busy() && m_serialEngine && m_serialEngine->isConnected())
        emit sendCommand(QByteArray("$G"), CommandPriority::Front);
}

void GrblEngine::subscribeStatusUpdate()
{
    m_statusTimer.start();
}

void GrblEngine::unsubscribeStatusUpdate()
{
    m_statusTimer.stop();
}

void GrblEngine::requestSettings()
{
    emit sendCommand(QByteArray("$$"), CommandPriority::Front);
}

void GrblEngine::clearSettings()
{
    m_settings->clear();
}
