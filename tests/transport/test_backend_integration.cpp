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

// GrblFamilyBackend and GrblEngine wired by MachineBackendHost (not threaded) against the PTY
// simulator: identification, the handshake's command order (design §6 "Identification in the
// backend"), the dialects' rules and states. GRBL 1.1 cases are named grbl*, grblHAL cases
// grblHal*.

#include "../support/simulatedgrbl.h"
#include "backendselection.h"
#include "grblalarmcodemapper.h"
#include "grblconnection.h"
#include "grblconsole.h"
#include "grblengine.h"
#include "grblfamilybackend.h"
#include "grblgcodestate.h"
#include "grblserial.h"
#include "grblsettingsmodel.h"
#include "machine/grbldialects.h"
#include "machinebackendhost.h"
#include <QFile>
#include <QGuiApplication>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <algorithm>
#include <memory>

using namespace QtGrbl;

// Runs a helper that checks with QVERIFY/QCOMPARE, and ends the test if it failed.
#define CHECKED(call)                                                                              \
    do {                                                                                           \
        call;                                                                                      \
        if (QTest::currentTestFailed())                                                            \
            return;                                                                                \
    } while (false)

namespace {
// The handshake of each dialect when nothing defers it (design §6): $I, the enumerations
// with grblHAL's ENUMS, $ES before $$ when settings are described, then $G.
constexpr QByteArrayView GrblHandshakeCommands[] = { "$I", "$$", "$G" };
constexpr QByteArrayView GrblHalHandshakeCommands[] = { "$I", "$EA", "$EE", "$EG",
                                                       "$ES", "$$", "$G" };

// The commands as the simulator records them, to compare with its list.
template <std::size_t N>
QByteArrayList commandList(const QByteArrayView (&commands)[N])
{
    QByteArrayList list;
    for (const auto command : commands)
        list.append(command.toByteArray());
    return list;
}

QByteArrayList GrblHandshake()
{
    return commandList(GrblHandshakeCommands);
}

QByteArrayList GrblHalHandshake()
{
    return commandList(GrblHalHandshakeCommands);
}
// Short: a test must fail, never hang.
constexpr int Timeout = 3000;
// Long enough for a few 200 ms status polls: nothing more may be sent meanwhile.
constexpr int Settle = 500;
// An A: report asks for $G within this; a deduplicated one stays quiet as long.
constexpr int AccessoryRefreshWait = 2000;
// No (further) $G over this after an A: report was handled.
constexpr int AccessoryQuietWait = 1000;
constexpr QByteArrayView ModalQuery = "$G";
constexpr QLatin1StringView AccessoriesRefusal("spindle and coolant");
constexpr QByteArrayView ProbeWord = "G38.2";
// The probe session's setup line.
constexpr QByteArrayView ProbeSetup = "G21 G90 G94 M5";

// accessoryReportRefreshesModalState's scenarios (rows).
enum class AccessoryCase {
    CoolantOn,
    SpindleOn,
    Agreeing,
    NotIdle,
    PermanentMismatch,
    RepeatAfterModalChange,
    GrblHalEmptyOff,
    DistinctMismatch,
    RepeatAfterAgreeing,
};

template<typename T>
T lastArgument(const QSignalSpy &spy, int index = 0)
{
    return spy.isEmpty() ? T{ } : spy.last().at(index).value<T>();
}
bool hasDescriptor(const QList<SettingDescriptor> &settings, int id)
{
    return std::any_of(settings.cbegin(), settings.cend(),
                       [id](const SettingDescriptor &setting) { return setting.id == id; });
}
SettingDescriptor descriptor(const QList<SettingDescriptor> &settings, int id)
{
    for (const auto &setting : settings) {
        if (setting.id == id)
            return setting;
    }
    return { };
}
// Console records that hold text (the dialect mismatch note).
int consoleRecords(const QString &text)
{
    const auto *console = GrblConsole::instance();
    int count = 0;
    for (int row = 0; row < console->rowCount(); ++row) {
        const auto log = console->data(console->index(row), GrblConsole::LogRole).toString();
        count += log.contains(text) ? 1 : 0;
    }
    return count;
}
} // namespace

Q_DECLARE_METATYPE(AccessoryCase)
Q_DECLARE_METATYPE(SimulatedGrbl::Dialect)

class TestBackendIntegration : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void cleanup();

    void grblIdentifiesWithoutBanner();
    void grblIdentifiesWithBanner();
    void grblIdentifyDeferredWhileJogging();
    void grblIdentifyErrorStillIdentifies();
    void grblIdentifyTimeoutKeepsOrder();
    void grblRebootIdentifiesBeforeRefresh();
    void grblIdentifyLostReplyFallsBack();
    void grblIdentifyLateReplyNoResync();
    void grblIdentifyAlarmRetries();
    void grblHalEnumerationAlarmRetries();

    void grblHalConnectOrder();
    void grblHalIdentifiesInAlarm();
    void grblHalLateIdentifyRereadsSettings();
    void grblHalRebootIdentifiesFirst();
    void grblHalForcedGrblDetectsGrblHal();
    void grblHalOfflineChoiceDescribes();
    void grblHalSettingsRoundTrip();
    void grblHalLongJobLine();
    void grblHalProbeScanFourAxes();
    void grblHalFindZeroFourAxes();
    void grblHalStopDuringToolResets();
    void grblHalReconnectGrblClearsIdentity();
    void grblHalMismatchNotedOncePerConnection();
    void grblHalRebootIntoGrblDropsEnumerations();
    void grblHalDisconnectWhileConnectingClearsSettings();

    void accessoryReportRefreshesModalState_data();
    void accessoryReportRefreshesModalState();
    void accessoryReportBlocksProbing_data();
    void accessoryReportBlocksProbing();
    void accessoryRefreshAfterResetBanner();
    void accessoryRefreshAfterFailedLine();
    void accessoryRefreshWaitsForTransport();

private:
    // Opens the simulator's port through the backend, as GrblConnection does, and lets a
    // board that resets on open send its banner.
    void openPort();
    // GrblStateMachine's connecting state: status, then identify, settings, modal state.
    void handshake();
    // The simulator received exactly expected, and nothing more follows.
    void expectCommands(const QByteArrayList &expected);
    // A connected, identified grblHAL (or GRBL 1.1) with its handshake done.
    void connectIdentified(SimulatedGrbl::Dialect dialect, int axes = 3);
    // A new simulated board for the next connection.
    void replaceBoard(SimulatedGrbl::Dialect dialect);
    // The $G lines the simulator received since its commands were last cleared.
    int modalQueries() const;
    // A console line with the simulator's $G reporting accessories: its own refresh ($G)
    // done and shown by the engine's modal state; the commands cleared afterwards.
    void consoleModalChange(const QString &line, const QByteArray &accessories);
    // Exactly count $G within wait, and no more over the following settle time.
    void expectModalQueries(int count, int wait, int settle);
    // M5 M9 known, then a flood coolant reported (A:F) that $G does not confirm: the one
    // refresh it asks for; the commands cleared afterwards.
    void permanentMismatch();

    std::unique_ptr<SimulatedGrbl> m_fake;
    std::unique_ptr<GrblEngine> m_engine;
    std::unique_ptr<MachineBackendHost> m_host;
    GrblFamilyBackend *m_backend = nullptr; // Owned by m_host.
    QTemporaryDir m_directory;
};

