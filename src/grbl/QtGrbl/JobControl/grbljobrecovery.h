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

#include "../ProbeControl/grblheightmap.h"
#include "../machine/grbljobrules.h"
#include "../machine/machinetypes.h"
#include "grbljobcheckpoint.h"
#include "grbljobresume.h"

#include <QDateTime>
#include <QObject>
#include <QThreadPool>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QtQmlIntegration>

#include <atomic>
#include <memory>
#include <optional>

namespace QtGrbl {

// The job-recovery facade for QML, GrblEngine.recovery (design:
// docs/superpowers/orchestrator/2026-12-20-job-recovery, §5.7, §6.2-§6.5). GUI thread. It
// keeps the checkpoint of the running or last interrupted job on disk, from the backend's job
// signals (GrblEngine connects them with this object as receiver), and plans resumes for the
// dialog on its own one-thread pool. It never talks to the backend: start() asks through
// startRequested(), which GrblEngine turns into GrblEngine::startFrom().
class GrblJobRecovery : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("GrblEngine.recovery")
public:
    // HostLost: a Running checkpoint loaded at startup (QtGrbl or the computer stopped
    // while the job ran). The others are JobInterruption's.
    enum Interruption {
        HostLost,
        Stopped,
        ControllerAlarm,
        ControllerError,
        ControllerReset,
        Disconnected,
        AppClosing
    };
    Q_ENUM(Interruption)
    enum FileCheck { Checking, Same, Changed, Missing };
    Q_ENUM(FileCheck)

private:
    // The checkpoint (read-only views).
    Q_PROPERTY(bool available READ available NOTIFY checkpointChanged)
    Q_PROPERTY(Interruption interruption READ interruption NOTIFY checkpointChanged)
    Q_PROPERTY(QString reason READ reason NOTIFY checkpointChanged)
    Q_PROPERTY(QDateTime interruptedAt READ interruptedAt NOTIFY checkpointChanged)
    Q_PROPERTY(QString checkpointPath READ checkpointPath NOTIFY checkpointChanged)
    Q_PROPERTY(int suggestedLine READ suggestedLine NOTIFY checkpointChanged)
    Q_PROPERTY(int ackedLine READ ackedLine NOTIFY checkpointChanged)
    Q_PROPERTY(bool hasStopPosition READ hasStopPosition NOTIFY checkpointChanged)
    Q_PROPERTY(QList<double> stopWork READ stopWork NOTIFY checkpointChanged)
    Q_PROPERTY(QList<double> startG92 READ startG92 NOTIFY checkpointChanged)
    Q_PROPERTY(double startTlo READ startTlo NOTIFY checkpointChanged)
    Q_PROPERTY(int coordinateSystem READ coordinateSystem NOTIFY checkpointChanged)
    Q_PROPERTY(bool compensated READ compensated NOTIFY checkpointChanged)
    Q_PROPERTY(bool homedAtStart READ homedAtStart NOTIFY checkpointChanged)
    // A Find Z 0 succeeded since the interruption; cleared by a new job or discard().
    Q_PROPERTY(bool rezeroedSinceInterruption READ rezeroedSinceInterruption
                       NOTIFY checkpointChanged)
    Q_PROPERTY(FileCheck fileCheck READ fileCheck NOTIFY fileCheckChanged)
    // The last preview().
    Q_PROPERTY(bool planning READ planning NOTIFY planChanged)
    Q_PROPERTY(bool planValid READ planValid NOTIFY planChanged)
    Q_PROPERTY(QString planError READ planError NOTIFY planChanged)
    Q_PROPERTY(int planLine READ planLine NOTIFY planChanged)
    // {line: int, text: string}
    Q_PROPERTY(QVariantList planWarnings READ planWarnings NOTIFY planChanged)
    Q_PROPERTY(QStringList preamble READ preamble NOTIFY planChanged)
    // x, y, z, entryZ, coordinateSystem, plane, inches, relative, inverseTime, feed,
    // motion, spindle, spindleSpeed, mist, flood, tool (x, y, z undefined when unknown).
    // Frame changes before the line are among planWarnings.
    Q_PROPERTY(QVariantMap entry READ entry NOTIFY planChanged)
    Q_PROPERTY(int previousRetractLine READ previousRetractLine NOTIFY planChanged)
    Q_PROPERTY(double defaultSafeZ READ defaultSafeZ NOTIFY planChanged)
    // The last findNearest…(): {line, distance, xyDistance, z}.
    Q_PROPERTY(bool searching READ searching NOTIFY nearestChanged)
    Q_PROPERTY(QVariantList nearest READ nearest NOTIFY nearestChanged)
    // > 1 while a job resumed from that line runs; 0 otherwise.
    Q_PROPERTY(int runningFromLine READ runningFromLine NOTIFY runningFromLineChanged)

public:
    // checkpointPath: the JSON file (AppDataLocation/job-checkpoint.json in the app). Loads
    // it now; a Running file is HostLost.
    explicit GrblJobRecovery(const QString &checkpointPath, QObject *parent = nullptr);
    ~GrblJobRecovery() override; // Cancels and waits for the pool.

