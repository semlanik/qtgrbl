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

// Job recovery UI (design 2026-12-20 §6.3, §6.4): JobRecoveryDialog against fakes, and its
// entry points in Main.qml against the real GrblEngine. A binary of its own: the policy
// singleton supports one QQmlEngine per process.

#include "grblactivity.h"
#include "grblengine.h"
#include "machinebackendhost.h"
#include "machinebackendregistry.h"
#include "statepolicy.h"

#include <QFile>
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest>

#include <functional>
#include <memory>

// GrblJobRecovery as the dialog reads it. fileCheck: 0 Checking, 1 Same, 2 Changed,
// 3 Missing (GrblJobRecovery::FileCheck). The invokables record their calls.
class FakeRecovery : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool available MEMBER available NOTIFY changed)
    Q_PROPERTY(int interruption MEMBER interruption NOTIFY changed)
    Q_PROPERTY(QString reason MEMBER reason NOTIFY changed)
    Q_PROPERTY(QString checkpointPath MEMBER checkpointPath NOTIFY changed)
    Q_PROPERTY(int suggestedLine MEMBER suggestedLine NOTIFY changed)
    Q_PROPERTY(int ackedLine MEMBER ackedLine NOTIFY changed)
    Q_PROPERTY(bool hasStopPosition MEMBER hasStopPosition NOTIFY changed)
    Q_PROPERTY(QList<double> stopWork MEMBER stopWork NOTIFY changed)
    Q_PROPERTY(QList<double> startG92 MEMBER startG92 NOTIFY changed)
    Q_PROPERTY(double startTlo MEMBER startTlo NOTIFY changed)
    Q_PROPERTY(int coordinateSystem MEMBER coordinateSystem NOTIFY changed)
    Q_PROPERTY(bool compensated MEMBER compensated NOTIFY changed)
    Q_PROPERTY(bool homedAtStart MEMBER homedAtStart NOTIFY changed)
    Q_PROPERTY(bool rezeroedSinceInterruption MEMBER rezeroed NOTIFY changed)
    Q_PROPERTY(int fileCheck MEMBER fileCheck NOTIFY changed)
    Q_PROPERTY(bool planning MEMBER planning NOTIFY changed)
    Q_PROPERTY(bool planValid MEMBER planValid NOTIFY changed)
    Q_PROPERTY(QString planError MEMBER planError NOTIFY changed)
    Q_PROPERTY(int planLine MEMBER planLine NOTIFY changed)
    Q_PROPERTY(QVariantList planWarnings MEMBER planWarnings NOTIFY changed)
    Q_PROPERTY(QStringList preamble MEMBER preamble NOTIFY changed)
    Q_PROPERTY(QVariantMap entry MEMBER entry NOTIFY changed)
    Q_PROPERTY(int previousRetractLine MEMBER previousRetractLine NOTIFY changed)
    Q_PROPERTY(double defaultSafeZ MEMBER defaultSafeZ NOTIFY changed)
    Q_PROPERTY(bool searching MEMBER searching NOTIFY changed)
    Q_PROPERTY(QVariantList nearest MEMBER nearest NOTIFY changed)
    Q_PROPERTY(int runningFromLine MEMBER runningFromLine NOTIFY changed)
public:
    // Call this after changing members directly: bindings update before it returns.
    void notify()
    {
        emit changed();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    }
    Q_INVOKABLE void discard() { calls.append(QStringLiteral("discard")); }
    Q_INVOKABLE void preview(bool forCheckpoint, int line, double safeZ, double approachMargin,
                             double plungeFeed, double spinupSeconds, bool pause,
                             int restoreAxes)
    {
        calls.append(QStringLiteral("preview"));
        lastArguments = { forCheckpoint, line,          safeZ, approachMargin, plungeFeed,
                          spinupSeconds, pause, restoreAxes };
    }
    Q_INVOKABLE void findNearestToStop() { calls.append(QStringLiteral("findNearestToStop")); }
    Q_INVOKABLE void clearNearest()
    {
        calls.append(QStringLiteral("clearNearest"));
        nearest.clear();
        emit changed();
    }
    Q_INVOKABLE void findNearestToCurrent(bool forCheckpoint)
    {
        calls.append(QStringLiteral("findNearestToCurrent"));
        lastArguments = { forCheckpoint };
    }
    Q_INVOKABLE bool start(bool forCheckpoint, int line, double safeZ, double approachMargin,
                           double plungeFeed, double spinupSeconds, bool pause,
                           int restoreAxes, bool acceptChangedFile)
    {
        calls.append(QStringLiteral("start"));
        lastArguments = { forCheckpoint, line,          safeZ, approachMargin,   plungeFeed,
                          spinupSeconds, pause, restoreAxes, acceptChangedFile };
        return startResult;
    }

    bool available = true;
    int interruption = 1; // Stopped
    QString reason = QStringLiteral("Operation stopped");
    QString checkpointPath = QStringLiteral("/tmp/job.nc");
    int suggestedLine = 8;
    int ackedLine = 9;
    bool hasStopPosition = true;
    QList<double> stopWork{ 5, 0, -1 };
    QList<double> startG92{ 0, 0, 0 };
    double startTlo = 0;
    int coordinateSystem = 54;
    bool compensated = false;
    bool homedAtStart = true;
    bool rezeroed = false;
    int fileCheck = 1; // Same
    bool planning = false;
    bool planValid = true;
    QString planError;
    int planLine = 8;
    QVariantList planWarnings;
    QStringList preamble{ QStringLiteral("G21 G90 G94 G17 G54"),
                          QStringLiteral("G0 X10.000000 Y0.000000") };
    QVariantMap entry;
    int previousRetractLine = 2;
    double defaultSafeZ = 5;
    bool searching = false;
    QVariantList nearest;
    int runningFromLine = 0;
    bool startResult = true;
    QStringList calls;
    QVariantList lastArguments;