void TestBackendIntegration::initTestCase()
{
    registerMachineTypes();
    BackendSelection::instance()->setSettingsPath(m_directory.filePath("appearance.ini"));
}

void TestBackendIntegration::init()
{
    m_fake = std::make_unique<SimulatedGrbl>();
    QVERIFY2(!m_fake->portName.isEmpty(), "Unable to create local PTY simulator");
    m_engine = std::make_unique<GrblEngine>();
    m_engine->probe()->clear();
    QVERIFY(m_engine->probe()->configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
    GrblConsole::instance()->clear();
    m_host = std::make_unique<MachineBackendHost>();
    m_host->setFacades(m_engine.get(), GrblConnection::instance(), GrblConsole::instance());
    auto backend = std::make_unique<GrblFamilyBackend>();
    m_backend = backend.get();
    m_host->start(std::move(backend), false);
    QCOMPARE(m_host->backend(), m_backend);
}

void TestBackendIntegration::cleanup()
{
    auto *selection = BackendSelection::instance();
    selection->detach();
    selection->setSelected(QStringLiteral("auto"));
    if (m_engine)
        m_engine->cancelOperation();
    if (m_backend && m_backend->isConnected())
        m_backend->disconnectPort();
    m_host.reset();
    m_backend = nullptr;
    m_engine.reset();
    m_fake.reset();
}

void TestBackendIntegration::openPort()
{
    QVERIFY(m_backend->connectPort(m_fake->portName));
    QVERIFY(m_backend->isConnected());
    // The transport the backend owns (nullptr before plan I6).
    QVERIFY(m_backend->serial());
    QVERIFY(m_backend->serial()->isConnected());
    m_fake->portOpened();
}

void TestBackendIntegration::handshake()
{
    QSignalSpy status(m_backend, &MachineBackend::statusReported);
    m_engine->subscribeStatusUpdate();
    QTRY_VERIFY_WITH_TIMEOUT(!status.isEmpty(), Timeout);
    m_engine->identify();
    m_engine->requestSettings();
    m_engine->updateGCodeState();
}

void TestBackendIntegration::expectCommands(const QByteArrayList &expected)
{
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->commands, expected, Timeout);
    QTest::qWait(Settle);
    QCOMPARE(m_fake->commands, expected);
}

void TestBackendIntegration::connectIdentified(SimulatedGrbl::Dialect dialect, int axes)
{
    m_fake->dialect = dialect;
    m_fake->axes = axes;
    CHECKED(openPort());
    CHECKED(handshake());
    CHECKED(expectCommands(dialect == SimulatedGrbl::Dialect::GrblHal ? GrblHalHandshake()
                                                                      : GrblHandshake()));
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->identified(), Timeout);
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->settingsLoaded(), Timeout);
}

void TestBackendIntegration::replaceBoard(SimulatedGrbl::Dialect dialect)
{
    m_fake = std::make_unique<SimulatedGrbl>();
    QVERIFY(!m_fake->portName.isEmpty());
    m_fake->dialect = dialect;
}

// A board that does not reset on open (no banner): the connect sends today's commands plus
// $I first, and the identity is GRBL's.
void TestBackendIntegration::grblIdentifiesWithoutBanner()
{
    QSignalSpy identified(m_backend, &MachineBackend::identified);
    CHECKED(openPort());
    CHECKED(handshake());
    CHECKED(expectCommands(GrblHandshake()));
    QCOMPARE(identified.size(), 1);
    const auto identity = lastArgument<MachineIdentity>(identified);
    QCOMPARE(identity.dialectId, QStringLiteral("grbl"));
    QCOMPARE(identity.detectedDialectId, QStringLiteral("grbl"));
    QCOMPARE(identity.firmware, QStringLiteral("Grbl"));
    QCOMPARE(identity.version, QStringLiteral("1.1h"));
    QCOMPARE(identity.build, QStringLiteral("20190825"));
    QCOMPARE(identity.axes, QStringLiteral("XYZ"));
    const auto capabilities = lastArgument<MachineCapabilities>(identified, 1);
    QVERIFY(!capabilities.settingDescriptions);
    QVERIFY(!capabilities.codeDescriptions);
    QCOMPARE(capabilities.job.lineLimit, 79);
    QCOMPARE(m_backend->dialect().id(), QStringLiteral("grbl"));
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->identified(), Timeout);
    QVERIFY2(m_engine->firmware().contains(QStringLiteral("1.1h")),
             qPrintable(m_engine->firmware()));
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->settingsLoaded(), Timeout);
}

// An AVR board resets when its port opens: the banner's identify and refresh and the
// handshake's requests make one $I, then $$ and $G once each.
void TestBackendIntegration::grblIdentifiesWithBanner()
{
    m_fake->resetsOnOpen = true;
    // $I stays unanswered until the handshake has asked too, so the banner's refresh cannot
    // finish before the handshake's requests whatever the event loop's timing.
    m_fake->heldReplies = { "$I" };
    QSignalSpy identified(m_backend, &MachineBackend::identified);
    CHECKED(openPort());
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("$I"), Timeout);
    // The handshake asks before any status report: nothing goes ahead of $I.
    m_engine->identify();
    m_engine->requestSettings();
    m_engine->updateGCodeState();
    m_engine->subscribeStatusUpdate();
    m_fake->releaseReplies();
    CHECKED(expectCommands(GrblHandshake()));
    QCOMPARE(identified.size(), 1);
    const auto identity = lastArgument<MachineIdentity>(identified);
    QCOMPARE(identity.dialectId, QStringLiteral("grbl"));
    QCOMPARE(identity.detectedDialectId, QStringLiteral("grbl"));
    QCOMPARE(identity.version, QStringLiteral("1.1h"));
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->identified(), Timeout);
}