    bool available() const;
    Interruption interruption() const;
    QString reason() const;
    QDateTime interruptedAt() const;
    QString checkpointPath() const;
    int suggestedLine() const;
    int ackedLine() const;
    bool hasStopPosition() const;
    QList<double> stopWork() const;
    QList<double> startG92() const;
    double startTlo() const;
    int coordinateSystem() const;
    bool compensated() const;
    bool homedAtStart() const;
    bool rezeroedSinceInterruption() const;
    FileCheck fileCheck() const;
    bool planning() const;
    bool planValid() const;
    QString planError() const;
    int planLine() const;
    QVariantList planWarnings() const;
    QStringList preamble() const;
    QVariantMap entry() const;
    int previousRetractLine() const;
    double defaultSafeZ() const;
    bool searching() const;
    QVariantList nearest() const;
    int runningFromLine() const;
    // Why the checkpoint file found at construction was not loaded (corrupt, unreadable),
    // or empty. The constructor emits nothing: GrblEngine writes it to the console.
    QString startupNote() const;
    // The checkpoint as loaded or kept (tests, GrblEngine).
    const std::optional<JobCheckpoint> &checkpoint() const;

    // Removes the checkpoint file; available() turns false.
    Q_INVOKABLE void discard();
    // forCheckpoint: recover the checkpoint (its file, WCS and frame); false: the selected
    // file from a line, no checkpoint data. Asynchronous; a newer call cancels the older.
    Q_INVOKABLE void preview(bool forCheckpoint, int line, double safeZ, double approachMargin,
                             double plungeFeed, double spinupSeconds, bool pause,
                             int restoreAxes);
    // Nearest moves to the checkpoint's stop position / the current work position.
    Q_INVOKABLE void findNearestToStop();
    Q_INVOKABLE void findNearestToCurrent(bool forCheckpoint);
    // Drops the candidates (and cancels a search).
    Q_INVOKABLE void clearNearest();
    // Emits startRequested() unless refused (false, the reason in planError): not idle per
    // the caller, no plan, a changed file not accepted, a missing file.
    Q_INVOKABLE bool start(bool forCheckpoint, int line, double safeZ, double approachMargin,
                           double plungeFeed, double spinupSeconds, bool pause,
                           int restoreAxes, bool acceptChangedFile);