signals:
    void changed();
};

// GrblProbeController as the dialog reads it; rebind() is counted.
class FakeRecoveryProbe : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled MEMBER enabled NOTIFY changed)
    Q_PROPERTY(bool needsRebind MEMBER needsRebind NOTIFY changed)
    Q_PROPERTY(bool canRebind MEMBER canRebind NOTIFY changed)
    Q_PROPERTY(bool rebindPending MEMBER rebindPending NOTIFY changed)
public:
    void notify()
    {
        emit changed();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    }
    Q_INVOKABLE void rebind() { ++rebinds; }
    bool enabled = false;
    bool needsRebind = false;
    bool canRebind = false;
    bool rebindPending = false;
    int rebinds = 0;
signals:
    void changed();
};

// GrblEngine as the dialog reads it.
class FakeRecoveryEngine : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy MEMBER busy NOTIFY changed)
    Q_PROPERTY(bool homed MEMBER homed NOTIFY changed)
    Q_PROPERTY(bool homingEnabled MEMBER homingEnabled NOTIFY changed)
    Q_PROPERTY(bool laserMode MEMBER laserMode NOTIFY changed)
    Q_PROPERTY(QString filePath MEMBER filePath NOTIFY changed)
    Q_PROPERTY(QObject *recovery READ recoveryObject CONSTANT)
    Q_PROPERTY(QObject *probe READ probeObject CONSTANT)
public:
    void notify()
    {
        emit changed();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    }
    QObject *recoveryObject() { return &recovery; }
    QObject *probeObject() { return &probe; }
    bool busy = false;
    bool homed = true;
    bool homingEnabled = true;
    bool laserMode = false;
    QString filePath = QStringLiteral("/tmp/job.nc");
    FakeRecovery recovery;
    FakeRecoveryProbe probe;
signals:
    void changed();
};

class TestRecoveryUi : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void cleanup();

    // Dialog (fakes). Start is enabled with the "idle" state, !busy, planValid, no blocker.
    void recoveryDialogStartNeedsIdle();
    // engine.homingEnabled && !engine.homed blocks when line > 1 or restoreAxes != 0.
    void recoveryDialogHomingBlocker();
    // Checkpoint mode: fileCheck Missing blocks; Changed until recoveryAcceptChangedCheck.
    void recoveryDialogFileBlocker();
    // Compensation blockers in both modes; rebindPending lifts them.
    void recoveryDialogCompensationBlocker();
    // recoveryRebindButton visible when probe.canRebind && !probe.rebindPending; calls rebind.
    void recoveryDialogRebindButton();
    // Start calls recovery.start() with the fields; a true result closes the dialog.
    void recoveryDialogStartCalls();
    // A changed line asks for a preview in the dialog's mode.
    void recoveryDialogPreviewOnChange();
    // Pick in file… emits pickLineRequested(line); setPickedLine() keeps the mode.
    void recoveryDialogPickLine();
    // recoveryLaserWarning visible only with engine.laserMode.
    void recoveryDialogLaserWarning();
    // The nearest buttons call findNearestToStop()/findNearestToCurrent(); stop: checkpoint only.
    void recoveryDialogNearest();
    // Start waits for the preview and the file check.
    void recoveryDialogStartWaits();
    // Warnings shown as the plan words them; the entry shown as G-code words.
    void recoveryDialogWarningsAndEntry();
    // An opening keeps nothing of the last one (safe Z, nearest candidates).
    void recoveryDialogResetOnOpen();
    // Turning compensation on or arming a re-bind previews again.
    void recoveryDialogPreviewOnCompensation();
    // OperationView names the line a resumed job runs from.
    void recoveryOperationFromLine();

    // Entry points (Main.qml, the real GrblEngine).
    // The strip shows while recovery.available; Recover…/Discard enabled while !busy.
    void recoveryEntryStrip();
    // Discard removes the checkpoint: the strip hides.
    void recoveryEntryDiscard();
    // Recover… opens the dialog in checkpoint mode.
    void recoveryEntryRecoverOpensDialog();
    // Start from… (a file read) opens the dialog in from-line mode.
    void recoveryEntryStartFromLine();
    // The viewer's Start from this line… closes it and opens the dialog at the marked line.
    void recoveryEntryViewerStartFromLine();
    // Pick in file… opens the viewer picking; Use this line returns the line, mode kept.
    void recoveryEntryPickInFile();
    // The console does not take the focus while the dialog is open.
    void recoveryEntryConsoleFocus();