// Connected while jogging: the handshake reads settings and modal state at once (as today),
// $I waits for the first Idle report; GRBL describes no settings, so nothing is re-read.
void TestBackendIntegration::grblIdentifyDeferredWhileJogging()
{
    m_fake->injectedState = "Jog";
    CHECKED(openPort());
    QSignalSpy status(m_backend, &MachineBackend::statusReported);
    m_engine->subscribeStatusUpdate();
    QTRY_VERIFY_WITH_TIMEOUT(!status.isEmpty(), Timeout);
    QCOMPARE(lastArgument<MachineStatus>(status).state, MachineState::Jog);
    m_engine->requestSettings();
    m_engine->updateGCodeState();
    m_engine->identify();
    CHECKED(expectCommands({ "$$", "$G" }));
    QVERIFY(!m_engine->identified());
    m_fake->injectedState.clear();
    CHECKED(expectCommands({ "$$", "$G", "$I" }));
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->identified(), Timeout);
}

// error: on $I: identified anyway (GRBL 1.1 by default, empty build), not asked again; the
// waiting settings and modal state follow once the error is dismissed.
void TestBackendIntegration::grblIdentifyErrorStillIdentifies()
{
    m_fake->identifyError = 3;
    QSignalSpy identified(m_backend, &MachineBackend::identified);
    CHECKED(openPort());
    CHECKED(handshake());
    QTRY_COMPARE_WITH_TIMEOUT(identified.size(), 1, Timeout);
    const auto identity = lastArgument<MachineIdentity>(identified);
    QCOMPARE(identity.dialectId, QStringLiteral("grbl"));
    QVERIFY(identity.build.isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->identified(), Timeout);
    // As the user dismisses the error popup (GrblSerial stops sending on an error).
    if (m_backend->transportStatus() == TransportStatus::Error)
        m_backend->clearError();
    CHECKED(expectCommands(GrblHandshake()));
    QCOMPARE(identified.size(), 1);
}

// $I unanswered for longer than the handshake waits: settings and modal state, asked again
// by its fallbacks, stay behind $I and go once each after the late reply.
void TestBackendIntegration::grblIdentifyTimeoutKeepsOrder()
{
    m_fake->heldReplies = { "$I" };
    CHECKED(openPort());
    CHECKED(handshake());
    CHECKED(expectCommands({ "$I" }));
    QVERIFY(!m_engine->identified());
    // GrblStateMachine's identifyDelay ran out: readSettings, then readGCodeState.
    m_engine->requestSettings();
    m_engine->updateGCodeState();
    CHECKED(expectCommands({ "$I" }));
    m_fake->releaseReplies();
    CHECKED(expectCommands(GrblHandshake()));
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->identified(), Timeout);
}

// A reboot (banner) with a settings read unanswered: $I goes first, then the $$ asked again
// and the $G of the refresh.
void TestBackendIntegration::grblRebootIdentifiesBeforeRefresh()
{
    CHECKED(connectIdentified(SimulatedGrbl::Dialect::Grbl11));
    m_fake->heldReplies = { "$$" };
    m_engine->requestSettings();
    CHECKED(expectCommands(GrblHandshake() + QByteArrayList{ "$$" }));
    m_fake->commands.clear();
    m_fake->heldReplies.clear();
    m_fake->reboot(); // Drops the held $$ unanswered.
    CHECKED(expectCommands(GrblHandshake()));
}

// $I's reply never comes (its newline lost) while status reports go on: the backend's
// identification deadline completes the line with a newline, whose ok identifies without
// build info; the waiting settings and modal state follow in order.
void TestBackendIntegration::grblIdentifyLostReplyFallsBack()
{
    constexpr int IdentifyTimeout = 3000; // GrblFamilyBackend's.
    m_fake->heldReplies = { "$I" };
    QSignalSpy identified(m_backend, &MachineBackend::identified);
    CHECKED(openPort());
    CHECKED(handshake());
    CHECKED(expectCommands({ "$I" }));
    QVERIFY(identified.isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(identified.size(), 1, IdentifyTimeout + Timeout);
    const auto identity = lastArgument<MachineIdentity>(identified);
    QCOMPARE(identity.dialectId, QStringLiteral("grbl"));
    QVERIFY(identity.build.isEmpty());
    CHECKED(expectCommands({ "$I", "", "$$", "$G" }));
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->identified(), Timeout);
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->settingsLoaded(), Timeout);
}

// The deadline asked for status to resync $I, but $I's reply came first: the next query
// ($$) is not given the newline meant for $I (its extra ok would acknowledge a later line).
void TestBackendIntegration::grblIdentifyLateReplyNoResync()
{
    constexpr int IdentifyTimeout = 3000; // GrblFamilyBackend's.
    m_fake->heldReplies = { "$I" };
    CHECKED(openPort());
    CHECKED(handshake());
    CHECKED(expectCommands({ "$I" }));
    m_fake->answerStatus = false; // The deadline's status request stays unanswered.
    QTest::qWait(IdentifyTimeout + Settle);
    QCOMPARE(m_fake->commands, QByteArrayList{ "$I" });
    m_fake->releaseReplies(); // $I's reply, late.
    m_fake->heldReplies = { "$$" };
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("$$"), Timeout);
    m_fake->answerStatus = true; // Now Idle reports arrive while $$ is awaited.
    QTest::qWait(2 * Settle);
    QCOMPARE(m_fake->commands, (QByteArrayList{ "$I", "$$" }));
    m_fake->releaseReplies();
    CHECKED(expectCommands({ "$I", "$$", "$G" }));
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->settingsLoaded(), Timeout);
}

// An alarm interrupting $I fails it without refusing it: no identity until the unlock's
// reset, then $I again (a grblHAL without a banner stays grblHAL).
void TestBackendIntegration::grblIdentifyAlarmRetries()
{
    m_fake->dialect = SimulatedGrbl::Dialect::GrblHal;
    m_fake->heldReplies = { "$I" };
    QSignalSpy identified(m_backend, &MachineBackend::identified);
    CHECKED(openPort());
    CHECKED(handshake());
    CHECKED(expectCommands({ "$I" }));
    m_fake->raiseAlarm(1);
    QTRY_COMPARE_WITH_TIMEOUT(m_backend->transportStatus(), TransportStatus::Alarm, Timeout);
    QTest::qWait(Settle);
    QVERIFY(identified.isEmpty());
    m_fake->heldReplies.clear();
    m_fake->commands.clear();
    m_backend->clearAlarm(); // The user's unlock: a reset, then its banner.
    QTRY_COMPARE_WITH_TIMEOUT(identified.size(), 1, Timeout);
    QCOMPARE(lastArgument<MachineIdentity>(identified).dialectId, QStringLiteral("grblhal"));
    QCOMPARE(m_fake->commands.first(), QByteArray("$I"));
}

