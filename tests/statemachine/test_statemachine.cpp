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

#include "backendselection.h"
#include "digitalnumberdisplay.h"
#include "grblalarmcodemapper.h"
#include "grblbuiltinsettings.h"
#include "grblengine.h"
#include "grblerrorcodemapper.h"
#include "grbllanguage.h"
#include "grblsettingsmodel.h"
#include "grblgcodestate.h"
#include "grblparsers.h"
#include "grblstatus.h"
#include "statepolicy.h"
#include "support/fakebackend.h"
#include "machinebackendhost.h"
#include "machinebackendregistry.h"
#include <QElapsedTimer>
#include <QEvent>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>
#include <algorithm>
#include <functional>
#include <limits>
#include <memory>

class FakeModal : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool isValid READ isValid NOTIFY isValidChanged)
    Q_PROPERTY(QtGrbl::GrblGCodeState::SpindleState spindleState MEMBER spindle NOTIFY
                       spindleStateChanged)
    Q_PROPERTY(QtGrbl::GrblGCodeState::CoolantState coolantState MEMBER coolant NOTIFY
                       coolantStateChanged)
public:
    bool isValid() const { return valid; }
    // Like GrblGCodeState, a change of validity re-announces every mode.
    void receive(bool value)
    {
        valid = value;
        emit isValidChanged();
        emit spindleStateChanged();
        emit coolantStateChanged();
    }
    void setSpindle(QtGrbl::GrblGCodeState::SpindleState value)
    {
        spindle = value;
        emit spindleStateChanged();
    }
    void setCoolant(QtGrbl::GrblGCodeState::CoolantState value)
    {
        coolant = value;
        emit coolantStateChanged();
    }
    bool valid = false;
    QtGrbl::GrblGCodeState::SpindleState spindle = QtGrbl::GrblGCodeState::SpindleStop;
    QtGrbl::GrblGCodeState::CoolantState coolant = QtGrbl::GrblGCodeState::CoolantOff;
signals:
    void isValidChanged();
    void spindleStateChanged();
    void coolantStateChanged();
};
class FakeSerial : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool isConnected READ isConnected NOTIFY isConnectedChanged)
public:
    bool connected = false;
    bool openSucceeds = true;
    bool suppressOpenResult = false;
    int openCalls = 0;
    int closeCalls = 0;
    bool isConnected() const { return connected; }
    Q_INVOKABLE void updatePortList() { }
    Q_INVOKABLE void connectPort()
    {
        ++openCalls;
        if (suppressOpenResult)
            return;
        connected = openSucceeds;
        emit isConnectedChanged();
    }
    Q_INVOKABLE void disconnectPort()
    {
        ++closeCalls;
        if (!connected)
            return;
        connected = false;
        emit isConnectedChanged();
    }
signals:
    void isConnectedChanged();
};
// Alarm/error codes as GrblSerial exposes them, for the message popup.
class FakeCodes : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int alarmCode MEMBER alarmCode NOTIFY alarmCodeChanged)
    Q_PROPERTY(int errorCode MEMBER errorCode NOTIFY errorCodeChanged)
public:
    int alarmCode = 0;
    int errorCode = 0;
    int alarmClears = 0;
    int errorClears = 0;
    void setAlarm(int code)
    {
        alarmCode = code;
        emit alarmCodeChanged();
    }
    void setError(int code)
    {
        errorCode = code;
        emit errorCodeChanged();
    }
    Q_INVOKABLE void clearAlarm() { ++alarmClears; }
    Q_INVOKABLE void clearError() { ++errorClears; }
signals:
    void alarmCodeChanged();
    void errorCodeChanged();
};
class FakeEngine : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QtGrbl::GrblStatus *grblStatus READ grblStatus CONSTANT)
    Q_PROPERTY(FakeModal *gcodeState READ gcodeState CONSTANT)
    // As GrblEngine (design §5.5): reset on disconnect (resetState) and by requestSettings().
    Q_PROPERTY(bool identified READ identified NOTIFY identifiedChanged)
    Q_PROPERTY(QString firmware READ firmware NOTIFY identifiedChanged)
    Q_PROPERTY(bool settingsLoaded READ settingsLoaded NOTIFY settingsLoadedChanged)
public:
    explicit FakeEngine(FakeSerial *serial) : serial(serial)
    {
        timer.setInterval(10);
        connect(&timer, &QTimer::timeout, this, [this] {
            if (this->serial->connected && !reportedState.isEmpty())
                report(reportedState);
        });
    }
    QtGrbl::GrblStatus *grblStatus() { return &status; }
    FakeModal *gcodeState() { return &modal; }
    Q_INVOKABLE void resetState()
    {
        status.clear();
        modal.receive(false);
        if (isIdentified)
            setIdentified(false);
        isSettingsLoaded = false;
    }
    Q_INVOKABLE void requestSettings()
    {
        ++settingsRequests;
        calls << QStringLiteral("requestSettings");
        isSettingsLoaded = false;
    }
    Q_INVOKABLE void updateGCodeState()
    {
        ++modalRequests;
        calls << QStringLiteral("updateGCodeState");
        modal.receive(false);
    }
    // Identifies at once, so the handshake keeps its timing, unless the test holds the
    // answer back (as FakeSerial::suppressOpenResult).
    Q_INVOKABLE void identify()
    {
        ++identifyCalls;
        calls << QStringLiteral("identify");
        if (suppressIdentify)
            return;
        setIdentified(true);
    }
    bool identified() const { return isIdentified; }
    QString firmware() const { return isIdentified ? QStringLiteral("Grbl 1.1h") : QString(); }
    bool settingsLoaded() const { return isSettingsLoaded; }
    // Emits even when unchanged: the identify state must check its guard.
    void setIdentified(bool on)
    {
        isIdentified = on;
        emit identifiedChanged();
    }
    void setSettingsLoaded(bool on)
    {
        isSettingsLoaded = on;
        emit settingsLoadedChanged();
    }
    Q_INVOKABLE void subscribeStatusUpdate() { timer.start(); }
    Q_INVOKABLE void unsubscribeStatusUpdate() { timer.stop(); }
    Q_INVOKABLE void clearSettings() { ++settingsClears; }
    void report(const QByteArray &state)
    {
        reportedState = state;
        status.parseRawData("<" + state + "|MPos:0,0,0|FS:0,0>\r\n");
    }
    void reset()
    {
        timer.stop();
        reportedState.clear();
        settingsRequests = 0;
        modalRequests = 0;
        settingsClears = 0;
        identifyCalls = 0;
        suppressIdentify = false;
        isIdentified = false;
        isSettingsLoaded = false;
        calls.clear();
        status.parseRawData("<Invalid|MPos:0,0,0>\r\n");
        status.clear();
        // Every test starts with the spindle and coolant off.
        modal.spindle = QtGrbl::GrblGCodeState::SpindleStop;
        modal.coolant = QtGrbl::GrblGCodeState::CoolantOff;
        modal.receive(false);
    }
    FakeSerial *serial;
    QtGrbl::GrblStatus status;
    FakeModal modal;
    QTimer timer;
    QByteArray reportedState;
    int settingsRequests = 0;
    int modalRequests = 0;
    int settingsClears = 0;
    int identifyCalls = 0;
    bool suppressIdentify = false;
    bool isIdentified = false;
    bool isSettingsLoaded = false;
    // requestSettings, updateGCodeState and identify, in call order.
    QStringList calls;
signals:
    void identifiedChanged();
    void settingsLoadedChanged();
};
// The jog controller's limits and units, for the positions panel. The limits
// are named by magnitude: the upper one is -travel (the far end), the lower
// one -margin.
class FakeJog : public QObject
{
    Q_OBJECT
    Q_PROPERTY(qreal xUpperLimit MEMBER xUpper NOTIFY changed)
    Q_PROPERTY(qreal xLowerLimit MEMBER xLower NOTIFY changed)
    Q_PROPERTY(qreal yUpperLimit MEMBER yUpper NOTIFY changed)
    Q_PROPERTY(qreal yLowerLimit MEMBER yLower NOTIFY changed)
    Q_PROPERTY(qreal zUpperLimit MEMBER zUpper NOTIFY changed)
    Q_PROPERTY(qreal zLowerLimit MEMBER zLower NOTIFY changed)
    Q_PROPERTY(bool limitsKnown MEMBER limitsKnown NOTIFY changed)
    Q_PROPERTY(bool reportInches MEMBER reportInches NOTIFY changed)
public:
    qreal xUpper = -300;
    qreal xLower = -1;
    qreal yUpper = -200;
    qreal yLower = -1;
    qreal zUpper = -80;
    qreal zLower = -1;
    bool limitsKnown = true;
    bool reportInches = false;
    void setInches(bool on)
    {
        reportInches = on;
        emit changed();
    }
signals:
    void changed();
};
// What the positions panel reads from GrblEngine, and its two operations.
class FakeTravelEngine : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int travelRevision MEMBER revision NOTIFY travelInputsChanged)
    Q_PROPERTY(QtGrbl::GrblPositionList *positions READ positions CONSTANT)
    Q_PROPERTY(QtGrbl::GrblStatus *grblStatus READ grblStatus CONSTANT)
    Q_PROPERTY(FakeJog *jog READ jog CONSTANT)
    Q_PROPERTY(bool homed MEMBER homed NOTIFY homedChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(int activity READ activity NOTIFY busyChanged)
    Q_PROPERTY(QString error MEMBER error NOTIFY errorChanged)
public:
    FakeTravelEngine()
    {
        connect(&jogLimits, &FakeJog::changed, this, &FakeTravelEngine::bump);
        connect(this, &FakeTravelEngine::homedChanged, this, &FakeTravelEngine::bump);
    }
    QtGrbl::GrblPositionList *positions() { return &list; }
    // GrblEngine::travelError() from these limits: the planner itself, with
    // $130-$132 = -upper, the top at -margin (zLower), Z homing up.
    Q_INVOKABLE QString travelError(int row) const
    {
        const auto entry = list.at(row);
        if (!entry)
            return QStringLiteral("No saved position to travel to");
        QtGrbl::TravelInputs inputs;
        inputs.target = entry->machine;
        inputs.topZ = jogLimits.zLower;
        inputs.maxTravel = { -jogLimits.xUpper, -jogLimits.yUpper, -jogLimits.zUpper };
        inputs.limitsKnown = jogLimits.limitsKnown;
        inputs.homed = homed;
        inputs.jogFeed = 250;
        inputs.zeroDistance = 10;
        inputs.safeZ = 5;
        return QtGrbl::planPositionTravel(inputs).error;
    }
    void bump()
    {
        ++revision;
        emit travelInputsChanged();
    }
    QtGrbl::GrblStatus *grblStatus() { return &status; }
    FakeJog *jog() { return &jogLimits; }
    bool busy() const { return current != QtGrbl::GrblActivity::None; }
    int activity() const { return current; }
    void setHomed(bool on)
    {
        homed = on;
        emit homedChanged();
    }
    void setActivity(QtGrbl::GrblActivity::Activity activity)
    {
        current = activity;
        emit busyChanged();
    }
    void setError(const QString &text)
    {
        error = text;
        emit errorChanged();
    }
    // GrblEngine::savePosition() reads and converts the MPos; here the
    // report is taken as mm.
    Q_INVOKABLE int savePosition()
    {
        ++saveCalls;
        const auto mPos = status.mPos();
        return list.add(mPos.x(), mPos.y(), mPos.z());
    }
    Q_INVOKABLE bool goToPosition(int row)
    {
        goCalls.append(row);
        return true;
    }
    Q_INVOKABLE bool findZeroAtPosition(int row)
    {
        zeroCalls.append(row);
        return true;
    }
    QtGrbl::GrblPositionList list;
    QtGrbl::GrblStatus status;
    FakeJog jogLimits;
    bool homed = false;
    QtGrbl::GrblActivity::Activity current = QtGrbl::GrblActivity::None;
    QString error;
    QList<int> goCalls;
    QList<int> zeroCalls;
    int saveCalls = 0;
    int revision = 0;
signals:
    void travelInputsChanged();
    void homedChanged();
    void busyChanged();
    void errorChanged();
};
class TestStateMachine : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void cleanup();
    void normalConnectAndDisconnect();
    void connectionLoss_data();
    void connectionLoss();
    void liveMachineStates_data();
    void liveMachineStates();
    void initialMachineStates_data();
    void initialMachineStates();
    void holdKeepsPollingForExternalResume();
    void freshStatusWithUnchangedState();
    void invalidStatusDisablesIdleControls();
    void accessoriesSplitIdle();
    void jobEndingWithSpindleOnKeepsProbingDisabled_data();
    void jobEndingWithSpindleOnKeepsProbingDisabled();
    void initializationDeadline_data();
    void initializationDeadline();
    void cancelInitialization_data();
    void cancelInitialization();
    void failedOpenCanRetry();
    void suspendedControllerDefersQueries_data();
    void suspendedControllerDefersQueries();
    void queryableControllerReadsDuringConnect_data();
    void queryableControllerReadsDuringConnect();
    void mainWindowPolicies_data();
    void mainWindowPolicies();
    void consoleDoesNotStealFocus();
    void buttonPressSurvivesConsoleFocus();
    void consoleRegainsFocusAfterJog();
    void consoleStaysBehindDialogs();
    void stepPulseFieldRefusesBelowThree();
    void cancelReachableWithRightPanelCollapsed();
    void findZeroControls();
    void messagePopupIsShared();
    void themeSelection();
    void languageSelection();
    void framelessWindowControls();
    void bottomMargin();
    void operationPanelDocksAtRightPanelBottom();
    void operationPanelNamesActivity();
    void operationPanelNamesTravel();
    void operationNoteShowsTimes();
    void jobRunTimeRow();
    void positionsOutsideMinimumHeight();
    void saveNeedsHomed();
    void saveFollowsIdlePolicy();
    void goDisabledOutsideLimits();
    void goPolicyIdle();
    void promptAfterTravel();
    void noPromptAfterFailure();
    void workEnvelopeFrameMargins();
    void sidePanelsCollapse_data();
    void sidePanelsCollapse();
    void jogControlsStayEnabled();
    void jobFileNotKeptOpen();
    void jobPanelAndViewer();
    void settingEditsAtReportedPrecision();
    void homingWrittenBeforeSoftLimits();
    void displayedLimits_data();
    void displayedLimits();
    void displayShowsFittingText();
    void latePolicyCreation();
    void policyChanges_data();
    void policyChanges();
    // Selectable controller backend (plan task T5).
    void handshakeTimingDefaults();
    void handshakeIdentifyAfterStatus_data();
    void handshakeIdentifyAfterStatus();
    void handshakeIdentifyTimeout();
    void handshakeAlreadyIdentified();
    void handshakeSkipsIdentify_data();
    void handshakeSkipsIdentify();
    void handshakeStatusFallback();
    void handshakeLateIdentify_data();
    void handshakeLateIdentify();
    void handshakeDeferredReplayOrder();
    void handshakeLeaveIdentify_data();
    void handshakeLeaveIdentify();
    void handshakeSettingsLoaded();
    void handshakeSettingsFallback();
    void selectorInToolbar();
    void selectorPolicy();
    void selectorFollowsSelection();
    void selectorMismatch();
    void mapperErrorTexts();
    void mapperAlarmTexts();
    void mapperLanguageChange();
    void mapperChangedRefreshesPopup();
    void settingsDescriptorRows();
    void settingsDescriptorOverlay();
    void settingsDescriptorUnknownIds();
    void settingsDescriptorBuiltInLimits();
    void settingsDescriptorChanges();
    void settingsDescriptorSerialize();
    void settingsTextRefusesCleanedLines_data();
    void settingsTextRefusesCleanedLines();
    void settingsDescriptorDelegates();
    void settingsGrblHalLayout();

