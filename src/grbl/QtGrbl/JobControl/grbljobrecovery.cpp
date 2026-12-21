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

#include "grbljobrecovery.h"

#include "grbljobfile.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace QtGrbl {

namespace {

constexpr int DefaultWriteInterval = 2000; // ms

QList<double> toList(const Numeric::Position &position)
{
    return { position[0], position[1], position[2] };
}

// A job file as the backend reads it (pool threads): a regular file within the size limit.
std::optional<QByteArray> readJobFile(const QString &path, QString *error)
{
    if (path.isEmpty()) {
        *error = GrblJobRecovery::tr("Select a G-code file first");
        return std::nullopt;
    }
    QFile file(path);
    QString openError;
    if (!GrblJobFile::openRegular(file, openError)) {
        *error = GrblJobRecovery::tr("Unable to read the G-code file: %1").arg(openError);
        return std::nullopt;
    }
    if (file.size() > GrblMaximumJobFileSize) {
        *error = GrblJobRecovery::tr("The G-code file is too large");
        return std::nullopt;
    }
    return file.readAll();
}

} // namespace

GrblJobRecovery::GrblJobRecovery(const QString &checkpointPath, QObject *parent)
    : QObject(parent), m_checkpointPath(checkpointPath), m_rules(grbl11JobRules())
{
    m_pool.setMaxThreadCount(1);
    m_writeTimer.setSingleShot(true);
    m_writeTimer.setInterval(DefaultWriteInterval);
    connect(&m_writeTimer, &QTimer::timeout, this, &GrblJobRecovery::writeNow);
    if (!QFile::exists(m_checkpointPath))
        return;
    JobCheckpoint loaded;
    QString error;
    if (!loadJobCheckpoint(m_checkpointPath, &loaded, &error)) {
        // Kept on disk: the user may want to look at it.
        m_startupNote = tr("The job checkpoint %1 was not loaded: %2")
                                .arg(QDir::toNativeSeparators(m_checkpointPath), error);
        return;
    }
    m_checkpoint = loaded;
    checkJobFile();
}

GrblJobRecovery::~GrblJobRecovery()
{
    if (m_planCancel)
        m_planCancel->store(true);
    if (m_nearestCancel)
        m_nearestCancel->store(true);
    m_closing->store(true); // A hash of a large file on slow storage.
    m_pool.clear();
    m_pool.waitForDone();
}

template <typename Work, typename Apply>
void GrblJobRecovery::runTask(Work work, Apply apply)
{
    // The destructor waits for the pool, and a call posted to a deleted object is dropped.
    m_pool.start([this, work = std::move(work), apply = std::move(apply)]() mutable {
        auto result = work();
        QMetaObject::invokeMethod(
                this,
                [apply = std::move(apply), result = std::move(result)]() mutable {
                    apply(std::move(result));
                },
                Qt::QueuedConnection);
    });
}

bool GrblJobRecovery::available() const
{
    return m_checkpoint.has_value() && !m_jobRunning;
}

GrblJobRecovery::Interruption GrblJobRecovery::interruption() const
{
    if (!m_checkpoint || !m_checkpoint->interruption)
        return HostLost;
    // Interruption lists JobInterruption's values after HostLost.
    return Interruption(int(*m_checkpoint->interruption) + 1);
}

QString GrblJobRecovery::reason() const
{
    if (!m_checkpoint)
        return { };
    // A running checkpoint has no reason: nothing saw the job end.
    if (m_checkpoint->reason.isEmpty() && interruption() == HostLost)
        return tr("QtGrbl or the computer stopped while the job ran");
    return m_checkpoint->reason;
}

QDateTime GrblJobRecovery::interruptedAt() const
{
    return m_checkpoint ? m_checkpoint->updatedAt : QDateTime();
}

QString GrblJobRecovery::checkpointPath() const
{
    return m_checkpoint ? m_checkpoint->path : QString();
}

int GrblJobRecovery::suggestedLine() const
{
    return m_checkpoint ? m_checkpoint->resumeLine : 0;
}

