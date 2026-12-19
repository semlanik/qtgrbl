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

// The seam between the GUI-side facades and a MachineBackend (plan task T1, design §8
// "Seam"): GrblEngine, GrblConnection, GrblConsole and GrblProbeController attached to a
// FakeBackend in this thread, MachineBackendHost without a thread, BackendSelection with a
// temporary settings file, and the engine's leak scan.

#include "backendselection.h"
#include "grblalarmcodemapper.h"
#include "grblconnection.h"
#include "grblconsole.h"
#include "grblengine.h"
#include "grblerrorcodemapper.h"
#include "grbllanguage.h"
#include "machinebackendhost.h"
#include "support/fakebackend.h"
#include "testsupport.h"

#include <QFile>
#include <QGuiApplication>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>

#include <algorithm>
#include <cmath>
#include <memory>

using namespace QtGrbl;
using TestSupport::FakeBackend;
using TestSupport::FakeProbeSession;

namespace {

// A FakeBackend whose shutdown() calls and destruction are counted outside it, so a test
// can check them after the host has taken (and perhaps deleted) the backend.
class CountingBackend : public FakeBackend
{
    Q_OBJECT
public:
    CountingBackend(int *shutdowns, bool *destroyed)
        : m_shutdowns(shutdowns), m_destroyed(destroyed)
    {
    }
    ~CountingBackend() override { *m_destroyed = true; }
    void shutdown() override
    {
        FakeBackend::shutdown();
        ++*m_shutdowns;
    }

private:
    int *m_shutdowns;
    bool *m_destroyed;
};

// The id of a settings row's "data" gadget: "id" (design §6 Settings) or, before plan task
// I4, "code".
int settingId(const QVariant &data)
{
    const QMetaObject *meta = data.metaType().metaObject();
    if (!meta)
        return -1;
    for (const char *name : { "id", "code" }) {
        const int index = meta->indexOfProperty(name);
        if (index >= 0)
            return meta->property(index).readOnGadget(data.constData()).toInt();
    }
    return -1;
}

// Stages an edit of setting id as the settings view does (the "userValue" role).
bool editSetting(GrblSettingsModel *model, int id, const QString &text)
{
    const int data = model->roleNames().key("data");
    const int userValue = model->roleNames().key("userValue");
    for (int row = 0; row < model->rowCount(); ++row) {
        if (settingId(model->data(model->index(row), data)) == id)
            return model->setData(model->index(row), text, userValue);
    }
    return false;
}

SettingDescriptor decimalSetting(int id, const QString &name)
{
    SettingDescriptor descriptor;
    descriptor.id = id;
    descriptor.name = name;
    descriptor.unit = QStringLiteral("mm/min");
    descriptor.type = SettingDescriptor::Type::Decimal;
    descriptor.decimals = 3;
    return descriptor;
}

// $110-$112 (rates) and a grblHAL-only id, as settingsDescribed() carries them.
QList<SettingDescriptor> rateDescriptors()
{
    QList<SettingDescriptor> settings{ decimalSetting(110, QStringLiteral("X max rate")),
                                       decimalSetting(111, QStringLiteral("Y max rate")),
                                       decimalSetting(112, QStringLiteral("Z max rate")) };
    SettingDescriptor extra;
    extra.id = 300;
    extra.name = QStringLiteral("Hostname");
    extra.type = SettingDescriptor::Type::String;
    settings << extra;
    return settings;
}

// A homed-capable machine: travel 200 x 200 x 50 mm (the top is Z -1), rates 3000/2000/500,
// jog feed ($25) 300, Z homing upward. As tests/transport prepareTravel() sets it up.
MachineParameters travelParameters()
{
    MachineParameters parameters;
    parameters.homingEnabled = true;
    parameters.homingDirectionMask = 0;
    parameters.homingSeekRate = 300;
    parameters.stepsPerMm = { 80, 80, 400 };
    parameters.maxRate = { 3000, 2000, 500 };
    parameters.maxTravel = { 200, 200, 50 };
    return parameters;
}

MachineIdentity halIdentity(const QString &dialectId)
{
    MachineIdentity identity;
    identity.dialectId = dialectId;
    identity.detectedDialectId = QStringLiteral("grblhal");
    identity.firmware = QStringLiteral("grblHAL");
    identity.version = QStringLiteral("1.1f");
    identity.build = QStringLiteral("20250101");
    return identity;
}

QByteArray statusAt(double x, double y, double z)
{
    return "<Idle|MPos:" + QByteArray::number(x, 'f', 3) + "," + QByteArray::number(y, 'f', 3)
        + "," + QByteArray::number(z, 'f', 3) + "|FS:0,0>";
}

} // namespace

class TestBackend : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void cleanup();

    // GrblEngine requests: each invokable is exactly one backend call.
    void engineInvokables_data();
    void engineInvokables();
    void engineReturnToZero_data();
    void engineReturnToZero();
    void engineStartFile();
    void engineStartProbing();
    void engineFindZero();
    void engineJog();
    void engineApplySettings();
    void engineGoToPosition();
    void engineFindZeroAtPosition();

    // GrblEngine mirrors the backend's signals.
    void engineMirrorsActivity();
    void engineMirrorsErrorProgressAndCompletion();
    void engineMirrorsJobEstimate();
    void engineMirrorsReference();
    void engineMirrorsStatus();
    void engineMirrorsModalState();
    void engineMirrorsSettings();
    void engineMirrorsParameters();
    void engineMirrorsIdentity();
    void engineMirrorsSettingsLoaded();
    void engineMirrorsCapabilities();
    void engineMirrorsCodeDescriptions();
    void engineDetachStopsRequests();

    // GrblConnection.
    void connectionInitialValuesOnAttach();
    void connectionMirrorsSignals();
    void connectionForwardsRequests();
    void connectionCoalescesPortRequests();

    // GrblConsole.
    void consoleSendsInput();
    void consoleRecordsBackendTraffic();
    void consoleShowsStatusWhenAsked();
    void consoleWriteNote();

    // GrblProbeController.
    void probeMirrorsSession();
    void probeForwardsRequests();
    void probeReattach();
    void probeAttachNull();

    // MachineBackendHost (threaded = false).
    void hostAttachesAll();
    void hostReplaceRefusedWhileConnected();
    void hostReplaceReattaches();
    void hostShutdownOnce();

    // BackendSelection (plan task I5 runs these by the prefix).
    void backendSelectionDefaultsToAuto();
    void backendSelectionReadsSavedChoice();
    void backendSelectionUnknownSavedValueIsAuto();
    void backendSelectionPersistsAndForwards();
    void backendSelectionMismatchOnForcedChoice();
    void backendSelectionNoMismatchForAutoOrSame();
    void backendSelectionMismatchFollowsLanguage();

    // No GRBL transport or text left in the engine.
    void engineLeakScan();

private:
    QString freshPath(const QString &stem);
    // The engine's travel inputs for goToPosition()/findZeroAtPosition(): parameters,
    // homed, MPos at (x, y, z) and one saved position, row 0, at (-10, -20, -30).
    void prepareTravel(double x, double y, double z);

    QTemporaryDir m_directory;
    int m_files = 0;
    qint64 m_now = 0;
    std::unique_ptr<FakeBackend> m_backend;
    std::unique_ptr<GrblEngine> m_engine;
};