private:
    QString currentState() const { return machine->property("currentState").toString(); }
    // The lifecycle state: the accessory substates are details of idle.
    QString state() const
    {
        const auto name = currentState();
        return name.startsWith("accessories") ? QString("idle") : name;
    }
    void toggle() { QVERIFY(QMetaObject::invokeMethod(machine.get(), "toggleConnect")); }
    void connectTo(const QByteArray &report, const QString &expected);
    void enterPhase(const QString &phase);
    static void stateRows();
    // PositionsView over engine, shown in window.
    std::unique_ptr<QObject> createPositions(FakeTravelEngine &engine, QQuickWindow &window);
    void enterStates(const QStringList &states);
    void exitStates(const QStringList &states);
    // Main.qml with the fixture's machine stopped, shown at 1280x800; nullptr on failure.
    std::unique_ptr<QObject> createMainWindow();
    FakeSerial serial;
    FakeEngine driver{ &serial };
    // The policy singleton deliberately supports one QQmlEngine per process.
    std::unique_ptr<QQmlEngine> qml;
    std::unique_ptr<QSignalSpy> warnings;
    std::unique_ptr<QObject> machine;
    std::unique_ptr<QQuickItem> idleControl;
};
void TestStateMachine::initTestCase()
{
    // The theme choice is saved in the config folder: keep it out of the user's.
    QStandardPaths::setTestModeEnabled(true);
    StatePolicyCollection::instance();
    qml = std::make_unique<QQmlEngine>();
    auto *host = new QtGrbl::MachineBackendHost(qml.get());
    host->setFacades(QtGrbl::GrblEngine::instance(), nullptr, nullptr);
    host->start(QtGrbl::MachineBackendRegistry::create("grbl-family"), false);
    warnings = std::make_unique<QSignalSpy>(qml.get(), &QQmlEngine::warnings);
}
void TestStateMachine::init()
{
    warnings->clear();
    serial.connected = false;
    serial.openSucceeds = true;
    serial.suppressOpenResult = false;
    serial.openCalls = 0;
    serial.closeCalls = 0;
    driver.reset();
    idleControl = std::make_unique<QQuickItem>();
    StatePolicy::qmlAttachedProperties(idleControl.get())->setAllowed("idle");
    QQmlComponent component(qml.get(),
                            QUrl("qrc:/qt/qml/QtGrbl/GrblStateMachine/GrblStateMachine.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    machine.reset(component.createWithInitialProperties({
        { "serial",                QVariant::fromValue(&serial) },
        { "engine",                QVariant::fromValue(&driver) },
        { "portReadyDelay",        10                           },
        { "statusDelay",           10                           },
        { "identifyDelay",         10                           },
        { "settingsDelay",         10                           },
        { "initializationTimeout", 1500                         }
    }));
    QVERIFY2(machine != nullptr, qPrintable(component.errorString()));
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("disconnected"), 500);
    QTRY_VERIFY_WITH_TIMEOUT(!idleControl->isEnabled(), 500);
}
void TestStateMachine::cleanup()
{
    driver.timer.stop();
    if (machine) {
        machine->setProperty("running", false);
        QTest::qWait(1);
        machine.reset();
    }
    idleControl.reset();
    // Stopping a Qt state machine need not emit each state's exited signal.
    // Clear test-owned active names so one scenario cannot influence the next.
    for (const auto *name : { "disconnected",   "connecting",   "openPort",       "portReady",
                              "readStatus",     "identify",     "readSettings",   "readGCodeState",
                              "connected",      "connectedProxy", "unknown",      "idle",
                              "running",        "hold",         "jog",            "alarm",
                              "door",           "check",        "home",           "sleep",
                              "disconnecting",  "policyRefresh" })
        StatePolicyCollection::instance()->exitState(QString::fromLatin1(name));
    QCOMPARE(warnings->size(), 0);
}
void TestStateMachine::connectTo(const QByteArray &report, const QString &expected)
{
    const int queries = driver.modalRequests;
    toggle();
    QTRY_VERIFY_WITH_TIMEOUT(driver.modalRequests > queries, 500);
    driver.report(report);
    driver.modal.receive(true);
    QTRY_COMPARE_WITH_TIMEOUT(state(), expected, 500);
    // Policies apply after the complete state-machine step, before painting.
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    QVERIFY(serial.connected);
}
void TestStateMachine::normalConnectAndDisconnect()
{
    connectTo("Idle", "idle");
    QTRY_VERIFY_WITH_TIMEOUT(idleControl->isEnabled(), 500);
    QVERIFY(driver.timer.isActive());
    toggle();
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("disconnected"), 500);
    QVERIFY(!serial.connected);
    QVERIFY(!driver.timer.isActive());
    QTRY_VERIFY_WITH_TIMEOUT(!idleControl->isEnabled(), 500);
    connectTo("Idle", "idle");
    QTRY_VERIFY_WITH_TIMEOUT(idleControl->isEnabled(), 500);
}
void TestStateMachine::connectionLoss_data()
{
    QTest::addColumn<QString>("phase");
    for (const auto *phase :
         { "portReady", "readStatus", "readSettings", "readGCodeState", "idle", "running", "hold" })
        QTest::newRow(phase) << QString::fromLatin1(phase);
}
void TestStateMachine::enterPhase(const QString &phase)
{
    if (phase == "idle" || phase == "running" || phase == "hold") {
        connectTo(phase == "running" ? "Run" : phase == "hold" ? "Hold:0" : "Idle", phase);
    } else {
        if (phase == "portReady")
            machine->setProperty("portReadyDelay", 200);
        if (phase == "readStatus")
            machine->setProperty("statusDelay", 200);
        if (phase == "readSettings")
            machine->setProperty("settingsDelay", 200);
        toggle();
        QTRY_COMPARE_WITH_TIMEOUT(state(), phase, 500);
    }
}
void TestStateMachine::connectionLoss()
{
    QFETCH(QString, phase);
    enterPhase(phase);
    serial.disconnectPort();
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("disconnected"), 500);
    QVERIFY(!driver.timer.isActive());
    QTRY_VERIFY_WITH_TIMEOUT(!idleControl->isEnabled(), 500);
    // Reopening the port resets the controller; a busy one would defer queries.
    driver.reportedState.clear();
    connectTo("Idle", "idle");
    QTRY_VERIFY_WITH_TIMEOUT(idleControl->isEnabled(), 500);
}
void TestStateMachine::stateRows()
{
    QTest::addColumn<QByteArray>("report");
    QTest::addColumn<QString>("expected");
    QTest::newRow("Idle") << QByteArray("Idle") << QString("idle");
    QTest::newRow("Run") << QByteArray("Run") << QString("running");
    QTest::newRow("Alarm") << QByteArray("Alarm") << QString("alarm");
    QTest::newRow("Hold") << QByteArray("Hold:0") << QString("hold");
    QTest::newRow("Jog") << QByteArray("Jog") << QString("jog");
    QTest::newRow("Door") << QByteArray("Door:1") << QString("door");
    QTest::newRow("Check") << QByteArray("Check") << QString("check");
    QTest::newRow("Home") << QByteArray("Home") << QString("home");
    QTest::newRow("Sleep") << QByteArray("Sleep") << QString("sleep");
    QTest::newRow("Invalid") << QByteArray("Invalid") << QString("unknown");
}
void TestStateMachine::liveMachineStates_data()
{
    stateRows();
}
void TestStateMachine::liveMachineStates()
{
    QFETCH(QByteArray, report);
    QFETCH(QString, expected);
    connectTo("Idle", "idle");
    driver.report(report);
    QTRY_COMPARE_WITH_TIMEOUT(state(), expected, 500);
    QTRY_COMPARE_WITH_TIMEOUT(idleControl->isEnabled(), expected == "idle", 500);
    driver.report("Idle");
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("idle"), 500);
    QTRY_VERIFY_WITH_TIMEOUT(idleControl->isEnabled(), 500);
}
void TestStateMachine::initialMachineStates_data()
{
    stateRows();
}
void TestStateMachine::initialMachineStates()
{
    QFETCH(QByteArray, report);
    QFETCH(QString, expected);
    connectTo(report, expected);
    QTRY_COMPARE_WITH_TIMEOUT(idleControl->isEnabled(), expected == "idle", 500);
}
void TestStateMachine::holdKeepsPollingForExternalResume()
{
    connectTo("Run", "running");
    driver.report("Hold:0");
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("hold"), 500);
    QVERIFY(driver.timer.isActive());
    // A front-panel resume only changes the simulated machine; the next poll
    // must discover it without invoking the application's resume() action.
    driver.reportedState = "Idle";
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("idle"), 500);
    QVERIFY(driver.timer.isActive());
    QTRY_VERIFY_WITH_TIMEOUT(idleControl->isEnabled(), 500);
}
void TestStateMachine::freshStatusWithUnchangedState()
{
    // clear() invalidates the report but preserves the previous state enum.
    driver.report("Idle");
    driver.status.clear();
    driver.reportedState.clear();
    toggle();
    QTRY_COMPARE_WITH_TIMEOUT(driver.modalRequests, 1, 500);
    driver.modal.receive(true);
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("unknown"), 500);
    QTRY_VERIFY_WITH_TIMEOUT(!idleControl->isEnabled(), 500);
    driver.report("Idle"); // isValidChanged fires; grblStateChanged does not.
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("idle"), 500);
    QTRY_VERIFY_WITH_TIMEOUT(idleControl->isEnabled(), 500);
}
void TestStateMachine::invalidStatusDisablesIdleControls()
{
    connectTo("Idle", "idle");
    driver.timer.stop();
    // Only the machine state decides validity; a bad optional field is skipped.
    driver.status.parseRawData("<Bogus|MPos:0,0,0>\r\n");
    QVERIFY(!driver.status.isValid());
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("unknown"), 500);
    QTRY_VERIFY_WITH_TIMEOUT(!idleControl->isEnabled(), 500);
    driver.report("Idle");
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("idle"), 500);
    QTRY_VERIFY_WITH_TIMEOUT(idleControl->isEnabled(), 500);
}
void TestStateMachine::accessoriesSplitIdle()
{
    using Modal = QtGrbl::GrblGCodeState;
    connectTo("Idle", "idle");
    QQuickItem probeControl;
    StatePolicy::qmlAttachedProperties(&probeControl)->setAllowed("accessoriesOff");
    // Read during the handshake, all off: the probe controls are allowed.
    QTRY_VERIFY_WITH_TIMEOUT(probeControl.isEnabled(), 500);
    QCOMPARE(currentState(), QString("accessoriesOff"));
    QVERIFY(idleControl->isEnabled());
    // M3 from the console, then M8 after M5: each leaves accessoriesOff.
    driver.modal.setSpindle(Modal::SpindleOnCW);
    QTRY_COMPARE_WITH_TIMEOUT(currentState(), QString("accessoriesOn"), 500);
    QTRY_VERIFY_WITH_TIMEOUT(!probeControl.isEnabled(), 500);
    QVERIFY(idleControl->isEnabled()); // Still idle.
    driver.modal.setCoolant(Modal::CoolantFlood);
    driver.modal.setSpindle(Modal::SpindleStop);
    QTest::qWait(30);
    QCOMPARE(currentState(), QString("accessoriesOn"));
    driver.modal.setCoolant(Modal::CoolantOff);
    QTRY_COMPARE_WITH_TIMEOUT(currentState(), QString("accessoriesOff"), 500);
    QTRY_VERIFY_WITH_TIMEOUT(probeControl.isEnabled(), 500);
    // An unread modal state counts as on, until it is read again.
    driver.modal.receive(false);
    QTRY_COMPARE_WITH_TIMEOUT(currentState(), QString("accessoriesOn"), 500);
    driver.modal.receive(true);
    QTRY_COMPARE_WITH_TIMEOUT(currentState(), QString("accessoriesOff"), 500);
    // Re-entering idle picks the substate from the modal state.
    driver.modal.setSpindle(Modal::SpindleOnCCW);
    driver.report("Jog");
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("jog"), 500);
    driver.report("Idle");
    QTRY_COMPARE_WITH_TIMEOUT(currentState(), QString("accessoriesOn"), 500);
}
void TestStateMachine::jobEndingWithSpindleOnKeepsProbingDisabled_data()
{
    QTest::addColumn<bool>("spindleBeforeIdle");
    QTest::newRow("m3-before-idle") << true;
    QTest::newRow("m3-after-idle") << false;
}
void TestStateMachine::jobEndingWithSpindleOnKeepsProbingDisabled()
{
    using Modal = QtGrbl::GrblGCodeState;
    QFETCH(bool, spindleBeforeIdle);
    connectTo("Idle", "idle");
    QQuickItem probeControl;
    StatePolicy::qmlAttachedProperties(&probeControl)->setAllowed("accessoriesOff");
    QTRY_COMPARE_WITH_TIMEOUT(currentState(), QString("accessoriesOff"), 500);
    QTRY_VERIFY_WITH_TIMEOUT(probeControl.isEnabled(), 500);
    // A job that ends with M3 leaves the spindle on when the machine is idle again.
    driver.report("Run");
    QTRY_COMPARE_WITH_TIMEOUT(currentState(), QString("running"), 500);
    QTRY_VERIFY_WITH_TIMEOUT(!probeControl.isEnabled(), 500);
    if (spindleBeforeIdle) {
        driver.modal.setSpindle(Modal::SpindleOnCW);
        driver.report("Idle");
    } else {
        driver.report("Idle");
        QTRY_COMPARE_WITH_TIMEOUT(currentState(), QString("accessoriesOff"), 500);
        QTRY_VERIFY_WITH_TIMEOUT(probeControl.isEnabled(), 500);
        driver.modal.setSpindle(Modal::SpindleOnCW);
    }
    QTRY_COMPARE_WITH_TIMEOUT(currentState(), QString("accessoriesOn"), 500);
    QTRY_VERIFY_WITH_TIMEOUT(idleControl->isEnabled(), 500); // Idle again.
    QTRY_VERIFY_WITH_TIMEOUT(!probeControl.isEnabled(), 500);
    // The policy settles there: the probe controls stay disabled.
    QTest::qWait(30);
    QCOMPARE(currentState(), QString("accessoriesOn"));
    QVERIFY(!probeControl.isEnabled());
}
void TestStateMachine::initializationDeadline_data()
{
    QTest::addColumn<QString>("failure");
    QTest::newRow("missing-reply") << QString("missing");
    QTest::newRow("invalid-reply") << QString("invalid");
    QTest::newRow("open-no-result") << QString("opening");
}
void TestStateMachine::initializationDeadline()
{
    QFETCH(QString, failure);
    machine->setProperty("initializationTimeout", 150);
    serial.suppressOpenResult = failure == "opening";
    toggle();
    QTRY_COMPARE_WITH_TIMEOUT(state(),
                              failure == "opening" ? QString("openPort")
                                                   : QString("readGCodeState"),
                              100);
    if (failure == "invalid")
        driver.modal.receive(false);
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("disconnected"), 500);
    QVERIFY(!serial.connected);
    QVERIFY(!driver.timer.isActive());
    QTRY_VERIFY_WITH_TIMEOUT(!idleControl->isEnabled(), 500);
    QVERIFY(!machine->property("connectionError").toString().isEmpty());
    driver.modal.receive(true); // A late response must not revive the timed-out session.
    QTest::qWait(20);
    QCOMPARE(state(), QString("disconnected"));
    machine->setProperty("initializationTimeout", 1500);
    serial.suppressOpenResult = false;
    connectTo("Idle", "idle");
    QVERIFY(machine->property("connectionError").toString().isEmpty());
}
void TestStateMachine::cancelInitialization_data()
{
    QTest::addColumn<QString>("phase");
    for (const auto *phase :
         { "openPort", "portReady", "readStatus", "readSettings", "readGCodeState" })
        QTest::newRow(phase) << QString::fromLatin1(phase);
}
void TestStateMachine::cancelInitialization()
{
    QFETCH(QString, phase);
    if (phase == "openPort")
        serial.suppressOpenResult = true;
    enterPhase(phase);
    toggle();
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("disconnected"), 500);
    QVERIFY(!serial.connected);
    QTRY_VERIFY_WITH_TIMEOUT(!idleControl->isEnabled(), 500);
}
void TestStateMachine::failedOpenCanRetry()
{
    serial.openSucceeds = false;
    toggle();
    QTRY_VERIFY_WITH_TIMEOUT(serial.openCalls == 1, 500);
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("disconnected"), 500);
    serial.openSucceeds = true;
    connectTo("Idle", "idle");
}
void TestStateMachine::jogControlsStayEnabled()
{
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/JogControl/ButtonJog.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.createWithInitialProperties({
        { "width", 600 }
    }));
    auto *item = qobject_cast<QQuickItem *>(object.get());
    QVERIFY(item);
    connectTo("Idle", "idle");
    QVERIFY(item->isEnabled());
    QSignalSpy enabledChanges(item, &QQuickItem::enabledChanged);
    driver.report("Jog");
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("jog"), 500);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    QVERIFY(item->isEnabled());
    // Briefly disabling the panel cancels pressed buttons, even if it is
    // immediately enabled again after entering Jog.
    QCOMPARE(enabledChanges.size(), 0);
    QTRY_VERIFY_WITH_TIMEOUT(!idleControl->isEnabled(), 500);
    driver.report("Hold:0");
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("hold"), 500);
    QTRY_VERIFY_WITH_TIMEOUT(!item->isEnabled(), 500);
}
void TestStateMachine::suspendedControllerDefersQueries_data()
{
    // Without a reset on port open, GRBL may already be busy. In Hold, Door and
    // Sleep its main loop is suspended and never answers $$ or $G; Run rejects
    // $$ (error:8) and homing blocks line processing until it finishes.
    QTest::addColumn<QByteArray>("report");
    QTest::addColumn<QString>("expected");
    QTest::addColumn<QByteArray>("next");
    QTest::addColumn<QString>("nextState");
    QTest::newRow("Hold") << QByteArray("Hold:0") << QString("hold") << QByteArray("Idle")
                          << QString("idle");
    QTest::newRow("Door") << QByteArray("Door:0") << QString("door") << QByteArray("Idle")
                          << QString("idle");
    QTest::newRow("Sleep") << QByteArray("Sleep") << QString("sleep") << QByteArray("Alarm")
                           << QString("alarm");
    QTest::newRow("Run") << QByteArray("Run") << QString("running") << QByteArray("Idle")
                         << QString("idle");
    QTest::newRow("Home") << QByteArray("Home") << QString("home") << QByteArray("Alarm")
                          << QString("alarm");
}
void TestStateMachine::suspendedControllerDefersQueries()
{
    QFETCH(QByteArray, report);
    QFETCH(QString, expected);
    QFETCH(QByteArray, next);
    QFETCH(QString, nextState);
    machine->setProperty("statusDelay", 500);
    driver.reportedState = report;
    toggle();
    QTRY_COMPARE_WITH_TIMEOUT(state(), expected, 1000);
    QCOMPARE(driver.settingsRequests, 0);
    QCOMPARE(driver.modalRequests, 0);
    QVERIFY(driver.timer.isActive());
    // Controls for the suspended state are reachable; queries wait until GRBL
    // can answer them.
    QTest::qWait(50);
    QCOMPARE(state(), expected);
    driver.reportedState = next;
    QTRY_COMPARE_WITH_TIMEOUT(state(), nextState, 500);
    QTRY_COMPARE_WITH_TIMEOUT(driver.settingsRequests, 1, 500);
    QCOMPARE(driver.modalRequests, 1);
    driver.reportedState = report;
    QTRY_COMPARE_WITH_TIMEOUT(state(), expected, 500);
    driver.reportedState = next;
    QTRY_COMPARE_WITH_TIMEOUT(state(), nextState, 500);
    QCOMPARE(driver.settingsRequests, 1);
    QCOMPARE(driver.modalRequests, 1);
}
void TestStateMachine::queryableControllerReadsDuringConnect_data()
{
    QTest::addColumn<QByteArray>("report");
    QTest::addColumn<QString>("expected");
    QTest::newRow("Idle") << QByteArray("Idle") << QString("idle");
    QTest::newRow("Alarm") << QByteArray("Alarm") << QString("alarm");
    QTest::newRow("Jog") << QByteArray("Jog") << QString("jog");
    QTest::newRow("Check") << QByteArray("Check") << QString("check");
}
void TestStateMachine::queryableControllerReadsDuringConnect()
{
    QFETCH(QByteArray, report);
    QFETCH(QString, expected);
    machine->setProperty("statusDelay", 500);
    driver.reportedState = report;
    toggle();
    QTRY_COMPARE_WITH_TIMEOUT(driver.modalRequests, 1, 400); // well before statusDelay
    QCOMPARE(driver.settingsRequests, 1);
    QCOMPARE(state(), QString("readGCodeState"));
    driver.modal.receive(true);
    QTRY_COMPARE_WITH_TIMEOUT(state(), expected, 500);
}
void TestStateMachine::mainWindowPolicies_data()
{
    QTest::addColumn<QString>("objectName");
    QTest::addColumn<QStringList>("states");
    QTest::addColumn<bool>("enabled");
    // A soft reset is the only way out of Sleep and the only abort for homing.
    for (const auto *s :
         { "idle", "running", "hold", "jog", "alarm", "door", "check", "home", "sleep", "unknown" })
        QTest::newRow(qPrintable(QString("reset-") + s))
            << QString("resetButton") << QStringList{ "connected", s } << true;
    QTest::newRow("reset-connecting")
        << QString("resetButton") << QStringList{ "connecting" } << false;
    QTest::newRow("reset-disconnected") << QString("resetButton") << QStringList{ } << false;
    // Door:0 waits for cycle start.
    QTest::newRow("resume-door") << QString("resumeButton") << QStringList{ "connected", "door" }
                                 << true;
    QTest::newRow("resume-hold") << QString("resumeButton") << QStringList{ "connected", "hold" }
                                 << true;
    QTest::newRow("resume-sleep") << QString("resumeButton") << QStringList{ "connected", "sleep" }
                                  << false;
    // $C entered from the console must be reversible from the console.
    QTest::newRow("console-check")
        << QString("consoleInput") << QStringList{ "connected", "check" } << true;
    QTest::newRow("console-idle") << QString("consoleInput") << QStringList{ "connected", "idle" }
                                  << true;
    QTest::newRow("console-running")
        << QString("consoleInput") << QStringList{ "connected", "running" } << false;
    // Hold acts while GRBL runs, jogs or idles (it then blocks streaming);
    // it does nothing during the handshake, homing, door, sleep or check. An
    // unparsed report keeps it, as a safety control.
    for (const auto *st : { "idle", "running", "jog", "unknown" })
        QTest::newRow(qPrintable(QString("hold-") + st))
            << QString("holdButton") << QStringList{ "connected", st } << true;
    for (const auto *st : { "hold", "alarm", "door", "sleep", "check", "home" })
        QTest::newRow(qPrintable(QString("hold-") + st))
            << QString("holdButton") << QStringList{ "connected", st } << false;
    for (const auto *phase : { "openPort", "readSettings", "readGCodeState" })
        QTest::newRow(qPrintable(QString("hold-connecting-") + phase))
            << QString("holdButton") << QStringList{ "connecting", phase } << false;
    QTest::newRow("hold-disconnecting")
        << QString("holdButton") << QStringList{ "disconnecting" } << false;
    QTest::newRow("hold-disconnected") << QString("holdButton") << QStringList{ } << false;
    QTest::newRow("reset-alarm-alarm")
        << QString("resetAlarmButton") << QStringList{ "connected", "alarm" } << true;
    QTest::newRow("reset-alarm-idle")
        << QString("resetAlarmButton") << QStringList{ "connected", "idle" } << false;
    // Find Z 0 moves the machine and probes: only when idle with the spindle
    // and coolant off (idle's substates).
    QTest::newRow("find-zero-idle") << QString("findZeroButton")
                                    << QStringList{ "connected", "idle", "accessoriesOff" } << true;
    QTest::newRow("find-zero-spindle-on")
        << QString("findZeroButton") << QStringList{ "connected", "idle", "accessoriesOn" }
        << false;
    // The probe dialog's buttons also need a connected port: test the policy
    // on their wrappers.
    for (const auto *policy : { "probeGridPolicy", "probeFindZeroPolicy" }) {
        QTest::addRow("%s-accessories-off", policy)
            << QString(policy) << QStringList{ "connected", "idle", "accessoriesOff" } << true;
        QTest::addRow("%s-accessories-on", policy)
            << QString(policy) << QStringList{ "connected", "idle", "accessoriesOn" } << false;
        QTest::addRow("%s-running", policy)
            << QString(policy) << QStringList{ "connected", "running" } << false;
    }
    for (const auto *st :
         { "running", "hold", "jog", "alarm", "door", "check", "home", "sleep", "unknown" })
        QTest::newRow(qPrintable(QString("find-zero-") + st))
            << QString("findZeroButton") << QStringList{ "connected", st } << false;
    QTest::newRow("find-zero-connecting")
        << QString("findZeroButton") << QStringList{ "connecting" } << false;
    // A file is chosen only while idle (the button also waits for
    // GrblEngine.busy: test the policy on its wrapper).
    QTest::newRow("select-file-idle")
        << QString("selectFilePolicy") << QStringList{ "connected", "idle" } << true;
    for (const auto *st : { "running", "hold", "jog", "alarm", "check" })
        QTest::newRow(qPrintable(QString("select-file-") + st))
            << QString("selectFilePolicy") << QStringList{ "connected", st } << false;
}
void TestStateMachine::mainWindowPolicies()
{
    QFETCH(QString, objectName);
    QFETCH(QStringList, states);
    QFETCH(bool, enabled);
    // Stop the fixture's machine; Main owns another lifecycle machine, which
    // enters disconnected. Leave that name so only the listed states apply.
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> window(component.create());
    QVERIFY2(window, qPrintable(component.errorString()));
    auto *item = window->findChild<QQuickItem *>(objectName);
    QVERIFY2(item, qPrintable(objectName));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    StatePolicyCollection::instance()->exitState("disconnected");
    for (const auto &s : states)
        StatePolicyCollection::instance()->enterState(s);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    QCOMPARE(item->isEnabled(), enabled);
    for (const auto &s : states)
        StatePolicyCollection::instance()->exitState(s);
    window.reset();
    // Main emits unrelated pre-existing warnings (test-missing icons, layout
    // binding loops); this test checks policies only.
    warnings->clear();
}
// The console reclaims focus so typing reaches it after a button click, but
// it must leave focus with another text field (jog targets, dialogs).
void TestStateMachine::consoleDoesNotStealFocus()
{
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY2(window, qPrintable(component.errorString()));
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    const QStringList states{ "connected", "idle" };
    StatePolicyCollection::instance()->exitState("disconnected");
    for (const auto &s : states)
        StatePolicyCollection::instance()->enterState(s);
    const auto leave = qScopeGuard([&] {
        for (const auto &s : states)
            StatePolicyCollection::instance()->exitState(s);
    });
    window->showNormal();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    auto *console = window->findChild<QQuickItem *>("consoleInput");
    QVERIFY(console);
    console->forceActiveFocus();
    QTRY_VERIFY(console->hasActiveFocus());
    QQuickItem *field = nullptr;
    QQuickItem *button = nullptr;
    for (auto *item : window->findChildren<QQuickItem *>()) {
        if (!field && item->inherits("QQuickTextField") && item != console && item->isVisible()
            && item->isEnabled())
            field = item;
        if (!button && item->inherits("QQuickAbstractButton") && item->isVisible()
            && item->isEnabled())
            button = item;
    }
    QVERIFY(field);
    QVERIFY(button);
    field->forceActiveFocus();
    QTest::qWait(50);
    QVERIFY2(field->hasActiveFocus(), "the console took focus from a text field");
    QVERIFY(!console->hasActiveFocus());
    // A control that edits no text gives focus back to the console.
    button->forceActiveFocus();
    QTRY_VERIFY(console->hasActiveFocus());
}
// The console takes focus back after a button click, not during it: a button
// that loses focus while pressed cancels the press, and never emits clicked.
void TestStateMachine::buttonPressSurvivesConsoleFocus()
{
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY2(window, qPrintable(component.errorString()));
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    const QStringList states{ "connected", "alarm" };
    StatePolicyCollection::instance()->exitState("disconnected");
    for (const auto &s : states)
        StatePolicyCollection::instance()->enterState(s);
    const auto leave = qScopeGuard([&] {
        for (const auto &s : states)
            StatePolicyCollection::instance()->exitState(s);
    });
    window->showNormal();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    auto *console = window->findChild<QQuickItem *>("consoleInput");
    auto *button = window->findChild<QQuickItem *>("homeButton");
    QVERIFY(console);
    QVERIFY(button);
    QVERIFY(button->isEnabled());
    console->forceActiveFocus();
    QTRY_VERIFY(console->hasActiveFocus());
    QSignalSpy clicked(button, SIGNAL(clicked()));
    const QPoint centre =
            button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint();
    for (int i = 1; i <= 2; ++i) {
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, centre);
        QTest::qWait(50); // A real click: the event loop runs while the button is down.
        QVERIFY2(button->property("pressed").toBool(), "the press was cancelled");
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, centre);
        QCOMPARE(clicked.count(), i);
        QTRY_VERIFY(console->hasActiveFocus());
    }
}
// The console is disabled while jogging. A jog button released then still
// has focus: once Idle enables the console, it must take focus back, or the
// next Space typed for the console presses the jog button again.
void TestStateMachine::consoleRegainsFocusAfterJog()
{
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY2(window, qPrintable(component.errorString()));
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    auto *policies = StatePolicyCollection::instance();
    policies->exitState("disconnected");
    policies->enterState("connected");
    policies->enterState("idle");
    QString current = "idle";
    const auto leave = qScopeGuard([&] {
        policies->exitState(current);
        policies->exitState("connected");
    });
    window->showNormal();
    window->resize(1280, 800);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QTRY_COMPARE(window->height(), 800);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    auto *console = window->findChild<QQuickItem *>("consoleInput");
    QVERIFY(console);
    QQuickItem *jogButton = nullptr;
    for (auto *item : window->findChildren<QQuickItem *>())
        if (item->inherits("QQuickAbstractButton") && item->isVisible() && item->isEnabled()
            && QQmlProperty(item, "icon.source").read().toString().contains("jog-up"))
            jogButton = item;
    QVERIFY(jogButton);
    console->forceActiveFocus();
    QTRY_VERIFY(console->hasActiveFocus());
    const QPoint centre =
            jogButton->mapToScene(QPointF(jogButton->width() / 2, jogButton->height() / 2))
                    .toPoint();
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, centre);
    QTest::qWait(50);
    QVERIFY(jogButton->property("pressed").toBool());
    // GRBL reports Jog: the console is disabled.
    policies->exitState("idle");
    policies->enterState("jog");
    current = "jog";
    QTest::qWait(50);
    QVERIFY(!console->isEnabled());
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, centre);
    QTest::qWait(50); // Still Jog while it decelerates.
    policies->exitState("jog");
    policies->enterState("idle");
    current = "idle";
    QTRY_VERIFY(console->isEnabled());
    QTRY_VERIFY2(console->hasActiveFocus(),
                 qPrintable(QString("focus stays on %1").arg(
                         window->activeFocusItem() ? window->activeFocusItem()->metaObject()->className()
                                                   : "nothing")));
}
// An open dialog keeps the keyboard: a modal popup (alarm/error) must not
// hand Enter to the console behind it, and a non-modal dialog must keep focus
// so Escape closes it.
void TestStateMachine::consoleStaysBehindDialogs()
{
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY2(window, qPrintable(component.errorString()));
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    const QStringList states{ "connected", "idle" };
    StatePolicyCollection::instance()->exitState("disconnected");
    for (const auto &s : states)
        StatePolicyCollection::instance()->enterState(s);
    const auto leave = qScopeGuard([&] {
        for (const auto &s : states)
            StatePolicyCollection::instance()->exitState(s);
    });
    window->showNormal();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    auto *console = window->findChild<QQuickItem *>("consoleInput");
    auto *popup = window->findChild<QObject *>("messagePopup");
    auto *settings = window->findChild<QObject *>("settingsDialog");
    QVERIFY(console && popup && settings);
    console->forceActiveFocus();
    QTRY_VERIFY(console->hasActiveFocus());

    QVERIFY(QMetaObject::invokeMethod(popup, "show", Q_ARG(QVariant, QString("error"))));
    QTRY_VERIFY(popup->property("opened").toBool());
    QTest::qWait(100);
    const bool consoleBehindModal = console->hasActiveFocus();
    QVERIFY(QMetaObject::invokeMethod(popup, "show", Q_ARG(QVariant, QString())));
    QTRY_VERIFY(!popup->property("visible").toBool());

    QVERIFY(QMetaObject::invokeMethod(settings, "open"));
    QTRY_VERIFY(settings->property("opened").toBool());
    QTest::qWait(100);
    const bool consoleBehindSettings = console->hasActiveFocus();
    QTest::keyClick(window, Qt::Key_Escape);
    QTest::qWait(100);
    const bool escapeClosed = !settings->property("visible").toBool();
    if (!escapeClosed)
        QMetaObject::invokeMethod(settings, "close");
    QVERIFY2(!consoleBehindModal && !consoleBehindSettings && escapeClosed,
             qPrintable(QString("console focused behind the modal popup: %1, behind settings: "
                                "%2; Escape closed settings: %3")
                                .arg(consoleBehindModal)
                                .arg(consoleBehindSettings)
                                .arg(escapeClosed)));
    // Closed, the dialog gives the keyboard back to the console.
    QTRY_VERIFY(console->hasActiveFocus());

    auto *toolkit = window->findChild<QObject *>("toolkitDialog");
    QVERIFY(toolkit);
    QVERIFY(QMetaObject::invokeMethod(toolkit, "open"));
    QTRY_VERIFY(toolkit->property("opened").toBool());
    QTest::qWait(100);
    QVERIFY(!console->hasActiveFocus());
    QTest::keyClick(window, Qt::Key_Escape);
    QTRY_VERIFY(!toolkit->property("visible").toBool());
    QTRY_VERIFY(console->hasActiveFocus());
}
// GRBL refuses $0 (step pulse) below 3 µs and the model drops such an edit:
// the field must show it as unacceptable, not take it silently.
void TestStateMachine::stepPulseFieldRefusesBelowThree()
{
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY2(window, qPrintable(component.errorString()));
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    window->showNormal();
    window->resize(1280, 800);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto *model = QtGrbl::GrblEngine::instance()->settings();
    model->parseItemData("$0=10");
    model->parseItemData("$1=25");
    const auto forget = qScopeGuard([model] { model->clear(); });
    auto *settings = window->findChild<QObject *>("settingsDialog");
    QVERIFY(settings);
    QVERIFY(QMetaObject::invokeMethod(settings, "open"));
    QTRY_VERIFY(settings->property("opened").toBool());
    const auto close = qScopeGuard([&] { QMetaObject::invokeMethod(settings, "close"); });
    QObject *stepPulse = nullptr;
    QObject *other = nullptr;
    // Delegates are in the dialog's visual tree, not its QObject tree.
    std::function<void(QQuickItem *, QList<QQuickItem *> &)> collect =
            [&collect](QQuickItem *item, QList<QQuickItem *> &items) {
                items.append(item);
                for (auto *child : item->childItems())
                    collect(child, items);
            };
    QTRY_VERIFY([&] {
        QList<QQuickItem *> items;
        collect(settings->property("contentItem").value<QQuickItem *>(), items);
        for (auto *item : items) {
            if (!item->property("minimum").isValid())
                continue;
            if (item->property("name").toString().contains("Step pulse"))
                stepPulse = item;
            else
                other = item;
        }
        return stepPulse && other;
    }());
    QCOMPARE(stepPulse->property("validator").value<QObject *>()->property("bottom").toInt(), 3);
    QCOMPARE(other->property("validator").value<QObject *>()->property("bottom").toInt(), 0);
}
// U30 (fifth review). Progress, the last error and Cancel live in the right
// toolbar's operation panel: collapsing the toolbar while an error or active
// operation exists must not hide them off-screen, or a held job has no visible
// Cancel.
void TestStateMachine::cancelReachableWithRightPanelCollapsed()
{
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY2(window, qPrintable(component.errorString()));
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    window->showNormal();
    window->resize(1280, 800);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto *engine = QtGrbl::GrblEngine::instance();
    // No job selected and no error afterwards.
    const auto clearError = qScopeGuard([engine] { engine->setFilePath({ }); });
    engine->setFilePath(QUrl::fromLocalFile(dir.filePath("missing.nc")).toString());
    QVERIFY(!engine->error().isEmpty());
    auto *tab = window->findChild<QQuickItem *>("rightPanelTab");
    auto *side = window->findChild<QQuickItem *>("rightPanel");
    QVERIFY(tab && side);
    QVERIFY(QMetaObject::invokeMethod(tab, "clicked"));
    QTRY_VERIFY(side->property("collapsed").toBool());
    auto *cancel = window->findChild<QQuickItem *>("cancelOperationButton");
    auto *panel = window->findChild<QQuickItem *>("operationPanel");
    QVERIFY2(cancel && cancel->isVisible() && panel && panel->isVisible(),
             "the operation panel is hidden with the right toolbar");
    const QRectF panelBox = panel->mapRectToScene(panel->boundingRect());
    QVERIFY2(panelBox.width() > 0 && panelBox.height() > 0 && panelBox.left() >= 0
                     && panelBox.right() <= window->width() && panelBox.top() >= 0
                     && panelBox.bottom() <= window->height(),
             "the operation panel is outside the window when the right toolbar is collapsed");
}
// Find Z 0 sits in the left toolbar's Work zero section and in the probe
// dialog; both start GrblEngine::findZero(), with the dialog's plate
// thickness, probe distance and feed.
void TestStateMachine::findZeroControls()
{
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY2(window, qPrintable(component.errorString()));
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    window->showNormal();
    window->resize(1280, 800);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto *engine = QtGrbl::GrblEngine::instance();
    auto *probe = engine->probe();
    const auto restore = qScopeGuard([probe] {
        probe->setSafeZ(5);
        probe->setPlateThickness(0);
        probe->setZeroDistance(10);
        probe->setFeedRate(100);
    });
    // No job selected and no error afterwards.
    const auto clearError = qScopeGuard([engine] { engine->setFilePath({ }); });

    auto *section = window->findChild<QQuickItem *>("workZeroSection");
    auto *toolbarButton = window->findChild<QQuickItem *>("findZeroButton");
    QVERIFY(section && toolbarButton);
    QVERIFY(section->isAncestorOf(toolbarButton));
    QVERIFY(toolbarButton->property("text").toString().contains("Z 0"));
    const auto tooltip = [toolbarButton] {
        return QQmlProperty(toolbarButton, "ToolTip.text", qmlContext(toolbarButton))
            .read()
            .toString();
    };
    QVERIFY2(tooltip().contains("10 mm"), qPrintable(tooltip()));
    // Wired to the engine: with no controller it reports why it cannot run.
    QVERIFY(QMetaObject::invokeMethod(toolbarButton, "clicked"));
    QVERIFY2(engine->error().contains("Connect"), qPrintable(engine->error()));
    QVERIFY(!engine->busy());

    auto *dialog = window->findChild<QObject *>("probeDialog");
    QVERIFY(dialog);
    // Idle: modal, so a press outside closes it without clicking what lies
    // under it. Busy, it lets presses through to Hold/Reset (modal follows
    // GrblEngine.busy).
    QVERIFY(!engine->busy());
    QVERIFY(dialog->property("modal").toBool());
    // The 3D preview exists only while the dialog is shown.
    QVERIFY(!dialog->findChild<QQuickItem *>("probeView"));
    QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
    QTRY_VERIFY(dialog->property("opened").toBool());
    QTRY_VERIFY(dialog->findChild<QQuickItem *>("probeView"));
    const auto close = qScopeGuard([&] { QMetaObject::invokeMethod(dialog, "close"); });
    std::function<QQuickItem *(QQuickItem *, const QString &)> find =
        [&find](QQuickItem *item, const QString &name) -> QQuickItem * {
        if (item->objectName() == name)
            return item;
        for (auto *child : item->childItems())
            if (auto *found = find(child, name))
                return found;
        return nullptr;
    };
    auto *content = dialog->property("contentItem").value<QQuickItem *>();
    QVERIFY(content);
    // Close works in every state: probing goes on in the background.
    auto *closeButton = find(content, "probeCloseButton");
    QVERIFY(closeButton && closeButton->isEnabled());
    auto *dialogButton = find(content, "probeFindZeroButton");
    auto *clearance = find(content, "probeClearance");
    auto *plate = find(content, "zeroPlateThickness");
    auto *distance = find(content, "zeroDistance");
    QVERIFY(dialogButton && clearance && plate && distance);
    // Probe grid waits for Find Z 0, and the dialog says so.
    auto *zeroState = find(content, "probeZeroState");
    auto *gridButton = find(content, "probeGridButton");
    QVERIFY(zeroState && gridButton);
    QVERIFY(!probe->zeroFound());
    QVERIFY2(zeroState->property("text").toString().contains("Run Find Z 0"),
             qPrintable(zeroState->property("text").toString()));
    QVERIFY(!gridButton->isEnabled());
    probe->setZeroReference({ 54, 0, QPointF() });
    QTRY_VERIFY(zeroState->property("text").toString().contains("Z zero found"));
    QVERIFY(!gridButton->isEnabled()); // Still not connected.
    probe->forgetZero();
    QTRY_VERIFY(zeroState->property("text").toString().contains("Run Find Z 0"));
    QCOMPARE(plate->property("text").toString(), QString("0"));
    QCOMPARE(distance->property("text").toString(), QString("10"));
    QVERIFY(!dialogButton->isEnabled()); // Not connected.
    QVERIFY(dialog->property("zeroFieldsValid").toBool());
    plate->setProperty("text", "-1");
    QVERIFY(!dialog->property("zeroFieldsValid").toBool());
    plate->setProperty("text", "1,5"); // Not a C number.
    QVERIFY(!dialog->property("zeroFieldsValid").toBool());
    plate->setProperty("text", "1.5");
    clearance->setProperty("text", "1.5"); // Not above plate thickness.
    QVERIFY(!dialog->property("zeroFieldsValid").toBool());
    clearance->setProperty("text", "6.5");
    distance->setProperty("text", "0");
    QVERIFY(!dialog->property("zeroFieldsValid").toBool());
    distance->setProperty("text", "");
    QVERIFY(!dialog->property("zeroFieldsValid").toBool());
    distance->setProperty("text", "4");
    QVERIFY(dialog->property("zeroFieldsValid").toBool());
    // A click hands the values to the controller, then asks the engine.
    QVERIFY(QMetaObject::invokeMethod(dialogButton, "clicked"));
    QCOMPARE(probe->safeZ(), 6.5);
    QCOMPARE(probe->plateThickness(), 1.5);
    QCOMPARE(probe->zeroDistance(), 4.0);
    QVERIFY2(engine->error().contains("Connect"), qPrintable(engine->error()));
    QVERIFY2(tooltip().contains("4 mm"), qPrintable(tooltip()));

    // Typed values are kept when the dialog closes: the toolbar button uses
    // them, never the ones from before (a stale plate thickness would put
    // work Z 0 that far below the surface).
    auto *feed = find(content, "probeFeed");
    QVERIFY(feed);
    const auto type = [window](QQuickItem *field, const QByteArray &text) {
        field->forceActiveFocus();
        QVERIFY(field->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(field, "selectAll"));
        for (const char c : text)
            QTest::keyClick(window, c);
    };
    type(clearance, "25");
    type(plate, "19.5");
    type(distance, "7");
    type(feed, "20");
    QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
    QTRY_VERIFY(!dialog->property("visible").toBool());
    QTRY_VERIFY(!dialog->findChild<QQuickItem *>("probeView"));
    QCOMPARE(probe->safeZ(), 25.0);
    QCOMPARE(probe->plateThickness(), 19.5);
    QCOMPARE(probe->zeroDistance(), 7.0);
    QCOMPARE(probe->feedRate(), 20.0);
    QVERIFY2(tooltip().contains("7 mm") && tooltip().contains("19.5"), qPrintable(tooltip()));
    // Out of range: the controller keeps its value and the field shows it.
    QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
    QTRY_VERIFY(dialog->property("opened").toBool());
    type(distance, "5000");
    plate->forceActiveFocus();
    QCOMPARE(probe->zeroDistance(), 7.0);
    QCOMPARE(distance->property("text").toString(), QString("7"));
}
void TestStateMachine::bottomMargin()
{
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY2(window, qPrintable(component.errorString()));
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    window->showNormal();
    QCoreApplication::processEvents();
    // Whatever the height, on or off the grid, the lowest items end at least
    // one grid cell above the window's bottom edge.
    for (int height : { 800, 807, 815, 600 }) {
        window->setHeight(height);
        QTRY_COMPARE(window->height(), height);
        QCoreApplication::processEvents();
        for (const char *name : { "leftPanelContent", "rightPanelContent", "consoleInput" }) {
            auto *item = window->findChild<QQuickItem *>(name);
            QVERIFY2(item, name);
            const qreal bottom = item->mapToScene(QPointF(0, item->height())).y();
            QVERIFY2(height - bottom >= 16,
                     qPrintable(QString("%1 at height %2: gap %3")
                                    .arg(name)
                                    .arg(height)
                                    .arg(height - bottom)));
        }
    }
}
// The operation panel (last error, job progress, Cancel) sits at the bottom of
// the right toolbar, one empty cell above the window's bottom edge, below the
// content. It always shows; without an error or a running operation
// its note and its text are dashes, and Cancel is disabled.
void TestStateMachine::operationPanelNamesActivity()
{
    // The panel follows GrblEngine.activity; here it is set directly, as no
    // controller runs an operation in this test.
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/OperationView.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    const QString longName = "contour_finishing_pass_with_a_very_long_name_v12_final.nc";
    std::unique_ptr<QObject> object(component.createWithInitialProperties(
            { { "width", 320 },
              { "activity", int(QtGrbl::GrblActivity::Job) },
              { "jobPath", "/home/user/cnc/jobs/" + longName } }));
    auto *panel = qobject_cast<QQuickItem *>(object.get());
    QVERIFY2(panel, qPrintable(component.errorString()));
    auto *message = panel->findChild<QQuickItem *>("operationMessage");
    QVERIFY(message);
    const auto text = [message] { return message->property("text").toString(); };

    // The file name, not the path: one line, elided in the middle, still
    // filling the line (a wrapping label would show "Running" alone).
    QCOMPARE(text(), "Running " + longName);
    QCOMPARE(panel->property("note").toString(), QString("00:00:00"));
    QVERIFY(message->property("truncated").toBool());
    QCOMPARE(message->property("lineCount").toInt(), 1);
    QVERIFY2(message->property("paintedWidth").toDouble() > 0.8 * message->width(),
             qPrintable(QString::number(message->property("paintedWidth").toDouble())));
    panel->setProperty("jobPath", "/home/user/job.nc");
    QCOMPARE(text(), QString("Running job.nc"));
    QVERIFY(!message->property("truncated").toBool());

    panel->setProperty("activity", int(QtGrbl::GrblActivity::ProbeGrid));
    QCOMPARE(text(), QString("Probing the height map grid"));
    panel->setProperty("activity", int(QtGrbl::GrblActivity::FindZero));
    QCOMPARE(text(), QString("Finding Z 0"));
    panel->setProperty("activity", int(QtGrbl::GrblActivity::None));
    QCOMPARE(text(), QString("-----"));

    // An error wraps, inside a long path too.
    panel->setProperty("connectionError", "Unable to read /home/user/cnc/jobs/" + longName
                                                  + "/and/a/deeper/folder/name.nc");
    QVERIFY(message->property("lineCount").toInt() > 1);
    QVERIFY(message->property("paintedWidth").toDouble() <= message->width() + 0.5);
}