int GrblJobRecovery::ackedLine() const
{
    return m_checkpoint ? m_checkpoint->ackedLine : 0;
}

bool GrblJobRecovery::hasStopPosition() const
{
    return m_checkpoint && m_checkpoint->stopWork.has_value();
}

QList<double> GrblJobRecovery::stopWork() const
{
    return hasStopPosition() ? toList(*m_checkpoint->stopWork) : QList<double>();
}

QList<double> GrblJobRecovery::startG92() const
{
    return m_checkpoint ? toList(m_checkpoint->g92) : QList<double>();
}

double GrblJobRecovery::startTlo() const
{
    return m_checkpoint ? m_checkpoint->tlo : 0;
}

int GrblJobRecovery::coordinateSystem() const
{
    return m_checkpoint ? m_checkpoint->coordinateSystem : 54;
}

bool GrblJobRecovery::compensated() const
{
    return m_checkpoint && m_checkpoint->compensated;
}

bool GrblJobRecovery::homedAtStart() const
{
    return m_checkpoint && m_checkpoint->homedAtStart;
}

bool GrblJobRecovery::rezeroedSinceInterruption() const { return m_rezeroed; }
GrblJobRecovery::FileCheck GrblJobRecovery::fileCheck() const { return m_fileCheck; }
bool GrblJobRecovery::planning() const { return m_planning; }
bool GrblJobRecovery::planValid() const { return m_plan.valid; }
QString GrblJobRecovery::planError() const { return m_plan.error; }
int GrblJobRecovery::planLine() const { return m_plan.startLine; }
QStringList GrblJobRecovery::preamble() const
{
    QStringList result;
    for (const auto &line : m_plan.preamble)
        result.append(QString::fromLatin1(line));
    return result;
}
int GrblJobRecovery::previousRetractLine() const { return m_plan.previousRetractLine; }
double GrblJobRecovery::defaultSafeZ() const { return m_plan.defaultSafeZ; }
bool GrblJobRecovery::searching() const { return m_searching; }
int GrblJobRecovery::runningFromLine() const { return m_runningFromLine; }
QString GrblJobRecovery::startupNote() const { return m_startupNote; }
const std::optional<JobCheckpoint> &GrblJobRecovery::checkpoint() const { return m_checkpoint; }

void GrblJobRecovery::writeNow()
{
    m_writeTimer.stop();
    if (!m_checkpoint)
        return;
    m_checkpoint->updatedAt = QDateTime::currentDateTimeUtc();
    // The first write of an installation: the data folder may not exist yet.
    QDir().mkpath(QFileInfo(m_checkpointPath).absolutePath());
    QString error;
    if (!saveJobCheckpoint(m_checkpointPath, *m_checkpoint, &error))
        emit noteRaised(tr("The job checkpoint was not saved: %1").arg(error));
}

void GrblJobRecovery::scheduleWrite()
{
    if (!m_writeTimer.isActive())
        m_writeTimer.start();
}

void GrblJobRecovery::removeCheckpoint()
{
    m_writeTimer.stop();
    QString error;
    if (!removeJobCheckpoint(m_checkpointPath, &error))
        emit noteRaised(tr("The job checkpoint was not removed: %1").arg(error));
    m_checkpoint.reset();
    m_rezeroed = false;
    emit checkpointChanged();
}

void GrblJobRecovery::discard()
{
    removeCheckpoint();
}

void GrblJobRecovery::setSelectedFile(const QString &path)
{
    m_selectedFile = path;
}

void GrblJobRecovery::setJobRules(const JobRules &rules)
{
    m_rules = rules;
}

void GrblJobRecovery::setCompensation(bool enabled, const HeightMap &map, double referenceZ)
{
    m_compensating = enabled;
    m_map = enabled ? map : HeightMap();
    m_referenceZ = referenceZ;
}