private:
    // JobRecoveryDialog over m_engine in m_window; nullptr on failure.
    std::unique_ptr<QObject> createDialog();
    // Main.qml shown at 1280x800; nullptr on failure.
    std::unique_ptr<QObject> createMainWindow();
    // The item named name under root (depth first), or nullptr.
    static QQuickItem *find(QQuickItem *root, const QString &name);
    // The dialog's contentItem.
    static QQuickItem *content(QObject *dialog);
    // A job file in m_directory.
    QString jobFile(const QByteArray &content);
    // Makes GrblEngine's recovery available: an interrupted job of path from line 1.
    void interruptJob(const QString &path);
    void enterStates(const QStringList &states);
    void exitStates(const QStringList &states);

    std::unique_ptr<QQmlEngine> m_qml;
    std::unique_ptr<QQuickWindow> m_window;
    std::unique_ptr<FakeRecoveryEngine> m_engine;
    QTemporaryDir m_directory;
};

void TestRecoveryUi::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    QVERIFY(m_directory.isValid());
    StatePolicyCollection::instance();
    m_qml = std::make_unique<QQmlEngine>();
    auto *host = new QtGrbl::MachineBackendHost(m_qml.get());
    host->setFacades(QtGrbl::GrblEngine::instance(), nullptr, nullptr);
    host->start(QtGrbl::MachineBackendRegistry::create("grbl-family"), false);
}

void TestRecoveryUi::init()
{
    m_engine = std::make_unique<FakeRecoveryEngine>();
    m_window = std::make_unique<QQuickWindow>();
    m_window->resize(1280, 800);
    m_window->show();
    QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
    // No state but those a test enters.
    exitStates({ "disconnected", "connected", "idle" });
}

void TestRecoveryUi::cleanup()
{
    exitStates({ "connected", "idle" });
    m_window.reset();
    m_engine.reset();
    QtGrbl::GrblEngine::instance()->recovery()->discard();
    QtGrbl::GrblEngine::instance()->setFilePath({ });
}

std::unique_ptr<QObject> TestRecoveryUi::createDialog()
{
    QQmlComponent component(m_qml.get(),
                            QUrl("qrc:/qt/qml/QtGrbl/JobControl/JobRecoveryDialog.qml"));
    if (!QTest::qWaitFor([&] { return component.status() != QQmlComponent::Loading; }, 1000))
        return nullptr;
    if (!component.isReady()) {
        qWarning() << component.errorString();
        return nullptr;
    }
    std::unique_ptr<QObject> dialog(component.createWithInitialProperties({
            { "engine", QVariant::fromValue(static_cast<QObject *>(m_engine.get())) },
            { "parent", QVariant::fromValue(m_window->contentItem()) },
    }));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    return dialog;
}