void TestStateMachine::operationPanelDocksAtRightPanelBottom()
{
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY2(window, qPrintable(component.errorString()));
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    window->showNormal();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    window->resize(1280, 800);
    QTRY_COMPARE(window->height(), 800);
    QObject *stateMachine = nullptr;
    for (auto *o : window->findChildren<QObject *>())
        if (o->metaObject()->indexOfProperty("connectionError") >= 0)
            stateMachine = o;
    QVERIFY(stateMachine);
    auto *panel = window->findChild<QQuickItem *>("operationPanel");
    auto *rightPanel = window->findChild<QQuickItem *>("rightPanel");
    auto *content = window->findChild<QQuickItem *>("rightPanelContent");
    QVERIFY(panel);
    QVERIFY(rightPanel);
    QVERIFY(content);
    QVERIFY(rightPanel->isAncestorOf(panel));
    QTRY_COMPARE(rightPanel->height(), 800.0); // The resize has reached the layout.
    // Neither panel scrolls. The window is at least as tall as the left
    // panel's sections down to Jog and as the right one's with five rows of
    // work log; the log and the saved positions below Jog take any height
    // beyond.
    {
        auto *leftContent = window->findChild<QQuickItem *>("leftPanelContent");
        auto *log = window->findChild<QQuickItem *>("consoleOutput");
        QVERIFY(leftContent);
        QVERIFY(log);
        const auto columnHeight = [](QQuickItem *panel) {
            return panel->childItems().first()->height();
        };
        const int minimum = window->minimumHeight();
        QCOMPARE(minimum % 16, 0);
        window->resize(1280, minimum);
        QTRY_COMPARE(window->height(), minimum);
        QTRY_COMPARE(columnHeight(content), content->height());
        auto *jog = window->findChild<QQuickItem *>("jogSection");
        QVERIFY(jog);
        QTRY_VERIFY(jog->y() + jog->height() <= leftContent->height());
        const qreal shortLog = log->height();
        window->resize(1280, minimum + 160);
        QTRY_COMPARE(window->height(), minimum + 160);
        QTRY_COMPARE(log->height(), shortLog + 160);
        QCOMPARE(columnHeight(content), content->height());
        window->resize(1280, 800);
        QTRY_COMPARE(rightPanel->height(), 800.0);
    }
    auto *message = window->findChild<QQuickItem *>("operationMessage");
    QVERIFY(message);
    const QString placeholder("-----");
    QTRY_VERIFY(panel->isVisible());
    QCOMPARE(panel->property("note").toString(), placeholder);
    QCOMPARE(message->property("text").toString(), placeholder);
    auto *progress = window->findChild<QQuickItem *>("operationProgress");
    auto *cancel = window->findChild<QQuickItem *>("cancelOperationButton");
    QVERIFY(progress);
    QVERIFY(cancel);
    QVERIFY(panel->isAncestorOf(progress));
    QVERIFY(panel->isAncestorOf(cancel));
    // Both stay in place, so the panel keeps its height; nothing to cancel.
    QVERIFY(progress->isVisible());
    QVERIFY(cancel->isVisible());
    QVERIFY(!cancel->isEnabled());
    QCOMPARE(progress->property("value").toDouble(), 0.0);
    const qreal idleHeight = panel->height();
    stateMachine->setProperty("connectionError",
                              "Controller interrupted the operation: ALARM:5");
    QTRY_VERIFY(panel->isVisible());
    QCOMPARE(panel->property("title").toString(), QString("Operation"));
    QCOMPARE(panel->height(), idleHeight);
    const QRectF r = panel->mapRectToScene(QRectF(0, 0, panel->width(), panel->height()));
    // On the grid, ending one empty cell above the bottom edge.
    QCOMPARE(window->height() - r.bottom(), 16.0);
    QCOMPARE(int(r.top()) % 16, 0);
    // The content ends two cells above it, as between sections.
    const qreal contentBottom = content->mapToScene(QPointF(0, content->height())).y();
    QCOMPARE(r.top() - contentBottom, 32.0);
    QCOMPARE(panel->property("note").toString(), QString("CONNECTION"));
    QCOMPARE(message->property("text").toString(),
             QString("Controller interrupted the operation: ALARM:5"));
    // Not in the preview any more.
    auto *preview = window->findChild<QQuickItem *>("preview");
    QVERIFY(preview);
    QVERIFY(!preview->isAncestorOf(panel));
    for (auto *item : preview->findChildren<QQuickItem *>())
        QVERIFY2(!item->inherits("QQuickProgressBar") && !item->inherits("QQuickButton"),
                 "the preview holds operation controls");
    stateMachine->setProperty("connectionError", "");
    QTRY_COMPARE(message->property("text").toString(), placeholder);
    QVERIFY(panel->isVisible());
    QCOMPARE(panel->property("note").toString(), placeholder);
}
void TestStateMachine::workEnvelopeFrameMargins()
{
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY2(window, qPrintable(component.errorString()));
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    window->showNormal();
    window->resize(1280, 960);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto *frame = window->findChild<QQuickItem *>("workEnvelope");
    auto *left = window->findChild<QQuickItem *>("leftPanel");
    auto *right = window->findChild<QQuickItem *>("rightPanel");
    auto *leftContent = window->findChild<QQuickItem *>("leftPanelContent");
    auto *rightContent = window->findChild<QQuickItem *>("rightPanelContent");
    QVERIFY(frame && left && right && leftContent && rightContent);
    const auto rect = [frame] { return frame->mapRectToScene(QRectF(0, 0, frame->width(), frame->height())); };
    // The panels keep one cell inside their inner edge: the frame meets that
    // edge, one cell from each panel's content.
    const qreal leftContentEnd = leftContent->mapToScene(QPointF(leftContent->width(), 0)).x()
            - 16; // The column inside it starts and ends one cell in.
    const qreal rightContentStart = rightContent->mapToScene(QPointF(16, 0)).x();
    QTRY_COMPARE(rect().left() - leftContentEnd, 16.0);
    QCOMPARE(rightContentStart - rect().right(), 16.0);
    QCOMPARE(rect().right(), right->x());
    // A collapsed panel leaves one cell to the window edge.
    left->setProperty("collapsed", true);
    right->setProperty("collapsed", true);
    QTRY_COMPARE(rect().left(), 16.0);
    QCOMPARE(rect().right(), right->x() - 16);
    left->setProperty("collapsed", false);
    right->setProperty("collapsed", false);
}