    // Inputs from GrblEngine.
    void setSelectedFile(const QString &path);
    void setJobRules(const QtGrbl::JobRules &rules);
    // The probe controller's map while it compensates; disabled: no map.
    void setCompensation(bool enabled, const QtGrbl::HeightMap &map, double referenceZ);
    // The controller's active WCS (GrblGCodeState): the frame of the reported work position.
    void setCoordinateSystem(int coordinateSystem);
    // The last reported position in mm (either may be unknown).
    void positionReported(const std::optional<Numeric::Position> &machineMm,
                          const std::optional<Numeric::Position> &workMm);
    // A new zero was found (GrblProbeController::zeroEstablished).
    void zeroFound();
    // GrblEngine::detach(): a job still running ends here (its backend is gone).
    void backendDetached();
    // The backend's job signals.
    void jobStarted(const QtGrbl::JobStartReport &report);
    void jobLinesChanged(int ackedLine, int resumeLine);
    void jobInterrupted(QtGrbl::JobInterruption kind, const QString &reason);
    void jobCompleted();
    // Quit: delivers posted calls, finishes a Running checkpoint as AppClosing, writes now.
    void flush();
    // Replaces the 2 s write throttle (tests).
    void setWriteIntervalForTest(int milliseconds);

signals:
    void checkpointChanged();
    void fileCheckChanged();
    void planChanged();
    void nearestChanged();
    void runningFromLineChanged();
    // start(): GrblEngine selects path (if not selected) and calls startFrom(start).
    void startRequested(const QString &path, const QtGrbl::JobStart &start);
    // A write failure after construction, for the console (GrblEngine connects it).
    void noteRaised(const QString &text);

private:
    // Runs work() on the pool, then apply(result) on this object's thread. Callers check
    // their generation in apply: a newer request replaces an older one.
    template <typename Work, typename Apply>
    void runTask(Work work, Apply apply);
    // Writes m_checkpoint now (updatedAt = now); a failure raises a note.
    void writeNow();
    // Writes within the throttle interval (m_writeTimer).
    void scheduleWrite();
    // Removes the file and forgets the checkpoint; checkpointChanged().
    void removeCheckpoint();
    // Hashes the running job's file; stores the hash if the job is still the same.
    void hashJobFile();
    // Compares the checkpoint's job file with its identity: fileCheck().
    void checkJobFile();
    // Re-runs checkJobFile() when the job file's size or time differ from what the last
    // check saw (edited, replaced, recreated); false while that check runs.
    bool fileCheckCurrent();
    // The file a preview or start uses, and its JobStart (from the checkpoint or none).
    QString jobPath(bool forCheckpoint) const;
    QtGrbl::JobStart jobStart(bool forCheckpoint, int line, double safeZ, double approachMargin,
                              double plungeFeed, double spinupSeconds, bool pause,
                              int restoreAxes) const;
    // Lists the nearest moves of path's program to point (work mm) in nearest().
    void findNearest(const QString &path, int coordinateSystem,
                     const std::optional<Numeric::Position> &point,
                     int frameLine = 0);
    void setRunningFromLine(int line);

    QString m_checkpointPath;
    QString m_startupNote;
    std::optional<JobCheckpoint> m_checkpoint;
    // A job runs in this session (a Running checkpoint loaded at startup is not one).
    bool m_jobRunning = false;
    // Bumped by every jobStarted(): a hash of an older job's file is dropped.
    quint64 m_jobGeneration = 0;
    bool m_rezeroed = false;
    FileCheck m_fileCheck = Checking;
    quint64 m_fileCheckGeneration = 0;
    // The job file as the last check saw it: size, modification time; nullopt when missing.
    struct FileStat
    {
        qint64 size = 0;
        QDateTime modified;
        bool operator==(const FileStat &other) const
        {
            return size == other.size && modified == other.modified;
        }
    };
    std::optional<FileStat> m_checkedStat;
    static std::optional<FileStat> statJobFile(const QString &path);
    int m_runningFromLine = 0;
    std::optional<Numeric::Position> m_lastMachine;
    std::optional<Numeric::Position> m_lastWork;
    int m_coordinateSystem = 54;
    // The acknowledged line when the last position was reported (0: the start frame), or
    // UnknownFrame before a recovery's first source line.
    static constexpr int UnknownFrame = -1;
    int m_lastReportLine = 0;
    // Set by the destructor: file hashes stop (their results are dropped anyway).
    std::shared_ptr<std::atomic_bool> m_closing = std::make_shared<std::atomic_bool>(false);
    // The current position in the checkpoint's start frame (its WCS offset, G92 and tool
    // length): from the machine position, else the work position while that WCS is active.
    std::optional<Numeric::Position> currentInJobFrame() const;
    // Planning inputs.
    QString m_selectedFile;
    JobRules m_rules;
    bool m_compensating = false;
    HeightMap m_map;
    double m_referenceZ = 0;
    // The last preview: m_planGeneration counts requests, m_planCancel stops the older.
    bool m_planning = false;
    ResumePlan m_plan;
    quint64 m_planGeneration = 0;
    std::shared_ptr<std::atomic_bool> m_planCancel;
    // The last nearest-move search, likewise.
    bool m_searching = false;
    QList<NearestMove> m_nearest;
    quint64 m_nearestGeneration = 0;
    std::shared_ptr<std::atomic_bool> m_nearestCancel;
    QThreadPool m_pool;
    QTimer m_writeTimer;
};

} // namespace QtGrbl