void TestBackend::initTestCase()
{
    QVERIFY(m_directory.isValid());
    registerMachineTypes();
}

void TestBackend::init()
{
    m_now = 0;
    m_backend = std::make_unique<FakeBackend>();
    m_engine = std::make_unique<GrblEngine>();
    m_engine->setClockForTest([this] { return m_now; });
    m_engine->positions()->setSettingsPath(freshPath(QStringLiteral("positions")));
    m_engine->attach(m_backend.get());
}

void TestBackend::cleanup()
{
    if (m_engine)
        m_engine->detach();
    GrblConnection::instance()->detach();
    BackendSelection::instance()->detach();
    GrblErrorCodeMapper::instance()->setDialect(nullptr);
    GrblErrorCodeMapper::instance()->clearDescriptions();
    GrblAlarmCodeMapper::instance()->setDialect(nullptr);
    GrblAlarmCodeMapper::instance()->clearDescriptions();
    m_engine.reset();
    m_backend.reset();
}

QString TestBackend::freshPath(const QString &stem)
{
    return m_directory.filePath(QStringLiteral("%1-%2.ini").arg(stem).arg(++m_files));
}

void TestBackend::prepareTravel(double x, double y, double z)
{
    emit m_backend->parametersChanged(travelParameters());
    emit m_backend->referenceChanged(true, true);
    m_engine->grblStatus()->parseRawData(statusAt(x, y, z));
    QVERIFY(m_engine->grblStatus()->mPosKnown());
    QCOMPARE(m_engine->positions()->add(-10, -20, -30), 0);
}

// ---------------------------------------------------------------------------------------
// Engine requests

void TestBackend::engineInvokables_data()
{
    QTest::addColumn<QByteArray>("invokable");
    QTest::addColumn<QString>("call");
    QTest::addColumn<QVariantList>("arguments");
    const auto row = [](const char *invokable, const char *call, QVariantList arguments = {}) {
        QTest::newRow(invokable) << QByteArray(invokable) << QString::fromLatin1(call)
                                 << arguments;
    };
    row("home", "home");
    row("resetAlarm", "unlock");
    row("updateGCodeState", "refreshModalState");
    row("requestSettings", "requestSettings");
    row("subscribeStatusUpdate", "subscribeStatusUpdate");
    row("unsubscribeStatusUpdate", "unsubscribeStatusUpdate");
    row("cancelOperation", "cancelOperation");
    row("hold", "hold");
    row("resume", "resume");
    row("stop", "stop");
    row("reset", "reset");
    row("identify", "identify");
    // grblengine.cpp resetToZero(): "G92 X0 Y0 Z0" at Back.
    row("resetToZero", "sendLines",
        { QStringList{ QStringLiteral("G92 X0 Y0 Z0") }, int(CommandPriority::Back) });
}

void TestBackend::engineInvokables()
{
    QFETCH(QByteArray, invokable);
    QFETCH(QString, call);
    QFETCH(QVariantList, arguments);
    m_backend->clearCalls();
    QVERIFY(QMetaObject::invokeMethod(m_engine.get(), invokable.constData()));
    QCOMPARE(m_backend->calls, QStringList{ call });
    QCOMPARE(m_backend->arguments.value(0), arguments);
}

void TestBackend::engineReturnToZero_data()
{
    QTest::addColumn<QByteArray>("modal");
    QTest::addColumn<QStringList>("lines");
    // grblengine.cpp returnToZero(): lift 5 mm in G21/G90, then put back the units and
    // distance mode of the $G report, when it is known. Front priority.
    const QStringList lift{ QStringLiteral("G21 G90"), QStringLiteral("G0 Z5"),
                            QStringLiteral("G0 Y0 X0"), QStringLiteral("G0 Z0") };
    QTest::newRow("unknown") << QByteArray() << lift;
    QTest::newRow("mm absolute") << QByteArray("[GC:G0 G54 G17 G21 G90 G94 M5 M9 T0 F0 S0]")
                                 << lift;
    QTest::newRow("inches") << QByteArray("[GC:G0 G54 G17 G20 G90 G94 M5 M9 T0 F0 S0]")
                            << lift + QStringList{ QStringLiteral("G20") };
    QTest::newRow("incremental")
            << QByteArray("[GC:G0 G54 G17 G21 G91 G94 M5 M9 T0 F0 S0]")
            << lift + QStringList{ QStringLiteral("G91") };
    QTest::newRow("both") << QByteArray("[GC:G0 G54 G17 G20 G91 G94 M5 M9 T0 F0 S0]")
                          << lift + QStringList{ QStringLiteral("G20 G91") };
}

void TestBackend::engineReturnToZero()
{
    QFETCH(QByteArray, modal);
    QFETCH(QStringList, lines);
    if (!modal.isEmpty()) {
        m_engine->gcodeState()->parseRawData(modal);
        QVERIFY(m_engine->gcodeState()->isValid());
    }
    m_backend->clearCalls();
    m_engine->returnToZero();
    QCOMPARE(m_backend->calls, QStringList{ QStringLiteral("sendLines") });
    QCOMPARE(m_backend->arguments.value(0),
             (QVariantList{ lines, int(CommandPriority::Front) }));
}