void TestStateMachine::framelessWindowControls()
{
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY2(window, qPrintable(component.errorString()));
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    QCoreApplication::processEvents();
    QVERIFY(window->flags() & Qt::FramelessWindowHint);
    for (const char *name : { "minimizeButton", "maximizeButton", "closeButton" }) {
        auto *button = window->findChild<QQuickItem *>(name);
        QVERIFY2(button, name);
        QVERIFY(button->isVisible());
        // Top-right corner: the buttons end on the window's last full grid cell.
        const QRectF r = button->mapRectToScene(QRectF(0, 0, button->width(), button->height()));
        QCOMPARE(r.top(), 0.0);
        QVERIFY2(r.right() <= window->width(), name);
        QVERIFY(r.left() > window->width() / 2);
    }
    auto *close = window->findChild<QQuickItem *>("closeButton");
    auto *minimize = window->findChild<QQuickItem *>("minimizeButton");
    auto *toolBar = window->findChild<QQuickItem *>("mainToolBar");
    QVERIFY(toolBar);
    // At any width, including the minimum, the controls end on the right
    // border and leave at least two grid cells after the main toolbar.
    // The offscreen screen is narrower than the minimum: test a normal window.
    window->showNormal();
    QCoreApplication::processEvents();
    for (int width :
         { window->minimumWidth(), window->minimumWidth() + 7, window->minimumWidth() + 300 }) {
        window->setWidth(width);
        QTRY_COMPARE(window->width(), width);
        QCoreApplication::processEvents();
        QCOMPARE(close->mapToScene(QPointF(close->width(), 0)).x(), qreal(width));
        const qreal toolBarRight = toolBar->mapToScene(QPointF(toolBar->width(), 0)).x();
        QVERIFY2(minimize->mapToScene(QPointF(0, 0)).x() - toolBarRight >= 32,
                 qPrintable(QString("width %1: gap %2")
                                .arg(width)
                                .arg(minimize->mapToScene(QPointF(0, 0)).x() - toolBarRight)));
    }
    // The window manager enforces the minimum; check that it leaves room for
    // the toolbar plus controls and a two-cell gap on each side.
    auto *controls = window->findChild<QQuickItem *>("windowControls");
    // And the toolkit dialog, which does not shrink, has to fit: whole grid cells.
    auto *toolkit = window->findChild<QObject *>("toolkitDialog");
    QVERIFY(toolkit);
    QCOMPARE(window->minimumWidth(),
             std::max(int(toolBar->width() + 2 * (controls->width() + 32)),
                      int(std::ceil(toolkit->property("width").toDouble() / 16)) * 16));
    QVERIFY(QMetaObject::invokeMethod(close, "clicked"));
    QTRY_VERIFY(!window->isVisible());
}
void TestStateMachine::themeSelection()
{
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> window(component.create());
    QVERIFY2(window, qPrintable(component.errorString()));
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    QCoreApplication::processEvents();
    auto *theme = qml->singletonInstance<QObject *>("BlueprintTheme", "Theme");
    QVERIFY(theme);
    const auto restore = qScopeGuard([theme] {
        QMetaObject::invokeMethod(theme, "setTheme", Q_ARG(QVariant, "blueprint"));
    });
    const QStringList names{ "blueprint", "dark", "light" };
    // Repeater delegates are only reachable through the visual item tree.
    const auto find = [&](const QString &objectName) -> QQuickItem * {
        QList<QQuickItem *> queue{ qobject_cast<QQuickWindow *>(window.get())->contentItem() };
        while (!queue.isEmpty()) {
            auto *item = queue.takeFirst();
            if (item->objectName() == objectName)
                return item;
            queue += item->childItems();
        }
        return nullptr;
    };
    QHash<QString, QColor> papers;
    for (const auto &name : names) {
        auto *button = find("theme_" + name);
        QVERIFY2(button, qPrintable(name));
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        QCOMPARE(theme->property("name").toString(), name);
        papers[name] = theme->property("paper").value<QColor>();
        // Exactly the chosen button is checked.
        for (const auto &other : names)
            QCOMPARE(find("theme_" + other)->property("checked").toBool(), other == name);
    }
    QCOMPARE(papers.size(), 3);
    QVERIFY(papers["blueprint"] != papers["dark"] && papers["dark"] != papers["light"]);
    // Unknown names are ignored.
    QVERIFY(QMetaObject::invokeMethod(theme, "setTheme", Q_ARG(QVariant, "sepia")));
    QCOMPARE(theme->property("name").toString(), QString("light"));
}
void TestStateMachine::languageSelection()
{
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> window(component.create());
    QVERIFY2(window, qPrintable(component.errorString()));
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    QCoreApplication::processEvents();
    auto *language = QtGrbl::GrblLanguage::instance();
    QCOMPARE(qml->singletonInstance<QtGrbl::GrblLanguage *>("QtGrbl", "GrblLanguage"), language);
    const auto restore = qScopeGuard([language] { language->setLanguage("en"); });
    const auto find = [&](const QString &objectName) -> QQuickItem * {
        QList<QQuickItem *> queue{ qobject_cast<QQuickWindow *>(window.get())->contentItem() };
        while (!queue.isEmpty()) {
            auto *item = queue.takeFirst();
            if (item->objectName() == objectName)
                return item;
            queue += item->childItems();
        }
        return nullptr;
    };
    // Text from C++ follows the language without a state change.
    auto *status = QtGrbl::GrblEngine::instance()->grblStatus();
    status->parseRawData("<Idle|MPos:0,0,0>");
    QSignalSpy stateChanges(status, &QtGrbl::GrblStatus::grblStateChanged);
    QSignalSpy stateTextChanges(status, &QtGrbl::GrblStatus::grblStateStringChanged);
    auto *themeSection = find("themeSection");
    QVERIFY(themeSection);

    struct Row
    {
        QString code;
        QString label;
        QString theme;
        QString idle;
    };
    const QList<Row> rows{
        { "de", "DE", "Design", "Bereit"   },
        { "ru", "РУ", "Тема",   "Ожидание" },
        { "en", "EN", "Theme",  "Idle"     }
    };
    for (const auto &row : rows) {
        auto *button = find("language_" + row.code);
        QVERIFY2(button, qPrintable(row.code));
        // Codes are written in their own language, whatever the current one.
        QCOMPARE(button->property("text").toString(), row.label);
        stateTextChanges.clear();
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        QCOMPARE(language->language(), row.code);
        for (const auto &other : rows)
            QCOMPARE(find("language_" + other.code)->property("checked").toBool(),
                     other.code == row.code);
        QCOMPARE(themeSection->property("title").toString(), row.theme);
        QCOMPARE(status->grblStateString(), row.idle);
        QCOMPARE(stateTextChanges.count(), 1);
        // The choice is kept with the theme.
        QSettings saved(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
                            + "/appearance.ini",
                        QSettings::IniFormat);
        QCOMPARE(saved.value("appearance/language").toString(), row.code);
    }
    QCOMPARE(stateChanges.count(), 0);
    // Unsupported codes are ignored.
    language->setLanguage("fr");
    QCOMPARE(language->language(), QString("en"));
}
void TestStateMachine::messagePopupIsShared()
{
    FakeCodes codes;
    QQuickWindow window;
    window.resize(800, 600);
    window.show();
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/GrblMessagePopup.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> popup(component.createWithInitialProperties({
        { "serial", QVariant::fromValue(&codes)               },
        { "parent", QVariant::fromValue(window.contentItem()) }
    }));
    QVERIFY2(popup, qPrintable(component.errorString()));
    const auto shown = [&] { return popup->property("shown").toString(); };
    const auto header = [&] { return popup->property("headerText").toString(); };
    const auto visible = [&] { return popup->property("visible").toBool(); };
    const auto click = [&] { QVERIFY(QMetaObject::invokeMethod(popup.get(), "clicked")); };

    codes.setAlarm(1);
    QCOMPARE(shown(), "alarm");
    QVERIFY(header().startsWith("Alarm(1)"));
    QTRY_VERIFY(visible());
    // A second condition replaces the content of the same popup.
    codes.setError(9);
    QCOMPARE(shown(), "error");
    QVERIFY(header().startsWith("Error(9)"));
    QVERIFY(visible());
    QCOMPARE(popup->property("buttonText").toString(), "Clear error");
    click();
    QCOMPARE(codes.errorClears, 1);
    QCOMPARE(codes.alarmClears, 0);
    // The error ends while the alarm stays: back to the alarm, still open.
    codes.setError(0);
    QCOMPARE(shown(), "alarm");
    QVERIFY(header().startsWith("Alarm(1)"));
    QVERIFY(visible());
    click();
    QCOMPARE(codes.alarmClears, 1);
    codes.setAlarm(0);
    QCOMPARE(shown(), "");
    QTRY_VERIFY(!visible());
    // An error alone opens and closes it the same way.
    codes.setError(20);
    QCOMPARE(shown(), "error");
    QTRY_VERIFY(visible());
    codes.setError(0);
    QTRY_VERIFY(!visible());
}
void TestStateMachine::sidePanelsCollapse_data()
{
    QTest::addColumn<QString>("panel");
    QTest::addColumn<QString>("hide");
    QTest::addColumn<QString>("show");
    // The glyph points the way a click moves the panel.
    QTest::newRow("left") << QString("leftPanel") << QString("<") << QString(">");
    QTest::newRow("right") << QString("rightPanel") << QString(">") << QString("<");
}
void TestStateMachine::sidePanelsCollapse()
{
    QFETCH(QString, panel);
    QFETCH(QString, hide);
    QFETCH(QString, show);
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> window(component.create());
    QVERIFY2(window, qPrintable(component.errorString()));
    // Main emits unrelated pre-existing warnings (layout binding loops).
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    QCoreApplication::processEvents(); // Main maximizes itself on completion.
    const qreal windowWidth = window->property("width").toReal();
    auto *side = window->findChild<QQuickItem *>(panel);
    auto *tab = window->findChild<QQuickItem *>(panel + "Tab");
    auto *preview = window->findChild<QQuickItem *>("preview");
    QVERIFY(side && tab && preview);
    const qreal openWidth = preview->width();
    QCOMPARE(tab->property("glyph").toString(), hide);
    QVERIFY(QMetaObject::invokeMethod(tab, "clicked"));
    QVERIFY(side->property("collapsed").toBool());
    QCOMPARE(side->width(), 0.0);
    QCOMPARE(tab->property("glyph").toString(), show);
    // The drawing takes the panel's width; the tab stays on screen at the edge.
    QCOMPARE(preview->width(), openWidth + 26 * 16);
    const QPointF tabPos = tab->mapToScene(QPointF(0, 0));
    QVERIFY2(tabPos.x() >= 0 && tabPos.x() + tab->width() <= windowWidth,
             qPrintable(QString("tab at %1 in a %2 px window").arg(tabPos.x()).arg(windowWidth)));
    QVERIFY(tab->isVisible());
    QVERIFY(QMetaObject::invokeMethod(tab, "clicked"));
    QVERIFY(!side->property("collapsed").toBool());
    QCOMPARE(preview->width(), openWidth);
}
void TestStateMachine::jobPanelAndViewer()
{
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY2(window, qPrintable(component.errorString()));
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    const QStringList states{ "connected", "idle" };
    StatePolicyCollection::instance()->exitState("disconnected");
    for (const auto &s : states)
        StatePolicyCollection::instance()->enterState(s);
    const auto leave = qScopeGuard([&] {
        for (const auto &s : states)
            StatePolicyCollection::instance()->exitState(s);
    });
    window->showNormal();
    window->resize(1280, 960);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    auto *engine = QtGrbl::GrblEngine::instance();
    const auto forget = qScopeGuard([engine] { engine->setFilePath({ }); });

    auto *select = window->findChild<QQuickItem *>("selectFileButton");
    auto *view = window->findChild<QQuickItem *>("viewFileButton");
    auto *warningsLabel = window->findChild<QQuickItem *>("jobWarnings");
    auto *statsPanel = window->findChild<QQuickItem *>("jobStatistics");
    auto *dialog = window->findChild<QObject *>("jobFileDialog");
    auto *console = window->findChild<QQuickItem *>("consoleInput");
    QVERIFY(select && view && warningsLabel && statsPanel && dialog && console);
    // No file: select, nothing to view or warn about.
    QVERIFY(select->isEnabled());
    QVERIFY(!view->isEnabled());
    QVERIFY(!warningsLabel->isVisible());
    const int baseMinimumHeight = window->minimumHeight();

    // Select file and the eye share a line, Start from is on the next one. Import PCB is in
    // the folded Tools between the Job panel and the work log.
    auto *section = window->findChild<QQuickItem *>("jobSection");
    auto *startFrom = window->findChild<QQuickItem *>("startFromLineButton");
    auto *tools = window->findChild<QQuickItem *>("toolsSection");
    auto *toggle = window->findChild<QQuickItem *>("toolsSectionToggle");
    auto *import = window->findChild<QQuickItem *>("importPcbButton");
    auto *log = window->findChild<QQuickItem *>("consoleSection");
    QVERIFY(section && startFrom && tools && toggle && import && log);
    const auto place = [section](QQuickItem *item) {
        return item->mapRectToItem(section, QRectF(0, 0, item->width(), item->height()));
    };
    QCOMPARE(place(select).top(), place(view).top());
    QCOMPARE(place(select).left(), 0);
    QCOMPARE(place(view).right(), section->width());
    QVERIFY(place(select).right() < place(view).left());
    QVERIFY(view->property("text").toString().isEmpty());
    QVERIFY(view->width() < 64);
    QVERIFY(QQmlProperty(view, "icon.source").read().toUrl().toString().endsWith("view-48.png"));
    // The tooltip names the eye, disabled too.
    const auto viewToolTip = [view](const QString &name) {
        return QQmlProperty(view, "ToolTip." + name, qmlContext(view)).read();
    };
    QCOMPARE(viewToolTip("text").toString(), QString("View file"));
    QVERIFY(!view->isEnabled());
    QTest::mouseMove(window, view->mapToScene(QPointF(view->width() / 2, view->height() / 2)).toPoint());
    QTRY_VERIFY(viewToolTip("visible").toBool());
    QTest::mouseMove(window, QPoint(window->width() / 2, window->height() / 2));
    QTRY_VERIFY(!viewToolTip("visible").toBool());
    QVERIFY(place(startFrom).top() >= place(select).bottom());
    QVERIFY(!section->isAncestorOf(import));
    QVERIFY(place(tools).top() >= section->height());
    QVERIFY(place(tools).bottom() <= place(log).top());
    if (!tools->property("collapsed").toBool())
        QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
    QVERIFY(tools->property("collapsed").toBool());
    QVERIFY(!import->isVisible());
    QCOMPARE(int(tools->height()) % 16, 0);
    const int foldedMinimum = window->minimumHeight();
    QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
    QTRY_VERIFY(import->isVisible());
    const auto fold = qScopeGuard([toggle] { QMetaObject::invokeMethod(toggle, "clicked"); });
    QTRY_VERIFY(place(import).bottom() <= place(log).top());
    // The log gives the room, not the window (one row more with this test's higher buttons).
    QTRY_COMPARE(window->findChild<QObject *>("consoleOutput")->property("minimumRows"), 2);
    QTRY_VERIFY2(window->minimumHeight() <= foldedMinimum + 16,
                 qPrintable(QString::number(window->minimumHeight())));
    auto *importDialog = window->findChild<QObject *>("pcbImportDialog");
    QVERIFY(importDialog);
    QVERIFY(QMetaObject::invokeMethod(import, "clicked"));
    QTRY_VERIFY(importDialog->property("opened").toBool());

    // The toolkit opens above it.
    auto *toolkitDialog = window->findChild<QObject *>("toolkitDialog");
    QVERIFY(toolkitDialog);
    QVERIFY(QMetaObject::invokeMethod(importDialog, "toolkitRequested"));
    QTRY_VERIFY(toolkitDialog->property("opened").toBool());
    QVERIFY(toolkitDialog->property("width").toInt() <= window->minimumWidth());
    QVERIFY(importDialog->property("opened").toBool());
    QVERIFY(QMetaObject::invokeMethod(toolkitDialog, "close"));
    QTRY_VERIFY(!toolkitDialog->property("visible").toBool());
    QVERIFY(QMetaObject::invokeMethod(importDialog, "close"));
    QTRY_VERIFY(!importDialog->property("visible").toBool());

    // From the toolbar as well, whatever the machine does.
    auto *toolkitButton = window->findChild<QQuickItem *>("toolkitButton");
    QVERIFY(toolkitButton && toolkitButton->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(toolkitButton, "clicked"));
    QTRY_VERIFY(toolkitDialog->property("opened").toBool());
    QVERIFY(QMetaObject::invokeMethod(toolkitDialog, "close"));
    QTRY_VERIFY(!toolkitDialog->property("visible").toBool());

    // A line GRBL refuses (NUL byte) and unsupported codes (M6, G81) are warned
    // about on whole grid rows; many tools stay bounded in height.
    QTemporaryDir dir;
    const auto path = dir.filePath("job.nc");
    QFile file(path);
    QVERIFY(file.open(QFile::WriteOnly));
    file.write(QByteArray("G0 X1\0\n", 7));
    for (int t = 0; t < 100; ++t)
        file.write(QByteArray("T") + QByteArray::number(t) + " M6\n");
    file.write("G81 X10 Y10 Z-5 R2\n");
    for (int i = 2; i <= 40; ++i)
        file.write(QByteArray("G1 X") + QByteArray::number(i) + " F100\n");
    file.close();
    engine->setFilePath(QUrl::fromLocalFile(path).toString());
    QTRY_VERIFY(engine->job()->ready());
    QTRY_VERIFY(view->isEnabled());
    QTRY_VERIFY(warningsLabel->isVisible());
    const auto warningText = warningsLabel->property("text").toString();
    QVERIFY2(warningText.contains("NUL"), qPrintable(warningText));
    QVERIFY2(warningText.contains("M6") && warningText.contains("G81"), qPrintable(warningText));
    QCOMPARE(int(warningsLabel->height()) % 16, 0);
    // 100 tools wrap to at most 2 rows (+16 px over 1 row), never overflowing the window.
    QVERIFY2(window->minimumHeight() - baseMinimumHeight < 160,
             qPrintable(QString::number(window->minimumHeight() - baseMinimumHeight)));
    QVERIFY(select->property("text").toString().endsWith("job.nc"));

    // The viewer: modal dismissal must not click controls underneath, filter,
    // jump to a line, and clean state once closed.
    console->forceActiveFocus();
    QVERIFY(QMetaObject::invokeMethod(view, "clicked"));
    QTRY_VERIFY(dialog->property("opened").toBool());
    QVERIFY(dialog->property("modal").toBool());
    // Press outside the dialog directly over reset0Button: dialog closes, button is not clicked.
    auto *reset0 = window->findChild<QQuickItem *>("reset0Button");
    QVERIFY(reset0 && reset0->isEnabled());
    QSignalSpy reset0Clicked(reset0, SIGNAL(clicked()));
    const QPoint outsideBtn = reset0->mapToScene(QPointF(reset0->width() / 2, reset0->height() / 2)).toPoint();
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, outsideBtn);
    QTRY_VERIFY(!dialog->property("visible").toBool());
    QCOMPARE(reset0Clicked.count(), 0);

    // Reopen for filter, jumpTo, and close cleanup.
    QVERIFY(QMetaObject::invokeMethod(view, "clicked"));
    QTRY_VERIFY(dialog->property("opened").toBool());
    std::function<QQuickItem *(QQuickItem *, const QString &)> find =
        [&find](QQuickItem *item, const QString &name) -> QQuickItem * {
        if (item->objectName() == name)
            return item;
        for (auto *child : item->childItems())
            if (auto *found = find(child, name))
                return found;
        return nullptr;
    };
    auto *content = dialog->property("contentItem").value<QQuickItem *>();
    QVERIFY(content);
    auto *lines = find(content, "jobFileLines");
    auto *filter = find(content, "jobFilter");
    auto *goTo = find(content, "jobGoToLine");
    QVERIFY(lines && filter && goTo);
    const int totalRows = engine->job()->rowCount();
    QTRY_COMPARE(lines->property("count").toInt(), totalRows);
    // Typed, it applies after a pause.
    filter->forceActiveFocus();
    for (const char c : QByteArray("X3[0-9]"))
        QTest::keyClick(window, c);
    QTRY_VERIFY(engine->job()->filterActive());
    QTRY_COMPARE(lines->property("count").toInt(), 10);
    QVERIFY(QMetaObject::invokeMethod(dialog, "jumpTo", Q_ARG(QVariant, 35)));
    QVERIFY(engine->job()->filter().isEmpty());
    QTRY_COMPARE(lines->property("count").toInt(), totalRows);
    QCOMPARE(dialog->property("markedLine").toInt(), 35);
    goTo->setProperty("text", "12");
    QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
    QTRY_VERIFY(!dialog->property("visible").toBool());
    QCOMPARE(dialog->property("markedLine").toInt(), 0);
    QVERIFY(filter->property("text").toString().isEmpty());
    QVERIFY(goTo->property("text").toString().isEmpty());
    // Closed, the viewer gives the keyboard back to the console.
    QTRY_VERIFY(console->hasActiveFocus());

    // Removing the file on disk updates File statistics note to ERROR.
    QVERIFY(QFile::remove(path));
    QTRY_VERIFY(!engine->job()->ready());
    QTRY_COMPARE(statsPanel->property("note").toString(), QString("ERROR"));
}