// An alarm during $ES publishes nothing of the interrupted enumerations; once unlocked they
// are all read again.
void TestBackendIntegration::grblHalEnumerationAlarmRetries()
{
    m_fake->dialect = SimulatedGrbl::Dialect::GrblHal;
    m_fake->heldReplies = { "$ES" };
    QSignalSpy codes(m_backend, &MachineBackend::codesDescribed);
    QSignalSpy described(m_backend, &MachineBackend::settingsDescribed);
    CHECKED(openPort());
    CHECKED(handshake());
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("$ES"), Timeout);
    const auto describedBefore = described.size();
    m_fake->raiseAlarm(1);
    QTRY_COMPARE_WITH_TIMEOUT(m_backend->transportStatus(), TransportStatus::Alarm, Timeout);
    QTest::qWait(Settle);
    QVERIFY(codes.isEmpty());
    QCOMPARE(described.size(), describedBefore);
    m_fake->heldReplies.clear();
    m_fake->commands.clear();
    m_backend->clearAlarm(); // The user's unlock: a reset, then its banner.
    QTRY_COMPARE_WITH_TIMEOUT(codes.size(), 1, Timeout);
    QTRY_VERIFY_WITH_TIMEOUT(described.size() > describedBefore, Timeout);
    QVERIFY(m_fake->commands.contains("$EA"));
    QVERIFY(m_fake->commands.contains("$ES"));
}

// grblHAL without a banner: $I, the three enumerations, $ES, $$, $G, each once, even when
// settings and modal state are asked again while the enumerations run.
void TestBackendIntegration::grblHalConnectOrder()
{
    m_fake->dialect = SimulatedGrbl::Dialect::GrblHal;
    m_fake->axes = 4;
    QSignalSpy identified(m_backend, &MachineBackend::identified);
    QSignalSpy codes(m_backend, &MachineBackend::codesDescribed);
    QSignalSpy described(m_backend, &MachineBackend::settingsDescribed);
    CHECKED(openPort());
    m_fake->heldReplies = { "$EE" };
    CHECKED(handshake());
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("$EE"), Timeout);
    m_engine->requestSettings();
    m_engine->updateGCodeState();
    m_fake->releaseReplies();
    CHECKED(expectCommands(GrblHalHandshake()));

    QCOMPARE(identified.size(), 1);
    const auto identity = lastArgument<MachineIdentity>(identified);
    QCOMPARE(identity.dialectId, QStringLiteral("grblhal"));
    QCOMPARE(identity.detectedDialectId, QStringLiteral("grblhal"));
    QCOMPARE(identity.firmware, QStringLiteral("grblHAL"));
    QCOMPARE(identity.version, QStringLiteral("1.1f"));
    QCOMPARE(identity.build, QStringLiteral("20250101"));
    QCOMPARE(identity.axes, QStringLiteral("XYZA"));
    QVERIFY(identity.options.contains(QStringLiteral("ENUMS")));
    const auto capabilities = lastArgument<MachineCapabilities>(identified, 1);
    QVERIFY(capabilities.settingDescriptions);
    QVERIFY(capabilities.codeDescriptions);
    QCOMPARE(capabilities.job.dialectName, QStringLiteral("grblHAL"));
    QCOMPARE(capabilities.job.lineLimit, 126); // D12
    QCOMPARE(m_backend->dialect().id(), QStringLiteral("grblhal"));

    QCOMPARE(codes.size(), 1);
    const auto errors = lastArgument<CodeDescriptions>(codes, 0);
    const auto alarms = lastArgument<CodeDescriptions>(codes, 1);
    QCOMPARE(errors.size(), 3);
    QCOMPARE(errors.value(60).message, QStringLiteral("SD Card"));
    QCOMPARE(errors.value(60).details, QStringLiteral("SD Card mount failed."));
    QCOMPARE(alarms.size(), 3);
    QCOMPARE(alarms.value(19).message, QStringLiteral("Modbus exception"));

    QVERIFY(!described.isEmpty());
    const auto settings = lastArgument<QList<SettingDescriptor>>(described, 0);
    const auto groups = lastArgument<QList<SettingGroup>>(described, 1);
    QVERIFY(hasDescriptor(settings, 300));
    const auto hostname = descriptor(settings, 300);
    QCOMPARE(hostname.name, QStringLiteral("Hostname"));
    QCOMPARE(hostname.group, 60);
    QCOMPARE(hostname.type, SettingDescriptor::Type::String);
    QCOMPARE(hostname.maximumLength, 64);
    QVERIFY(hostname.rebootRequired);
    // $22 keeps $ES's type and options; its name may be the translated one.
    const auto homing = descriptor(settings, 22);
    QCOMPARE(homing.type, SettingDescriptor::Type::Bitfield);
    QCOMPARE(homing.options.size(), 8);
    QCOMPARE(descriptor(settings, 110).decimals, 3);
    QVERIFY(std::any_of(groups.cbegin(), groups.cend(), [](const SettingGroup &group) {
        return group.id == 60 && group.name == QStringLiteral("Networking");
    }));
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->identified(), Timeout);
    QVERIFY2(m_engine->firmware().contains(QStringLiteral("grblHAL")),
             qPrintable(m_engine->firmware()));
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->settingsLoaded(), Timeout);
}

// Boards that require homing start in Alarm:11: $I is accepted there (Idle or Alarm).
void TestBackendIntegration::grblHalIdentifiesInAlarm()
{
    m_fake->dialect = SimulatedGrbl::Dialect::GrblHal;
    m_fake->injectedState = "Alarm:11";
    QSignalSpy status(m_backend, &MachineBackend::statusReported);
    CHECKED(openPort());
    CHECKED(handshake());
    CHECKED(expectCommands(GrblHalHandshake()));
    const auto last = lastArgument<MachineStatus>(status);
    QCOMPARE(last.state, MachineState::Alarm);
    QCOMPARE(last.subState, 11);
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->identified(), Timeout);
}

// Connected while jogging: settings were read under GRBL 1.1's rules; once Idle, $I and the
// enumerations, then the backend reads $ES, $$ and $G again by itself.
void TestBackendIntegration::grblHalLateIdentifyRereadsSettings()
{
    m_fake->dialect = SimulatedGrbl::Dialect::GrblHal;
    m_fake->injectedState = "Jog";
    CHECKED(openPort());
    QSignalSpy status(m_backend, &MachineBackend::statusReported);
    m_engine->subscribeStatusUpdate();
    QTRY_VERIFY_WITH_TIMEOUT(!status.isEmpty(), Timeout);
    m_engine->requestSettings();
    m_engine->updateGCodeState();
    m_engine->identify();
    CHECKED(expectCommands({ "$$", "$G" }));
    QVERIFY(!m_engine->identified());
    m_fake->injectedState.clear();
    CHECKED(expectCommands({ "$$", "$G", "$I", "$EA", "$EE", "$EG", "$ES", "$$", "$G" }));
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->identified(), Timeout);
}