void GrblJobRecovery::positionReported(const std::optional<Numeric::Position> &machineMm,
                                       const std::optional<Numeric::Position> &workMm)
{
    m_lastMachine = machineMm;
    m_lastWork = workMm;
    // Queued in the backend's order: the acknowledgements before this report are in.
    // Before the first one the frame stays the one jobStarted() set.
    if (!m_jobRunning || !m_checkpoint)
        m_lastReportLine = 0;
    else if (m_checkpoint->ackedLine > 0)
        m_lastReportLine = m_checkpoint->ackedLine;
}

void GrblJobRecovery::setCoordinateSystem(int coordinateSystem)
{
    m_coordinateSystem = coordinateSystem;
}

std::optional<Numeric::Position> GrblJobRecovery::currentInJobFrame() const
{
    if (!m_checkpoint)
        return std::nullopt;
    if (!m_lastMachine) {
        if (m_coordinateSystem == m_checkpoint->coordinateSystem)
            return m_lastWork;
        return std::nullopt;
    }
    Numeric::Position work{ };
    for (int axis = 0; axis < 3; ++axis) {
        work[axis] = (*m_lastMachine)[axis] - m_checkpoint->wcsOffset[axis]
                     - m_checkpoint->g92[axis];
    }
    work[2] -= m_checkpoint->tlo;
    return work;
}

void GrblJobRecovery::zeroFound()
{
    if (!m_checkpoint || m_jobRunning || m_rezeroed)
        return;
    m_rezeroed = true;
    emit checkpointChanged();
}

void GrblJobRecovery::setWriteIntervalForTest(int milliseconds)
{
    m_writeTimer.setInterval(milliseconds);
}

void GrblJobRecovery::setRunningFromLine(int line)
{
    if (std::exchange(m_runningFromLine, line) != line)
        emit runningFromLineChanged();
}

// ---- Step T4b.2.S1: job events.
void GrblJobRecovery::jobStarted(const JobStartReport &report)
{
    JobCheckpoint checkpoint;
    checkpoint.state = JobCheckpoint::State::Running;
    const QFileInfo fileInfo(report.path);
    checkpoint.path = fileInfo.absoluteFilePath();
    checkpoint.size = fileInfo.size();
    checkpoint.modified = fileInfo.lastModified().toUTC();
    checkpoint.startedAt = QDateTime::currentDateTimeUtc();
    checkpoint.dialectId = report.dialectId;
    checkpoint.startLine = report.startLine;
    checkpoint.sourceLines = report.sourceLines;
    checkpoint.coordinateSystem = report.coordinateSystem;
    checkpoint.wcsOffset = report.wcsOffset;
    checkpoint.g92 = report.g92;
    checkpoint.tlo = report.tlo;
    checkpoint.homedAtStart = report.homed;
    checkpoint.compensated = report.compensated;
    checkpoint.ackedLine = 0;
    checkpoint.resumeLine = report.startLine;
    // The last position stays: it is only reported again once the machine moves. It is in
    // a fresh job's start frame; a recovery's preamble moves the machine from it to the
    // entry frame, so until the first source line its positions have no known frame.
    m_lastReportLine = report.recovery ? UnknownFrame : 0;
    m_checkpoint = checkpoint;
    m_jobRunning = true;
    ++m_jobGeneration;
    m_rezeroed = false;
    writeNow();
    hashJobFile();
    setRunningFromLine(report.startLine > 1 ? report.startLine : 0);
    emit checkpointChanged();
}
void GrblJobRecovery::jobLinesChanged(int ackedLine, int resumeLine)
{
    if (!m_jobRunning || !m_checkpoint)
        return;
    m_checkpoint->ackedLine = ackedLine;
    m_checkpoint->resumeLine = resumeLine;
    scheduleWrite();
    emit checkpointChanged();
}
void GrblJobRecovery::jobInterrupted(JobInterruption kind, const QString &reason)
{
    if (!m_jobRunning || !m_checkpoint)
        return;
    m_checkpoint->state = JobCheckpoint::State::Interrupted;
    m_checkpoint->interruption = kind;
    m_checkpoint->reason = reason;
    m_checkpoint->stopMachine = m_lastMachine;
    m_checkpoint->stopWork = m_lastWork;
    m_checkpoint->stopFrameLine = m_lastReportLine;
    if (m_lastReportLine == UnknownFrame) {
        m_checkpoint->stopWork.reset(); // No frame to search it in.
        m_checkpoint->stopFrameLine.reset();
    }
    m_jobRunning = false;
    writeNow();
    checkJobFile();
    setRunningFromLine(0);
    emit checkpointChanged();
}
void GrblJobRecovery::backendDetached()
{
    if (m_jobRunning) {
        jobInterrupted(JobInterruption::Disconnected,
                       tr("The controller was detached while the job ran"));
    }
    setRunningFromLine(0);
}
void GrblJobRecovery::jobCompleted()
{
    if (!m_jobRunning)
        return;
    m_jobRunning = false;
    setRunningFromLine(0);
    removeCheckpoint();
}
void GrblJobRecovery::flush()
{
    QCoreApplication::sendPostedEvents(this, QEvent::MetaCall);
    if (m_jobRunning) {
        jobInterrupted(JobInterruption::AppClosing,
                       tr("QtGrbl was closed while the job ran"));
    } else if (m_writeTimer.isActive()) {
        writeNow();
    }
}