std::unique_ptr<QObject> TestRecoveryUi::createMainWindow()
{
    QQmlComponent component(m_qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    if (!QTest::qWaitFor([&] { return component.status() != QQmlComponent::Loading; }, 1000))
        return nullptr;
    if (!component.isReady()) {
        qWarning() << component.errorString();
        return nullptr;
    }
    std::unique_ptr<QObject> object(component.create());
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    if (!window)
        return nullptr;
    window->showNormal();
    window->resize(1280, 800);
    if (!QTest::qWaitForWindowExposed(window))
        return nullptr;
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    return object;
}

QQuickItem *TestRecoveryUi::find(QQuickItem *root, const QString &name)
{
    if (!root)
        return nullptr;
    if (root->objectName() == name)
        return root;
    for (auto *child : root->childItems()) {
        if (auto *found = find(child, name))
            return found;
    }
    return nullptr;
}

QQuickItem *TestRecoveryUi::content(QObject *dialog)
{
    return dialog ? dialog->property("contentItem").value<QQuickItem *>() : nullptr;
}

QString TestRecoveryUi::jobFile(const QByteArray &content)
{
    static int files = 0;
    const QString path = m_directory.filePath(QStringLiteral("job-%1.nc").arg(++files));
    QFile file(path);
    if (file.open(QIODevice::WriteOnly))
        file.write(content);
    return path;
}

void TestRecoveryUi::interruptJob(const QString &path)
{
    auto *recovery = QtGrbl::GrblEngine::instance()->recovery();
    QtGrbl::JobStartReport report;
    report.path = path;
    report.sourceLines = 3;
    recovery->jobStarted(report);
    recovery->jobLinesChanged(2, 2);
    recovery->jobInterrupted(QtGrbl::JobInterruption::Stopped, QStringLiteral("stop"));
}

void TestRecoveryUi::enterStates(const QStringList &states)
{
    for (const auto &state : states)
        StatePolicyCollection::instance()->enterState(state);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
}

void TestRecoveryUi::exitStates(const QStringList &states)
{
    for (const auto &state : states)
        StatePolicyCollection::instance()->exitState(state);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
}

// ---- Test bodies: wave 5a steps fill these in.
void TestRecoveryUi::recoveryDialogStartNeedsIdle()
{
    auto dialog = createDialog();
    QVERIFY(dialog);
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openForCheckpoint"));
    QTRY_VERIFY(dialog->property("opened").toBool());
    auto *start = find(content(dialog.get()), "recoveryStartButton");
    QVERIFY(start);
    QVERIFY(!start->isEnabled());
    enterStates({ "connected", "idle" });
    QTRY_VERIFY(start->isEnabled());
    m_engine->busy = true;
    m_engine->notify();
    QTRY_VERIFY(!start->isEnabled());
    m_engine->busy = false;
    m_engine->notify();
    QTRY_VERIFY(start->isEnabled());
    m_engine->recovery.planValid = false;
    m_engine->recovery.notify();
    QTRY_VERIFY(!start->isEnabled());
}

void TestRecoveryUi::recoveryDialogHomingBlocker()
{
    auto dialog = createDialog();
    QVERIFY(dialog);
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openForCheckpoint"));
    QTRY_VERIFY(dialog->property("opened").toBool());
    auto *start = find(content(dialog.get()), "recoveryStartButton");
    QVERIFY(start);
    enterStates({ "connected", "idle" });
    QTRY_VERIFY(start->isEnabled());
    m_engine->homed = false;
    m_engine->notify();
    QTRY_VERIFY(!start->isEnabled());
    auto *blockers = find(content(dialog.get()), "recoveryBlockersText");
    QVERIFY(blockers);
    QTRY_VERIFY(!blockers->property("text").toString().isEmpty());
    dialog->setProperty("line", 1);
    QTRY_VERIFY(start->isEnabled());
    dialog->setProperty("restoreAxes", 4);
    QTRY_VERIFY(!start->isEnabled());
    m_engine->homed = true;
    m_engine->notify();
    QTRY_VERIFY(start->isEnabled());
}

void TestRecoveryUi::recoveryDialogFileBlocker()
{
    auto dialog = createDialog();
    QVERIFY(dialog);
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openForCheckpoint"));
    QTRY_VERIFY(dialog->property("opened").toBool());
    auto *start = find(content(dialog.get()), "recoveryStartButton");
    QVERIFY(start);
    enterStates({ "connected", "idle" });
    QTRY_VERIFY(start->isEnabled());
    auto *accept = find(content(dialog.get()), "recoveryAcceptChangedCheck");
    QVERIFY(accept);
    m_engine->recovery.fileCheck = 2;
    m_engine->recovery.notify();
    QTRY_VERIFY(!start->isEnabled());
    accept->setProperty("checked", true);
    QTRY_VERIFY(start->isEnabled());
    m_engine->recovery.fileCheck = 3;
    m_engine->recovery.notify();
    QTRY_VERIFY(!start->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openFromLine", Q_ARG(QVariant, 8)));
    QTRY_VERIFY(start->isEnabled());
}
void TestRecoveryUi::recoveryDialogCompensationBlocker()
{
    auto dialog = createDialog();
    QVERIFY(dialog);
    enterStates({ "connected", "idle" });
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openForCheckpoint"));
    QTRY_VERIFY(dialog->property("opened").toBool());
    auto *start = find(content(dialog.get()), "recoveryStartButton");
    QVERIFY(start);
    auto *blockers = find(content(dialog.get()), "recoveryBlockersText");
    QVERIFY(blockers);
    QTRY_VERIFY(start->isEnabled());

    m_engine->recovery.compensated = true;
    m_engine->recovery.notify();
    QTRY_VERIFY(!start->isEnabled());
    QTRY_VERIFY(!blockers->property("text").toString().isEmpty());

    m_engine->probe.enabled = true;
    m_engine->probe.notify();
    QTRY_VERIFY(start->isEnabled());

    m_engine->probe.needsRebind = true;
    m_engine->probe.notify();
    QTRY_VERIFY(!start->isEnabled());

    m_engine->probe.rebindPending = true;
    m_engine->probe.notify();
    QTRY_VERIFY(start->isEnabled());

    m_engine->recovery.compensated = false;
    m_engine->recovery.notify();
    m_engine->probe.enabled = true;
    m_engine->probe.needsRebind = true;
    m_engine->probe.rebindPending = false;
    m_engine->probe.notify();
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openFromLine", Q_ARG(QVariant, 8)));
    QTRY_VERIFY(!start->isEnabled());

    m_engine->probe.enabled = false;
    m_engine->probe.notify();
    QTRY_VERIFY(start->isEnabled());
}
void TestRecoveryUi::recoveryDialogRebindButton()
{
    auto dialog = createDialog();
    QVERIFY(dialog);
    enterStates({ "connected", "idle" });
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openForCheckpoint"));
    QTRY_VERIFY(dialog->property("opened").toBool());
    auto *rebind = find(content(dialog.get()), "recoveryRebindButton");
    QVERIFY(rebind);
    QVERIFY(!rebind->isVisible());

    m_engine->probe.canRebind = true;
    m_engine->probe.notify();
    QTRY_VERIFY(rebind->isVisible());
    QVERIFY(QMetaObject::invokeMethod(rebind, "clicked"));
    QCOMPARE(m_engine->probe.rebinds, 1);

    m_engine->probe.rebindPending = true;
    m_engine->probe.notify();
    QTRY_VERIFY(!rebind->isVisible());
}
void TestRecoveryUi::recoveryDialogStartCalls()
{
    auto dialog = createDialog();
    QVERIFY(dialog);
    enterStates({ "connected", "idle" });
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openForCheckpoint"));
    QTRY_VERIFY(dialog->property("opened").toBool());

    auto *safeZ = find(content(dialog.get()), "recoverySafeZField");
    auto *margin = find(content(dialog.get()), "recoveryMarginField");
    auto *plungeFeed = find(content(dialog.get()), "recoveryPlungeFeedField");
    auto *spinup = find(content(dialog.get()), "recoverySpinupField");
    auto *pause = find(content(dialog.get()), "recoveryPauseCheck");
    auto *start = find(content(dialog.get()), "recoveryStartButton");
    QVERIFY(safeZ);
    QVERIFY(margin);
    QVERIFY(plungeFeed);
    QVERIFY(spinup);
    QVERIFY(pause);
    QVERIFY(start);
    safeZ->setProperty("text", "5");
    margin->setProperty("text", "1");
    plungeFeed->setProperty("text", "100");
    spinup->setProperty("text", "2");
    pause->setProperty("checked", true);
    dialog->setProperty("restoreAxes", 3);
    QTRY_VERIFY(start->isEnabled());

    m_engine->recovery.calls.clear();
    QVERIFY(QMetaObject::invokeMethod(start, "clicked"));
    QVERIFY(m_engine->recovery.calls.contains(QStringLiteral("start")));
    QCOMPARE(m_engine->recovery.calls.last(), QStringLiteral("start"));
    QCOMPARE(m_engine->recovery.lastArguments.size(), 9);
    QVERIFY(m_engine->recovery.lastArguments.at(0).toBool());
    QCOMPARE(m_engine->recovery.lastArguments.at(1).toInt(), 8);
    QCOMPARE(m_engine->recovery.lastArguments.at(2).toDouble(), 5.0);
    QCOMPARE(m_engine->recovery.lastArguments.at(3).toDouble(), 1.0);
    QCOMPARE(m_engine->recovery.lastArguments.at(4).toDouble(), 100.0);
    QCOMPARE(m_engine->recovery.lastArguments.at(5).toDouble(), 2.0);
    QVERIFY(m_engine->recovery.lastArguments.at(6).toBool());
    QCOMPARE(m_engine->recovery.lastArguments.at(7).toInt(), 3);
    QVERIFY(!m_engine->recovery.lastArguments.at(8).toBool());
    QTRY_VERIFY(!dialog->property("opened").toBool());

    m_engine->recovery.startResult = false;
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openForCheckpoint"));
    QTRY_VERIFY(dialog->property("opened").toBool());
    QVERIFY(QMetaObject::invokeMethod(start, "clicked"));
    QVERIFY(dialog->property("opened").toBool());
}

void TestRecoveryUi::recoveryDialogPreviewOnChange()
{
    auto dialog = createDialog();
    QVERIFY(dialog);
    enterStates({ "connected", "idle" });
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openFromLine", Q_ARG(QVariant, 5)));
    QTRY_VERIFY(dialog->property("opened").toBool());
    QTRY_VERIFY(m_engine->recovery.calls.contains(QStringLiteral("preview")));
    QCOMPARE(m_engine->recovery.lastArguments.size(), 8);
    QVERIFY(!m_engine->recovery.lastArguments.at(0).toBool());
    QCOMPARE(m_engine->recovery.lastArguments.at(1).toInt(), 5);

    m_engine->recovery.calls.clear();
    dialog->setProperty("line", 9);
    QTRY_VERIFY(m_engine->recovery.calls.contains(QStringLiteral("preview")));
    QCOMPARE(m_engine->recovery.lastArguments.size(), 8);
    QVERIFY(!m_engine->recovery.lastArguments.at(0).toBool());
    QCOMPARE(m_engine->recovery.lastArguments.at(1).toInt(), 9);
}

void TestRecoveryUi::recoveryDialogPickLine()
{
    auto dialog = createDialog();
    QVERIFY(dialog);
    enterStates({ "connected", "idle" });
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openFromLine", Q_ARG(QVariant, 4)));
    QTRY_VERIFY(dialog->property("opened").toBool());
    QSignalSpy picked(dialog.get(), SIGNAL(pickLineRequested(int)));
    QVERIFY(picked.isValid());
    auto *pick = find(content(dialog.get()), "recoveryPickButton");
    QVERIFY(pick);
    QVERIFY(QMetaObject::invokeMethod(pick, "clicked"));
    QCOMPARE(picked.count(), 1);
    QCOMPARE(picked.at(0).at(0).toInt(), 4);

    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "setPickedLine", Q_ARG(QVariant, 11)));
    QCOMPARE(dialog->property("line").toInt(), 11);
    QVERIFY(dialog->property("fromLineMode").toBool());
}
void TestRecoveryUi::recoveryDialogStartWaits()
{
    auto dialog = createDialog();
    QVERIFY(dialog);
    enterStates({ "connected", "idle" });
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openForCheckpoint"));
    QTRY_VERIFY(dialog->property("opened").toBool());
    auto *start = find(content(dialog.get()), "recoveryStartButton");
    QVERIFY(start);
    QTRY_VERIFY(start->isEnabled());
    m_engine->recovery.planning = true;
    m_engine->recovery.notify();
    QTRY_VERIFY(!start->isEnabled());
    m_engine->recovery.planning = false;
    m_engine->recovery.fileCheck = 0; // Checking
    m_engine->recovery.notify();
    QTRY_VERIFY(!start->isEnabled());
    m_engine->recovery.fileCheck = 1; // Same
    m_engine->recovery.notify();
    QTRY_VERIFY(start->isEnabled());
}