// The selected job is remembered by path; the hardware thread reopens it at
// start. No handle stays open (it would block replacing the file on Windows).
void TestStateMachine::jobFileNotKeptOpen()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile job(dir.filePath("job.nc"));
    QVERIFY(job.open(QFile::WriteOnly));
    job.write("G0 X0\n");
    job.close();
    auto *engine = QtGrbl::GrblEngine::instance();
    const auto forget = qScopeGuard([engine] { engine->setFilePath({ }); });
    engine->setFilePath(QUrl::fromLocalFile(job.fileName()).toString());
    QVERIFY2(engine->error().isEmpty(), qPrintable(engine->error()));
    QCOMPARE(engine->filePath(), QFileInfo(job.fileName()).absoluteFilePath());
    // The job panel's scan reads it once, in the background, and closes it.
    QTRY_VERIFY(!engine->job()->scanning());
    QVERIFY(engine->job()->ready());
    QCOMPARE(engine->job()->statistics().commands, 1LL);
#ifdef Q_OS_LINUX
    const auto target = QFileInfo(job.fileName()).canonicalFilePath();
    for (const auto &fd : QDir("/proc/self/fd").entryInfoList(QDir::Files | QDir::System | QDir::NoDotAndDotDot))
        QVERIFY2(fd.symLinkTarget() != target, qPrintable(fd.filePath()));
#endif
    // A failed selection leaves no job selected.
    engine->setFilePath(QUrl::fromLocalFile(dir.filePath("missing.nc")).toString());
    QVERIFY(!engine->error().isEmpty());
    QVERIFY(engine->filePath().isEmpty());
    // The property reads a plain path and takes it back.
    engine->setFilePath(QUrl::fromLocalFile(job.fileName()).toString());
    engine->setFilePath(engine->filePath());
    QVERIFY2(engine->error().isEmpty(), qPrintable(engine->error()));
    QCOMPARE(engine->filePath(), QFileInfo(job.fileName()).absoluteFilePath());
    // An empty URL clears the selection and the error.
    engine->setFilePath(QUrl::fromLocalFile(job.fileName()).toString());
    QSignalSpy changed(engine, &QtGrbl::GrblEngine::filePathChanged);
    engine->setFilePath({ });
    QCOMPARE(changed.count(), 1);
    QVERIFY(engine->filePath().isEmpty());
    QVERIFY(engine->error().isEmpty());
}
// An edit is written as GRBL reports the setting: spindle speeds ($30/$31)
// without decimals, other numbers with three.
void TestStateMachine::settingEditsAtReportedPrecision()
{
    QtGrbl::GrblSettingsModel model;
    model.parseItemData("$30=1000");
    model.parseItemData("$100=80.000");
    const int data = model.roleNames().key("data");
    const int userValue = model.roleNames().key("userValue");
    const auto edit = [&](int code, const QString &text) {
        for (int row = 0; row < model.rowCount(); ++row) {
            const auto setting = model.data(model.index(row), data).value<QtGrbl::SettingData>();
            if (setting.id() == code)
                return model.setData(model.index(row), text, userValue);
        }
        return false;
    };
    QVERIFY(edit(30, "12000.4"));
    QVERIFY(edit(100, "80.5"));
    QCOMPARE(model.serialize(QtGrbl::GrblSettingsModel::SerializeMode::Changed),
             QByteArrayList({ "$30=12000", "$100=80.500" }));

    // A decimal comma is no number, not 1000x the value; nor is a readback
    // with a group separator.
    model.parseItemData("$27=1.000");
    edit(27, "1,500");
    QVERIFY(!model.serialize(QtGrbl::GrblSettingsModel::SerializeMode::Changed)
                     .contains("$27=1500.000"));
    QCOMPARE(model.serialize(QtGrbl::GrblSettingsModel::SerializeMode::Changed).size(), 2);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Ignoring malformed setting"));
    QVERIFY(!model.parseItemData("$27=1,500"));
    QCOMPARE(model.value(27), std::optional<double>(1.0));
}
// GRBL refuses $20=1 (soft limits) while $22 (homing) is off, and the error
// drops the rest of the batch: enabling both writes homing first.
void TestStateMachine::homingWrittenBeforeSoftLimits()
{
    QtGrbl::GrblSettingsModel model;
    for (const char *line : { "$20=0", "$21=0", "$22=0" })
        model.parseItemData(line);
    const int data = model.roleNames().key("data");
    const int userValue = model.roleNames().key("userValue");
    for (int row = 0; row < model.rowCount(); ++row) {
        const auto code = model.data(model.index(row), data).value<QtGrbl::SettingData>().id();
        if (code == 20 || code == 21 || code == 22)
            QVERIFY(model.setData(model.index(row), true, userValue));
    }
    using Mode = QtGrbl::GrblSettingsModel::SerializeMode;
    QCOMPARE(model.serialize(Mode::Changed), QByteArrayList({ "$22=1", "$20=1", "$21=1" }));
    // The rows themselves stay in $ code order.
    QCOMPARE(model.data(model.index(0), data).value<QtGrbl::SettingData>().id(), 0);
    const auto saved = model.serialize(Mode::Saved);
    QCOMPARE(saved, QByteArrayList({ "$22=0", "$20=0", "$21=0" }));
}
void TestStateMachine::displayedLimits_data()
{
    QTest::addColumn<double>("value");
    QTest::addColumn<bool>("fits");
    QTest::addColumn<int>("integer");
    QTest::addColumn<int>("decimal");
    QTest::newRow("zero") << 0.0 << true << 0 << 0;
    QTest::newRow("whole") << 12.0 << true << 12 << 0;
    QTest::newRow("fraction") << 0.125 << true << 0 << 125;
    QTest::newRow("negative") << -12.25 << true << 12 << 250;
    QTest::newRow("leading-zero-decimal") << 0.05 << true << 0 << 50;
    QTest::newRow("rounds-to-zero") << -0.0001 << true << 0 << 0;
    QTest::newRow("rounding-carry") << 2.999999 << true << 3 << 0;
    QTest::newRow("rounding-carry-overflow") << 999.9996 << false << 0 << 0;
    QTest::newRow("field-overflow") << 1000.0 << false << 0 << 0;
    QTest::newRow("large-value") << 1e100 << false << 0 << 0;
    QTest::newRow("infinity") << std::numeric_limits<double>::infinity() << false << 0 << 0;
    QTest::newRow("nan") << std::numeric_limits<double>::quiet_NaN() << false << 0 << 0;
}
void TestStateMachine::displayedLimits()
{
    QFETCH(double, value);
    QFETCH(bool, fits);
    QFETCH(int, integer);
    QFETCH(int, decimal);
    DigitalNumberDisplayImpl display;
    display.setValue(value);
    QCOMPARE(display.fits(), fits);
    if (fits) {
        // As the QML view used to build them from the integer and decimal
        // parts: one 4-space cell per missing digit and for the absent sign,
        // the decimal part zero-padded.
        const bool negative = value < 0 && (integer || decimal);
        const auto digits = QString::number(integer);
        const int blank = (negative ? 0 : 1) + display.before() - int(digits.size());
        QCOMPARE(display.integerText(),
                 QString(blank * 4, u' ') + (negative ? "-" : "") + digits + ".");
        QCOMPARE(display.decimalText(), QString("%1").arg(decimal, display.after(), 10, u'0'));
    } else {
        QVERIFY(display.integerText().isEmpty() && display.decimalText().isEmpty());
    }
    display.setAfter(std::numeric_limits<int>::max());
    QVERIFY(!display.fits());
    display.setAfter(3);
    QCOMPARE(display.fits(), fits);
}
// Values that stop and start fitting: the view shows the strings it is given
// (or dashes), with no script errors and no binding loop.
void TestStateMachine::displayShowsFittingText()
{
    QQmlComponent component(qml.get());
    component.setData("import QtQuick\nimport QtGrbl\nDigitalNumberDisplay { isValid: true; "
                      "digitsBefore: 3; value: -5 }",
                      QUrl());
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    warnings->clear();
    std::unique_ptr<QObject> object(component.create());
    QVERIFY(object);
    for (double value : { 12345.0, -5.0, -1000.0, 7.0 })
        object->setProperty("value", value);
    auto *integer = object->findChild<QObject *>("integerText");
    auto *decimal = object->findChild<QObject *>("decimalText");
    QVERIFY(integer && decimal);
    // Three blank cells (the sign's and two digits') of 4 spaces each.
    QCOMPARE(integer->property("text").toString(), QString(12, u' ') + "7.");
    QCOMPARE(decimal->property("text").toString(), QString("000"));
    object->setProperty("value", 12345.0);
    QCOMPARE(integer->property("text").toString(), QString("---."));
    QCOMPARE(decimal->property("text").toString(), QString("---"));
    // Its width comes from the LCD masks, not from its own children.
    QVERIFY(object->property("implicitWidth").toDouble() > 0);
    for (const auto &args : *warnings) {
        const auto text = args.first().toString();
        QVERIFY2(!text.contains("RangeError") && !text.contains("Binding loop"),
                 qPrintable(text));
    }
}
void TestStateMachine::latePolicyCreation()
{
    QQmlComponent component(qml.get());
    component.setData("import QtQuick\nimport PolicyStateMachine\nItem { StatePolicy.allowed: "
                      "\"idle\" }",
                      QUrl());
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto *item = qobject_cast<QQuickItem *>(object.get());
    QVERIFY(item);
    QVERIFY(!item->isEnabled());
    connectTo("Idle", "idle");
    QVERIFY(item->isEnabled());
}
void TestStateMachine::policyChanges_data()
{
    QTest::addColumn<QString>("allowed");
    QTest::addColumn<QString>("forbidden");
    QTest::addColumn<QString>("newAllowed");
    QTest::addColumn<QString>("newForbidden");
    QTest::addColumn<bool>("enabled");
    QTest::newRow("allow-now") << QString("idle") << QString() << QString("disconnected")
                               << QString() << true;
    QTest::newRow("deny-now") << QString("disconnected") << QString() << QString("idle")
                              << QString() << false;
    QTest::newRow("forbid-now") << QString() << QString() << QString() << QString("disconnected")
                                << false;
    QTest::newRow("unforbid-now") << QString() << QString("disconnected") << QString() << QString()
                                  << true;
    QTest::newRow("forbidden-overrides-allowed")
        << QString("idle") << QString("disconnected") << QString("disconnected")
        << QString("disconnected") << false;
}
void TestStateMachine::policyChanges()
{
    QFETCH(QString, allowed);
    QFETCH(QString, forbidden);
    QFETCH(QString, newAllowed);
    QFETCH(QString, newForbidden);
    QFETCH(bool, enabled);
    QQuickItem item;
    auto *policy = StatePolicy::qmlAttachedProperties(&item);
    policy->setAllowed(allowed);
    policy->setForbidden(forbidden);
    // Establish the starting rule even with the legacy implementation.
    StatePolicyCollection::instance()->enterState("policyRefresh");
    StatePolicyCollection::instance()->exitState("policyRefresh");
    policy->setAllowed(newAllowed);
    policy->setForbidden(newForbidden);
    QCOMPARE(item.isEnabled(), enabled);
}
namespace {
QQuickItem *findItem(QQuickItem *item, const QString &name)
{
    if (!item)
        return nullptr;
    if (item->objectName() == name)
        return item;
    for (auto *child : item->childItems()) {
        if (auto *found = findItem(child, name))
            return found;
    }
    return nullptr;
}
// The Go button of a row of the positions list.
QQuickItem *goButtonAt(QQuickItem *view, int row)
{
    auto *list = findItem(view, "positionsList");
    QQuickItem *delegate = nullptr;
    if (!list
        || !QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, delegate),
                                      Q_ARG(int, row))) {
        return nullptr;
    }
    return findItem(delegate, "goButton");
}
QString toolTip(QQuickItem *item)
{
    return QQmlProperty(item, "ToolTip.text", qmlContext(item)).read().toString();
}
} // namespace
std::unique_ptr<QObject> TestStateMachine::createPositions(FakeTravelEngine &engine,
                                                           QQuickWindow &window)
{
    // The fixture's machine stays out: the listed states alone apply.
    machine->setProperty("running", false);
    QTest::qWait(1);
    StatePolicyCollection::instance()->exitState("disconnected");
    window.resize(800, 600);
    window.show();
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/JogControl/PositionsView.qml"));
    if (component.status() == QQmlComponent::Loading)
        QTest::qWait(10);
    if (!component.isReady())
        qWarning() << component.errorString();
    std::unique_ptr<QObject> view(component.createWithInitialProperties({
        { "engine", QVariant::fromValue(&engine)               },
        { "width", 24 * 16                                     },
        { "parent", QVariant::fromValue(window.contentItem()) }
    }));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    return view;
}
void TestStateMachine::enterStates(const QStringList &states)
{
    for (const auto &state : states)
        StatePolicyCollection::instance()->enterState(state);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
}
void TestStateMachine::exitStates(const QStringList &states)
{
    for (const auto &state : states)
        StatePolicyCollection::instance()->exitState(state);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
}
// Saving reads the reported MPos: only once the machine is homed and the
// position is known; GrblEngine::savePosition() saves it.
void TestStateMachine::saveNeedsHomed()
{
    FakeTravelEngine engine;
    QQuickWindow window;
    auto view = createPositions(engine, window);
    auto *root = qobject_cast<QQuickItem *>(view.get());
    QVERIFY(root);
    const QStringList states{ "connected", "idle" };
    enterStates(states);
    const auto leave = qScopeGuard([&] { exitStates(states); });
    auto *save = findItem(root, "savePositionButton");
    QVERIFY(save);
    QVERIFY(!save->isEnabled());
    engine.setHomed(true);
    QVERIFY(!save->isEnabled()); // No position reported yet.
    engine.status.parseRawData("<Idle|MPos:-10.000,-20.000,-3.000|FS:0,0>\r\n");
    QVERIFY(engine.status.mPosKnown());
    QVERIFY(save->isEnabled());
    engine.setHomed(false);
    QVERIFY(!save->isEnabled());
    engine.setHomed(true);
    QVERIFY(QMetaObject::invokeMethod(save, "clicked"));
    QCOMPARE(engine.saveCalls, 1);
    QCOMPARE(engine.list.rowCount(), 1);
    const auto entry = engine.list.at(0);
    QVERIFY(entry);
    QCOMPARE(entry->machine[0], -10.0);
    QCOMPARE(entry->machine[1], -20.0);
    QCOMPARE(entry->machine[2], -3.0);
}
// A moving machine's report is already behind: Save is idle only (StatePolicy
// on a wrapper) and off while an operation runs.
void TestStateMachine::saveFollowsIdlePolicy()
{
    FakeTravelEngine engine;
    QQuickWindow window;
    auto view = createPositions(engine, window);
    auto *root = qobject_cast<QQuickItem *>(view.get());
    QVERIFY(root);
    auto *save = findItem(root, "savePositionButton");
    QVERIFY(save);
    engine.setHomed(true);
    engine.status.parseRawData("<Idle|MPos:-10.000,-20.000,-3.000|FS:0,0>\r\n");
    auto *wrapper = save->parentItem();
    auto *policy = qobject_cast<StatePolicyAttached *>(
            qmlAttachedPropertiesObject<StatePolicy>(wrapper, false));
    QVERIFY(policy);
    QCOMPARE(policy->allowed(), QString("idle"));
    for (const auto *state : { "running", "jog", "alarm", "hold" }) {
        const QStringList states{ "connected", state };
        enterStates(states);
        QVERIFY2(!save->isEnabled(), state);
        exitStates(states);
    }
    const QStringList idle{ "connected", "idle" };
    enterStates(idle);
    const auto leave = qScopeGuard([&] { exitStates(idle); });
    QVERIFY(save->isEnabled());
    engine.setActivity(QtGrbl::GrblActivity::FindZero);
    QVERIFY(!save->isEnabled());
    engine.setActivity(QtGrbl::GrblActivity::None);
    QVERIFY(save->isEnabled());
}
// An entry outside [-travel, 0] on any axis (saved on a machine with other
// $130-$132) is listed, but Go is off and says why.
void TestStateMachine::goDisabledOutsideLimits()
{
    FakeTravelEngine engine;
    QQuickWindow window;
    auto view = createPositions(engine, window);
    auto *root = qobject_cast<QQuickItem *>(view.get());
    QVERIFY(root);
    const QStringList states{ "connected", "idle", "accessoriesOff" };
    enterStates(states);
    const auto leave = qScopeGuard([&] { exitStates(states); });
    engine.setHomed(true);
    engine.list.add(-400, -10, -5); // X beyond the 300 mm travel.
    engine.list.add(-10, -10, 1); // Above machine Z 0.
    engine.list.add(-10, -10, -5);
    QTRY_VERIFY(goButtonAt(root, 2));
    auto *outside = goButtonAt(root, 0);
    QVERIFY(outside && !outside->isEnabled());
    QVERIFY2(toolTip(outside).contains("travel"), qPrintable(toolTip(outside)));
    auto *above = goButtonAt(root, 1);
    QVERIFY(above && !above->isEnabled());
    // Between the top (Z -1, the margin) and Z 0: the planner refuses it.
    engine.list.add(-10, -10, -0.5);
    QTRY_VERIFY(goButtonAt(root, 3));
    auto *aboveTop = goButtonAt(root, 3);
    QVERIFY(!aboveTop->isEnabled());
    QCOMPARE(toolTip(aboveTop), engine.travelError(3));
    QVERIFY2(toolTip(aboveTop).contains("above the safe Z"), qPrintable(toolTip(aboveTop)));
    auto *go = goButtonAt(root, 2);
    QVERIFY2(go->isEnabled(), qPrintable(toolTip(go)));
    // Not homed, limits unknown, or another operation running: off as well.
    engine.setHomed(false);
    QVERIFY(!go->isEnabled());
    QVERIFY2(toolTip(go).contains("Home"), qPrintable(toolTip(go)));
    engine.setHomed(true);
    engine.jogLimits.limitsKnown = false;
    emit engine.jogLimits.changed();
    QVERIFY(!go->isEnabled());
    QVERIFY2(toolTip(go).contains("limits"), qPrintable(toolTip(go)));
    engine.jogLimits.limitsKnown = true;
    emit engine.jogLimits.changed();
    engine.setActivity(QtGrbl::GrblActivity::Job);
    QVERIFY(!go->isEnabled());
    engine.setActivity(QtGrbl::GrblActivity::None);
    QVERIFY(go->isEnabled());
}
// Go moves the machine: idle only, through StatePolicy on a wrapper (the
// button itself binds enabled to the entry's limits).
void TestStateMachine::goPolicyIdle()
{
    FakeTravelEngine engine;
    QQuickWindow window;
    auto view = createPositions(engine, window);
    auto *root = qobject_cast<QQuickItem *>(view.get());
    QVERIFY(root);
    engine.setHomed(true);
    engine.list.add(-10, -10, -5);
    QTRY_VERIFY(goButtonAt(root, 0));
    auto *go = goButtonAt(root, 0);
    auto *wrapper = go->parentItem();
    QVERIFY(wrapper);
    auto *policy = qobject_cast<StatePolicyAttached *>(
            qmlAttachedPropertiesObject<StatePolicy>(wrapper, false));
    QVERIFY(policy);
    QCOMPARE(policy->allowed(), QString("idle"));
    QVERIFY(!go->isEnabled());
    for (const auto *state : { "running", "jog", "alarm", "hold" }) {
        const QStringList states{ "connected", state };
        enterStates(states);
        QVERIFY2(!go->isEnabled(), state);
        exitStates(states);
    }
    const QStringList idle{ "connected", "idle", "accessoriesOn" };
    enterStates(idle);
    QVERIFY(go->isEnabled());
    exitStates(idle);
    QVERIFY(!go->isEnabled());
}
// A travel that ends without an error asks before probing: "Probe now"
// starts Find Z 0 at that entry, "Not now" sends nothing.
void TestStateMachine::promptAfterTravel()
{
    FakeTravelEngine engine;
    QQuickWindow window;
    auto view = createPositions(engine, window);
    auto *root = qobject_cast<QQuickItem *>(view.get());
    QVERIFY(root);
    const QStringList states{ "connected", "idle", "accessoriesOff" };
    enterStates(states);
    const auto leave = qScopeGuard([&] { exitStates(states); });
    engine.setHomed(true);
    engine.list.add(-50, -50, -5);
    engine.list.add(-10, -10, -5);
    auto *popup = view->findChild<QObject *>("probeNowPopup");
    QVERIFY(popup);
    QVERIFY(!popup->property("visible").toBool());
    const auto travel = [&](int row) {
        QTRY_VERIFY(goButtonAt(root, row));
        auto *go = goButtonAt(root, row);
        QVERIFY(go->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(go, "clicked"));
        engine.setActivity(QtGrbl::GrblActivity::GoToPosition);
        engine.setActivity(QtGrbl::GrblActivity::None);
    };
    travel(1);
    QCOMPARE(engine.goCalls, QList<int>{ 1 });
    QTRY_VERIFY(popup->property("opened").toBool());
    QCOMPARE(popup->property("headerText").toString(), QString("Plate in place, clip on?"));
    auto *content = popup->property("contentItem").value<QQuickItem *>();
    auto *probeNow = findItem(content, "confirmButton");
    auto *notNow = findItem(content, "secondaryButton");
    QVERIFY(probeNow && notNow);
    QCOMPARE(probeNow->property("text").toString(), QString("Probe now"));
    QCOMPARE(notNow->property("text").toString(), QString("Not now"));
    QVERIFY(probeNow->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(notNow, "clicked"));
    QTRY_VERIFY(!popup->property("visible").toBool());
    QVERIFY(engine.zeroCalls.isEmpty());
    QCOMPARE(engine.goCalls.size(), 1);

    travel(1);
    QTRY_VERIFY(popup->property("opened").toBool());
    // Find Z 0's policy: off with the spindle or coolant on.
    exitStates({ "accessoriesOff" });
    enterStates({ "accessoriesOn" });
    QVERIFY(!probeNow->isEnabled());
    exitStates({ "accessoriesOn" });
    enterStates({ "accessoriesOff" });
    QVERIFY(probeNow->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(probeNow, "clicked"));
    QCOMPARE(engine.zeroCalls, QList<int>{ 1 });
    QTRY_VERIFY(!popup->property("visible").toBool());
}
// A travel that failed or was cancelled leaves its reason in error: no
// prompt. Nor after another operation.
void TestStateMachine::noPromptAfterFailure()
{
    FakeTravelEngine engine;
    QQuickWindow window;
    auto view = createPositions(engine, window);
    auto *root = qobject_cast<QQuickItem *>(view.get());
    QVERIFY(root);
    const QStringList states{ "connected", "idle", "accessoriesOff" };
    enterStates(states);
    const auto leave = qScopeGuard([&] { exitStates(states); });
    engine.setHomed(true);
    engine.list.add(-10, -10, -5);
    QTRY_VERIFY(goButtonAt(root, 0));
    auto *go = goButtonAt(root, 0);
    auto *popup = view->findChild<QObject *>("probeNowPopup");
    QVERIFY(popup);
    for (const auto *reason :
         { "Operation cancelled", "The machine stopped before reaching the position" }) {
        engine.setError({ });
        QVERIFY(QMetaObject::invokeMethod(go, "clicked"));
        engine.setActivity(QtGrbl::GrblActivity::GoToPosition);
        // As GrblController: the error, then the end of the operation.
        engine.setError(QString::fromLatin1(reason));
        engine.setActivity(QtGrbl::GrblActivity::None);
        QTest::qWait(20);
        QVERIFY2(!popup->property("visible").toBool(), reason);
    }
    engine.setError({ });
    engine.setActivity(QtGrbl::GrblActivity::FindZero);
    engine.setActivity(QtGrbl::GrblActivity::None);
    QTest::qWait(20);
    QVERIFY(!popup->property("visible").toBool());
    QVERIFY(engine.zeroCalls.isEmpty());
}
void TestStateMachine::operationPanelNamesTravel()
{
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/OperationView.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.createWithInitialProperties(
            { { "width", 320 },
              { "activity", int(QtGrbl::GrblActivity::GoToPosition) },
              { "travelName", "Vise corner" } }));
    auto *panel = qobject_cast<QQuickItem *>(object.get());
    QVERIFY2(panel, qPrintable(component.errorString()));
    auto *message = panel->findChild<QQuickItem *>("operationMessage");
    QVERIFY(message);
    const auto text = message->property("text").toString();
    QVERIFY2(text.startsWith("Moving to"), qPrintable(text));
    QCOMPARE(text, QString("Moving to Vise corner"));
    QCOMPARE(panel->property("note").toString(), QString("00:00:00"));
}
// While an operation runs the note shows its elapsed time and, once
// GrblEngine estimates it, the time left and the finish time.
void TestStateMachine::operationNoteShowsTimes()
{
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/OperationView.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.createWithInitialProperties(
            { { "width", 320 },
              { "activity", int(QtGrbl::GrblActivity::Job) },
              { "jobPath", "/home/user/job.nc" },
              { "elapsedSeconds", 754 },
              { "remainingSeconds", 1500.0 } }));
    auto *panel = qobject_cast<QQuickItem *>(object.get());
    QVERIFY2(panel, qPrintable(component.errorString()));
    const auto note = [panel] { return panel->property("note").toString(); };
    QVERIFY2(note().startsWith(QString::fromUtf8("00:12:34 · ≈ 25 min (")), qPrintable(note()));
    QVERIFY2(note().endsWith(")"), qPrintable(note()));
    panel->setProperty("remainingSeconds", -1.0);
    QCOMPARE(note(), QString("00:12:34"));
    panel->setProperty("activity", int(QtGrbl::GrblActivity::FindZero));
    QCOMPARE(note(), QString("00:12:34"));
    panel->setProperty("activity", int(QtGrbl::GrblActivity::Job));
    panel->setProperty("remainingSeconds", 30.0);
    QVERIFY2(note().startsWith(QString::fromUtf8("00:12:34 · ≈ < 1 min (")), qPrintable(note()));
    // Past 99 h no finish time: a time of day days ahead reads as today's.
    panel->setProperty("remainingSeconds", 400000.0);
    QCOMPARE(note(), QString("00:12:34 · > 99 h"));
    panel->setProperty("remainingSeconds", qQNaN());
    QCOMPARE(note(), QString("00:12:34"));
    panel->setProperty("elapsedSeconds", 37 * 3600 + 5);
    QVERIFY2(note().startsWith("37:00:05"), qPrintable(note()));
    // A note wider than the header room is elided after the title, never
    // over it.
    panel->setProperty("width", 200);
    panel->setProperty("remainingSeconds", 45000.0);
    auto *title = panel->findChild<QQuickItem *>("panelTitle");
    auto *noteText = panel->findChild<QQuickItem *>("panelNote");
    QVERIFY(title && noteText);
    QVERIFY(noteText->property("truncated").toBool());
    QVERIFY(noteText->x() >= title->x() + title->width());
    QVERIFY(noteText->x() + noteText->width() <= panel->width());
    // Nothing runs: the last time is not shown.
    panel->setProperty("activity", int(QtGrbl::GrblActivity::None));
    QCOMPARE(note(), QString("-----"));
}
// File statistics' run time: feed moves at their F, rapids at $110-$112
// once they are known.
void TestStateMachine::jobRunTimeRow()
{
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/JobControl/JobView.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.createWithInitialProperties({ { "width", 400 } }));
    auto *view = qobject_cast<QQuickItem *>(object.get());
    QVERIFY2(view, qPrintable(component.errorString()));
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    auto *engine = QtGrbl::GrblEngine::instance();
    auto *settings = engine->settings();
    const auto forget = qScopeGuard([engine, settings] {
        engine->setFilePath({ });
        settings->clear();
        engine->setParameters({ });
    });
    // Repeater delegates are only reachable through the visual item tree.
    const auto runTime = [view] {
        QList<QQuickItem *> queue{ view };
        while (!queue.isEmpty()) {
            auto *item = queue.takeFirst();
            if (item->property("label").toString() == "RUN TIME")
                return item->property("value").toString();
            queue += item->childItems();
        }
        return QString("missing");
    };
    QTemporaryDir dir;
    const auto load = [&](const QByteArray &program) {
        const auto path = dir.filePath(QString("job%1.nc").arg(qHash(program)));
        QFile file(path);
        if (!file.open(QFile::WriteOnly))
            return false;
        file.write(program);
        file.close();
        engine->setFilePath(QUrl::fromLocalFile(path).toString());
        return QTest::qWaitFor([engine] { return engine->job()->ready(); }, 5000);
    };
    // 800 mm at 10 mm/min: 80 min; the 10 mm rapid's rates are unknown.
    QVERIFY(load("G21 G0 X10\nG1 X810 F10\n"));
    QCOMPARE(runTime(), QString::fromUtf8("≈ 1 h 20 min + rapids"));
    // 10 mm at 10 mm/min more: one minute.
    settings->parseItemData("$110=10.000");
    settings->parseItemData("$111=10.000");
    settings->parseItemData("$112=10.000");
    // The same rates as the backend derives them (MachineParameters), for when the
    // engine reads them from parametersChanged instead of the settings model.
    QtGrbl::MachineParameters parameters;
    parameters.maxRate = { 10, 10, 10 };
    engine->setParameters(parameters);
    QTRY_COMPARE(runTime(), QString::fromUtf8("≈ 1 h 21 min"));
    // A read file without timed moves: a dash as Feed and the extents show.
    QVERIFY(load("G21\nM3 S1000\n"));
    QCOMPARE(runTime(), QString::fromUtf8("—"));
}