// ---- Step T4b.2.S2: file identity.
void GrblJobRecovery::hashJobFile()
{
    if (!m_checkpoint)
        return;
    const QString path = m_checkpoint->path;
    const quint64 generation = m_jobGeneration;
    runTask([path, closing = m_closing] { return fileSha256(path, closing.get()); },
            [this, generation](QByteArray hash) {
                if (generation != m_jobGeneration)
                    return;
                if (!m_checkpoint || hash.isEmpty())
                    return;
                m_checkpoint->sha256 = hash;
                if (m_jobRunning)
                    scheduleWrite();
                else
                    writeNow();
            });
}
void GrblJobRecovery::checkJobFile()
{
    if (!m_checkpoint)
        return;
    const quint64 generation = ++m_fileCheckGeneration;
    if (m_fileCheck != Checking) {
        m_fileCheck = Checking;
        emit fileCheckChanged();
    }
    const QString path = m_checkpoint->path;
    const qint64 size = m_checkpoint->size;
    const QDateTime modified = m_checkpoint->modified;
    const QByteArray sha256 = m_checkpoint->sha256;
    m_checkedStat = statJobFile(path);
    runTask([path, size, modified, sha256, closing = m_closing] {
                QFileInfo info(path);
                if (!info.exists() || !info.isFile())
                    return FileCheck::Missing;
                if (sha256.isEmpty()) {
                    if (info.size() == size && info.lastModified().toUTC() == modified)
                        return FileCheck::Same;
                    return FileCheck::Changed;
                }
                const QByteArray hash = fileSha256(path, closing.get());
                if (hash.isEmpty())
                    return FileCheck::Missing;
                if (hash == sha256)
                    return FileCheck::Same;
                return FileCheck::Changed;
            },
            [this, generation](FileCheck result) {
                if (generation != m_fileCheckGeneration)
                    return;
                if (m_fileCheck == result)
                    return;
                m_fileCheck = result;
                emit fileCheckChanged();
            });
}

std::optional<GrblJobRecovery::FileStat> GrblJobRecovery::statJobFile(const QString &path)
{
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile())
        return std::nullopt;
    return FileStat{ info.size(), info.lastModified().toUTC() };
}

bool GrblJobRecovery::fileCheckCurrent()
{
    if (!m_checkpoint)
        return true;
    if (m_fileCheck != Checking && !(statJobFile(m_checkpoint->path) == m_checkedStat))
        checkJobFile();
    return m_fileCheck != Checking;
}