void TestRecoveryUi::recoveryDialogWarningsAndEntry()
{
    const QString warning = QStringLiteral("Line 5: G92 origin before the resumed line; check");
    m_engine->recovery.planWarnings = { QVariantMap{ { "line", 5 }, { "text", warning } } };
    m_engine->recovery.entry = { { "x", 10.0 }, { "y", 2.5 }, { "z", -1.0 }, { "entryZ", -1.2 },
                                 { "coordinateSystem", 55 }, { "plane", 17 },
                                 { "inches", false }, { "relative", false },
                                 { "inverseTime", false }, { "feed", 600.0 }, { "motion", 1 },
                                 { "spindle", 3 }, { "spindleSpeed", 12000.0 },
                                 { "mist", false }, { "flood", true }, { "tool", 2 } };
    auto dialog = createDialog();
    QVERIFY(dialog);
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openFromLine", Q_ARG(QVariant, 8)));
    QTRY_VERIFY(dialog->property("opened").toBool());
    // Repeater delegates are visual children only.
    QStringList texts;
    std::function<void(QQuickItem *)> collect = [&](QQuickItem *item) {
        texts.append(item->property("text").toString());
        for (auto *child : item->childItems())
            collect(child);
    };
    collect(content(dialog.get()));
    QVERIFY(texts.contains(warning));
    QVERIFY(!texts.join('\n').contains(QStringLiteral("Line 5: Line 5")));
    auto *entry = find(content(dialog.get()), "recoveryEntryText");
    QVERIFY(entry);
    const QString text = entry->property("text").toString();
    QVERIFY2(text.startsWith(QStringLiteral("X10.000 Y2.500 Z-1.000")), qPrintable(text));
    for (const char *word : { "G55", "G21", "G90", "G94", "G1", "F600", "M3", "S12000", "M8",
                              "T2", "Z-1.200" }) {
        QVERIFY2(text.split(' ').contains(QLatin1StringView(word)), word);
    }
}