// The saved positions live in the rest of the left panel: the window's
// minimum height stays what it was before them (976 px since Start from has a row
// of its own in the Job panel and the tools are a section: the work log at its fewest
// rows), expanded, with no entry or with many.
void TestStateMachine::positionsOutsideMinimumHeight()
{
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> object(component.create());
    auto *window = qobject_cast<QQuickWindow *>(object.get());
    QVERIFY2(window, qPrintable(component.errorString()));
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    window->showNormal();
    window->resize(1280, 800);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto *section = window->findChild<QQuickItem *>("positionsSection");
    QVERIFY(section);
    if (section->property("collapsed").toBool()) {
        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem *>("positionsToggle"),
                                          "clicked"));
    }
    QTRY_VERIFY(!section->property("collapsed").toBool());
    // The tools as they start: folded, whatever an earlier run left.
    if (!window->findChild<QQuickItem *>("toolsSection")->property("collapsed").toBool())
        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem *>("toolsSectionToggle"), "clicked"));
    auto *positions = QtGrbl::GrblEngine::instance()->positions();
    QCOMPARE(positions->rowCount(), 0);
    const auto removeAll = qScopeGuard([positions] {
        while (positions->rowCount() > 0)
            positions->remove(0);
    });
    constexpr int Budget = 976;
    const int empty = window->minimumHeight();
    QVERIFY2(empty <= Budget, qPrintable(QString::number(empty)));
    for (int i = 0; i < 6; ++i)
        QVERIFY(positions->add(-10 * i, -10, -5) >= 0);
    QCoreApplication::processEvents();
    const int many = window->minimumHeight();
    QVERIFY2(many <= Budget, qPrintable(QString::number(many)));
    QCOMPARE(many, empty);
    // At that height the right panel keeps its operation panel in the window.
    window->resize(1280, many);
    QTRY_COMPARE(window->height(), many);
    auto *cancel = window->findChild<QQuickItem *>("cancelOperationButton");
    QVERIFY(cancel);
    QVERIFY(cancel->mapToScene(QPointF(0, cancel->height())).y() <= many);
}
// ---- Selectable controller backend (plan task T5) ----------------------------------------
// Design: docs/superpowers/specs/2026-12-19-selectable-controller-backend-design.md, §5.4,
// §5.5 and §6 (Handshake, Settings, Codes).