// ---- Step T4b.2.S3: preview.
QVariantList GrblJobRecovery::planWarnings() const
{
    QVariantList result;
    for (const auto &warning : m_plan.warnings) {
        QVariantMap item;
        item.insert(QStringLiteral("line"), warning.first);
        item.insert(QStringLiteral("text"), warning.second);
        result.append(item);
    }
    return result;
}
QVariantMap GrblJobRecovery::entry() const
{
    QVariantMap result;
    if (!m_plan.valid)
        return result;
    const auto &e = m_plan.entry;
    static constexpr QLatin1StringView Axes[] = { QLatin1StringView("x"),
                                                  QLatin1StringView("y"),
                                                  QLatin1StringView("z") };
    for (int axis = 0; axis < 3; ++axis)
        result.insert(Axes[axis], e.known[axis] ? QVariant(e.position[axis]) : QVariant());
    result.insert(QStringLiteral("entryZ"), m_plan.entryZ);
    result.insert(QStringLiteral("coordinateSystem"), e.coordinateSystem);
    result.insert(QStringLiteral("plane"), e.plane);
    result.insert(QStringLiteral("inches"), e.inches);
    result.insert(QStringLiteral("relative"), e.relative);
    result.insert(QStringLiteral("inverseTime"), e.inverseTime);
    result.insert(QStringLiteral("feed"), e.feed);
    result.insert(QStringLiteral("motion"), e.motion);
    result.insert(QStringLiteral("spindle"), e.spindle);
    result.insert(QStringLiteral("spindleSpeed"), e.spindleSpeed);
    result.insert(QStringLiteral("mist"), e.mist);
    result.insert(QStringLiteral("flood"), e.flood);
    result.insert(QStringLiteral("tool"), e.tool);
    return result;
}
QString GrblJobRecovery::jobPath(bool forCheckpoint) const
{
    if (forCheckpoint)
        return m_checkpoint ? m_checkpoint->path : QString();
    return m_selectedFile;
}
JobStart GrblJobRecovery::jobStart(bool forCheckpoint, int line, double safeZ,
                                   double approachMargin, double plungeFeed,
                                   double spinupSeconds, bool pause, int restoreAxes) const
{
    JobStart start;
    start.startLine = line;
    start.safeZ = safeZ;
    start.approachMargin = approachMargin;
    start.plungeFeed = plungeFeed;
    start.spinupSeconds = spinupSeconds;
    start.pauseBeforePlunge = pause;
    if (forCheckpoint && m_checkpoint) {
        start.coordinateSystem = m_checkpoint->coordinateSystem;
        start.startG92 = m_checkpoint->g92;
        start.startTlo = m_checkpoint->tlo;
        start.restoreAxes = restoreAxes;
        start.expectedWcsOffset = m_checkpoint->wcsOffset;
        // The bytes started are the bytes checked (same size and time prove nothing).
        if (m_fileCheck == Same)
            start.expectedSha256 = m_checkpoint->sha256;
    }
    return start;
}
void GrblJobRecovery::preview(bool forCheckpoint, int line, double safeZ, double approachMargin,
                              double plungeFeed, double spinupSeconds, bool pause,
                              int restoreAxes)
{
    if (m_planCancel)
        m_planCancel->store(true);
    m_planCancel = std::make_shared<std::atomic_bool>(false);
    const quint64 generation = ++m_planGeneration;
    m_planning = true;
    emit planChanged();
    if (forCheckpoint)
        fileCheckCurrent();
    const QString path = jobPath(forCheckpoint);
    const JobStart start = jobStart(forCheckpoint, line, safeZ, approachMargin, plungeFeed,
                                    spinupSeconds, pause, restoreAxes);
    const JobRules rules = m_rules;
    const bool compensating = m_compensating;
    const HeightMap map = m_map;
    const double referenceZ = m_referenceZ;
    const auto cancel = m_planCancel;
    runTask([path, start, rules, compensating, map, referenceZ, cancel] {
                QString error;
                const auto source = readJobFile(path, &error);
                if (!source) {
                    ResumePlan plan;
                    plan.startLine = start.startLine;
                    plan.error = error;
                    return plan;
                }
                ResumeContext context;
                context.map = compensating ? &map : nullptr;
                context.referenceZ = referenceZ;
                return planResume(*source, rules, start, context, cancel.get());
            },
            [this, generation](ResumePlan plan) {
                if (generation != m_planGeneration)
                    return;
                m_plan = std::move(plan);
                m_planning = false;
                emit planChanged();
            });
}