void TestRecoveryUi::recoveryDialogResetOnOpen()
{
    auto dialog = createDialog();
    QVERIFY(dialog);
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openForCheckpoint"));
    QTRY_VERIFY(dialog->property("opened").toBool());
    auto *safeZ = find(content(dialog.get()), "recoverySafeZField");
    QVERIFY(safeZ);
    safeZ->setProperty("text", QStringLiteral("7"));
    m_engine->recovery.nearest = { QVariantMap{ { "line", 3 }, { "distance", 1.0 },
                                                { "z", -1.0 } } };
    m_engine->recovery.notify();
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "close"));
    QTRY_VERIFY(!dialog->property("opened").toBool());

    m_engine->recovery.calls.clear();
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openFromLine", Q_ARG(QVariant, 2)));
    QTRY_VERIFY(dialog->property("opened").toBool());
    QVERIFY(safeZ->property("text").toString().isEmpty());
    QVERIFY(m_engine->recovery.calls.contains(QStringLiteral("clearNearest")));
    QVERIFY(m_engine->recovery.nearest.isEmpty());
    // The placeholder is in the field's own format, whatever the locale.
    QCOMPARE(safeZ->property("placeholderText").toString(), QStringLiteral("5.000"));
}

void TestRecoveryUi::recoveryDialogPreviewOnCompensation()
{
    auto dialog = createDialog();
    QVERIFY(dialog);
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openForCheckpoint"));
    QTRY_VERIFY(dialog->property("opened").toBool());
    QTRY_VERIFY(m_engine->recovery.calls.contains(QStringLiteral("preview")));
    m_engine->recovery.calls.clear();
    m_engine->probe.enabled = true;
    m_engine->probe.notify();
    QTRY_VERIFY(m_engine->recovery.calls.contains(QStringLiteral("preview")));
    m_engine->recovery.calls.clear();
    m_engine->probe.rebindPending = true;
    m_engine->probe.notify();
    QTRY_VERIFY(m_engine->recovery.calls.contains(QStringLiteral("preview")));
}