void TestBackend::engineStartFile()
{
    const QString path = m_directory.filePath(QStringLiteral("job.nc"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("G0 X1 Y1\nG1 X2 F100\n");
    file.close();
    m_engine->setFilePath(QUrl::fromLocalFile(path).toString());
    QCOMPARE(m_engine->filePath(), QFileInfo(path).absoluteFilePath());
    m_engine->probe()->setMaximumSegmentLength(2.5);
    m_backend->clearCalls();
    m_engine->start();
    QCOMPARE(m_backend->calls, QStringList{ QStringLiteral("startFile") });
    QCOMPARE(m_backend->arguments.value(0),
             (QVariantList{ QFileInfo(path).absoluteFilePath(),
                            m_engine->probe()->maximumSegmentLength() }));
}

void TestBackend::engineStartProbing()
{
    QVERIFY(m_engine->probe()->configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
    m_backend->clearCalls();
    m_engine->startProbing();
    QCOMPARE(m_backend->calls, QStringList{ QStringLiteral("startProbing") });
    const auto &settings = m_backend->probeSettings;
    QCOMPARE(settings.rect, QRectF(0, 0, 2, 1));
    QCOMPARE(settings.size.columns, 3);
    QCOMPARE(settings.size.rows, 2);
    QCOMPARE(settings.safeZ, 5.0);
    QCOMPARE(settings.probeDepth, -2.0);
    QCOMPARE(settings.feedRate, 100.0);
}

void TestBackend::engineFindZero()
{
    // Not homed: no ceiling (grblengine.cpp retractCeiling()).
    m_engine->probe()->setZeroDistance(7);
    m_backend->clearCalls();
    m_engine->findZero();
    QCOMPARE(m_backend->calls, QStringList{ QStringLiteral("findZero") });
    QVERIFY(std::isnan(m_backend->probeSettings.ceilingZ));
    QCOMPARE(m_backend->probeSettings.zeroDistance, 7.0);

    // Homed with the travel known (parameters): the top of the envelope, Z -1.
    emit m_backend->parametersChanged(travelParameters());
    emit m_backend->referenceChanged(true, true);
    m_backend->clearCalls();
    m_engine->findZero();
    QCOMPARE(m_backend->calls, QStringList{ QStringLiteral("findZero") });
    QCOMPARE(m_backend->probeSettings.ceilingZ, -1.0);
}

void TestBackend::engineJog()
{
    using Direction = GrblJogController::JogDirection;
    // GrblJogController refuses unless the shown state is Idle or Jog.
    m_engine->grblStatus()->parseRawData(statusAt(0, 0, 0));
    m_backend->clearCalls();
    // Travel unknown: a bounded 10 mm step at the default feed of 250 mm/min
    // (grbljogcontroller.cpp UnknownTravelStep, DefaultFeedRate).
    QVERIFY(m_engine->jog()->jog(GrblJogController::JogDirections(Direction::Left)));
    QCOMPARE(m_backend->calls, QStringList{ QStringLiteral("jog") });
    QCOMPARE(m_backend->jogs.size(), 1);
    const auto &request = m_backend->jogs.first();
    QCOMPARE(request.kind, JogRequest::Kind::Interactive);
    QCOMPARE(request.mode, JogRequest::Mode::Incremental);
    QCOMPARE(request.axes[0], std::optional<double>(-10.0));
    QVERIFY(!request.axes[1]);
    QVERIFY(!request.axes[2]);
    QCOMPARE(request.feed, 250.0);

    // A typed target: machine coordinates, once the travel is known.
    emit m_backend->parametersChanged(travelParameters());
    m_backend->clearCalls();
    m_backend->jogs.clear();
    QVERIFY(m_engine->jog()->jog(QStringLiteral("-1"), QStringLiteral("-2"),
                                 QStringLiteral("-3")));
    QCOMPARE(m_backend->calls, QStringList{ QStringLiteral("jog") });
    QCOMPARE(m_backend->jogs.size(), 1);
    const auto &target = m_backend->jogs.first();
    QCOMPARE(target.kind, JogRequest::Kind::Interactive);
    QCOMPARE(target.mode, JogRequest::Mode::MachineAbsolute);
    QCOMPARE(target.axes[0], std::optional<double>(-1.0));
    QCOMPARE(target.axes[1], std::optional<double>(-2.0));
    QCOMPARE(target.axes[2], std::optional<double>(-3.0));
    QCOMPARE(target.feed, m_engine->jog()->feedRate());

    m_backend->clearCalls();
    QVERIFY(m_engine->jog()->cancel());
    QCOMPARE(m_backend->calls, QStringList{ QStringLiteral("cancelJog") });
}

void TestBackend::engineApplySettings()
{
    emit m_backend->settingsDescribed(rateDescriptors(), {});
    for (int id = 110; id <= 112; ++id)
        emit m_backend->settingReported({ id, QStringLiteral("1000.000") });
    QVERIFY(editSetting(m_engine->settings(), 110, QStringLiteral("1500")));
    QVERIFY(editSetting(m_engine->settings(), 112, QStringLiteral("250.5")));
    m_backend->clearCalls();
    m_engine->applySettings();
    QCOMPARE(m_backend->calls, QStringList{ QStringLiteral("applySettings") });
    // Only the changed values; the order is the dialect's (writeOrder()), in the backend.
    auto changes = m_backend->appliedSettings;
    std::sort(changes.begin(), changes.end(),
              [](const SettingValue &a, const SettingValue &b) { return a.id < b.id; });
    QCOMPARE(changes.size(), 2);
    QCOMPARE(changes.at(0).id, 110);
    QCOMPARE(changes.at(0).value.toDouble(), 1500.0);
    QCOMPARE(changes.at(1).id, 112);
    QCOMPARE(changes.at(1).value.toDouble(), 250.5);
}

void TestBackend::engineGoToPosition()
{
    prepareTravel(-50, -60, -20);
    m_backend->clearCalls();
    QVERIFY2(m_engine->goToPosition(0), qPrintable(m_engine->error()));
    QCOMPARE(m_backend->calls, QStringList{ QStringLiteral("travel") });
    // planPositionTravel(): up to the top (Z -1) at $112, then XY at min($110, $111).
    QCOMPARE(m_backend->travelSteps.size(), 2);
    const auto &raise = m_backend->travelSteps.at(0);
    QCOMPARE(raise.kind, JogRequest::Kind::Travel);
    QCOMPARE(raise.mode, JogRequest::Mode::MachineAbsolute);
    QVERIFY(!raise.axes[0]);
    QVERIFY(!raise.axes[1]);
    QCOMPARE(raise.axes[2], std::optional<double>(-1.0));
    QCOMPARE(raise.feed, 500.0);
    const auto &move = m_backend->travelSteps.at(1);
    QCOMPARE(move.kind, JogRequest::Kind::Travel);
    QCOMPARE(move.mode, JogRequest::Mode::MachineAbsolute);
    QCOMPARE(move.axes[0], std::optional<double>(-10.0));
    QCOMPARE(move.axes[1], std::optional<double>(-20.0));
    QVERIFY(!move.axes[2]);
    QCOMPARE(move.feed, 2000.0);
    QCOMPARE(m_backend->travelTargets,
             (QList<Numeric::Position>{ { -50, -60, -1 }, { -10, -20, -1 } }));
}

// Today findZeroAtPosition() is a Find Z 0 with the approach of the plan (not a travel):
// grblengine.cpp findZeroAtPosition() → controller->findZero(settings).
void TestBackend::engineFindZeroAtPosition()
{
    prepareTravel(-10, -20, -1); // At the top above the entry, as goToPosition() leaves it.
    m_backend->clearCalls();
    QVERIFY2(m_engine->findZeroAtPosition(0), qPrintable(m_engine->error()));
    QCOMPARE(m_backend->calls, QStringList{ QStringLiteral("findZero") });
    const auto &settings = m_backend->probeSettings;
    QCOMPARE(settings.approachXY, QPointF(-10, -20));
    // min(top -1, Z -30 + zeroDistance 10 - 1), bottom Z - 1, the jog feed ($25).
    QCOMPARE(settings.approachZ, -21.0);
    QCOMPARE(settings.bottomZ, -31.0);
    QCOMPARE(settings.approachFeed, 300.0);
}

// ---------------------------------------------------------------------------------------
// Engine mirrors

void TestBackend::engineMirrorsActivity()
{
    QSignalSpy busy(m_engine.get(), &GrblEngine::busyChanged);
    emit m_backend->activityChanged(GrblActivity::Job);
    QCOMPARE(busy.size(), 1);
    QCOMPARE(m_engine->activity(), GrblActivity::Job);
    QVERIFY(m_engine->busy());
    emit m_backend->activityChanged(GrblActivity::None);
    QCOMPARE(busy.size(), 2);
    QCOMPARE(m_engine->activity(), GrblActivity::None);
    QVERIFY(!m_engine->busy());
}

void TestBackend::engineMirrorsErrorProgressAndCompletion()
{
    QSignalSpy error(m_engine.get(), &GrblEngine::errorChanged);
    QSignalSpy progress(m_engine.get(), &GrblEngine::jobProgressChanged);
    QSignalSpy completed(m_engine.get(), &GrblEngine::operationCompleted);
    emit m_backend->errorChanged(QStringLiteral("Probe failed"));
    QCOMPARE(error.size(), 1);
    QCOMPARE(m_engine->error(), QStringLiteral("Probe failed"));
    emit m_backend->jobProgressChanged(0.25);
    QCOMPARE(progress.size(), 1);
    QCOMPARE(m_engine->jobProgress(), 0.25);
    emit m_backend->operationCompleted();
    QCOMPARE(completed.size(), 1);
}

void TestBackend::engineMirrorsJobEstimate()
{
    emit m_backend->activityChanged(GrblActivity::Job);
    m_now = 60000;
    QSignalSpy elapsed(m_engine.get(), &GrblEngine::elapsedChanged);
    // Half done in 60 s: 60 s left (GrblEngine::remainingSeconds()).
    emit m_backend->jobEstimateChanged(50, 100);
    QVERIFY(elapsed.size() >= 1);
    QCOMPARE(m_engine->remainingSeconds(), 60.0);
}

void TestBackend::engineMirrorsReference()
{
    QSignalSpy homed(m_engine.get(), &GrblEngine::homedChanged);
    emit m_backend->referenceChanged(true, true);
    QCOMPARE(homed.size(), 1);
    QVERIFY(m_engine->homed());
    QVERIFY(m_engine->homingEnabled());
    emit m_backend->referenceChanged(false, true);
    QCOMPARE(homed.size(), 2);
    QVERIFY(!m_engine->homed());
}

void TestBackend::engineMirrorsStatus()
{
    MachineStatus status;
    status.state = MachineState::Idle;
    status.stateName = "Idle";
    status.machinePosition = Numeric::Position{ 1, 2, 3 };
    emit m_backend->statusReported(status);
    auto *model = m_engine->grblStatus();
    QVERIFY(model->isValid());
    QCOMPARE(model->grblState(), GrblStatus::GrblState::Idle);
    QVERIFY(model->mPosKnown());
    QCOMPARE(model->mPos().x(), 1.0);
    QCOMPARE(model->mPos().y(), 2.0);
    QCOMPARE(model->mPos().z(), 3.0);
}

void TestBackend::engineMirrorsModalState()
{
    ModalState state;
    state.valid = true;
    state.unitsMode = GrblGCodeState::Inches;
    state.distanceMode = GrblGCodeState::IncrementalProgramming;
    state.coordinateSystem = 591;
    emit m_backend->modalStateReported(state);
    auto *model = m_engine->gcodeState();
    QVERIFY(model->isValid());
    QCOMPARE(model->unitsMode(), GrblGCodeState::Inches);
    QCOMPARE(model->distanceMode(), GrblGCodeState::IncrementalProgramming);
    QCOMPARE(model->coordinateSystem(), 591);
}

void TestBackend::engineMirrorsSettings()
{
    emit m_backend->settingsDescribed(rateDescriptors(), {});
    auto *model = m_engine->settings();
    QCOMPARE(model->rowCount(), 4);
    const int data = model->roleNames().key("data");
    QCOMPARE(settingId(model->data(model->index(3), data)), 300);
    emit m_backend->settingReported({ 110, QStringLiteral("1500.000") });
    QCOMPARE(model->value(110), std::optional<double>(1500.0));
}

void TestBackend::engineMirrorsParameters()
{
    QSignalSpy rates(m_engine.get(), &GrblEngine::maxRatesChanged);
    QSignalSpy travel(m_engine.get(), &GrblEngine::travelInputsChanged);
    const int revision = m_engine->travelRevision();
    emit m_backend->parametersChanged(travelParameters());
    QVERIFY(rates.size() >= 1);
    QCOMPARE(m_engine->maxRates(), (QList<double>{ 3000, 2000, 500 }));
    QVERIFY(travel.size() >= 1);
    QVERIFY(m_engine->travelRevision() != revision);
    // The jog controller follows: limits from the travel, feed from $25.
    auto *jog = m_engine->jog();
    QVERIFY(jog->limitsKnown());
    QCOMPARE(jog->zLowerLimit(), -1.0);
    QCOMPARE(jog->zUpperLimit(), -50.0);
    QCOMPARE(jog->feedRate(), 300.0);
}

void TestBackend::engineMirrorsIdentity()
{
    QSignalSpy identified(m_engine.get(), &GrblEngine::identifiedChanged);
    QVERIFY(!m_engine->identified());
    emit m_backend->connectedChanged(true);
    emit m_backend->identified(halIdentity(QStringLiteral("grblhal")), MachineCapabilities{});
    QVERIFY(identified.size() >= 1);
    QVERIFY(m_engine->identified());
    // Design §5.5: the firmware's display name, e.g. "grblHAL 1.1f".
    QCOMPARE(m_engine->firmware(), QStringLiteral("grblHAL 1.1f"));
    const auto before = identified.size();
    emit m_backend->connectedChanged(false);
    QVERIFY(identified.size() > before);
    QVERIFY(!m_engine->identified());
}

void TestBackend::engineMirrorsSettingsLoaded()
{
    QSignalSpy loaded(m_engine.get(), &GrblEngine::settingsLoadedChanged);
    emit m_backend->settingsLoaded();
    QCOMPARE(loaded.size(), 1);
    QVERIFY(m_engine->settingsLoaded());
    // A new read resets it (design §5.5).
    m_engine->requestSettings();
    QCOMPARE(loaded.size(), 2);
    QVERIFY(!m_engine->settingsLoaded());
}

void TestBackend::engineMirrorsCapabilities()
{
    MachineCapabilities capabilities;
    capabilities.coordinateSystems = 9;
    capabilities.job.dialectName = QStringLiteral("grblHAL");
    capabilities.job.lineLimit = 126;
    capabilities.job.valueLetters = QStringLiteral("AEFHIJKLNPQRSTXYZ");
    emit m_backend->capabilitiesChanged(capabilities);
    const auto rules = m_engine->job()->jobRules();
    QCOMPARE(rules.dialectName, QStringLiteral("grblHAL"));
    QCOMPARE(rules.lineLimit, 126);
    QCOMPARE(rules.valueLetters, QStringLiteral("AEFHIJKLNPQRSTXYZ"));
}

void TestBackend::engineMirrorsCodeDescriptions()
{
    auto *errors = GrblErrorCodeMapper::instance();
    auto *alarms = GrblAlarmCodeMapper::instance();
    QSignalSpy errorsChanged(errors, &GrblErrorCodeMapper::changed);
    QSignalSpy alarmsChanged(alarms, &GrblAlarmCodeMapper::changed);
    // Codes GRBL 1.1 has no text for: the connection's enumerated ($EE/$EA) texts apply.
    CodeDescriptions errorTexts;
    errorTexts.insert(70, { QStringLiteral("Enumerated error"), QStringLiteral("Error details") });
    CodeDescriptions alarmTexts;
    alarmTexts.insert(20, { QStringLiteral("Enumerated alarm"), QStringLiteral("Alarm details") });
    emit m_backend->connectedChanged(true);
    emit m_backend->codesDescribed(errorTexts, alarmTexts);
    QVERIFY(errorsChanged.size() >= 1);
    QVERIFY(alarmsChanged.size() >= 1);
    QCOMPARE(errors->getString(70), QStringLiteral("Enumerated error"));
    QCOMPARE(errors->getDetails(70), QStringLiteral("Error details"));
    QCOMPARE(alarms->getString(20), QStringLiteral("Enumerated alarm"));
    QCOMPARE(alarms->getDetails(20), QStringLiteral("Alarm details"));

    // A disconnect forgets the connection's texts.
    emit m_backend->connectedChanged(false);
    QVERIFY(errors->getString(70) != QStringLiteral("Enumerated error"));
    QVERIFY(alarms->getString(20) != QStringLiteral("Enumerated alarm"));

    // Identified as grblHAL, the mappers use grblHAL's table: error 18 is "Unknown" in
    // GRBL 1.1's table but has no grblHAL text (grblHalDialectCodeTexts), so the
    // enumerated text applies instead of GRBL 1.1's "Unknown".
    CodeDescriptions halErrors;
    halErrors.insert(18, { QStringLiteral("Enumerated 18"), QStringLiteral("Details 18") });
    emit m_backend->connectedChanged(true);
    errorsChanged.clear();
    alarmsChanged.clear();
    // The engine gives both mappers the identified dialect (setDialect() emits changed()).
    emit m_backend->identified(halIdentity(QStringLiteral("grblhal")), MachineCapabilities{});
    QVERIFY(errorsChanged.size() >= 1);
    QVERIFY(alarmsChanged.size() >= 1);
    emit m_backend->codesDescribed(halErrors, CodeDescriptions{});
    QCOMPARE(errors->getString(18), QStringLiteral("Enumerated 18"));
    QCOMPARE(errors->getDetails(18), QStringLiteral("Details 18"));

    // A disconnect goes back to GRBL 1.1's table without descriptions: setDialect(nullptr),
    // which also brings back GRBL's own texts (grblHAL's table is not consulted any more).
    emit m_backend->connectedChanged(false);
    QVERIFY(errors->getString(18) != QStringLiteral("Enumerated 18"));
    QCOMPARE(errors->getString(1), QStringLiteral("Expected command letter"));
    QCOMPARE(alarms->getString(1), QStringLiteral("Hard limit triggered"));
}

void TestBackend::engineDetachStopsRequests()
{
    // Attached: requests arrive (precondition), detached: none, signals ignored.
    m_engine->home();
    QCOMPARE(m_backend->count(QStringLiteral("home")), 1);
    m_engine->detach();
    m_backend->clearCalls();
    m_engine->home();
    m_engine->identify();
    QVERIFY(m_backend->calls.isEmpty());
    emit m_backend->errorChanged(QStringLiteral("Stale"));
    QVERIFY(m_engine->error().isEmpty());
}

// ---------------------------------------------------------------------------------------
// GrblConnection

void TestBackend::connectionInitialValuesOnAttach()
{
    auto *connection = GrblConnection::instance();
    FakeBackend backend;
    backend.connected = true;
    backend.status = TransportStatus::Busy;
    backend.error = 9;
    backend.alarm = 2;
    connection->attach(&backend);
    QVERIFY(connection->isConnected());
    QCOMPARE(connection->status(), GrblConnection::Status::Busy);
    QCOMPARE(connection->errorCode(), 9);
    QCOMPARE(connection->alarmCode(), 2);
    connection->detach();
}

void TestBackend::connectionMirrorsSignals()
{
    auto *connection = GrblConnection::instance();
    FakeBackend backend;
    connection->attach(&backend);
    QSignalSpy connected(connection, &GrblConnection::isConnectedChanged);
    QSignalSpy status(connection, &GrblConnection::statusChanged);
    QSignalSpy error(connection, &GrblConnection::errorCodeChanged);
    QSignalSpy alarm(connection, &GrblConnection::alarmCodeChanged);

    emit backend.connectedChanged(true);
    QCOMPARE(connected.size(), 1);
    QVERIFY(connection->isConnected());
    emit backend.transportStatusChanged(TransportStatus::Idle);
    QCOMPARE(status.size(), 1);
    QCOMPARE(connection->status(), GrblConnection::Status::Idle);
    emit backend.transportStatusChanged(TransportStatus::Error);
    QCOMPARE(status.size(), 2);
    QCOMPARE(connection->status(), GrblConnection::Status::Error);
    emit backend.errorCodeChanged(20);
    QCOMPARE(error.size(), 1);
    QCOMPARE(connection->errorCode(), 20);
    emit backend.alarmCodeChanged(1);
    QCOMPARE(alarm.size(), 1);
    QCOMPARE(connection->alarmCode(), 1);
    emit backend.connectedChanged(false);
    QCOMPARE(connected.size(), 2);
    QVERIFY(!connection->isConnected());
    connection->detach();
}

void TestBackend::connectionForwardsRequests()
{
    auto *connection = GrblConnection::instance();
    FakeBackend backend;
    connection->attach(&backend);
    QSignalSpy connected(connection, &GrblConnection::isConnectedChanged);
    connection->connectPortName(QStringLiteral("ttyFAKE0"));
    QTRY_VERIFY_WITH_TIMEOUT(connection->isConnected(), 1000);
    QCOMPARE(backend.calls.value(0), QStringLiteral("connectPort"));
    QCOMPARE(backend.arguments.value(0), QVariantList{ QStringLiteral("ttyFAKE0") });
    QCOMPARE(connected.size(), 1);

    backend.clearCalls();
    connection->clearError();
    connection->clearAlarm();
    connection->disconnectPort();
    QTRY_VERIFY_WITH_TIMEOUT(!connection->isConnected(), 1000);
    QCOMPARE(backend.calls,
             (QStringList{ QStringLiteral("clearError"), QStringLiteral("clearAlarm"),
                           QStringLiteral("disconnectPort") }));
    connection->detach();
}

// Connect, Cancel, Connect before the backend's thread answers: only the last request's
// outcome is announced, read with isConnected() after it (grblconnection.cpp requestPort()).
void TestBackend::connectionCoalescesPortRequests()
{
    auto *connection = GrblConnection::instance();
    auto *backend = new FakeBackend;
    QThread thread;
    thread.start();
    backend->moveToThread(&thread);
    // Brings the backend back and stops the thread, on failure too.
    QStringList calls;
    bool finished = false;
    const auto finish = [&] {
        if (finished)
            return;
        finished = true;
        connection->detach();
        auto *main = QThread::currentThread();
        QMetaObject::invokeMethod(backend, [backend, main] { backend->moveToThread(main); },
                                  Qt::BlockingQueuedConnection);
        thread.quit();
        thread.wait();
        calls = backend->calls;
        delete backend;
    };
    const auto guard = qScopeGuard(finish);

    connection->attach(backend);
    QSignalSpy connected(connection, &GrblConnection::isConnectedChanged);
    connection->connectPortName(QStringLiteral("ttyFAKE0"));
    connection->disconnectPort();
    connection->connectPortName(QStringLiteral("ttyFAKE1"));
    QTRY_COMPARE_WITH_TIMEOUT(connected.size(), 1, 2000);
    QTest::qWait(50);
    QCOMPARE(connected.size(), 1);
    QVERIFY(connection->isConnected());

    finish();
    QCOMPARE(calls,
             (QStringList{ QStringLiteral("connectPort"), QStringLiteral("disconnectPort"),
                           QStringLiteral("connectPort") }));
}

// ---------------------------------------------------------------------------------------
// GrblConsole

void TestBackend::consoleSendsInput()
{
    GrblConsole console;
    FakeBackend backend;
    console.attach(&backend);
    console.sendCommand(QStringLiteral("G0 X1"));
    QCOMPARE(backend.calls, QStringList{ QStringLiteral("sendConsoleCommand") });
    QCOMPARE(backend.arguments.value(0),
             (QVariantList{ QStringLiteral("G0 X1"), int(CommandPriority::Front) }));
    console.detach();
}

void TestBackend::consoleRecordsBackendTraffic()
{
    GrblConsole console;
    FakeBackend backend;
    console.attach(&backend);
    console.setNoStatus(true);
    // Status polls and reports are hidden.
    emit backend.commandSent("?", true);
    emit backend.responseReceived("<Idle|MPos:0.000,0.000,0.000|FS:0,0>", true);
    QCOMPARE(console.count(), 0);
    emit backend.commandSent("G0 X1", false);
    emit backend.responseReceived("ok", false);
    // The backend classifies, not the console: not a status report, so shown.
    emit backend.responseReceived("<not a status>", false);
    QCOMPARE(console.count(), 3);
    const auto type = [&](int row) {
        return console.data(console.index(row), GrblConsole::TypeRole).toInt();
    };
    const auto log = [&](int row) {
        return console.data(console.index(row), GrblConsole::LogRole).toString();
    };
    QCOMPARE(type(0), int(GrblConsoleRecord::Command));
    QCOMPARE(log(0), QStringLiteral("G0 X1"));
    QCOMPARE(type(1), int(GrblConsoleRecord::Response));
    QCOMPARE(log(1), QStringLiteral("ok"));
    QCOMPARE(type(2), int(GrblConsoleRecord::Response));
    QCOMPARE(log(2), QStringLiteral("<not a status>"));
    console.detach();
}

void TestBackend::consoleShowsStatusWhenAsked()
{
    GrblConsole console;
    FakeBackend backend;
    console.attach(&backend);
    console.setNoStatus(false);
    emit backend.commandSent("?", true);
    emit backend.responseReceived("<Idle|MPos:0.000,0.000,0.000|FS:0,0>", true);
    QCOMPARE(console.count(), 2);
    QCOMPARE(console.data(console.index(0), GrblConsole::TypeRole).toInt(),
             int(GrblConsoleRecord::Status));
    QCOMPARE(console.data(console.index(1), GrblConsole::TypeRole).toInt(),
             int(GrblConsoleRecord::Status));
    QCOMPARE(console.data(console.index(1), GrblConsole::LogRole).toString(),
             QStringLiteral("<Idle|MPos:0.000,0.000,0.000|FS:0,0>"));
    console.detach();
}

void TestBackend::consoleWriteNote()
{
    GrblConsole console;
    QSignalSpy count(&console, &GrblConsole::countChanged);
    console.writeNote(QStringLiteral("The controller reports grblHAL"));
    QCOMPARE(console.count(), 1);
    QCOMPARE(count.size(), 1);
    QCOMPARE(console.data(console.index(0), GrblConsole::LogRole).toString(),
             QStringLiteral("The controller reports grblHAL"));
}

// ---------------------------------------------------------------------------------------
// GrblProbeController

void TestBackend::probeMirrorsSession()
{
    GrblProbeController probe;
    FakeProbeSession session;
    probe.attach(&session);

    emit session.busyChanged(true, true);
    QVERIFY(probe.busy());
    QVERIFY(probe.findingZero());
    emit session.errorChanged(QStringLiteral("No contact"));
    QCOMPARE(probe.error(), QStringLiteral("No contact"));
    const ProbeZeroReference reference{ 55, -12.5, QPointF(3, 4) };
    emit session.zeroReferenceChanged(true, reference);
    QVERIFY(probe.zeroFound());
    QCOMPARE(probe.zeroReference().coordinateSystem, 55);
    QCOMPARE(probe.zeroReference().machineZ, -12.5);
    emit session.busyChanged(false, false);
    QVERIFY(!probe.busy());

    QVERIFY(probe.configure(0, 0, 4, 4, 3, 3, 5, -2, 100));
    emit session.busyChanged(true, false);
    emit session.scanStarted();
    emit session.samplesChanged(4);
    QCOMPARE(probe.progress(), 4.0 / 9.0);
    QSignalSpy probed(&probe, &GrblProbeController::mapProbed);
    emit session.scanCompleted({ TestSupport::map(), {}, 0.5 });
    QCOMPARE(probed.size(), 1);
    QVERIFY(probe.hasMap());
    QCOMPARE(probe.referenceZ(), 0.5);
    emit session.busyChanged(false, false);
    emit session.compensationChanged(true);
    QVERIFY(probe.enabled());
}

void TestBackend::probeForwardsRequests()
{
    GrblProbeController probe;
    FakeProbeSession session;
    probe.attach(&session);
    probe.forgetZero();
    const ProbeZeroReference reference{ 54, -7, QPointF(1, 2) };
    probe.setZeroReference(reference);
    QCOMPARE(session.calls,
             (QStringList{ QStringLiteral("forgetZero"), QStringLiteral("setZeroReference") }));
    QCOMPARE(session.zeroReference.machineZ, -7.0);
    QCOMPARE(session.zeroReference.machineXY, QPointF(1, 2));

    emit session.scanCompleted({ TestSupport::map(), {}, 0 });
    session.calls.clear();
    probe.setEnabled(true);
    QCOMPARE(session.calls, QStringList{ QStringLiteral("setCompensation") });
    QVERIFY(session.compensation);
    QVERIFY(session.lastMap.map.isValid());
}

void TestBackend::probeReattach()
{
    GrblProbeController probe;
    FakeProbeSession first;
    FakeProbeSession second;
    probe.attach(&first);
    probe.attach(&second);
    // The first session is no longer heard nor asked.
    emit first.errorChanged(QStringLiteral("Old session"));
    QVERIFY(probe.error().isEmpty());
    probe.forgetZero();
    QVERIFY(first.calls.isEmpty());
    QCOMPARE(second.calls, QStringList{ QStringLiteral("forgetZero") });
    emit second.errorChanged(QStringLiteral("New session"));
    QCOMPARE(probe.error(), QStringLiteral("New session"));
}

void TestBackend::probeAttachNull()
{
    GrblProbeController probe;
    FakeProbeSession session;
    probe.attach(&session);
    probe.forgetZero();
    QCOMPARE(session.calls.size(), 1); // Attached before: the request arrived.
    // Probing disabled: nothing heard, nothing asked, no crash.
    probe.attach(static_cast<ProbeSession *>(nullptr));
    session.calls.clear();
    probe.forgetZero();
    probe.setZeroReference({ 54, -1, QPointF(0, 0) });
    QVERIFY(session.calls.isEmpty());
    emit session.errorChanged(QStringLiteral("Detached"));
    QVERIFY(probe.error().isEmpty());
}

// ---------------------------------------------------------------------------------------
// MachineBackendHost

void TestBackend::hostAttachesAll()
{
    m_engine->detach();
    GrblConsole console;
    auto *connection = GrblConnection::instance();
    {
        MachineBackendHost host;
        host.setFacades(m_engine.get(), connection, &console);
        auto backend = std::make_unique<FakeBackend>();
        auto *fake = backend.get();
        fake->status = TransportStatus::Idle;
        fake->connected = true;
        host.start(std::move(backend), false);
        QCOMPARE(host.backend(), static_cast<MachineBackend *>(fake));

        // Engine: requests and mirrors.
        m_engine->identify();
        QCOMPARE(fake->count(QStringLiteral("identify")), 1);
        emit fake->errorChanged(QStringLiteral("From the host's backend"));
        QCOMPARE(m_engine->error(), QStringLiteral("From the host's backend"));
        // Connection: initial values and mirrors.
        QVERIFY(connection->isConnected());
        QCOMPARE(connection->status(), GrblConnection::Status::Idle);
        emit fake->transportStatusChanged(TransportStatus::Busy);
        QCOMPARE(connection->status(), GrblConnection::Status::Busy);
        // Console.
        emit fake->commandSent("G0 X1", false);
        QCOMPARE(console.count(), 1);
        // Probe controller: the backend's session.
        emit fake->probe->busyChanged(true, false);
        QVERIFY(m_engine->probe()->busy());
        emit fake->probe->busyChanged(false, false);
    }
    connection->detach();
}

void TestBackend::hostReplaceRefusedWhileConnected()
{
    m_engine->detach();
    GrblConsole console;
    auto *connection = GrblConnection::instance();
    {
        MachineBackendHost host;
        host.setFacades(m_engine.get(), connection, &console);
        auto backend = std::make_unique<FakeBackend>();
        auto *fake = backend.get();
        host.start(std::move(backend), false);
        fake->connected = true;
        emit fake->connectedChanged(true);
        int shutdowns = 0;
        bool destroyed = false;
        QVERIFY(!host.replace(std::make_unique<CountingBackend>(&shutdowns, &destroyed)));
        QCOMPARE(host.backend(), static_cast<MachineBackend *>(fake));
        // Nothing changed: the facades still talk to the first backend.
        m_engine->identify();
        QCOMPARE(fake->count(QStringLiteral("identify")), 1);
    }
    connection->detach();
}

void TestBackend::hostReplaceReattaches()
{
    m_engine->detach();
    GrblConsole console;
    auto *connection = GrblConnection::instance();
    {
        MachineBackendHost host;
        host.setFacades(m_engine.get(), connection, &console);
        int firstShutdowns = 0;
        bool firstDestroyed = false;
        host.start(std::make_unique<CountingBackend>(&firstShutdowns, &firstDestroyed), false);
        auto replacement = std::make_unique<FakeBackend>();
        auto *fake = replacement.get();
        fake->status = TransportStatus::Unknown;
        QVERIFY(host.replace(std::move(replacement)));
        QCOMPARE(host.backend(), static_cast<MachineBackend *>(fake));
        QTRY_VERIFY_WITH_TIMEOUT(firstDestroyed, 1000);

        // Every facade follows the new backend.
        m_engine->identify();
        QCOMPARE(fake->count(QStringLiteral("identify")), 1);
        emit fake->errorChanged(QStringLiteral("From the replacement"));
        QCOMPARE(m_engine->error(), QStringLiteral("From the replacement"));
        emit fake->transportStatusChanged(TransportStatus::Busy);
        QCOMPARE(connection->status(), GrblConnection::Status::Busy);
        console.sendCommand(QStringLiteral("$$"));
        QCOMPARE(fake->count(QStringLiteral("sendConsoleCommand")), 1);
        emit fake->responseReceived("ok", false);
        QCOMPARE(console.count(), 1);
        emit fake->probe->busyChanged(true, false);
        QVERIFY(m_engine->probe()->busy());
        emit fake->probe->busyChanged(false, false);
    }
    connection->detach();
}

void TestBackend::hostShutdownOnce()
{
    m_engine->detach();
    GrblConsole console;
    auto *connection = GrblConnection::instance();
    int shutdowns = 0;
    bool destroyed = false;
    {
        MachineBackendHost host;
        host.setFacades(m_engine.get(), connection, &console);
        host.start(std::make_unique<CountingBackend>(&shutdowns, &destroyed), false);
        host.shutdown();
        QCOMPARE(shutdowns, 1);
    }
    QCOMPARE(shutdowns, 1);
    connection->detach();
}

// ---------------------------------------------------------------------------------------
// BackendSelection

void TestBackend::backendSelectionDefaultsToAuto()
{
    auto *selection = BackendSelection::instance();
    selection->setSettingsPath(freshPath(QStringLiteral("selection")));
    QCOMPARE(selection->selected(), QStringLiteral("auto"));
    QCOMPARE(selection->selectedIndex(), 0);
    QVERIFY(selection->detected().isEmpty());
    QVERIFY(selection->mismatch().isEmpty());
}

void TestBackend::backendSelectionReadsSavedChoice()
{
    const QString path = freshPath(QStringLiteral("selection"));
    QSettings(path, QSettings::IniFormat)
            .setValue(QStringLiteral("connection/backend"), QStringLiteral("grblhal"));
    auto *selection = BackendSelection::instance();
    selection->setSettingsPath(path);
    QCOMPARE(selection->selected(), QStringLiteral("grblhal"));
    QCOMPARE(selection->selectedIndex(), 2);
}

void TestBackend::backendSelectionUnknownSavedValueIsAuto()
{
    auto *selection = BackendSelection::instance();
    const QString forced = freshPath(QStringLiteral("selection"));
    QSettings(forced, QSettings::IniFormat)
            .setValue(QStringLiteral("connection/backend"), QStringLiteral("grbl"));
    selection->setSettingsPath(forced);
    QCOMPARE(selection->selected(), QStringLiteral("grbl"));

    const QString path = freshPath(QStringLiteral("selection"));
    QSettings(path, QSettings::IniFormat)
            .setValue(QStringLiteral("connection/backend"), QStringLiteral("fluidnc"));
    selection->setSettingsPath(path);
    QCOMPARE(selection->selected(), QStringLiteral("auto"));
    QCOMPARE(selection->selectedIndex(), 0);
}

void TestBackend::backendSelectionPersistsAndForwards()
{
    auto *selection = BackendSelection::instance();
    const QString path = freshPath(QStringLiteral("selection"));
    selection->setSettingsPath(path);
    FakeBackend backend;
    selection->attach(&backend);
    QSignalSpy changed(selection, &BackendSelection::selectedChanged);
    backend.clearCalls();

    selection->setSelected(QStringLiteral("grbl"));
    QCOMPARE(changed.size(), 1);
    QCOMPARE(selection->selectedIndex(), 1);
    QCOMPARE(QSettings(path, QSettings::IniFormat).value(QStringLiteral("connection/backend")),
             QVariant(QStringLiteral("grbl")));
    QCOMPARE(backend.calls, QStringList{ QStringLiteral("setDialectChoice") });
    QCOMPARE(backend.arguments.value(0), QVariantList{ QStringLiteral("grbl") });

    backend.clearCalls();
    selection->setSelectedIndex(2);
    QCOMPARE(selection->selected(), QStringLiteral("grblhal"));
    QCOMPARE(QSettings(path, QSettings::IniFormat).value(QStringLiteral("connection/backend")),
             QVariant(QStringLiteral("grblhal")));
    QCOMPARE(backend.calls, QStringList{ QStringLiteral("setDialectChoice") });
    QCOMPARE(backend.arguments.value(0), QVariantList{ QStringLiteral("grblhal") });

    selection->setSelected(QStringLiteral("auto"));
    QCOMPARE(QSettings(path, QSettings::IniFormat).value(QStringLiteral("connection/backend")),
             QVariant(QStringLiteral("auto")));
    selection->detach();
}

void TestBackend::backendSelectionMismatchOnForcedChoice()
{
    auto *selection = BackendSelection::instance();
    auto *console = GrblConsole::instance();
    selection->setSettingsPath(freshPath(QStringLiteral("selection")));
    FakeBackend backend;
    selection->attach(&backend);
    selection->setSelected(QStringLiteral("grbl"));
    QSignalSpy detected(selection, &BackendSelection::detectedChanged);
    const int records = console->count();

    // Forced GRBL, the controller says grblHAL: a warning and one console note.
    emit backend.connectedChanged(true);
    emit backend.identified(halIdentity(QStringLiteral("grbl")), MachineCapabilities{});
    QVERIFY(detected.size() >= 1);
    QCOMPARE(selection->detected(), QStringLiteral("grblHAL"));
    QVERIFY(!selection->mismatch().isEmpty());
    QCOMPARE(console->count(), records + 1);

    // A re-identification on the same connection (a controller reset) notes nothing more.
    emit backend.identified(halIdentity(QStringLiteral("grbl")), MachineCapabilities{});
    QVERIFY(!selection->mismatch().isEmpty());
    QCOMPARE(console->count(), records + 1);

    // Disconnected: nothing detected, no warning.
    emit backend.connectedChanged(false);
    QVERIFY(selection->detected().isEmpty());
    QVERIFY(selection->mismatch().isEmpty());
    QCOMPARE(console->count(), records + 1);

    // The next connection notes it once again.
    emit backend.connectedChanged(true);
    emit backend.identified(halIdentity(QStringLiteral("grbl")), MachineCapabilities{});
    QVERIFY(!selection->mismatch().isEmpty());
    QCOMPARE(console->count(), records + 2);
    emit backend.identified(halIdentity(QStringLiteral("grbl")), MachineCapabilities{});
    QCOMPARE(console->count(), records + 2);
    emit backend.connectedChanged(false);
    selection->setSelected(QStringLiteral("auto"));
    selection->detach();
}

void TestBackend::backendSelectionNoMismatchForAutoOrSame()
{
    auto *selection = BackendSelection::instance();
    auto *console = GrblConsole::instance();
    selection->setSettingsPath(freshPath(QStringLiteral("selection")));
    FakeBackend backend;
    selection->attach(&backend);
    const int records = console->count();

    selection->setSelected(QStringLiteral("auto"));
    emit backend.connectedChanged(true);
    emit backend.identified(halIdentity(QStringLiteral("grblhal")), MachineCapabilities{});
    QCOMPARE(selection->detected(), QStringLiteral("grblHAL"));
    QVERIFY(selection->mismatch().isEmpty());
    emit backend.connectedChanged(false);

    selection->setSelected(QStringLiteral("grblhal"));
    emit backend.connectedChanged(true);
    emit backend.identified(halIdentity(QStringLiteral("grblhal")), MachineCapabilities{});
    QCOMPARE(selection->detected(), QStringLiteral("grblHAL"));
    QVERIFY(selection->mismatch().isEmpty());
    QCOMPARE(console->count(), records);
    emit backend.connectedChanged(false);
    selection->setSelected(QStringLiteral("auto"));
    selection->detach();
}

// The mismatch warning is translated: a language change announces it again (the tooltip
// rebinds), and only while something is detected.
void TestBackend::backendSelectionMismatchFollowsLanguage()
{
    auto *selection = BackendSelection::instance();
    selection->setSettingsPath(freshPath(QStringLiteral("selection")));
    FakeBackend backend;
    selection->attach(&backend);
    selection->setSelected(QStringLiteral("grbl"));
    QSignalSpy detected(selection, &BackendSelection::detectedChanged);
    emit GrblLanguage::instance()->languageChanged();
    QCOMPARE(detected.size(), 0);

    emit backend.connectedChanged(true);
    emit backend.identified(halIdentity(QStringLiteral("grbl")), MachineCapabilities{});
    QVERIFY(!selection->mismatch().isEmpty());
    detected.clear();
    emit GrblLanguage::instance()->languageChanged();
    QCOMPARE(detected.size(), 1);

    emit backend.connectedChanged(false);
    selection->setSelected(QStringLiteral("auto"));
    selection->detach();
}

// ---------------------------------------------------------------------------------------
// Leak scan (design §1 A): the engine knows the backend interface only.

void TestBackend::engineLeakScan()
{
    const QString root = QStringLiteral(QTGRBL_SOURCE_DIR "/src/grbl/QtGrbl/");
    for (const char *name : { "grblengine.h", "grblengine.cpp" }) {
        QFile file(root + QLatin1StringView(name));
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(file.fileName()));
        const QByteArray text = file.readAll();
        for (const char *leak : { "grblcontroller.h", "grblserial.h", "grblresponse.h", "\"$" }) {
            QVERIFY2(!text.contains(leak),
                     qPrintable(QStringLiteral("%1 contains %2").arg(QLatin1StringView(name),
                                                                    QLatin1StringView(leak))));
        }
    }
}

int main(int argc, char **argv)
{
    // The engine reads and writes the height map and saved positions under the user's
    // data and config folders: keep them in a temporary one.
    QTemporaryDir home;
    qputenv("XDG_DATA_HOME", QFile::encodeName(home.filePath(QStringLiteral("data"))));
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(home.filePath(QStringLiteral("config"))));
    QGuiApplication app(argc, argv);
    TestBackend test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_backend.moc"