// ---- Step T4b.2.S4: nearest moves.
QVariantList GrblJobRecovery::nearest() const
{
    QVariantList result;
    for (const auto &move : m_nearest) {
        QVariantMap item;
        item.insert(QStringLiteral("line"), move.line);
        item.insert(QStringLiteral("distance"), move.distance);
        item.insert(QStringLiteral("xyDistance"), move.xyDistance);
        item.insert(QStringLiteral("z"), move.z);
        result.append(item);
    }
    return result;
}
void GrblJobRecovery::findNearest(const QString &path, int coordinateSystem,
                                  const std::optional<Numeric::Position> &point, int frameLine)
{
    if (m_nearestCancel)
        m_nearestCancel->store(true);
    m_nearestCancel = std::make_shared<std::atomic_bool>(false);
    const quint64 generation = ++m_nearestGeneration;
    if (!point || path.isEmpty()) {
        m_nearest.clear();
        m_searching = false;
        emit nearestChanged();
        return;
    }
    m_searching = true;
    emit nearestChanged();
    const Numeric::Position target = *point;
    const JobRules rules = m_rules;
    const auto cancel = m_nearestCancel;
    runTask([path, coordinateSystem, target, rules, cancel, frameLine] {
                QString error;
                const auto source = readJobFile(path, &error);
                if (!source)
                    return QList<NearestMove>();
                return findNearestMoves(*source, rules, coordinateSystem, target, 10,
                                        cancel.get(), frameLine);
            },
            [this, generation](QList<NearestMove> moves) {
                if (generation != m_nearestGeneration)
                    return;
                m_nearest = std::move(moves);
                m_searching = false;
                emit nearestChanged();
            });
}
void GrblJobRecovery::findNearestToStop()
{
    if (m_checkpoint) {
        // GRBL reports work coordinates in the frame of the lines acknowledged so far: the
        // frame at the line acknowledged when the stop position was reported.
        findNearest(m_checkpoint->path, m_checkpoint->coordinateSystem, m_checkpoint->stopWork,
                    m_checkpoint->stopFrameLine.value_or(m_checkpoint->ackedLine));
    } else {
        findNearest({ }, 54, std::nullopt);
    }
}
void GrblJobRecovery::clearNearest()
{
    findNearest({ }, 54, std::nullopt);
}
void GrblJobRecovery::findNearestToCurrent(bool forCheckpoint)
{
    // After a stop GRBL's reset selects G54: a checkpoint's search stays in the job's frame.
    if (forCheckpoint && m_checkpoint)
        findNearest(m_checkpoint->path, m_checkpoint->coordinateSystem, currentInJobFrame());
    else
        findNearest(jobPath(forCheckpoint), m_coordinateSystem, m_lastWork);
}

bool GrblJobRecovery::start(bool forCheckpoint, int line, double safeZ, double approachMargin,
                            double plungeFeed, double spinupSeconds, bool pause,
                            int restoreAxes, bool acceptChangedFile)
{
    // The plan stays valid: the dialog shows why, and may start again once confirmed.
    const auto refuse = [this](const QString &reason) {
        m_plan.error = reason;
        emit planChanged();
        return false;
    };
    const QString path = jobPath(forCheckpoint);
    if (path.isEmpty() || (forCheckpoint && m_fileCheck == Missing))
        return refuse(tr("The job file is missing"));
    if (m_planning)
        return refuse(tr("The preview is not ready yet"));
    if (!m_plan.valid)
        return false; // Its own error is shown.
    if (forCheckpoint && !fileCheckCurrent())
        return refuse(tr("The job file is still being checked"));
    if (forCheckpoint && m_fileCheck == Changed && !acceptChangedFile)
        return refuse(tr("The job file changed since the job ran: confirm to start it anyway"));
    emit startRequested(path, jobStart(forCheckpoint, line, safeZ, approachMargin, plungeFeed,
                                       spinupSeconds, pause, restoreAxes));
    return true;
}

} // namespace QtGrbl