// grblHAL's own banner ("GrblHAL ", not "Grbl ") is a reboot too: $I goes first again.
void TestBackendIntegration::grblHalRebootIdentifiesFirst()
{
    CHECKED(connectIdentified(SimulatedGrbl::Dialect::GrblHal));
    m_fake->commands.clear();
    m_fake->reboot();
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("$G"), Timeout);
    QCOMPARE(m_fake->commands.first(), QByteArray("$I"));
    QCOMPARE(m_fake->commands.count("$I"), 1);
}

// Forced GRBL on a grblHAL board: GRBL 1.1's handshake, and the detection says grblHAL.
void TestBackendIntegration::grblHalForcedGrblDetectsGrblHal()
{
    m_backend->setDialectChoice(QStringLiteral("grbl"));
    m_fake->dialect = SimulatedGrbl::Dialect::GrblHal;
    QSignalSpy identified(m_backend, &MachineBackend::identified);
    CHECKED(openPort());
    CHECKED(handshake());
    CHECKED(expectCommands(GrblHandshake()));
    QCOMPARE(identified.size(), 1);
    const auto identity = lastArgument<MachineIdentity>(identified);
    QCOMPARE(identity.dialectId, QStringLiteral("grbl"));
    QCOMPARE(identity.detectedDialectId, QStringLiteral("grblhal"));
    QCOMPARE(m_backend->dialect().id(), QStringLiteral("grbl"));
    QCOMPARE(lastArgument<MachineCapabilities>(identified, 1).job.lineLimit, 79);
}

// Choosing grblHAL offline: its capabilities and built-in descriptors at once.
void TestBackendIntegration::grblHalOfflineChoiceDescribes()
{
    QSignalSpy capabilities(m_backend, &MachineBackend::capabilitiesChanged);
    QSignalSpy described(m_backend, &MachineBackend::settingsDescribed);
    m_backend->setDialectChoice(QStringLiteral("grblhal"));
    QCOMPARE(capabilities.size(), 1);
    QCOMPARE(described.size(), 1);
    const auto rules = lastArgument<MachineCapabilities>(capabilities).job;
    QCOMPARE(rules.dialectName, QStringLiteral("grblHAL"));
    QCOMPARE(rules.lineLimit, 126);
    const auto settings = lastArgument<QList<SettingDescriptor>>(described);
    QVERIFY(hasDescriptor(settings, 22));
    for (const auto &setting : settings)
        QVERIFY2(setting.translated, qPrintable(QString::number(setting.id)));
    QCOMPARE(m_backend->dialect().id(), QStringLiteral("grblhal"));
}

// $22=5 (bit 0) enables homing on grblHAL; writes go $22 before $20, then $$ reads back.
void TestBackendIntegration::grblHalSettingsRoundTrip()
{
    m_fake->settings = "$20=0\r\n$22=5\r\n";
    QSignalSpy parameters(m_backend, &MachineBackend::parametersChanged);
    CHECKED(connectIdentified(SimulatedGrbl::Dialect::GrblHal));
    QVERIFY(!parameters.isEmpty());
    QVERIFY(lastArgument<MachineParameters>(parameters).homingEnabled);
    QVERIFY(!lastArgument<MachineParameters>(parameters).softLimits);
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->homingEnabled(), Timeout);
    m_fake->commands.clear();
    m_backend->applySettings({ SettingValue{ 20, QStringLiteral("1") },
                               SettingValue{ 22, QStringLiteral("7") } });
    CHECKED(expectCommands({ "$22=7", "$20=1", "$$" }));
    QTRY_VERIFY_WITH_TIMEOUT(lastArgument<MachineParameters>(parameters).softLimits, Timeout);
    QVERIFY(lastArgument<MachineParameters>(parameters).homingEnabled);
}

// A 100-character line runs on grblHAL (line limit 126, D12); GRBL 1.1 would refuse it.
void TestBackendIntegration::grblHalLongJobLine()
{
    CHECKED(connectIdentified(SimulatedGrbl::Dialect::GrblHal));
    const QByteArray line = "G1X1." + QByteArray(91, '0') + "F100";
    QCOMPARE(line.size(), 100);
    const auto path = m_directory.filePath("long.nc");
    QFile file(path);
    QVERIFY(file.open(QFile::WriteOnly));
    file.write("G21G90\n" + line + "\n");
    file.close();
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    m_engine->setFilePath(QUrl::fromLocalFile(path).toString());
    m_engine->start();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QVERIFY(m_fake->commands.contains(line));
}

// A grid scan on a 4-axis grblHAL: [G54:], [G92:] and [PRB:] carry four values.
void TestBackendIntegration::grblHalProbeScanFourAxes()
{
    CHECKED(connectIdentified(SimulatedGrbl::Dialect::GrblHal, 4));
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    // The simulator's G54 is (10, -20, 30).
    TestSupport::foundZero(*m_engine->probe(), Numeric::Position{ 10, -20, 30 });
    m_engine->startProbing();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QVERIFY(m_engine->probe()->hasMap());
    QCOMPARE(m_fake->probes, 7); // The zero check, then 3 x 2 grid points.
}

// Find Z 0 on a 4-axis grblHAL: the contact at machine Z 33.5 with a 0.5 mm plate sets
// G54 Z 33 (as findZeroSetsWorkZero on GRBL).
void TestBackendIntegration::grblHalFindZeroFourAxes()
{
    CHECKED(connectIdentified(SimulatedGrbl::Dialect::GrblHal, 4));
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    m_engine->probe()->setPlateThickness(0.5);
    m_engine->findZero();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QVERIFY(m_fake->commands.contains("G10 L2 P0 Z33.000000"));
    QCOMPARE(m_fake->resetCount, 0);
    QVERIFY(m_engine->probe()->zeroFound());
    const auto &reference = m_engine->probe()->zeroReference();
    QCOMPARE(reference.coordinateSystem, 54);
    QVERIFY(TestSupport::near(reference.machineZ, 33));
}

// A pending tool change (Tool) is a stopped machine: Stop holds and resets at once, without
// the stop's 10 s timeout.
void TestBackendIntegration::grblHalStopDuringToolResets()
{
    CHECKED(connectIdentified(SimulatedGrbl::Dialect::GrblHal));
    QSignalSpy status(m_backend, &MachineBackend::statusReported);
    m_fake->injectedState = "Tool";
    QTRY_COMPARE_WITH_TIMEOUT(lastArgument<MachineStatus>(status).stateName, QByteArray("Tool"),
                              Timeout);
    QCOMPARE(lastArgument<MachineStatus>(status).state, MachineState::Hold);
    m_engine->stop();
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->resetCount, 1, 2000);
    const auto hold = m_fake->transcript.lastIndexOf("!");
    QVERIFY(hold >= 0);
    QVERIFY(hold < m_fake->transcript.lastIndexOf("\x18"));
}