void TestRecoveryUi::recoveryOperationFromLine()
{
    QQmlComponent component(m_qml.get(), QUrl("qrc:/qt/qml/QtGrbl/OperationView.qml"));
    QTRY_VERIFY(component.status() != QQmlComponent::Loading);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> view(component.createWithInitialProperties({
            { "activity", int(QtGrbl::GrblActivity::Job) },
            { "jobPath", QStringLiteral("/work/part.nc") },
            { "runningFromLine", 0 },
            { "parent", QVariant::fromValue(m_window->contentItem()) },
    }));
    QVERIFY(view);
    QCOMPARE(view->property("activityText").toString(), QStringLiteral("Running part.nc"));
    view->setProperty("runningFromLine", 42);
    QCOMPARE(view->property("activityText").toString(),
             QStringLiteral("Running part.nc (from line 42)"));
}

void TestRecoveryUi::recoveryDialogLaserWarning()
{
    auto dialog = createDialog();
    QVERIFY(dialog);
    enterStates({ "connected", "idle" });
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openForCheckpoint"));
    QTRY_VERIFY(dialog->property("opened").toBool());
    auto *warning = find(content(dialog.get()), "recoveryLaserWarning");
    QVERIFY(warning);
    QVERIFY(!warning->isVisible());

    m_engine->laserMode = true;
    m_engine->notify();
    QTRY_VERIFY(warning->isVisible());
}
void TestRecoveryUi::recoveryDialogNearest()
{
    auto dialog = createDialog();
    QVERIFY(dialog);
    enterStates({ "connected", "idle" });
    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openForCheckpoint"));
    QTRY_VERIFY(dialog->property("opened").toBool());
    auto *stop = find(content(dialog.get()), "recoveryNearestStopButton");
    auto *current = find(content(dialog.get()), "recoveryNearestCurrentButton");
    QVERIFY(stop);
    QVERIFY(current);
    QVERIFY(stop->isVisible());

    m_engine->recovery.calls.clear();
    QVERIFY(QMetaObject::invokeMethod(stop, "clicked"));
    QVERIFY(m_engine->recovery.calls.contains(QStringLiteral("findNearestToStop")));
    QVERIFY(QMetaObject::invokeMethod(current, "clicked"));
    QVERIFY(m_engine->recovery.calls.contains(QStringLiteral("findNearestToCurrent")));
    QCOMPARE(m_engine->recovery.lastArguments.size(), 1);
    QVERIFY(m_engine->recovery.lastArguments.at(0).toBool());

    QVERIFY(QMetaObject::invokeMethod(dialog.get(), "openFromLine", Q_ARG(QVariant, 3)));
    QTRY_VERIFY(dialog->property("opened").toBool());
    QVERIFY(!stop->isVisible());
    QVERIFY(QMetaObject::invokeMethod(current, "clicked"));
    QCOMPARE(m_engine->recovery.lastArguments.size(), 1);
    QVERIFY(!m_engine->recovery.lastArguments.at(0).toBool());
}
void TestRecoveryUi::recoveryEntryStrip()
{
    auto object = createMainWindow();
    QVERIFY(object);
    auto *strip = object->findChild<QQuickItem *>("jobRecoveryStrip");
    auto *recover = object->findChild<QQuickItem *>("recoverButton");
    auto *discard = object->findChild<QQuickItem *>("discardRecoveryButton");
    QVERIFY(strip);
    QVERIFY(recover);
    QVERIFY(discard);
    QVERIFY(!strip->isVisible());

    interruptJob(jobFile("G0 X1\nG1 X2 F100\nG1 X3\n"));
    QTRY_VERIFY(strip->isVisible());
    QVERIFY(recover->isEnabled());
    QVERIFY(discard->isEnabled());
}

void TestRecoveryUi::recoveryEntryDiscard()
{
    auto object = createMainWindow();
    QVERIFY(object);
    auto *strip = object->findChild<QQuickItem *>("jobRecoveryStrip");
    auto *discard = object->findChild<QQuickItem *>("discardRecoveryButton");
    QVERIFY(strip);
    QVERIFY(discard);

    interruptJob(jobFile("G0 X1\nG1 X2 F100\nG1 X3\n"));
    QTRY_VERIFY(strip->isVisible());
    QVERIFY(QMetaObject::invokeMethod(discard, "clicked"));
    auto *recovery = QtGrbl::GrblEngine::instance()->recovery();
    QTRY_VERIFY(!recovery->available());
    QTRY_VERIFY(!strip->isVisible());
}

void TestRecoveryUi::recoveryEntryRecoverOpensDialog()
{
    auto object = createMainWindow();
    QVERIFY(object);
    auto *recover = object->findChild<QQuickItem *>("recoverButton");
    QVERIFY(recover);

    interruptJob(jobFile("G0 X1\nG1 X2 F100\nG1 X3\n"));
    QTRY_VERIFY(recover->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(recover, "clicked"));
    auto *dialog = object->findChild<QObject *>("jobRecoveryDialog");
    QVERIFY(dialog);
    QTRY_VERIFY(dialog->property("opened").toBool());
    QVERIFY(!dialog->property("fromLineMode").toBool());
    QCOMPARE(dialog->property("line").toInt(), 2);
    QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
}
void TestRecoveryUi::recoveryEntryStartFromLine()
{
    auto object = createMainWindow();
    QVERIFY(object);
    auto *start = object->findChild<QQuickItem *>("startFromLineButton");
    QVERIFY(start);
    QVERIFY(!start->isEnabled());

    auto *engine = QtGrbl::GrblEngine::instance();
    engine->setFilePath(QUrl::fromLocalFile(
            jobFile("G0 X1\nG1 X2 F100\nG1 X3\n")).toString());
    QTRY_VERIFY(engine->job()->property("ready").toBool());
    QTRY_VERIFY(start->isEnabled());

    QVERIFY(QMetaObject::invokeMethod(start, "clicked"));
    auto *dialog = object->findChild<QObject *>("jobRecoveryDialog");
    QVERIFY(dialog);
    QTRY_VERIFY(dialog->property("opened").toBool());
    QVERIFY(dialog->property("fromLineMode").toBool());
    QCOMPARE(dialog->property("line").toInt(), 1);
}