std::unique_ptr<QObject> TestStateMachine::createMainWindow()
{
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Main.qml"));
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
// The design's timings: identifyDelay 2000 ms; settingsDelay raised to 4000 ms (now a
// fallback); initializationTimeout 15 s bounds 3 + 1 + 2 + 4 s of fallbacks. The others as
// today.
void TestStateMachine::handshakeTimingDefaults()
{
    machine->setProperty("running", false);
    QTest::qWait(1);
    QQmlComponent component(qml.get(),
                            QUrl("qrc:/qt/qml/QtGrbl/GrblStateMachine/GrblStateMachine.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> defaults(component.createWithInitialProperties({
        { "serial",  QVariant::fromValue(&serial) },
        { "engine",  QVariant::fromValue(&driver) },
        { "running", false                        }
    }));
    QVERIFY2(defaults, qPrintable(component.errorString()));
    QCOMPARE(defaults->property("portReadyDelay").toInt(), 3000);
    QCOMPARE(defaults->property("statusDelay").toInt(), 1000);
    QCOMPARE(defaults->property("identifyDelay").toInt(), 2000);
    QCOMPARE(defaults->property("settingsDelay").toInt(), 4000);
    QCOMPARE(defaults->property("initializationTimeout").toInt(), 15000);
}
void TestStateMachine::handshakeIdentifyAfterStatus_data()
{
    // $I needs IDLE or ALARM (grbl/system.c:173).
    QTest::addColumn<QByteArray>("report");
    QTest::addColumn<QString>("expected");
    QTest::newRow("Idle") << QByteArray("Idle") << QString("idle");
    QTest::newRow("Alarm") << QByteArray("Alarm") << QString("alarm");
}
// readStatus → identify on a valid Idle/Alarm report; identify asks the engine once and
// advances on identifiedChanged only when identified (the guard), long before identifyDelay.
void TestStateMachine::handshakeIdentifyAfterStatus()
{
    QFETCH(QByteArray, report);
    QFETCH(QString, expected);
    machine->setProperty("statusDelay", 500);
    machine->setProperty("identifyDelay", 1000);
    driver.suppressIdentify = true;
    driver.reportedState = report;
    toggle();
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("identify"), 400);
    QCOMPARE(driver.identifyCalls, 1);
    QCOMPARE(driver.settingsRequests, 0);
    QCOMPARE(driver.modalRequests, 0);
    // A change that is no identification keeps waiting.
    driver.setIdentified(false);
    QTest::qWait(50);
    QCOMPARE(state(), QString("identify"));
    QCOMPARE(driver.settingsRequests, 0);
    driver.setIdentified(true);
    QTRY_COMPARE_WITH_TIMEOUT(driver.settingsRequests, 1, 300);
    QTRY_COMPARE_WITH_TIMEOUT(driver.modalRequests, 1, 300);
    QCOMPARE(driver.calls, QStringList({ "identify", "requestSettings", "updateGCodeState" }));
    driver.modal.receive(true);
    QTRY_COMPARE_WITH_TIMEOUT(state(), expected, 500);
    // Identified: entering idle or alarm asks no more.
    QTest::qWait(30);
    QCOMPARE(driver.identifyCalls, 1);
}
// No identification within identifyDelay: the handshake goes on (the backend never owns the
// transport for $I), and idle asks again on entry.
void TestStateMachine::handshakeIdentifyTimeout()
{
    machine->setProperty("statusDelay", 500);
    machine->setProperty("identifyDelay", 250);
    driver.suppressIdentify = true;
    driver.reportedState = "Idle";
    // Started before the connection: identify waits its full delay after this point.
    QElapsedTimer waited;
    waited.start();
    toggle();
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("identify"), 400);
    QCOMPARE(driver.identifyCalls, 1);
    // Still waiting well inside identifyDelay (QTRY_ polls in 50 ms steps).
    QTest::qWait(60);
    QCOMPARE(state(), QString("identify"));
    QCOMPARE(driver.settingsRequests, 0);
    QTRY_COMPARE_WITH_TIMEOUT(driver.settingsRequests, 1, 1000);
    QVERIFY2(waited.elapsed() >= 200, qPrintable(QString::number(waited.elapsed())));
    QVERIFY(!driver.identified());
    QTRY_COMPARE_WITH_TIMEOUT(driver.modalRequests, 1, 500);
    driver.modal.receive(true);
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("idle"), 500);
    QTRY_COMPARE_WITH_TIMEOUT(driver.identifyCalls, 2, 500);
}
// An AVR board resets when its port opens: the backend identifies it from the banner before
// readStatus enters identify. identify must check the engine's identified at entry, not only
// wait for identifiedChanged, or the connection stalls for identifyDelay.
void TestStateMachine::handshakeAlreadyIdentified()
{
    machine->setProperty("statusDelay", 500);
    machine->setProperty("identifyDelay", 1000);
    driver.suppressIdentify = true;
    toggle();
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("readStatus"), 400);
    driver.setIdentified(true);
    driver.reportedState = "Idle";
    // identify() emits nothing more (suppressed): only the entry check can advance.
    QTRY_COMPARE_WITH_TIMEOUT(driver.settingsRequests, 1, 300);
    QTRY_COMPARE_WITH_TIMEOUT(driver.modalRequests, 1, 300);
    QVERIFY(driver.identified());
    driver.modal.receive(true);
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("idle"), 500);
}
void TestStateMachine::handshakeSkipsIdentify_data()
{
    // Queries work in Jog and Check, $I does not (grbl/system.c:173).
    QTest::addColumn<QByteArray>("report");
    QTest::addColumn<QString>("expected");
    QTest::newRow("Jog") << QByteArray("Jog") << QString("jog");
    QTest::newRow("Check") << QByteArray("Check") << QString("check");
}
void TestStateMachine::handshakeSkipsIdentify()
{
    QFETCH(QByteArray, report);
    QFETCH(QString, expected);
    machine->setProperty("statusDelay", 500);
    machine->setProperty("identifyDelay", 1000);
    driver.reportedState = report;
    toggle();
    // readStatus → readSettings directly: well before statusDelay and identifyDelay.
    QTRY_COMPARE_WITH_TIMEOUT(driver.modalRequests, 1, 400);
    QCOMPARE(driver.settingsRequests, 1);
    QCOMPARE(driver.identifyCalls, 0);
    QCOMPARE(state(), QString("readGCodeState"));
    driver.modal.receive(true);
    QTRY_COMPARE_WITH_TIMEOUT(state(), expected, 500);
    QTest::qWait(30);
    QCOMPARE(driver.identifyCalls, 0); // jog and check do not ask.
    // Late identification once the controller can answer.
    driver.reportedState = "Idle";
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("idle"), 500);
    QTRY_COMPARE_WITH_TIMEOUT(driver.identifyCalls, 1, 500);
    QVERIFY(driver.identified());
    driver.reportedState = report;
    QTRY_COMPARE_WITH_TIMEOUT(state(), expected, 500);
    driver.reportedState = "Idle";
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("idle"), 500);
    QTest::qWait(30);
    QCOMPARE(driver.identifyCalls, 1);
}
// statusDelay without a valid report goes to readSettings as today, without identify.
void TestStateMachine::handshakeStatusFallback()
{
    toggle();
    QTRY_COMPARE_WITH_TIMEOUT(driver.settingsRequests, 1, 500);
    QCOMPARE(driver.identifyCalls, 0);
    QTRY_COMPARE_WITH_TIMEOUT(driver.modalRequests, 1, 500);
    driver.modal.receive(true);
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("unknown"), 500);
    QCOMPARE(driver.identifyCalls, 0);
    driver.report("Idle");
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("idle"), 500);
    QTRY_COMPARE_WITH_TIMEOUT(driver.identifyCalls, 1, 500);
}
void TestStateMachine::handshakeLateIdentify_data()
{
    QTest::addColumn<QByteArray>("report");
    QTest::addColumn<QString>("expected");
    QTest::newRow("idle") << QByteArray("Idle") << QString("idle");
    QTest::newRow("alarm") << QByteArray("Alarm") << QString("alarm");
}
// idle and alarm call identify() on entry while the engine is not identified: on every
// entry until it is, never after.
void TestStateMachine::handshakeLateIdentify()
{
    QFETCH(QByteArray, report);
    QFETCH(QString, expected);
    driver.suppressIdentify = true;
    machine->setProperty("statusDelay", 500);
    driver.reportedState = "Jog";
    toggle();
    QTRY_COMPARE_WITH_TIMEOUT(driver.modalRequests, 1, 400);
    driver.modal.receive(true);
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("jog"), 500);
    QCOMPARE(driver.identifyCalls, 0);
    driver.reportedState = report;
    QTRY_COMPARE_WITH_TIMEOUT(state(), expected, 500);
    QTRY_COMPARE_WITH_TIMEOUT(driver.identifyCalls, 1, 500);
    driver.reportedState = "Jog";
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("jog"), 500);
    driver.reportedState = report;
    QTRY_COMPARE_WITH_TIMEOUT(state(), expected, 500);
    QTRY_COMPARE_WITH_TIMEOUT(driver.identifyCalls, 2, 500);
    driver.setIdentified(true);
    driver.reportedState = "Jog";
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("jog"), 500);
    driver.reportedState = report;
    QTRY_COMPARE_WITH_TIMEOUT(state(), expected, 500);
    QTest::qWait(30);
    QCOMPARE(driver.identifyCalls, 2);
}
// A suspended controller defers $$ and $G; on reaching idle the deferred queries run first,
// then identify() (design §6: "after runDeferredQueries()"). The backend orders the wire.
void TestStateMachine::handshakeDeferredReplayOrder()
{
    machine->setProperty("statusDelay", 500);
    driver.reportedState = "Hold:0";
    toggle();
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("hold"), 1000);
    QVERIFY(driver.calls.isEmpty());
    driver.reportedState = "Idle";
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("idle"), 500);
    QTRY_COMPARE_WITH_TIMEOUT(driver.calls.size(), 3, 500);
    QCOMPARE(driver.calls, QStringList({ "requestSettings", "updateGCodeState", "identify" }));
}
void TestStateMachine::handshakeLeaveIdentify_data()
{
    QTest::addColumn<bool>("portLost");
    QTest::newRow("connection-loss") << true;
    QTest::newRow("cancel") << false;
}
// Leaving identify (port lost or Disconnect) ends the session like any connecting phase;
// the next connection identifies again.
void TestStateMachine::handshakeLeaveIdentify()
{
    QFETCH(bool, portLost);
    machine->setProperty("statusDelay", 500);
    machine->setProperty("identifyDelay", 1000);
    driver.suppressIdentify = true;
    driver.reportedState = "Idle";
    toggle();
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("identify"), 400);
    if (portLost)
        serial.disconnectPort();
    else
        toggle();
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("disconnected"), 500);
    QVERIFY(!serial.connected);
    QVERIFY(!driver.timer.isActive());
    QCOMPARE(machine->property("connectionError").toString().isEmpty(), !portLost);
    QCOMPARE(driver.settingsRequests, 0);
    // Reconnect as connectionLoss does: no report until connectTo's, so idle identifies.
    machine->setProperty("statusDelay", 10);
    driver.suppressIdentify = false;
    driver.reportedState.clear();
    connectTo("Idle", "idle");
    QCOMPARE(driver.identifyCalls, 2);
    QVERIFY(driver.identified());
}
// readSettings advances once the engine reports the settings loaded (guarded), well before
// settingsDelay, which is now only a fallback.
void TestStateMachine::handshakeSettingsLoaded()
{
    machine->setProperty("statusDelay", 500);
    machine->setProperty("settingsDelay", 1000);
    driver.reportedState = "Idle";
    toggle();
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("readSettings"), 400);
    QCOMPARE(driver.settingsRequests, 1);
    QVERIFY(!driver.settingsLoaded());
    driver.setSettingsLoaded(false);
    QTest::qWait(50);
    QCOMPARE(state(), QString("readSettings"));
    QCOMPARE(driver.modalRequests, 0);
    driver.setSettingsLoaded(true);
    QTRY_COMPARE_WITH_TIMEOUT(driver.modalRequests, 1, 300);
    QCOMPARE(state(), QString("readGCodeState"));
    driver.modal.receive(true);
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("idle"), 500);
}
// Settings that never load: readGCodeState after settingsDelay, as today.
void TestStateMachine::handshakeSettingsFallback()
{
    machine->setProperty("statusDelay", 500);
    machine->setProperty("settingsDelay", 250);
    driver.reportedState = "Idle";
    // Started before the connection: readSettings waits its full delay after this point.
    QElapsedTimer waited;
    waited.start();
    toggle();
    QTRY_COMPARE_WITH_TIMEOUT(driver.settingsRequests, 1, 400);
    // Still waiting well inside settingsDelay (QTRY_ polls in 50 ms steps).
    QTest::qWait(60);
    QCOMPARE(state(), QString("readSettings"));
    QCOMPARE(driver.modalRequests, 0);
    QTRY_COMPARE_WITH_TIMEOUT(driver.modalRequests, 1, 1000);
    QVERIFY2(waited.elapsed() >= 200, qPrintable(QString::number(waited.elapsed())));
    driver.modal.receive(true);
    QTRY_COMPARE_WITH_TIMEOUT(state(), QString("idle"), 500);
}
// The firmware choice: a ComboBox of 5 grid cells in the main toolbar, left of the port
// selector, listing Auto, GRBL and grblHAL (design §5.4).
void TestStateMachine::selectorInToolbar()
{
    auto object = createMainWindow();
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    QVERIFY(object);
    auto *selector = object->findChild<QQuickItem *>("backendSelector");
    auto *toolBar = object->findChild<QQuickItem *>("mainToolBar");
    auto *ports = object->findChild<QQuickItem *>("portSelector");
    QVERIFY(selector);
    QVERIFY(toolBar);
    QVERIFY(ports);
    QVERIFY(selector->inherits("QQuickComboBox"));
    QVERIFY(toolBar->isAncestorOf(selector));
    QVERIFY(selector->mapToScene(QPointF(selector->width(), 0)).x()
            <= ports->mapToScene(QPointF(0, 0)).x());
    auto *theme = qml->singletonInstance<QObject *>("BlueprintTheme", "Theme");
    QVERIFY(theme);
    QCOMPARE(selector->width(), 5 * theme->property("grid").toReal());
    QCOMPARE(selector->property("count").toInt(), 3);
    const QStringList labels{ "Auto", "GRBL", "grblHAL" };
    for (int i = 0; i < labels.size(); ++i) {
        QString text;
        QVERIFY(QMetaObject::invokeMethod(selector, "textAt", Q_RETURN_ARG(QString, text),
                                          Q_ARG(int, i)));
        QCOMPARE(text, labels.at(i));
    }
}
// The choice is changed only while disconnected (StatePolicy, as the port selector).
void TestStateMachine::selectorPolicy()
{
    auto object = createMainWindow();
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    QVERIFY(object);
    auto *selector = object->findChild<QQuickItem *>("backendSelector");
    QVERIFY(selector);
    auto *policy = qobject_cast<StatePolicyAttached *>(
            qmlAttachedPropertiesObject<StatePolicy>(selector, false));
    QVERIFY(policy);
    QCOMPARE(policy->allowed(), QString("disconnected"));
    QTRY_VERIFY(selector->isEnabled());
    exitStates({ "disconnected" });
    const QList<QStringList> others{
        { "connecting", "openPort" },     { "connecting", "identify" },
        { "connecting", "readSettings" }, { "connected", "idle" },
        { "connected", "alarm" },         { "disconnecting" }
    };
    for (const auto &states : others) {
        enterStates(states);
        const bool enabled = selector->isEnabled();
        exitStates(states);
        QVERIFY2(!enabled, qPrintable(states.join(u'/')));
    }
    enterStates({ "disconnected" });
    QVERIFY(selector->isEnabled());
}
// Bound to BackendSelection.selectedIndex both ways; the choice is saved in appearance.ini
// (connection/backend).
void TestStateMachine::selectorFollowsSelection()
{
    auto *selection = QtGrbl::BackendSelection::instance();
    const auto restore = qScopeGuard([selection] { selection->setSelected("auto"); });
    selection->setSelected("auto");
    auto object = createMainWindow();
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    QVERIFY(object);
    auto *selector = object->findChild<QQuickItem *>("backendSelector");
    QVERIFY(selector);
    QTRY_VERIFY(selector->isEnabled());
    QCOMPARE(selector->property("currentIndex").toInt(), 0);
    selection->setSelected("grblhal");
    QTRY_COMPARE(selector->property("currentIndex").toInt(), 2);
    // The user picks GRBL (one step up emits activated, as a click on the list does).
    QVERIFY(QMetaObject::invokeMethod(selector, "decrementCurrentIndex"));
    QTRY_COMPARE(selection->selected(), QString("grbl"));
    QCOMPARE(selection->selectedIndex(), 1);
    QSettings saved(QtGrbl::GrblLanguage::settingsPath(), QSettings::IniFormat);
    QCOMPARE(saved.value("connection/backend").toString(), QString("grbl"));
    // Still bound after the user's choice.
    selection->setSelected("auto");
    QTRY_COMPARE(selector->property("currentIndex").toInt(), 0);
}
namespace {
// Whether the item or one inside it is painted in color (fill, text, border, Blueprint's
// strokeColor, or the palette's button text or text).
bool paintedIn(QQuickItem *item, const QColor &color)
{
    if (!item)
        return false;
    if (item->property("color").value<QColor>() == color)
        return true;
    if (item->property("strokeColor").value<QColor>() == color)
        return true;
    for (const char *name : { "border.color", "palette.buttonText", "palette.text" }) {
        const QQmlProperty property(item, QString::fromLatin1(name), qmlContext(item));
        if (property.isValid() && property.read().value<QColor>() == color)
            return true;
    }
    for (auto *child : item->childItems()) {
        if (paintedIn(child, color))
            return true;
    }
    return false;
}
QString selectorToolTip(QQuickItem *item)
{
    return QQmlProperty(item, "ToolTip.text", qmlContext(item)).read().toString();
}
} // namespace
// A forced choice that differs from what the controller says it is: the selector turns
// Theme.redPencil and its tooltip gives BackendSelection.mismatch. Auto, a matching choice
// and a disconnect show none.
void TestStateMachine::selectorMismatch()
{
    auto *selection = QtGrbl::BackendSelection::instance();
    TestSupport::FakeBackend backend;
    selection->attach(&backend);
    const auto restore = qScopeGuard([selection] {
        selection->detach();
        selection->setSelected("auto");
    });
    selection->setSelected("grbl");
    auto object = createMainWindow();
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    QVERIFY(object);
    auto *selector = object->findChild<QQuickItem *>("backendSelector");
    QVERIFY(selector);
    auto *theme = qml->singletonInstance<QObject *>("BlueprintTheme", "Theme");
    QVERIFY(theme);
    const auto red = theme->property("redPencil").value<QColor>();
    QVERIFY(red.isValid());
    QVERIFY(!paintedIn(selector, red));
    QtGrbl::MachineIdentity identity;
    identity.dialectId = "grbl"; // forced
    identity.detectedDialectId = "grblhal";
    identity.firmware = "grblHAL";
    identity.version = "1.1f";
    emit backend.identified(identity, QtGrbl::MachineCapabilities());
    QCOMPARE(selection->detected(), QString("grblHAL"));
    const auto warning = selection->mismatch();
    QVERIFY(!warning.isEmpty());
    QTRY_VERIFY(paintedIn(selector, red));
    QCOMPARE(selectorToolTip(selector), warning);
    // Disconnected: nothing detected, no warning.
    emit backend.connectedChanged(false);
    QTRY_VERIFY(selection->mismatch().isEmpty());
    QVERIFY(selection->detected().isEmpty());
    QTRY_VERIFY(!paintedIn(selector, red));
    QVERIFY(selectorToolTip(selector) != warning);
    // Auto and a matching forced choice never warn.
    for (const char *choice : { "auto", "grblhal" }) {
        selection->setSelected(QString::fromLatin1(choice));
        identity.dialectId = "grblhal";
        emit backend.identified(identity, QtGrbl::MachineCapabilities());
        QCOMPARE(selection->detected(), QString("grblHAL"));
        QVERIFY2(selection->mismatch().isEmpty(), choice);
        QTest::qWait(20);
        QVERIFY2(!paintedIn(selector, red), choice);
        emit backend.connectedChanged(false);
    }
}
namespace {
// A dialect with its own text for code 5 only; everything else is irrelevant here.
class TextDialect : public QtGrbl::GrblDialect
{
public:
    QString id() const override { return QStringLiteral("test"); }
    QString displayName() const override { return QStringLiteral("Test"); }
    bool ownsBanner(QByteArrayView) const override { return false; }
    bool ownsBuildInfo(const QList<QByteArray> &) const override { return false; }
    QtGrbl::MachineIdentity identity(const QList<QByteArray> &) const override { return { }; }
    QtGrbl::MachineCapabilities capabilities(const QtGrbl::MachineIdentity &) const override
    {
        return { };
    }
    QtGrbl::MachineState state(QByteArrayView) const override
    {
        return QtGrbl::MachineState::Invalid;
    }
    bool holdsMotion(QByteArrayView, int) const override { return false; }
    bool stoppedForReset(QByteArrayView, int) const override { return false; }
    bool ignoresStatusField(QByteArrayView) const override { return false; }
    bool ignoresModalWord(QByteArrayView) const override { return false; }
    QList<QtGrbl::SettingDescriptor> builtInSettings() const override { return { }; }
    QList<QtGrbl::SettingValue> writeOrder(QList<QtGrbl::SettingValue> changes) const override
    {
        return changes;
    }
    QtGrbl::MachineParameters parameters(const QHash<int, QString> &) const override
    {
        return { };
    }
    std::optional<QtGrbl::CodeText> errorText(int code) const override { return text(code); }
    std::optional<QtGrbl::CodeText> alarmText(int code) const override { return text(code); }
    AlarmEffect alarmEffect(int) const override { return AlarmEffect::PositionLost; }
    bool alarmResetsController(int) const override { return false; }

private:
    static std::optional<QtGrbl::CodeText> text(int code)
    {
        if (code != 5)
            return std::nullopt;
        return QtGrbl::CodeText{ QStringLiteral("Dialect five"),
                                 QStringLiteral("Dialect five details") };
    }
};
// The mapper's lookup (design §5.5, §6 Codes): the dialect's text (GRBL 1.1's while no
// dialect is set), then the connection's enumerated text, then "Unknown"; changed() on every
// change of descriptions or dialect.
template <typename Mapper>
void checkMapperTexts(const QString &grblFirst, const QString &unknown)
{
    Mapper mapper;
    QSignalSpy changed(&mapper, &Mapper::changed);
    QCOMPARE(mapper.getString(1), grblFirst);
    QCOMPARE(mapper.getString(70), unknown);
    QtGrbl::CodeDescriptions descriptions;
    descriptions.insert(1, { QStringLiteral("Enumerated one"), QStringLiteral("One details") });
    descriptions.insert(70, { QStringLiteral("Seventy"), QStringLiteral("Seventy details") });
    mapper.setDescriptions(descriptions);
    QCOMPARE(changed.count(), 1);
    QCOMPARE(mapper.getString(1), grblFirst); // the dialect's own text wins
    QCOMPARE(mapper.getString(70), QString("Seventy"));
    QCOMPARE(mapper.getDetails(70), QString("Seventy details"));
    mapper.clearDescriptions();
    QCOMPARE(changed.count(), 2);
    QCOMPARE(mapper.getString(70), unknown);
    static const TextDialect dialect;
    mapper.setDialect(&dialect);
    QCOMPARE(changed.count(), 3);
    QCOMPARE(mapper.getString(5), QString("Dialect five"));
    QCOMPARE(mapper.getDetails(5), QString("Dialect five details"));
    QCOMPARE(mapper.getString(1), unknown); // no GRBL 1.1 fallback under another dialect
    mapper.setDescriptions(descriptions);
    QCOMPARE(changed.count(), 4);
    QCOMPARE(mapper.getString(1), QString("Enumerated one"));
    QCOMPARE(mapper.getDetails(1), QString("One details"));
    mapper.setDialect(nullptr);
    QCOMPARE(changed.count(), 5);
    QCOMPARE(mapper.getString(1), grblFirst);
    QCOMPARE(mapper.getString(70), QString("Seventy"));
}
} // namespace
void TestStateMachine::mapperErrorTexts()
{
    checkMapperTexts<GrblErrorCodeMapper>("Expected command letter", "Unknown error");
}
void TestStateMachine::mapperAlarmTexts()
{
    checkMapperTexts<GrblAlarmCodeMapper>("Hard limit triggered", "Unknown alarm");
}
// A language switch changes the texts: both mappers say so.
void TestStateMachine::mapperLanguageChange()
{
    auto *language = QtGrbl::GrblLanguage::instance();
    const auto restore = qScopeGuard([language] { language->setLanguage("en"); });
    language->setLanguage("en");
    QSignalSpy errors(GrblErrorCodeMapper::instance(), &GrblErrorCodeMapper::changed);
    QSignalSpy alarms(GrblAlarmCodeMapper::instance(), &GrblAlarmCodeMapper::changed);
    language->setLanguage("de");
    QTRY_VERIFY(errors.count() >= 1);
    QTRY_VERIFY(alarms.count() >= 1);
}
// Texts enumerated after the popup opened ($EE/$EA come late): the open popup re-reads them.
void TestStateMachine::mapperChangedRefreshesPopup()
{
    FakeCodes codes;
    QQuickWindow window;
    window.resize(800, 600);
    window.show();
    QQmlComponent component(qml.get(), QUrl("qrc:/qt/qml/QtGrbl/GrblMessagePopup.qml"));
    QTRY_VERIFY_WITH_TIMEOUT(component.status() != QQmlComponent::Loading, 1000);
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> popup(component.createWithInitialProperties({
        { "serial", QVariant::fromValue(&codes)               },
        { "parent", QVariant::fromValue(window.contentItem()) }
    }));
    QVERIFY2(popup, qPrintable(component.errorString()));
    auto *errors = GrblErrorCodeMapper::instance();
    auto *alarms = GrblAlarmCodeMapper::instance();
    const auto forget = qScopeGuard([errors, alarms] {
        errors->clearDescriptions();
        alarms->clearDescriptions();
    });
    const auto header = [&] { return popup->property("headerText").toString(); };
    const auto details = [&] { return popup->property("detailsText").toString(); };
    codes.setError(70);
    QCOMPARE(header(), QString("Error(70): Unknown error"));
    QtGrbl::CodeDescriptions errorTexts;
    errorTexts.insert(70, { QStringLiteral("Seventy"), QStringLiteral("Seventy details") });
    errors->setDescriptions(errorTexts);
    QTRY_COMPARE(header(), QString("Error(70): Seventy"));
    QCOMPARE(details(), QString("Seventy details"));
    codes.setError(0);
    codes.setAlarm(12);
    QCOMPARE(header(), QString("Alarm(12): Unknown alarm"));
    QtGrbl::CodeDescriptions alarmTexts;
    alarmTexts.insert(12, { QStringLiteral("Twelve"), QStringLiteral("Twelve details") });
    alarms->setDescriptions(alarmTexts);
    QTRY_COMPARE(header(), QString("Alarm(12): Twelve"));
    QCOMPARE(details(), QString("Twelve details"));
    QCOMPARE(popup->property("shown").toString(), QString("alarm"));
    codes.setAlarm(0);
    QTRY_VERIFY(!popup->property("visible").toBool());
}
namespace {
using SettingType = QtGrbl::SettingDescriptor::Type;
QVariant gadgetProperty(const QVariant &gadget, const char *name)
{
    const auto *meta = gadget.metaType().metaObject();
    if (!meta)
        return { };
    const int index = meta->indexOfProperty(name);
    if (index < 0)
        return { };
    return meta->property(index).readOnGadget(gadget.constData());
}
QVariant settingRole(const QtGrbl::GrblSettingsModel &model, int row, const QByteArray &role)
{
    const int key = model.roleNames().key(role, -1);
    if (key < 0 || row < 0)
        return { };
    return model.data(model.index(row), key);
}
// A row's data gadget property ("name", "unit", "value", ...).
QVariant settingField(const QtGrbl::GrblSettingsModel &model, int row, const char *name)
{
    return gadgetProperty(settingRole(model, row, "data"), name);
}
// The row of $id, or -1. The data gadget names it "id" (design §6 Settings); today's
// gadgets call it "code".
int settingRow(const QtGrbl::GrblSettingsModel &model, int id)
{
    for (int row = 0; row < model.rowCount(); ++row) {
        auto value = settingField(model, row, "id");
        if (!value.isValid())
            value = settingField(model, row, "code");
        if (value.isValid() && value.toInt() == id)
            return row;
    }
    return -1;
}
bool editSetting(QtGrbl::GrblSettingsModel &model, int id, const QVariant &value)
{
    const int row = settingRow(model, id);
    const int key = model.roleNames().key("userValue", -1);
    if (row < 0 || key < 0)
        return false;
    return model.setData(model.index(row), value, key);
}
QtGrbl::SettingDescriptor descriptor(int id, int group, const QString &name, SettingType type)
{
    QtGrbl::SettingDescriptor result;
    result.id = id;
    result.group = group;
    result.name = name;
    result.type = type;
    return result;
}
// As grblHAL describes them in $ES/$EG (names and groups abbreviated).
QtGrbl::SettingDescriptor rateDescriptor()
{
    auto result = descriptor(110, 1, "X-axis maximum rate", SettingType::Decimal);
    result.unit = "mm/min";
    result.decimals = 3;
    result.minimum = 1;
    result.maximum = 100000;
    return result;
}
QtGrbl::SettingDescriptor homingDescriptor()
{
    auto result = descriptor(22, 2, "Homing cycle", SettingType::Bitfield);
    result.options = QStringList{ "Enable", "Enable single axis commands",
                                  "Homing on startup required" };
    return result;
}
QtGrbl::SettingDescriptor hostDescriptor()
{
    auto result = descriptor(300, 3, "Hostname", SettingType::String);
    result.maximumLength = 64;
    result.rebootRequired = true;
    return result;
}
QList<QtGrbl::SettingGroup> descriptorGroups()
{
    return { { 1, 0, "Stepper" }, { 2, 0, "Homing" }, { 3, 0, "Networking" } };
}
} // namespace
// Rows come from the descriptors, with their type, group, options, decimals, limits and
// reboot flag as roles; values from applySetting().
void TestStateMachine::settingsDescriptorRows()
{
    QtGrbl::GrblSettingsModel model;
    const auto names = model.roleNames();
    for (const char *role : { "type", "data", "isValid", "isChanged", "userValue", "group",
                              "groupName", "rebootRequired", "options", "decimals", "minimum",
                              "maximum" }) {
        QVERIFY2(names.key(role, -1) >= 0, role);
    }
    model.setDescriptors({ rateDescriptor(), homingDescriptor(), hostDescriptor() },
                         descriptorGroups());
    QCOMPARE(model.rowCount(), 3);
    const int rate = settingRow(model, 110);
    const int homing = settingRow(model, 22);
    const int host = settingRow(model, 300);
    QVERIFY(rate >= 0 && homing >= 0 && host >= 0);
    QCOMPARE(settingRole(model, rate, "type").toInt(), int(SettingType::Decimal));
    QCOMPARE(settingRole(model, homing, "type").toInt(), int(SettingType::Bitfield));
    QCOMPARE(settingRole(model, host, "type").toInt(), int(SettingType::String));
    QCOMPARE(settingRole(model, rate, "group").toInt(), 1);
    QCOMPARE(settingRole(model, homing, "groupName").toString(), QString("Homing"));
    QCOMPARE(settingRole(model, host, "groupName").toString(), QString("Networking"));
    QCOMPARE(settingRole(model, homing, "options").toStringList(), homingDescriptor().options);
    QVERIFY(settingRole(model, rate, "options").toStringList().isEmpty());
    QCOMPARE(settingRole(model, rate, "decimals").toInt(), 3);
    QCOMPARE(settingRole(model, homing, "decimals").toInt(), 0);
    QCOMPARE(settingRole(model, rate, "minimum").toDouble(), 1.0);
    QCOMPARE(settingRole(model, rate, "maximum").toDouble(), 100000.0);
    QVERIFY(settingRole(model, host, "rebootRequired").toBool());
    QVERIFY(!settingRole(model, rate, "rebootRequired").toBool());
    QCOMPARE(settingField(model, host, "name").toString(), QString("Hostname"));
    for (int row : { rate, homing, host })
        QVERIFY(!settingRole(model, row, "isValid").toBool());
    model.applySetting({ 110, "500.000" });
    model.applySetting({ 22, "5" });
    model.applySetting({ 300, "cnc" });
    for (int row : { rate, homing, host })
        QVERIFY(settingRole(model, row, "isValid").toBool());
    QCOMPARE(settingField(model, rate, "value").toDouble(), 500.0);
    QCOMPARE(settingField(model, homing, "value").toInt(), 5);
    QCOMPARE(settingField(model, host, "value").toString(), QString("cnc"));
    QVERIFY(model.changes().isEmpty());
}
// grblHAL's $ES rows for ids of GRBL's table take the built-in translated name and unit;
// type, options, decimals and limits stay from $ES. Other ids keep their own name.
void TestStateMachine::settingsDescriptorOverlay()
{
    auto *language = QtGrbl::GrblLanguage::instance();
    const auto restore = qScopeGuard([language] { language->setLanguage("en"); });
    language->setLanguage("en");
    QtGrbl::GrblSettingsModel model;
    model.setDescriptors({ rateDescriptor(), homingDescriptor(), hostDescriptor() },
                         descriptorGroups());
    const int rate = settingRow(model, 110);
    const int homing = settingRow(model, 22);
    const int host = settingRow(model, 300);
    QVERIFY(rate >= 0 && homing >= 0 && host >= 0);
    QCOMPARE(settingField(model, rate, "name").toString(), QString("Max rate X"));
    QCOMPARE(settingField(model, homing, "name").toString(), QString("Homing cycle"));
    QCOMPARE(settingRole(model, homing, "type").toInt(), int(SettingType::Bitfield));
    QCOMPARE(settingRole(model, homing, "options").toStringList(), homingDescriptor().options);
    QCOMPARE(settingRole(model, rate, "maximum").toDouble(), 100000.0);
    language->setLanguage("de");
    QCOMPARE(settingField(model, rate, "name").toString(), QString("Max. Geschwindigkeit X"));
    QCOMPARE(settingField(model, homing, "name").toString(), QString("Referenzfahrt"));
    QCOMPARE(settingField(model, rate, "unit").toString(),
             QCoreApplication::translate("GrblSettingsModel", "mm/min"));
    QCOMPARE(settingField(model, host, "name").toString(), QString("Hostname"));
}
// A value without a descriptor is listed as a String row named $<id>, once.
void TestStateMachine::settingsDescriptorUnknownIds()
{
    QtGrbl::GrblSettingsModel model;
    model.setDescriptors({ rateDescriptor() }, descriptorGroups());
    QCOMPARE(model.rowCount(), 1);
    model.applySetting({ 481, "7" });
    QCOMPARE(model.rowCount(), 2);
    const int unknown = settingRow(model, 481);
    QVERIFY(unknown >= 0);
    QCOMPARE(settingRole(model, unknown, "type").toInt(), int(SettingType::String));
    QCOMPARE(settingField(model, unknown, "name").toString(), QString("$481"));
    QVERIFY(settingRole(model, unknown, "isValid").toBool());
    QCOMPARE(settingField(model, unknown, "value").toString(), QString("7"));
    model.applySetting({ 481, "8" });
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(settingField(model, settingRow(model, 481), "value").toString(), QString("8"));
}
// GRBL's built-in table: $0 at least 3 µs (settings.c, error:6), the byte masks at most 255,
// decimals as GRBL reports them (report.c: $30/$31 without, others with 3).
void TestStateMachine::settingsDescriptorBuiltInLimits()
{
    QtGrbl::GrblSettingsModel model;
    model.setDescriptors(QtGrbl::grblBuiltInSettings(), { });
    QCOMPARE(model.rowCount(), 34);
    const int pulse = settingRow(model, 0);
    QVERIFY(pulse >= 0);
    QCOMPARE(settingRole(model, pulse, "minimum").toDouble(), 3.0);
    QCOMPARE(settingRole(model, pulse, "decimals").toInt(), 0);
    for (int mask : { 2, 3, 10, 23 }) {
        const int row = settingRow(model, mask);
        QVERIFY2(row >= 0, qPrintable(QString::number(mask)));
        QCOMPARE(settingRole(model, row, "maximum").toDouble(), 255.0);
    }
    QCOMPARE(settingRole(model, settingRow(model, 100), "decimals").toInt(), 3);
    QCOMPARE(settingRole(model, settingRow(model, 11), "decimals").toInt(), 3);
    QCOMPARE(settingRole(model, settingRow(model, 30), "decimals").toInt(), 0);
    model.applySetting({ 0, "10" });
    model.applySetting({ 2, "0" });
    editSetting(model, 0, "2");
    editSetting(model, 2, "256");
    QVERIFY(model.changes().isEmpty());
}
// changes(): the edits that differ from the controller's values, as raw text at the
// setting's precision (the backend orders them).
void TestStateMachine::settingsDescriptorChanges()
{
    QtGrbl::GrblSettingsModel model;
    model.setDescriptors({ rateDescriptor(), homingDescriptor(), hostDescriptor() },
                         descriptorGroups());
    model.applySetting({ 110, "500.000" });
    model.applySetting({ 22, "1" });
    model.applySetting({ 300, "cnc" });
    QVERIFY(editSetting(model, 110, "750.5"));
    QVERIFY(editSetting(model, 22, "5"));
    QVERIFY(editSetting(model, 300, "router"));
    auto changes = model.changes();
    std::sort(changes.begin(), changes.end(),
              [](const auto &a, const auto &b) { return a.id < b.id; });
    QCOMPARE(changes.size(), 3);
    QCOMPARE(changes.at(0).id, 22);
    QCOMPARE(changes.at(0).value, QString("5"));
    QCOMPARE(changes.at(1).id, 110);
    QCOMPARE(changes.at(1).value, QString("750.500"));
    QCOMPARE(changes.at(2).id, 300);
    QCOMPARE(changes.at(2).value, QString("router"));
    QVERIFY(settingRole(model, settingRow(model, 110), "isChanged").toBool());
    // Back to the controller's value: no change.
    editSetting(model, 110, "500");
    QCOMPARE(model.changes().size(), 2);
    model.resetChanges();
    QVERIFY(model.changes().isEmpty());
}
// Text, password and address settings go out as typed or not at all: text the transport's
// line cleaner would change (a comment, ';', realtime characters, bytes outside printable
// ASCII, surrounding blanks) is no edit, so Apply never stores another value.
void TestStateMachine::settingsTextRefusesCleanedLines_data()
{
    QTest::addColumn<int>("type");
    QTest::addColumn<QString>("text");
    QTest::addColumn<bool>("accepted");
    const auto rows = [](const char *name, SettingType type) {
        const auto row = [name, type](const char *tag, const QString &text, bool accepted) {
            QTest::addRow("%s %s", name, tag) << int(type) << text << accepted;
        };
        row("plain", QStringLiteral("router-1.local"), true);
        row("inner space", QStringLiteral("my router"), true);
        row("punctuation", QStringLiteral("a#b$c%d&e*f+g=h@i"), true);
        row("comment", QStringLiteral("abc(def)ghi"), false);
        row("semicolon", QStringLiteral("abc;ghi"), false);
        row("status", QStringLiteral("abc?"), false);
        row("hold", QStringLiteral("abc!"), false);
        row("resume", QStringLiteral("a~b"), false);
        row("tab", QStringLiteral("a\tb"), false);
        row("leading blank", QStringLiteral(" abc"), false);
        row("latin1", QStringLiteral("stra\u00DFe"), false);
        row("cyrillic", QStringLiteral("\u0444"), false);
    };
    rows("string", SettingType::String);
    rows("password", SettingType::Password);
    QTest::addRow("ipv4 plain") << int(SettingType::IPv4) << QStringLiteral("192.168.5.1") << true;
    QTest::addRow("ipv4 comment") << int(SettingType::IPv4) << QStringLiteral("192.168.5.1(x)")
                                  << false;
}
void TestStateMachine::settingsTextRefusesCleanedLines()
{
    QFETCH(int, type);
    QFETCH(QString, text);
    QFETCH(bool, accepted);
    QtGrbl::GrblSettingsModel model;
    auto setting = descriptor(300, 3, "Text", SettingType(type));
    model.setDescriptors({ setting }, descriptorGroups());
    model.applySetting({ 300, "0.0.0.0" });
    editSetting(model, 300, text);
    QCOMPARE(model.changes().size(), accepted ? 1 : 0);
    QCOMPARE(model.serialize(QtGrbl::GrblSettingsModel::SerializeMode::Changed).size(),
             accepted ? 1 : 0);
}
// .sgrbl export over descriptors: "$<id>=<raw value>" for every type, unknown ids and ids
// above 255 included; rows without a value are not written (design §6 Settings).
void TestStateMachine::settingsDescriptorSerialize()
{
    using Mode = QtGrbl::GrblSettingsModel::SerializeMode;
    QtGrbl::GrblSettingsModel model;
    auto unread = rateDescriptor();
    unread.id = 111;
    model.setDescriptors({ rateDescriptor(), unread, homingDescriptor(), hostDescriptor() },
                         descriptorGroups());
    model.applySetting({ 110, "500.000" });
    model.applySetting({ 22, "1" });
    model.applySetting({ 300, "cnc" });
    model.applySetting({ 481, "7" }); // No descriptor: a String row.
    const auto sorted = [](QList<QByteArray> lines) {
        std::sort(lines.begin(), lines.end());
        return lines;
    };
    const QList<QByteArray> saved{ "$110=500.000", "$22=1", "$300=cnc", "$481=7" };
    QCOMPARE(sorted(model.serialize(Mode::Saved)), sorted(saved));
    QCOMPARE(sorted(model.serialize(Mode::All)), sorted(saved));
    QVERIFY(model.serialize(Mode::Changed).isEmpty());

    QVERIFY(editSetting(model, 110, "750.5"));
    QVERIFY(editSetting(model, 22, "5"));
    QVERIFY(editSetting(model, 300, "router"));
    QCOMPARE(sorted(model.serialize(Mode::Saved)), sorted(saved));
    QCOMPARE(sorted(model.serialize(Mode::All)),
             sorted({ "$110=750.500", "$22=5", "$300=router", "$481=7" }));
    QCOMPARE(sorted(model.serialize(Mode::Changed)),
             sorted({ "$110=750.500", "$22=5", "$300=router" }));
}
// Every descriptor type gets a delegate in the settings dialog; numeric ones take minimum,
// maximum and decimals from the model.
void TestStateMachine::settingsDescriptorDelegates()
{
    auto *model = QtGrbl::GrblEngine::instance()->settings();
    const auto restore = qScopeGuard([model] {
        model->setDescriptors(QtGrbl::grblBuiltInSettings(), { });
        model->clear();
    });
    const QList<std::pair<SettingType, QString>> types{
        { SettingType::Bool,              "Test bool"               },
        { SettingType::Bitfield,          "Test bitfield"           },
        { SettingType::ExclusiveBitfield, "Test exclusive bitfield" },
        { SettingType::RadioButtons,      "Test radio buttons"      },
        { SettingType::AxisMask,          "Test axis mask"          },
        { SettingType::Integer,           "Test integer"            },
        { SettingType::Decimal,           "Test decimal"            },
        { SettingType::String,            "Test string"             },
        { SettingType::Password,          "Test password"           },
        { SettingType::IPv4,              "Test address"            }
    };
    QList<QtGrbl::SettingDescriptor> descriptors;
    for (int i = 0; i < types.size(); ++i) {
        auto item = descriptor(400 + i, 1, types.at(i).second, types.at(i).first);
        if (item.type == SettingType::Bitfield || item.type == SettingType::ExclusiveBitfield
            || item.type == SettingType::RadioButtons || item.type == SettingType::AxisMask) {
            item.options = QStringList{ "A", "B", "C" };
        }
        if (item.type == SettingType::Integer) {
            item.minimum = 1;
            item.maximum = 1000;
        }
        if (item.type == SettingType::Decimal) {
            item.decimals = 2;
            item.minimum = 0.5;
            item.maximum = 99.5;
        }
        descriptors << item;
    }
    model->setDescriptors(descriptors, descriptorGroups());
    const QStringList values{ "1",  "5",    "2",    "1",      "3",
                              "10", "2.50", "text", "secret", "192.168.1.2" };
    for (int i = 0; i < values.size(); ++i)
        model->applySetting({ 400 + i, values.at(i) });
    QCOMPARE(model->rowCount(), int(types.size()));

    auto object = createMainWindow();
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    QVERIFY(object);
    auto *dialog = object->findChild<QObject *>("settingsDialog");
    QVERIFY(dialog);
    QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
    QTRY_VERIFY(dialog->property("opened").toBool());
    const auto close = qScopeGuard([dialog] { QMetaObject::invokeMethod(dialog, "close"); });
    std::function<void(QQuickItem *, QList<QQuickItem *> &)> collect =
            [&collect](QQuickItem *item, QList<QQuickItem *> &items) {
                if (!item)
                    return;
                items.append(item);
                for (auto *child : item->childItems())
                    collect(child, items);
            };
    QList<QQuickItem *> content;
    collect(dialog->property("contentItem").value<QQuickItem *>(), content);
    QQuickItem *list = nullptr;
    for (auto *item : content) {
        if (item->inherits("QQuickListView"))
            list = item;
    }
    QVERIFY(list);
    for (int i = 0; i < types.size(); ++i) {
        const auto &name = types.at(i).second;
        const int row = settingRow(*model, 400 + i);
        QVERIFY2(row >= 0, qPrintable(name));
        QVERIFY(QMetaObject::invokeMethod(list, "positionViewAtIndex", Q_ARG(int, row),
                                          Q_ARG(int, 0)));
        QQuickItem *delegate = nullptr;
        QTRY_VERIFY2(QMetaObject::invokeMethod(list, "itemAtIndex",
                                               Q_RETURN_ARG(QQuickItem *, delegate),
                                               Q_ARG(int, row))
                             && delegate,
                     qPrintable(name));
        QList<QQuickItem *> items;
        collect(delegate, items);
        QObject *validator = nullptr;
        bool named = false;
        for (auto *item : items) {
            if (item->property("name").toString() == name
                || item->property("text").toString() == name) {
                named = true;
            }
            if (!validator)
                validator = item->property("validator").value<QObject *>();
        }
        QVERIFY2(named, qPrintable(name));
        if (types.at(i).first == SettingType::Integer) {
            QVERIFY2(validator, qPrintable(name));
            QCOMPARE(validator->property("bottom").toInt(), 1);
            QCOMPARE(validator->property("top").toInt(), 1000);
        }
        if (types.at(i).first == SettingType::Decimal) {
            QVERIFY2(validator, qPrintable(name));
            QCOMPARE(validator->property("bottom").toDouble(), 0.5);
            QCOMPARE(validator->property("top").toDouble(), 99.5);
            QCOMPARE(validator->property("decimals").toInt(), 2);
        }
    }
}
// grblHAL's labelled bitfields ($10: twelve labels, $22: eight) in the settings dialog: the
// name on top, every check box below it and inside the row's width, the row as high as its
// wrapped boxes; a radio button choice ($32) stays on one row. Integer limits beyond 32 bits
// (a uint32 maximum) reach the int field's validator clamped, not wrapped negative.
void TestStateMachine::settingsGrblHalLayout()
{
    auto *model = QtGrbl::GrblEngine::instance()->settings();
    const auto restore = qScopeGuard([model] {
        model->setDescriptors(QtGrbl::grblBuiltInSettings(), { });
        model->clear();
    });
    QFile file(QStringLiteral(QTGRBL_GRBLHAL_DATA_DIR "/es.txt"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QList<QtGrbl::SettingDescriptor> descriptors;
    for (const auto &line : file.readAll().split('\n')) {
        if (const auto setting = QtGrbl::GrblParsers::parseSettingDescription(line.trimmed()))
            descriptors << *setting;
    }
    QtGrbl::SettingDescriptor wide;
    wide.id = 998;
    wide.name = QStringLiteral("Wide integer");
    wide.type = SettingType::Integer;
    wide.minimum = -1e10;
    wide.maximum = 4294967295.0;
    QtGrbl::SettingDescriptor mask = wide;
    mask.id = 999;
    mask.name = QStringLiteral("Wide mask");
    mask.type = SettingType::Bitfield;
    mask.minimum.reset();
    descriptors << wide << mask;
    model->setDescriptors(descriptors, { });
    model->applySetting({ 10, "511" });
    model->applySetting({ 22, "5" });
    model->applySetting({ 32, "1" });

    auto object = createMainWindow();
    const auto clearWarnings = qScopeGuard([this] { warnings->clear(); });
    QVERIFY(object);
    auto *dialog = object->findChild<QObject *>("settingsDialog");
    QVERIFY(dialog);
    QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
    QTRY_VERIFY(dialog->property("opened").toBool());
    const auto close = qScopeGuard([dialog] { QMetaObject::invokeMethod(dialog, "close"); });
    std::function<void(QQuickItem *, QList<QQuickItem *> &)> collect =
            [&collect](QQuickItem *item, QList<QQuickItem *> &items) {
                if (!item)
                    return;
                items.append(item);
                for (auto *child : item->childItems())
                    collect(child, items);
            };
    QList<QQuickItem *> content;
    collect(dialog->property("contentItem").value<QQuickItem *>(), content);
    QQuickItem *list = nullptr;
    for (auto *item : content) {
        if (item->inherits("QQuickListView"))
            list = item;
    }
    QVERIFY(list);
    const auto delegateOf = [list, model](int id) {
        QQuickItem *delegate = nullptr;
        const int row = settingRow(*model, id);
        QMetaObject::invokeMethod(list, "positionViewAtIndex", Q_ARG(int, row), Q_ARG(int, 0));
        QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, delegate),
                                  Q_ARG(int, row));
        return delegate;
    };
    for (const int id : { 10, 22 }) {
        const auto setting = std::find_if(descriptors.cbegin(), descriptors.cend(),
                                          [id](const auto &item) { return item.id == id; });
        QVERIFY(setting != descriptors.cend());
        QQuickItem *delegate = nullptr;
        QTRY_VERIFY((delegate = delegateOf(id)) != nullptr);
        QTRY_VERIFY2(delegate->height() > 50, qPrintable(setting->name));
        // The shown name: GRBL's own (translated) for the ids of its table.
        const auto shown = settingField(*model, settingRow(*model, id), "name").toString();
        QList<QQuickItem *> items;
        collect(delegate, items);
        QQuickItem *name = nullptr;
        QList<QQuickItem *> boxes;
        for (auto *item : std::as_const(items)) {
            if (!item->isVisible())
                continue;
            if (item->inherits("QQuickCheckBox"))
                boxes << item;
            else if (item->property("text").toString() == shown)
                name = item;
        }
        QVERIFY2(name, qPrintable(shown));
        QCOMPARE(boxes.size(), setting->options.size());
        const auto nameRect = name->mapRectToItem(delegate, name->boundingRect());
        for (auto *box : std::as_const(boxes)) {
            const auto rect = box->mapRectToItem(delegate, box->boundingRect());
            const auto label = box->property("text").toString();
            QVERIFY2(rect.left() >= 0 && rect.right() <= delegate->width() + 0.5,
                     qPrintable(label));
            QVERIFY2(rect.top() >= nameRect.bottom() - 0.5, qPrintable(label));
            QVERIFY2(rect.bottom() <= delegate->height() + 0.5, qPrintable(label));
        }
    }
    QQuickItem *mode = nullptr;
    QTRY_VERIFY((mode = delegateOf(32)) != nullptr);
    QCOMPARE(mode->height(), 50.0);
    for (const auto &[id, bottom] : { std::pair{ 998, -2147483648.0 }, std::pair{ 999, 0.0 } }) {
        QQuickItem *delegate = nullptr;
        QTRY_VERIFY((delegate = delegateOf(id)) != nullptr);
        QList<QQuickItem *> items;
        collect(delegate, items);
        QObject *validator = nullptr;
        for (auto *item : std::as_const(items)) {
            if (!validator && item->isVisible())
                validator = item->property("validator").value<QObject *>();
        }
        QVERIFY2(validator, qPrintable(QString::number(id)));
        QCOMPARE(validator->property("bottom").toDouble(), bottom);
        QCOMPARE(validator->property("top").toDouble(), 2147483647.0);
    }
}
int main(int argc, char **argv)
{
    QTemporaryDir directory;
    qputenv("XDG_DATA_HOME", directory.path().toUtf8());
    qputenv("QT_QUICK_CONTROLS_STYLE", "Fusion");
    QGuiApplication app(argc, argv);
    QFontDatabase::addApplicationFont(":/qtgrbl/fonts/DSEG14.ttf");
    TestStateMachine test;
    return QTest::qExec(&test, argc, argv);
}
#include "test_statemachine.moc"