// Disconnecting a grblHAL goes back to the choice's defaults (Auto: GRBL 1.1); a GRBL board
// on the next connection shows nothing of the grblHAL one.
void TestBackendIntegration::grblHalReconnectGrblClearsIdentity()
{
    CHECKED(connectIdentified(SimulatedGrbl::Dialect::GrblHal));
    // Alarm 19 has no text of the dialect: the enumerated one applies.
    QTRY_COMPARE_WITH_TIMEOUT(GrblAlarmCodeMapper::instance()->getString(19),
                              QStringLiteral("Modbus exception"), Timeout);
    QSignalSpy capabilities(m_backend, &MachineBackend::capabilitiesChanged);
    QSignalSpy described(m_backend, &MachineBackend::settingsDescribed);
    m_backend->disconnectPort();
    QVERIFY(!m_backend->isConnected());
    QTRY_VERIFY_WITH_TIMEOUT(!m_engine->identified(), Timeout);
    QTRY_COMPARE_WITH_TIMEOUT(capabilities.size(), 1, Timeout);
    QCOMPARE(lastArgument<MachineCapabilities>(capabilities).job.dialectName,
             QStringLiteral("GRBL 1.1"));
    QTRY_COMPARE_WITH_TIMEOUT(described.size(), 1, Timeout);
    QVERIFY(!hasDescriptor(lastArgument<QList<SettingDescriptor>>(described), 300));
    QTRY_VERIFY_WITH_TIMEOUT(GrblAlarmCodeMapper::instance()->getString(19)
                                     != QStringLiteral("Modbus exception"),
                             Timeout);

    CHECKED(replaceBoard(SimulatedGrbl::Dialect::Grbl11));
    QSignalSpy identified(m_backend, &MachineBackend::identified);
    CHECKED(connectIdentified(SimulatedGrbl::Dialect::Grbl11));
    QCOMPARE(identified.size(), 1);
    QCOMPARE(lastArgument<MachineIdentity>(identified).dialectId, QStringLiteral("grbl"));
    QCOMPARE(lastArgument<MachineIdentity>(identified).axes, QStringLiteral("XYZ"));
    QCOMPARE(m_backend->dialect().id(), QStringLiteral("grbl"));
    QVERIFY2(!m_engine->firmware().contains(QStringLiteral("grblHAL")),
             qPrintable(m_engine->firmware()));
    QVERIFY(GrblAlarmCodeMapper::instance()->getString(19) != QStringLiteral("Modbus exception"));
}

// Forced GRBL on grblHAL: the console notes the mismatch once per connection, not again on
// a reboot's re-identification.
void TestBackendIntegration::grblHalMismatchNotedOncePerConnection()
{
    auto *selection = BackendSelection::instance();
    selection->attach(m_backend);
    selection->setSelected(QStringLiteral("grbl"));
    m_fake->dialect = SimulatedGrbl::Dialect::GrblHal;
    CHECKED(openPort());
    CHECKED(handshake());
    CHECKED(expectCommands(GrblHandshake()));
    QTRY_VERIFY_WITH_TIMEOUT(!selection->mismatch().isEmpty(), Timeout);
    const auto note = selection->mismatch();
    QTRY_COMPARE_WITH_TIMEOUT(consoleRecords(note), 1, Timeout);

    m_fake->commands.clear();
    m_fake->reboot();
    CHECKED(expectCommands({ "$I", "$G" })); // The banner's identify and refresh.
    QCOMPARE(consoleRecords(note), 1);

    m_backend->disconnectPort();
    CHECKED(replaceBoard(SimulatedGrbl::Dialect::GrblHal));
    CHECKED(openPort());
    CHECKED(handshake());
    CHECKED(expectCommands(GrblHandshake()));
    QTRY_COMPARE_WITH_TIMEOUT(consoleRecords(note), 2, Timeout);
}

// A reboot interrupts the enumerations ($ES half read) and the board comes back as GRBL 1.1:
// nothing read by the abandoned enumerations, nor the previous connection's code texts,
// describes the GRBL board.
void TestBackendIntegration::grblHalRebootIntoGrblDropsEnumerations()
{
    CHECKED(connectIdentified(SimulatedGrbl::Dialect::GrblHal));
    QTRY_COMPARE_WITH_TIMEOUT(GrblAlarmCodeMapper::instance()->getString(19),
                              QStringLiteral("Modbus exception"), Timeout);
    m_fake->commands.clear();
    m_fake->heldReplies = { "$ES" };
    m_fake->reboot();
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("$ES"), Timeout);
    // The first descriptor of $ES, then the reboot.
    m_fake->reply("[SETTING:300|60|Hostname||7|x(64)|||1|0]\r\n");
    QTest::qWait(Settle);
    QSignalSpy identified(m_backend, &MachineBackend::identified);
    QSignalSpy described(m_backend, &MachineBackend::settingsDescribed);
    m_fake->heldReplies.clear();
    m_fake->commands.clear();
    m_fake->dialect = SimulatedGrbl::Dialect::Grbl11;
    m_fake->reboot();
    QTRY_COMPARE_WITH_TIMEOUT(identified.size(), 1, Timeout);
    QCOMPARE(lastArgument<MachineIdentity>(identified).dialectId, QStringLiteral("grbl"));
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("$G"), Timeout);
    QTest::qWait(Settle);
    QVERIFY(!described.isEmpty());
    QVERIFY(!hasDescriptor(lastArgument<QList<SettingDescriptor>>(described), 300));
    QTRY_VERIFY_WITH_TIMEOUT(GrblAlarmCodeMapper::instance()->getString(19)
                                     != QStringLiteral("Modbus exception"),
                             Timeout);
}

// Cancelled while the handshake still reads the modal state (settings read, connected never
// entered, so the state machine's clearSettings() does not run): no value of the grblHAL
// survives on GRBL 1.1's offline rows, and its own ids leave no rows.
void TestBackendIntegration::grblHalDisconnectWhileConnectingClearsSettings()
{
    m_fake->dialect = SimulatedGrbl::Dialect::GrblHal;
    m_fake->settings = "$20=0\r\n$22=5\r\n$300=host\r\n";
    m_fake->heldReplies = { "$G" };
    CHECKED(openPort());
    CHECKED(handshake());
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("$G"), Timeout);
    auto *settings = m_engine->settings();
    QTRY_COMPARE_WITH_TIMEOUT(settings->value(22), std::optional<double>(5), Timeout);
    m_backend->disconnectPort();
    QTRY_VERIFY_WITH_TIMEOUT(!m_engine->identified(), Timeout);
    QCOMPARE(settings->value(22), std::nullopt);
    QCOMPARE(settings->value(20), std::nullopt);
    QCOMPARE(settings->rowCount(), grbl11Dialect().builtInSettings().size());
}