void TestRecoveryUi::recoveryEntryViewerStartFromLine()
{
    auto object = createMainWindow();
    QVERIFY(object);
    auto *viewer = object->findChild<QObject *>("jobFileDialog");
    auto *start = object->findChild<QQuickItem *>("startFromThisLineItem");
    QVERIFY(viewer);
    QVERIFY(start);

    auto *engine = QtGrbl::GrblEngine::instance();
    engine->setFilePath(QUrl::fromLocalFile(
            jobFile("G0 X1\nG1 X2 F100\nG1 X3\n")).toString());
    QTRY_VERIFY(engine->job()->property("ready").toBool());
    QVERIFY(QMetaObject::invokeMethod(viewer, "open"));
    QTRY_VERIFY(viewer->property("opened").toBool());
    viewer->setProperty("markedLine", 2);
    QTRY_VERIFY(start->isEnabled());

    QVERIFY(QMetaObject::invokeMethod(start, "clicked"));
    QTRY_VERIFY(!viewer->property("opened").toBool());
    auto *dialog = object->findChild<QObject *>("jobRecoveryDialog");
    QVERIFY(dialog);
    QTRY_VERIFY(dialog->property("opened").toBool());
    QVERIFY(dialog->property("fromLineMode").toBool());
    QCOMPARE(dialog->property("line").toInt(), 2);
}

void TestRecoveryUi::recoveryEntryPickInFile()
{
    auto object = createMainWindow();
    QVERIFY(object);
    auto *viewer = object->findChild<QObject *>("jobFileDialog");
    auto *start = object->findChild<QQuickItem *>("startFromThisLineItem");
    QVERIFY(viewer);
    QVERIFY(start);

    auto *engine = QtGrbl::GrblEngine::instance();
    engine->setFilePath(QUrl::fromLocalFile(
            jobFile("G0 X1\nG1 X2 F100\nG1 X3\n")).toString());
    QTRY_VERIFY(engine->job()->property("ready").toBool());
    auto *dialog = object->findChild<QObject *>("jobRecoveryDialog");
    QVERIFY(dialog);
    QVERIFY(QMetaObject::invokeMethod(dialog, "openFromLine", Q_ARG(QVariant, 1)));
    QTRY_VERIFY(dialog->property("opened").toBool());
    auto *pick = find(content(dialog), "recoveryPickButton");
    QVERIFY(pick);
    QVERIFY(QMetaObject::invokeMethod(pick, "clicked"));
    QTRY_VERIFY(viewer->property("opened").toBool());
    QVERIFY(viewer->property("pickingLine").toBool());

    viewer->setProperty("markedLine", 3);
    QTRY_VERIFY(start->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(start, "clicked"));
    QTRY_VERIFY(!viewer->property("opened").toBool());
    QTRY_VERIFY(dialog->property("opened").toBool());
    QCOMPARE(dialog->property("line").toInt(), 3);
    QVERIFY(dialog->property("fromLineMode").toBool());
}

void TestRecoveryUi::recoveryEntryConsoleFocus()
{
    auto object = createMainWindow();
    QVERIFY(object);
    auto *dialog = object->findChild<QObject *>("jobRecoveryDialog");
    QVERIFY(dialog);
    QVERIFY(QMetaObject::invokeMethod(dialog, "openFromLine", Q_ARG(QVariant, 1)));
    QTRY_VERIFY(dialog->property("opened").toBool());
    // A button, not a text field: the console would take the focus from it.
    auto *button = find(content(dialog), "recoveryCancelButton");
    auto *console = object->findChild<QQuickItem *>("consoleInput");
    QVERIFY(button);
    QVERIFY(console);

    // The console takes the focus back only while it is enabled (connected, idle).
    enterStates({ "connected", "idle" });
    QTRY_VERIFY(console->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(button, "forceActiveFocus"));
    QTRY_VERIFY(button->hasActiveFocus());
    QVERIFY(QMetaObject::invokeMethod(object.get(), "reclaimConsoleFocus"));
    QTRY_VERIFY(!console->hasActiveFocus());
}

int main(int argc, char **argv)
{
    QTemporaryDir home;
    qputenv("XDG_DATA_HOME", QFile::encodeName(home.filePath(QStringLiteral("data"))));
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(home.filePath(QStringLiteral("config"))));
    QGuiApplication app(argc, argv);
    TestRecoveryUi test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_recoveryui.moc"