int TestBackendIntegration::modalQueries() const
{
    return int(m_fake->commands.count(ModalQuery.toByteArray()));
}

void TestBackendIntegration::consoleModalChange(const QString &line,
                                                const QByteArray &accessories)
{
    m_fake->accessories = accessories;
    m_fake->commands.clear();
    QSignalSpy modal(m_backend, &MachineBackend::modalStateReported);
    m_backend->sendConsoleCommand(line, CommandPriority::Back);
    QTRY_COMPARE_WITH_TIMEOUT(modal.size(), 1, Timeout);
    QCOMPARE(m_fake->commands, (QByteArrayList{ line.toLatin1(), ModalQuery.toByteArray() }));
    m_fake->commands.clear();
}

void TestBackendIntegration::expectModalQueries(int count, int wait, int settle)
{
    if (count > 0)
        QTRY_COMPARE_WITH_TIMEOUT(modalQueries(), count, wait);
    QTest::qWait(settle);
    QCOMPARE(modalQueries(), count);
}

void TestBackendIntegration::permanentMismatch()
{
    m_fake->accessories = "M5 M9";
    m_fake->commands.clear();
    m_fake->statusExtra = "|A:F";
    CHECKED(expectModalQueries(1, AccessoryRefreshWait, AccessoryRefreshWait));
    QCOMPARE(m_engine->gcodeState()->coolantState(), GrblGCodeState::CoolantOff);
    m_fake->commands.clear();
}

void TestBackendIntegration::accessoryReportRefreshesModalState_data()
{
    QTest::addColumn<SimulatedGrbl::Dialect>("dialect");
    QTest::addColumn<AccessoryCase>("scenario");
    for (const auto dialect : { SimulatedGrbl::Dialect::Grbl11, SimulatedGrbl::Dialect::GrblHal }) {
        const char *name = dialect == SimulatedGrbl::Dialect::GrblHal ? "grblhal" : "grbl";
        QTest::addRow("coolant-on/%s", name) << dialect << AccessoryCase::CoolantOn;
        QTest::addRow("spindle-on/%s", name) << dialect << AccessoryCase::SpindleOn;
    }
    QTest::newRow("agreeing") << SimulatedGrbl::Dialect::Grbl11 << AccessoryCase::Agreeing;
    QTest::newRow("not-idle") << SimulatedGrbl::Dialect::Grbl11 << AccessoryCase::NotIdle;
    QTest::newRow("permanent-mismatch")
            << SimulatedGrbl::Dialect::Grbl11 << AccessoryCase::PermanentMismatch;
    QTest::newRow("repeat-after-modal-change")
            << SimulatedGrbl::Dialect::Grbl11 << AccessoryCase::RepeatAfterModalChange;
    QTest::newRow("grblhal-empty-off")
            << SimulatedGrbl::Dialect::GrblHal << AccessoryCase::GrblHalEmptyOff;
    QTest::newRow("distinct-mismatch")
            << SimulatedGrbl::Dialect::Grbl11 << AccessoryCase::DistinctMismatch;
    QTest::newRow("repeat-after-agreeing")
            << SimulatedGrbl::Dialect::GrblHal << AccessoryCase::RepeatAfterAgreeing;
}

// A status report's A: that the last $G does not show, while Idle: one $G reads the
// modal state again (design §6), at most once per distinct A: value.
void TestBackendIntegration::accessoryReportRefreshesModalState()
{
    QFETCH(SimulatedGrbl::Dialect, dialect);
    QFETCH(AccessoryCase, scenario);
    CHECKED(connectIdentified(dialect)); // Polls status: the handshake subscribes.
    const auto *modal = m_engine->gcodeState();
    QCOMPARE(modal->spindleState(), GrblGCodeState::SpindleStop);
    QCOMPARE(modal->coolantState(), GrblGCodeState::CoolantOff);
    m_fake->commands.clear();
    switch (scenario) {
    case AccessoryCase::CoolantOn:
        m_fake->accessories = "M5 M8";
        m_fake->statusExtra = "|Ov:100,100,100|A:F";
        CHECKED(expectModalQueries(1, AccessoryRefreshWait, AccessoryQuietWait));
        QCOMPARE(modal->coolantState(), GrblGCodeState::CoolantFlood);
        break;
    case AccessoryCase::SpindleOn:
        m_fake->accessories = "M3 M9";
        m_fake->statusExtra = "|Ov:100,100,100|A:S";
        CHECKED(expectModalQueries(1, AccessoryRefreshWait, AccessoryQuietWait));
        QCOMPARE(modal->spindleState(), GrblGCodeState::SpindleOnCW);
        break;
    case AccessoryCase::Agreeing:
        CHECKED(consoleModalChange(QStringLiteral("M3"), "M3 M9"));
        QCOMPARE(modal->spindleState(), GrblGCodeState::SpindleOnCW);
        m_fake->statusExtra = "|A:S";
        CHECKED(expectModalQueries(0, 0, AccessoryQuietWait));
        break;
    case AccessoryCase::NotIdle: {
        QSignalSpy status(m_backend, &MachineBackend::statusReported);
        m_fake->accessories = "M5 M8";
        m_fake->injectedState = "Run";
        m_fake->statusExtra = "|A:F";
        QTRY_COMPARE_WITH_TIMEOUT(lastArgument<MachineStatus>(status).state, MachineState::Run,
                                  Timeout);
        CHECKED(expectModalQueries(0, 0, AccessoryQuietWait));
        break;
    }
    case AccessoryCase::PermanentMismatch:
        CHECKED(permanentMismatch());
        break;
    case AccessoryCase::RepeatAfterModalChange:
        CHECKED(permanentMismatch()); // The dedupe holds {flood}.
        m_fake->statusExtra.clear();
        // Its $G changes the modal outputs: the old request no longer applies (D1).
        CHECKED(consoleModalChange(QStringLiteral("M3"), "M3 M9"));
        QCOMPARE(modal->spindleState(), GrblGCodeState::SpindleOnCW);
        m_fake->statusExtra = "|A:F";
        CHECKED(expectModalQueries(1, AccessoryRefreshWait, AccessoryQuietWait));
        break;
    case AccessoryCase::GrblHalEmptyOff:
        CHECKED(consoleModalChange(QStringLiteral("M8"), "M5 M8"));
        QCOMPARE(modal->coolantState(), GrblGCodeState::CoolantFlood);
        m_fake->accessories = "M5 M9";
        m_fake->statusExtra = "|A:"; // grblHAL: everything off.
        CHECKED(expectModalQueries(1, AccessoryRefreshWait, AccessoryQuietWait));
        QCOMPARE(modal->coolantState(), GrblGCodeState::CoolantOff);
        break;
    case AccessoryCase::DistinctMismatch:
        CHECKED(permanentMismatch()); // The dedupe holds {flood}.
        m_fake->statusExtra = "|A:S"; // Another value: asked once more.
        CHECKED(expectModalQueries(1, AccessoryRefreshWait, AccessoryQuietWait));
        break;
    case AccessoryCase::RepeatAfterAgreeing: {
        CHECKED(permanentMismatch()); // The dedupe holds {flood}.
        // grblHAL's empty A: agrees with M5 M9: the dedupe is cleared, no $G.
        QSignalSpy status(m_backend, &MachineBackend::statusReported);
        m_fake->statusExtra = "|A:";
        QTRY_VERIFY_WITH_TIMEOUT(lastArgument<MachineStatus>(status).accessories.has_value()
                                         && !lastArgument<MachineStatus>(status)
                                                     .accessories->outputs()
                                                     .flood,
                                 Timeout);
        CHECKED(expectModalQueries(0, 0, AccessoryQuietWait));
        m_fake->statusExtra = "|A:F";
        CHECKED(expectModalQueries(1, AccessoryRefreshWait, AccessoryQuietWait));
        break;
    }
    }
}

void TestBackendIntegration::accessoryReportBlocksProbing_data()
{
    QTest::addColumn<QByteArray>("report");
    QTest::addColumn<QByteArray>("accessories");
    QTest::newRow("A:S") << QByteArray("|A:S") << QByteArray("M3 M9");
    QTest::newRow("A:F") << QByteArray("|A:F") << QByteArray("M5 M8");
}

// The spindle or coolant reported on (and in $G): Find Z 0 and the grid scan refuse before
// any probe or setup line (the TODO's test list).
void TestBackendIntegration::accessoryReportBlocksProbing()
{
    QFETCH(QByteArray, report);
    QFETCH(QByteArray, accessories);
    CHECKED(connectIdentified(SimulatedGrbl::Dialect::Grbl11));
    TestSupport::foundZero(*m_engine->probe(), Numeric::Position{ 10, -20, 30 });
    m_fake->accessories = accessories;
    m_fake->statusExtra = report;
    // Reports with A: arrive; the refresh they ask for has time to finish.
    QTest::qWait(AccessoryRefreshWait);
    for (const bool scan : { false, true }) {
        m_fake->commands.clear();
        // Each start reports its own refusal (the engine's error would still show the last).
        QSignalSpy errors(m_backend, &MachineBackend::errorChanged);
        if (scan)
            m_engine->startProbing();
        else
            m_engine->findZero();
        QTRY_VERIFY_WITH_TIMEOUT(
                std::any_of(errors.cbegin(), errors.cend(),
                            [](const QList<QVariant> &args) {
                                return args.at(0).toString().contains(AccessoriesRefusal);
                            }),
                Timeout);
        QTRY_VERIFY_WITH_TIMEOUT(!m_engine->busy(), Timeout);
        QTest::qWait(Settle);
        for (const auto &command : std::as_const(m_fake->commands)) {
            QVERIFY2(!command.contains(ProbeWord), command.constData());
            QVERIFY2(!command.contains(ProbeSetup), command.constData());
        }
        QCOMPARE(m_fake->probes, 0);
        QVERIFY(m_engine->probe()->zeroFound()); // Refused, not forgotten.
    }
}

// A reset banner clears the dedupe: the same mismatching A: after the banner's own $G asks
// once more, and only once.
void TestBackendIntegration::accessoryRefreshAfterResetBanner()
{
    CHECKED(connectIdentified(SimulatedGrbl::Dialect::Grbl11));
    CHECKED(permanentMismatch());
    m_engine->reset();
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->resetCount, 1, Timeout);
    // The banner's $G, then the fresh automatic one.
    CHECKED(expectModalQueries(2, Timeout, AccessoryRefreshWait));
}

// A refused line clears the dedupe (a queued $G may have been discarded): once the error is
// dismissed, the same mismatching A: asks again.
void TestBackendIntegration::accessoryRefreshAfterFailedLine()
{
    CHECKED(connectIdentified(SimulatedGrbl::Dialect::Grbl11));
    CHECKED(permanentMismatch());
    // GRBL 1.1 has no $EA: error:3.
    m_backend->sendConsoleCommand(QStringLiteral("$EA"), CommandPriority::Back);
    QTRY_COMPARE_WITH_TIMEOUT(m_backend->transportStatus(), TransportStatus::Error, Timeout);
    QCOMPARE(m_fake->commands, QByteArrayList{ "$EA" });
    m_backend->clearError(); // As the user dismisses the error popup.
    CHECKED(expectModalQueries(1, AccessoryRefreshWait, AccessoryRefreshWait));
}

// While another owner holds the transport (a stop, a session) a $G would be dropped: the
// A: is not acted on, so it is not remembered either, and the refresh follows the release.
void TestBackendIntegration::accessoryRefreshWaitsForTransport()
{
    CHECKED(connectIdentified(SimulatedGrbl::Dialect::Grbl11));
    QObject owner;
    QVERIFY(m_backend->serial()->claim(&owner));
    m_fake->commands.clear();
    m_fake->accessories = "M5 M8";
    QSignalSpy status(m_backend, &MachineBackend::statusReported);
    m_fake->statusExtra = "|A:F";
    QTRY_VERIFY_WITH_TIMEOUT(lastArgument<MachineStatus>(status).accessories.has_value(), Timeout);
    CHECKED(expectModalQueries(0, 0, AccessoryQuietWait));
    m_backend->serial()->release(&owner);
    CHECKED(expectModalQueries(1, AccessoryRefreshWait, AccessoryQuietWait));
    QCOMPARE(m_engine->gcodeState()->coolantState(), GrblGCodeState::CoolantFlood);
}

int main(int argc, char **argv)
{
    // The engine reads and writes the height map and saved positions under the user's
    // data and config folders: keep them in a temporary one.
    QTemporaryDir home;
    qputenv("XDG_DATA_HOME", QFile::encodeName(home.filePath(QStringLiteral("data"))));
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(home.filePath(QStringLiteral("config"))));
    QGuiApplication application(argc, argv);
    TestBackendIntegration test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_backend_integration.moc"
