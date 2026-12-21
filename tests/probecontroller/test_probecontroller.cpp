/*
 * MIT License
 *
 * Copyright (c) 2025 Alexey Edelev <semlanik@gmail.com>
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

#include <QtTest>

#include "../testsupport.h"
#include "grblheightmap.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <limits>

struct TestVertexPoint
{
    int col = 0;
    int row = 0;
    qreal z = 0;
};

struct TestPoint
{
    qreal x = 0;
    qreal y = 0;
    qreal expected = 0;
};

class TestProbeController : public QObject
{
    Q_OBJECT
private slots:
    void scanCompletionAdoptsItsGrid();
    void heightMapInterpolation_data();
    void heightMapInterpolation();
    void boundsAndMissingSamples();
    void bilinearPlaneAndEdges();
    void snapshotUnitsAndOffsets();
    void scanAndPersistence();
    void probeFailure_data();
    void probeFailure();
    void configurationAndCancellation();
    void g20AndReportScaleIndependence();
    void g21WithInchReports();
    void invalidSnapshotsNeverReady();
    void snapshotReadsMaxRates();
    void snapshotSettingsStrict_data();
    void snapshotSettingsStrict();
    void wPosAndG55Reporting();
    void findZeroSetsWorkZ_data();
    void findZeroSetsWorkZ();
    void findZeroKeepsMap();
    void findZeroSoftLimits();
    void findZeroRequiresClearanceAbovePlate();
    void findZeroRejectsBadContact_data();
    void findZeroRejectsBadContact();
    void findZeroIsExclusive();
    void zeroApproachLines_data();
    void zeroApproachLines();
    void zeroApproachRetractsToClearance();
    void zeroRetractStaysBelowCeiling();
    void zeroApproachContactAborts();
    void zeroApproachNeedsReport();
    void zeroApproachAtStartSkipsDescent();
    void zeroApproachRefusedUpward();
    void zeroApproachRefusedAwayFromXY();
    void zeroWithoutApproachUnchanged();
    void scanNeedsFoundZero();
    void scanRefusesChangedZero_data();
    void scanRefusesChangedZero();
    void scanChecksZeroFirst_data();
    void scanChecksZeroFirst();
    void scanNeedsRoomAroundZero_data();
    void scanNeedsRoomAroundZero();
    void zeroCheckFollowsMachineXY();
    void accessoriesBlockProbing_data();
    void accessoriesBlockProbing();
    void snapshotAccessoryReportCountsAsOn_data();
    void snapshotAccessoryReportCountsAsOn();
    void snapshotAccessoryReportDuringParameters();
    void zeroJsonRoundTrip();
    void zeroAbsentInOldFile();
    void zeroInvalidRefused();
    void rebindRefusedWithoutZero();
    void rebindRefusedElsewhere();
    void rebindRefusedMapWithoutZero();
    void rebindAccepted();
    void rebindPendingCleared();
    void rebindAdoptedAtJobStart();
    void rebindRefusedAtJobStart();
    void matchWithoutRebind();
    void canRebindRules();
    void needsRebindRules();
    void zeroEstablishedEveryTime();
    void rebindMirrorsAndRequests();
    void mapZeroKeptAndDropped();
    void mapReboundUpdatesMap();
};

namespace {
// A snapshot at machine X/Y 10.123/-20.765 and machine Z mz, in the active
// G54 with the given G92 and tool length Z offsets (all mm).
QtGrbl::MachineSnapshot zeroSnapshot(double mz, double g92z = 0, double tlo = 0,
                                     bool inches = false, bool softLimits = false,
                                     double travelZ = 0)
{
    const double scale = inches ? 25.4 : 1;
    const auto n = [scale](double v) { return TestSupport::number(v / scale); };
    QtGrbl::MachineSnapshot state;
    state.consume(inches ? "$13=1" : "$13=0");
    state.consume(softLimits ? "$20=1" : "$20=0");
    state.consume("$132=" + TestSupport::number(travelZ));
    state.consume("[GC:G1 G54 G17 G21 G91 G94 M5 M9 T0 F" + n(120) + " S0]");
    state.consume("[G54:" + n(10.123) + "," + n(-20.765) + "," + n(-30.5) + "]");
    state.consume("[G92:0,0," + n(g92z) + "]");
    state.consume("[TLO:" + n(tlo) + "]");
    state.consume("<Idle|MPos:" + n(10.123) + "," + n(-20.765) + "," + n(mz) + ">");
    return state;
}
struct ZeroRun
{
    QByteArrayList transcript;
    bool zeroSet = false;
};
// Acknowledges every request; the G38.2 reports contact at machine Z hitZ
// (or the given report instead).
// With settings, they replace the controller's (an approach height). The
// descent's G38.3 reaches its target without contact (PRB ...:0), or touches
// at machine Z descentHitZ when that is a number (PRB ...:1).
ZeroRun runFindZero(TestSupport::ProbeHarness &probe, const QtGrbl::MachineSnapshot &state,
                    double hitZ, const QByteArray &report = { }, bool acknowledgeProbe = true,
                    const QtGrbl::ProbeSettings *settings = nullptr,
                    double descentHitZ = qQNaN())
{
    ZeroRun run;
    QByteArrayList requests;
    const auto requested = QObject::connect(probe.session(), &QtGrbl::GrblProbeSession::commandRequested,
                                            &probe, [&](const QByteArray &command) {
                                                requests.append(command);
                                            });
    const auto done = QObject::connect(probe.session(), &QtGrbl::GrblProbeSession::zeroSet, &probe,
                                       [&] { run.zeroSet = true; });
    if (settings)
        probe.session()->beginFindZero(*settings, state);
    else
        probe.beginFindZero(state);
    for (int next = 0; probe.busy() && next < requests.size() && next < 100; ++next) {
        const auto command = requests[next];
        if (command.contains("G38.3")) {
            const double x = state.position[0] + state.offset[0];
            const double y = state.position[1] + state.offset[1];
            const bool contact = !std::isnan(descentHitZ);
            const double z = contact ? descentHitZ : TestSupport::word(command, 'Z') + state.offset[2];
            probe.receiveResponse("[PRB:" + TestSupport::number(x / state.reportScale) + ","
                                  + TestSupport::number(y / state.reportScale) + ","
                                  + TestSupport::number(z / state.reportScale)
                                  + (contact ? ":1]" : ":0]"));
            if (!probe.busy())
                break;
        } else if (command.contains("G38.2")) {
            const double x = state.position[0] + state.offset[0];
            const double y = state.position[1] + state.offset[1];
            probe.receiveResponse(!report.isEmpty()
                                      ? report
                                      : "[PRB:" + TestSupport::number(x / state.reportScale) + ","
                                          + TestSupport::number(y / state.reportScale) + ","
                                          + TestSupport::number(hitZ / state.reportScale) + ":1]");
            if (!acknowledgeProbe || !probe.busy())
                break;
        }
        probe.commandFinished(command, true);
    }
    QObject::disconnect(requested);
    QObject::disconnect(done);
    run.transcript = requests;
    return run;
}
} // namespace

void TestProbeController::heightMapInterpolation_data()
{
    QTest::addColumn<QRectF>("rect");
    QTest::addColumn<QtGrbl::GridSize>("grid");
    QTest::addColumn<std::vector<TestVertexPoint>>("vertices");
    QTest::addColumn<std::vector<TestPoint>>("points");

    QTest::newRow("(3.0x3.0, 4x4, 0.0)")
        << QRectF(0.0, 0.0, 3.0, 3.0)
        << QtGrbl::GridSize(4, 4)
        << std::vector<TestVertexPoint>{{0,0,0},{1,0,0},{2,0,0},{3,0,0},
                                        {0,1,0},{1,1,0},{2,1,0},{3,1,0},
                                        {0,2,0},{1,2,0},{2,2,0},{3,2,0},
                                        {0,3,0},{1,3,0},{2,3,0},{3,3,0}}
        << std::vector<TestPoint>{{-1.1, -2.1, 0.0},
                                  {0.0, 0.0, 0.0},
                                  {0.2, 0.2, 0.0},
                                  {1.3, 1.3, 0.0},
                                  {2.4, 2.4, 0.0},
                                  {3.0, 3.0, 0.0},
                                  {3.5, 3.5, 0.0}};
    QTest::newRow("(4.0x4.0, 5x5, x^3 + y^3)")
        << QRectF(1.023, 0.63, 4.0, 4.0)
        << QtGrbl::GridSize(5, 5)
        << std::vector<TestVertexPoint>{{0, 0, 0.00},{1, 0, 1.00},{2, 0, 8.00},{3, 0, 27.0},{4, 0, 64.00},
                                        {0, 1, 1.00},{1, 1, 2.00},{2, 1, 9.00},{3, 1, 28.0},{4, 1, 65.00},
                                        {0, 2, 8.00},{1, 2, 9.00},{2, 2, 16.0},{3, 2, 35.0},{4, 2, 72.00},
                                        {0, 3, 27.0},{1, 3, 28.0},{2, 3, 35.0},{3, 3, 54.0},{4, 3, 91.00},
                                        {0, 4, 64.0},{1, 4, 65.0},{2, 4, 72.0},{3, 4, 91.0},{4, 4, 128.0}}
        // Bilinear: linear between grid lines, so x^3 + y^3 sampled at the
        // integers reads as the sum of the two linear interpolations.
        << std::vector<TestPoint>{{1.500 + 1.023, 1.50 + 0.63, 9.0},
                                  {2.250 + 1.023, 1.750 + 0.63, 19.0},
                                  {1.200 + 1.023, 3.400 + 0.63, 44.2},
                                  {2.800 + 1.023, 2.100 + 0.63, 33.1},
                                  {3.500 + 1.023, 0.500 + 0.63, 46.0},
                                  {1.500 + 1.023, 1.500 + 0.63, 9.0},
                                  {1.200 + 1.023, 1.800 + 0.63, 9.0},
                                  {2.000 + 1.023, 1.500 + 0.63, 12.5},
                                  {1.750 + 1.023, 1.250 + 0.63, 9.0},
                                  {1.500 + 1.023, 2.000 + 0.63, 12.5},
                                  {4.000 + 1.023, 4.000 + 0.63, 128.0},
                                  {2.000 + 1.023, 3.000 + 0.63, 35.0},};
}

void TestProbeController::heightMapInterpolation()
{
    QFETCH(QRectF, rect);
    QFETCH(QtGrbl::GridSize, grid);
    QFETCH(std::vector<TestVertexPoint>, vertices);
    QFETCH(std::vector<TestPoint>, points);

    QtGrbl::HeightMap map;
    map.setRect(rect);
    map.setSize(grid);
    for (const auto &vertex : vertices)
        map.setVertexHeight(vertex.col, vertex.row, vertex.z);

    for (const auto &point : points) {
        const auto actual = map.interpolateBilinear(point.x, point.y);
        if (!map.contains(point.x, point.y)) {
            QVERIFY(std::isnan(actual));
        } else {
            QVERIFY2(TestSupport::near(actual, point.expected, 2e-11),
                     qPrintable(QString("%1 != %2")
                                    .arg(actual, 0, 'g', 17)
                                    .arg(point.expected, 0, 'g', 17)));
        }
    }
}

void TestProbeController::boundsAndMissingSamples()
{
    QtGrbl::HeightMap map;
    QVERIFY(!map.setSize({ 2, 0 }));
    QVERIFY(!map.setSize({ -1, 2 }));
    QVERIFY(!map.setSize({ std::numeric_limits<int>::max(), std::numeric_limits<int>::max() }));
    QVERIFY(!map.setRect({ 0, 0, 0, 1 }));
    QVERIFY(!map.setRect({ 1e20, 0, 1, 1 }));
    QVERIFY(!map.setRect({ 0, 0, std::numeric_limits<double>::infinity(), 1 }));
    QVERIFY(map.setRect({ 0, 0, 1, 1 }));
    QVERIFY(map.setSize({ 2, 2 }));
    QVERIFY(!map.isValid());
    QVERIFY(std::isnan(map.interpolateBilinear(0.5, 0.5)));
    QVERIFY(!map.setVertexHeight(2, 0, 1));
    QVERIFY(!map.setVertexHeight(0, 2, 1));
    QVERIFY(!map.setVertexHeight(-1, 0, 1));
    QVERIFY(std::isnan(map.value(0, 2)));
    QVERIFY(!map.setVertexHeight(0, 0, std::numeric_limits<double>::quiet_NaN()));
    QVERIFY(!map.setVertexHeight(0, 0, std::numeric_limits<double>::infinity()));
    for (int row = 0; row < 2; ++row)
        for (int col = 0; col < 2; ++col)
            QVERIFY(map.setVertexHeight(col, row, 0.25));
    QVERIFY(map.isValid());
    QVERIFY(map.setVertexHeight(0, 0, 0.75));
    QVERIFY(map.isValid());
    QVERIFY(std::isnan(map.interpolateBilinear(std::numeric_limits<double>::infinity(), 0)));
    map.clear();
    QVERIFY(!map.isValid());
    QVERIFY(std::isnan(map.value(0, 0)));
}
void TestProbeController::bilinearPlaneAndEdges()
{
    const auto map = TestSupport::map({ 1.023, -8.63, 7.3, 2.1 }, { 4, 7 });
    QVERIFY(map.isValid());
    for (int row = 0; row <= 100; ++row)
        for (int col = 0; col <= 100; ++col) {
            double x = map.rect().x() + map.rect().width() * col / 100.0;
            double y = map.rect().y() + map.rect().height() * row / 100.0;
            QVERIFY(TestSupport::near(map.interpolateBilinear(x, y), TestSupport::plane(x, y),
                                      1e-12));
        }
    const double right = map.rect().right();
    const double bottom = map.rect().bottom();
    QVERIFY(map.contains(std::nextafter(right, std::numeric_limits<double>::infinity()), bottom));
    QVERIFY(!map.contains(right + 1e-7, bottom));
    QVERIFY(std::isnan(map.interpolateBilinear(right + 1e-7, bottom)));
    QVERIFY(TestSupport::near(map.interpolateBilinear(right, bottom), map.value(3, 6)));
    QVERIFY((QtGrbl::GridSize{ 3, 7 } == QtGrbl::GridSize{ 3, 7 }));
    QVERIFY((QtGrbl::GridSize{ 3, 7 } != QtGrbl::GridSize{ 3, 3 }));
}
void TestProbeController::snapshotUnitsAndOffsets()
{
    for (bool inches : { false, true }) {
        auto state = TestSupport::snapshot({ 1.23456789, -2.5, 5 }, inches,
                                           "G0 G54 G17 G20 G91 G94", 254);
        QVERIFY(state.ready());
        QVERIFY(state.incremental);
        QCOMPARE(state.unitScale, 25.4);
        QVERIFY(TestSupport::near(state.position[0], 1.23456789));
        QVERIFY(TestSupport::near(state.position[1], -2.5));
        QVERIFY(TestSupport::near(state.feed, 254));
        QVERIFY(state.restoreModes().contains("G20 G91 G94"));
        QVERIFY(state.restoreModes().contains("F10.000000"));
        QVERIFY(state.consume("[G92:1,2,3]"));
        QVERIFY(state.consume("[TLO:2]"));
        QVERIFY(TestSupport::near(state.offset[2], 30.125 + 5 * state.reportScale));
        QString error;
        QVERIFY(!state.consume("<Idle|MPos:1,2,3,4>", &error));
        QVERIFY(!error.isEmpty());
    }
}
void TestProbeController::scanAndPersistence()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    for (bool inches : { false, true }) {
        TestSupport::ProbeHarness probe;
        QVERIFY(probe.configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
        const auto context = TestSupport::snapshot({ 0, 0, 5 }, inches);
        QByteArrayList transcript;
        QVERIFY2(TestSupport::completeScan(probe, context, &transcript), qPrintable(probe.error()));
        QCOMPARE(probe.progress(), 1.0);
        QVERIFY(probe.enabled());
        QVERIFY(probe.matches(context));
        QCOMPARE(transcript.first(), QByteArray("G21 G90 G94 M5"));
        QByteArrayList positions;
        for (const auto &line : transcript)
            if (line.startsWith("G0 X"))
                positions.append(line);
        // The Find Z 0 spot first, then the grid.
        QCOMPARE(positions.size(), 7);
        QVERIFY2(positions[0].contains("X-1.234568 Y0.000000"), positions[0].constData());
        QVERIFY(positions[1].contains("X0.000000 Y0.000000"));
        QVERIFY(positions[4].contains("X2.000000 Y1.000000"));
        QVERIFY(positions[6].contains("X0.000000 Y1.000000"));
        QVERIFY(TestSupport::near(probe.referenceZ(), 0));
        QVERIFY(TestSupport::near(probe.map().interpolateBilinear(0.5, 0.25) - probe.referenceZ(),
                                  TestSupport::plane(0.5, 0.25), 1e-12));
        QVERIFY(std::isnan(probe.map().interpolateBilinear(3, 0)));
        auto changed = context;
        changed.offset[0] += 0.001;
        QVERIFY(!probe.matches(changed));
        changed = context;
        changed.reportScale = inches ? 1 : 25.4;
        QVERIFY(!probe.matches(changed));
        const auto url = QUrl::fromLocalFile(directory.filePath(inches ? "inch.json" : "mm.json"));
        QVERIFY(probe.save(url));
        TestSupport::ProbeHarness loaded;
        QVERIFY(loaded.load(url));
        QVERIFY(loaded.hasMap());
        QVERIFY(!loaded.enabled());
        QVERIFY(loaded.matches(context));
        QCOMPARE(loaded.gridSize(), probe.gridSize());
        for (int row = 0; row < 2; ++row)
            for (int col = 0; col < 3; ++col)
                QCOMPARE(loaded.map().value(col, row), probe.map().value(col, row));
        loaded.setEnabled(true);
        QVERIFY(loaded.enabled());
        QFile file(url.toLocalFile());
        QVERIFY(file.open(QFile::ReadOnly));
        auto data = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
        data["rows"] = 0;
        QVERIFY(file.open(QFile::WriteOnly));
        file.write(QJsonDocument(data).toJson());
        file.close();
        QVERIFY(!loaded.load(url));
        QVERIFY(loaded.hasMap());
        QVERIFY(loaded.enabled());
    }
}
void TestProbeController::probeFailure_data()
{
    QTest::addColumn<QByteArray>("report");
    QTest::addColumn<bool>("acknowledge");
    QTest::newRow("unsuccessful") << QByteArray("[PRB:10.123,-20.765,30.125:0]") << false;
    QTest::newRow("malformed") << QByteArray("[PRB:nan,0,0:1]") << false;
    QTest::newRow("wrong-xy") << QByteArray("[PRB:11.123,-20.765,30.125:1]") << false;
    QTest::newRow("missing") << QByteArray{ } << true;
    QTest::newRow("error") << QByteArray("error:9") << false;
    QTest::newRow("alarm") << QByteArray("ALARM:5") << false;
    QTest::newRow("reset") << QByteArray("Grbl 1.1h ['$' for help]") << false;
}
void TestProbeController::probeFailure()
{
    QFETCH(QByteArray, report);
    QFETCH(bool, acknowledge);
    TestSupport::ProbeHarness probe;
    QByteArray last;
    connect(probe.session(), &QtGrbl::GrblProbeSession::commandRequested, this,
            [&](const QByteArray &line) { last = line; });
    TestSupport::foundZero(probe, TestSupport::snapshot());
    QVERIFY(probe.begin(TestSupport::snapshot()));
    probe.receiveResponse("[PRB:10,20,30:0]"); // Stale $# result outside pending probe: ignored.
    QVERIFY(probe.busy());
    for (int i = 0; i < 10 && !last.startsWith("G38.2"); ++i)
        probe.commandFinished(last, true);
    QVERIFY(last.startsWith("G38.2"));
    if (!report.isEmpty())
        probe.receiveResponse(report);
    if (acknowledge)
        probe.commandFinished(last, true);
    QVERIFY(!probe.busy());
    QVERIFY(!probe.hasMap());
    QVERIFY(!probe.enabled());
    QVERIFY(!probe.error().isEmpty());
}
void TestProbeController::configurationAndCancellation()
{
    TestSupport::ProbeHarness probe;
    QVERIFY(!probe.configure(0, 0, 1, 1, 2, 2, 0, 1, 100));
    QVERIFY(!probe.configure(0, 0, 1e-9, 1, 2, 2, 5, -1, 100));
    QVERIFY(!probe.configure(0, 0, 1, 1, 2, 2, 5, -1, std::numeric_limits<double>::infinity()));
    QVERIFY(probe.configure(0, 0, 1, 1, 2, 2, 5, -1, 100));
    QSignalSpy commands(probe.session(), &QtGrbl::GrblProbeSession::commandRequested);
    TestSupport::foundZero(probe, TestSupport::snapshot());
    QVERIFY(probe.begin(TestSupport::snapshot()));
    probe.setGridSize({ 7, 8 });
    QCOMPARE(probe.gridSize(), (QtGrbl::GridSize{ 2, 2 }));
    probe.abort("cancelled");
    QCOMPARE(commands.size(), 1);
    probe.commandFinished("G21 G90 G94 M5", true);
    QCOMPARE(commands.size(), 1);
    QVERIFY(!probe.hasMap());
    QVERIFY(!probe.begin(TestSupport::snapshot({ 0, 0, 6 })));
    const auto afterManualProbe = TestSupport::snapshot({ 0, 0, 5 }, false,
                                                        "G38.2 G54 G17 G21 G90 G94");
    QVERIFY(afterManualProbe.ready());
    QVERIFY(afterManualProbe.restoreModes().contains("G0"));
    QVERIFY(TestSupport::completeScan(probe, afterManualProbe));
}

void TestProbeController::g20AndReportScaleIndependence()
{
    QtGrbl::MachineSnapshot snapshot;
    QVERIFY(snapshot.consume("$13=0"));
    QVERIFY(snapshot.consume("[GC:G0 G54 G17 G20 G90 G94 M5 M9 F100]"));
    QVERIFY(snapshot.consume("[G54:10,20,30]"));
    QVERIFY(snapshot.consume("[G92:0,0,0]"));
    QVERIFY(snapshot.consume("[TLO:0.5]"));
    QVERIFY(snapshot.consume("<Idle|MPos:10.5,20.5,30.5>"));
    QVERIFY(snapshot.ready());
    QCOMPARE(snapshot.unitScale, 25.4);
    QCOMPARE(snapshot.reportScale, 1.0);
    QVERIFY(TestSupport::near(snapshot.position[0], 0.5));
    QVERIFY(TestSupport::near(snapshot.position[1], 0.5));
    QCOMPARE(snapshot.position[2], 0.0);
    QCOMPARE(snapshot.offset[2], 30.5);
    QCOMPARE(snapshot.feed, 100.0); // $G F reports mm/min despite G20 program units.
    QVERIFY(snapshot.restoreModes().contains("G20"));
    QVERIFY(snapshot.restoreModes().contains("F3.937008"));
    const auto zeroFeed = TestSupport::snapshot({ 0, 0, 5 }, false, "G0 G54 G17 G21 G90 G94", 0);
    // No feed: no F word (F0 is no feed), and never G1, which GRBL rejects then.
    QVERIFY(!zeroFeed.restoreModes().contains(" F"));
    QVERIFY(zeroFeed.restoreModes().endsWith(" G0"));
}
// $110-$112 (max rates, mm/min) time a job's rapids.
void TestProbeController::snapshotReadsMaxRates()
{
    QtGrbl::MachineSnapshot snapshot;
    QCOMPARE(snapshot.maxRate, (QtGrbl::Numeric::Position{ 0, 0, 0 }));
    QVERIFY(snapshot.consume("$110=600.000"));
    QVERIFY(snapshot.consume("$111=500"));
    QVERIFY(snapshot.consume("$112=300"));
    QCOMPARE(snapshot.maxRate, (QtGrbl::Numeric::Position{ 600, 500, 300 }));
    QtGrbl::MachineSnapshot negative;
    QVERIFY(!negative.consume("$110=-1"));
    QtGrbl::MachineSnapshot garbage;
    QVERIFY(!garbage.consume("$111=fast"));
}
void TestProbeController::g21WithInchReports()
{
    QtGrbl::MachineSnapshot snapshot;
    QVERIFY(snapshot.consume("$13=1"));
    QVERIFY(snapshot.consume("[GC:G1 G55 G17 G21 G90 G94 M5 M9 F200]"));
    QVERIFY(snapshot.consume("[G55:2,4,6]"));
    QVERIFY(snapshot.consume("[G92:0.5,0.5,0.5]"));
    QVERIFY(snapshot.consume("[TLO:1]"));
    QVERIFY(snapshot.consume("<Idle|WPos:3,5,7.5>"));
    QVERIFY(snapshot.ready());
    QCOMPARE(snapshot.coordinateSystem, 55);
    QCOMPARE(snapshot.unitScale, 1.0);
    QVERIFY(TestSupport::near(snapshot.position[0], 76.2));
    QVERIFY(TestSupport::near(snapshot.position[1], 127));
    QVERIFY(TestSupport::near(snapshot.position[2], 190.5));
    QVERIFY(TestSupport::near(snapshot.offset[0], 63.5));
    QVERIFY(TestSupport::near(snapshot.offset[1], 114.3));
    QVERIFY(TestSupport::near(snapshot.offset[2], 190.5));
    QCOMPARE(snapshot.feed, 5080.0);
    QVERIFY(snapshot.restoreModes().contains("F5080.000000"));
}
// The snapshot reads $$ through GrblParsers::parseSetting and keeps its own checks: a value
// it needs must be complete and in range; other ids and non-setting lines are ignored.
void TestProbeController::snapshotSettingsStrict_data()
{
    QTest::addColumn<QByteArray>("line");
    QTest::addColumn<bool>("accepted");
    QTest::newRow("units") << QByteArray("$13=1") << true;
    QTest::newRow("units 2") << QByteArray("$13=2") << false;
    QTest::newRow("units spaced") << QByteArray("$13= 1") << false;
    QTest::newRow("soft limits") << QByteArray("$20=1") << true;
    QTest::newRow("soft limits 2") << QByteArray("$20=2") << false;
    QTest::newRow("steps") << QByteArray("$101=80.5") << true;
    QTest::newRow("steps zero") << QByteArray("$100=0") << false;
    QTest::newRow("steps text") << QByteArray("$102=abc") << false;
    QTest::newRow("rate negative") << QByteArray("$110=-1") << false;
    QTest::newRow("rate inf") << QByteArray("$111=inf") << false;
    QTest::newRow("travel") << QByteArray("$132=0") << true;
    QTest::newRow("travel negative") << QByteArray("$130=-5") << false;
    QTest::newRow("other id") << QByteArray("$1000=abc") << true;
    QTest::newRow("not an id") << QByteArray("$1x=abc") << true;
}
void TestProbeController::snapshotSettingsStrict()
{
    QFETCH(QByteArray, line);
    QFETCH(bool, accepted);
    QtGrbl::MachineSnapshot snapshot;
    QString error;
    QCOMPARE(snapshot.consume(line, &error), accepted);
    QCOMPARE(error.isEmpty(), accepted);
}
void TestProbeController::invalidSnapshotsNeverReady()
{
    QtGrbl::MachineSnapshot snapshot;
    QString error;
    QVERIFY(!snapshot.consume("$13=2", &error));
    QVERIFY(!snapshot.ready());
    snapshot = { };
    QVERIFY(snapshot.consume("$13=0"));
    QVERIFY(!snapshot.consume("[GC:G0 G54 G17 G21 G90 G94 F-10]", &error));
    QVERIFY(!snapshot.ready());
    snapshot = { };
    QVERIFY(snapshot.consume("$13=0"));
    QVERIFY(snapshot.consume("[GC:G0 G54 G17 G21 G90 G94 M5 M9 F100]"));
    QVERIFY(snapshot.consume("[G54:1,2,3]"));
    QVERIFY(snapshot.consume("[G92:0,0,0]"));
    QVERIFY(!snapshot.consume("[TLO:nan]", &error));
    QVERIFY(!snapshot.ready());
    snapshot = TestSupport::snapshot();
    QVERIFY(snapshot.ready());
    QVERIFY(!snapshot.consume("<Idle|MPos:1,nan,3>", &error));
    QVERIFY(!snapshot.ready());
    QVERIFY(snapshot.consume("<Idle|MPos:10.123,-20.765,35.125>"));
    QVERIFY(!snapshot.ready()); // A failed snapshot must be reacquired from scratch.
    // A spindle or coolant state that is not reported is not "off".
    for (const QByteArray modes : { "M9", "M5", "M3" }) {
        snapshot = { };
        QVERIFY(snapshot.consume("$13=0"));
        error.clear();
        QVERIFY(!snapshot.consume("[GC:G0 G54 G17 G21 G90 G94 " + modes + " F100]", &error));
        QVERIFY2(error.contains("modal"), qPrintable(error));
        QVERIFY(!snapshot.ready());
    }
}
void TestProbeController::wPosAndG55Reporting()
{
    QtGrbl::MachineSnapshot snapshot;
    QVERIFY(snapshot.consume("$13=0"));
    QVERIFY(snapshot.consume("[GC:G1 G55 G17 G21 G90 G94 M5 M9 F50]"));
    QVERIFY(snapshot.consume("[G55:100,200,300]"));
    QVERIFY(snapshot.consume("[G92:10,20,30]"));
    QVERIFY(snapshot.consume("[TLO:5]"));
    QVERIFY(snapshot.consume("<Idle|WPos:115,225,335>"));
    QVERIFY(snapshot.ready());
    QCOMPARE(snapshot.coordinateSystem, 55);
    QCOMPARE(snapshot.position[0], 115.0);
    QCOMPARE(snapshot.position[1], 225.0);
    QCOMPARE(snapshot.position[2], 335.0);
    QCOMPARE(snapshot.offset[0], 110.0);
    QCOMPARE(snapshot.offset[1], 220.0);
    QCOMPARE(snapshot.offset[2], 335.0);
    QCOMPARE(snapshot.feed, 50.0);
}

// Find Z 0 probes down from the current Z, goes back up to it in machine
// coordinates and sets the active WCS so the contact is work Z = plate
// thickness. GRBL's own arithmetic (gcode.c: G10 L2 stores the value, G92
// = MPos - WCS - TLO - value) must give that zero, also after a soft reset
// clears G92.
void TestProbeController::findZeroSetsWorkZ_data()
{
    QTest::addColumn<double>("g92z");
    QTest::addColumn<double>("tlo");
    QTest::addColumn<bool>("inches");
    QTest::addColumn<double>("plate");
    QTest::addColumn<double>("clearance");
    QTest::newRow("plain") << 0.0 << 0.0 << false << 0.0 << 5.0;
    QTest::newRow("plate") << 0.0 << 0.0 << false << 1.5 << 5.0;
    QTest::newRow("custom-clearance") << 0.0 << 0.0 << false << 1.5 << 9.0;
    QTest::newRow("g92-tlo") << 7.25 << -2.0 << false << 0.8 << 5.0;
    QTest::newRow("inch-reports") << -3.0 << 1.27 << true << 0.5 << 4.2;
}
void TestProbeController::findZeroSetsWorkZ()
{
    QFETCH(double, g92z);
    QFETCH(double, tlo);
    QFETCH(bool, inches);
    QFETCH(double, plate);
    QFETCH(double, clearance);
    TestSupport::ProbeHarness probe;
    probe.setSafeZ(clearance);
    probe.setPlateThickness(plate);
    probe.setZeroDistance(12);
    probe.setFeedRate(80);
    const double startZ = -4.2;
    const double hitZ = -11.3; // Machine Z.
    const auto state = zeroSnapshot(startZ, g92z, tlo, inches);
    QVERIFY(state.ready());
    const auto run = runFindZero(probe, state, hitZ);
    QVERIFY2(run.zeroSet, qPrintable(probe.error() + " | " + run.transcript.join(" | ")));
    QVERIFY(!probe.busy());
    QVERIFY(!probe.findingZero());
    QVERIFY(probe.error().isEmpty());
    const auto &t = run.transcript;
    const double hitMm = std::round(hitZ / state.reportScale * 1e15) / 1e15 * state.reportScale;
    const double retractZ = hitMm - plate + clearance;
    QCOMPARE(t.value(0), QByteArray("G21 G90 G94 M5"));
    QCOMPARE(t.value(1), QByteArray("G91 G38.2 Z-12.000000 F80.000000"));
    QVERIFY2(t.value(2).startsWith("G90 G53 G0 Z"), t.value(2).constData());
    QVERIFY(TestSupport::near(TestSupport::word(t.value(2), 'Z'), retractZ, 1e-5));
    QCOMPARE(t.value(3), QByteArray("G4 P0"));
    QVERIFY2(t.value(4).startsWith("G10 L2 P0 Z"), t.value(4).constData());
    int next = 5;
    // GRBL: G10 L2 stores the value as the WCS; G92 Z<v> makes
    // G92 = MPos - WCS - TLO - v, MPos being the retract target.
    const double wcs = TestSupport::word(t.value(4), 'Z');
    const double tloMm = state.toolLengthOffset;
    double g92 = state.g92Offset()[2];
    if (g92z != 0) {
        QVERIFY2(t.value(5).startsWith("G92 Z"), t.value(5).constData());
        g92 = TestSupport::word(t.value(2), 'Z') - wcs - tloMm - TestSupport::word(t.value(5), 'Z');
        ++next;
    }
    QCOMPARE(t.value(next), state.restoreModes());
    QCOMPARE(t.size(), next + 1);
    QVERIFY2(TestSupport::near(hitMm - wcs - g92 - tloMm, plate, 1e-5),
             qPrintable(QString::number(hitMm - wcs - g92 - tloMm, 'g', 12)));
    // The retract leaves the tool at work Z = clearance.
    QVERIFY2(TestSupport::near(TestSupport::word(t.value(2), 'Z') - wcs - g92 - tloMm, clearance,
                               1e-5),
             qPrintable(QString::number(TestSupport::word(t.value(2), 'Z') - wcs - g92 - tloMm, 'g',
                                        12)));
    // A soft reset clears G92: the zero must not move.
    QVERIFY(TestSupport::near(g92, 0, 1e-5));
    QVERIFY(TestSupport::near(hitMm - wcs - tloMm, plate, 1e-5));
    // What a scan later compares its snapshot with: the total Z offset GRBL
    // reports now (WCS + G92 + TLO), the frame and the contact's XY.
    QVERIFY(probe.zeroFound());
    const auto &reference = probe.zeroReference();
    QCOMPARE(reference.coordinateSystem, 54);
    QVERIFY(TestSupport::near(reference.machineZ, wcs + g92 + tloMm, 1e-5));
    QVERIFY(TestSupport::near(reference.machineXY.x(), state.position[0] + state.offset[0], 1e-9));
    QVERIFY(TestSupport::near(reference.machineXY.y(), state.position[1] + state.offset[1], 1e-9));
}
// Find Z 0 is not a scan: the stored map, its progress and compensation stay
// as they were, on success and on failure. (A changed offset then fails
// matches(), so Start refuses a map probed against the old zero.)
void TestProbeController::findZeroKeepsMap()
{
    TestSupport::ProbeHarness probe;
    QVERIFY(probe.configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
    QVERIFY(TestSupport::completeScan(probe, TestSupport::snapshot()));
    QVERIFY(probe.enabled());
    QCOMPARE(probe.progress(), 1.0);
    // The scan stores the zero it checked with the map (job recovery re-bind, design §5.8).
    QVERIFY(probe.mapZero().has_value());
    QCOMPARE(probe.mapZero()->coordinateSystem, probe.zeroReference().coordinateSystem);
    QCOMPARE(probe.mapZero()->machineZ, probe.zeroReference().machineZ);
    QSignalSpy mapChanged(&probe, &QtGrbl::GrblProbeController::mapChanged);
    QSignalSpy progress(&probe, &QtGrbl::GrblProbeController::progressChanged);
    QVERIFY(runFindZero(probe, zeroSnapshot(-4), -6).zeroSet);
    QVERIFY(probe.hasMap());
    QVERIFY(probe.enabled());
    QCOMPARE(probe.progress(), 1.0);
    QSignalSpy aborted(probe.session(), &QtGrbl::GrblProbeSession::abortRequested);
    runFindZero(probe, zeroSnapshot(-4), -6, "ALARM:5");
    QCOMPARE(aborted.size(), 1);
    QVERIFY(!probe.busy());
    QVERIFY(!probe.findingZero());
    QVERIFY(!probe.error().isEmpty());
    QVERIFY(probe.hasMap());
    QVERIFY(probe.enabled());
    QCOMPARE(probe.progress(), 1.0);
    QCOMPARE(mapChanged.size(), 0);
    QCOMPARE(progress.size(), 0);
    // The failed run kept the first one's zero: contact -6, no plate.
    QVERIFY(probe.zeroFound());
    QVERIFY(TestSupport::near(probe.zeroReference().machineZ, -6));
    // That zero is not the one this snapshot reports (G54 Z 30.125): refused,
    // and forgotten.
    QVERIFY(!probe.begin(TestSupport::snapshot()));
    QVERIFY(!probe.zeroFound());
    QVERIFY(probe.error().contains("changed"));
    // A scan still works afterwards.
    QVERIFY(TestSupport::completeScan(probe, TestSupport::snapshot()));
}
// GRBL checks a probe's target against the soft limits ($20) and answers a
// target below -$132 with ALARM:2 and a reset: the distance stops short.
void TestProbeController::findZeroSoftLimits()
{
    TestSupport::ProbeHarness probe;
    probe.setZeroDistance(10);
    auto run = runFindZero(probe, zeroSnapshot(-35, 0, 0, false, true, 40), -38);
    QVERIFY2(run.zeroSet, qPrintable(probe.error()));
    const double travel = -TestSupport::word(run.transcript.value(1), 'Z');
    QVERIFY2(travel > 4.99 && travel < 5, run.transcript.value(1).constData());
    // Without soft limits, or with the travel unknown, the full distance.
    run = runFindZero(probe, zeroSnapshot(-35, 0, 0, false, false, 40), -38);
    QCOMPARE(run.transcript.value(1), QByteArray("G91 G38.2 Z-10.000000 F100.000000"));
    run = runFindZero(probe, zeroSnapshot(-35, 0, 0, false, true, 0), -38);
    QCOMPARE(run.transcript.value(1), QByteArray("G91 G38.2 Z-10.000000 F100.000000"));
    // At the limit: refused before any command.
    QSignalSpy commands(probe.session(), &QtGrbl::GrblProbeSession::commandRequested);
    QVERIFY(!probe.beginFindZero(zeroSnapshot(-40, 0, 0, false, true, 40)));
    QVERIFY(!probe.busy());
    QVERIFY(!probe.error().isEmpty());
    QCOMPARE(commands.size(), 0);
    // The retract to clearance is checked against the soft limits too: contact
    // at machine Z -3 with 5 mm clearance would retract to +2 (ALARM:2 and a
    // reset before the zero is set), so it stops at machine Z 0.
    run = runFindZero(probe, zeroSnapshot(0.0004, 2, 0, false, true, 40), -3);
    QVERIFY2(run.zeroSet, qPrintable(probe.error()));
    QCOMPARE(run.transcript.value(2), QByteArray("G90 G53 G0 Z0.000000"));
    // G92 is set at the height actually returned to: work Z = 0 - (-3) + plate.
    QCOMPARE(run.transcript.value(5), QByteArray("G92 Z3.000000"));
    for (const auto &line : run.transcript)
        QVERIFY2(!line.contains("Z0.0004") && !line.contains("Z2.000000"), line.constData());
    // When clearance fits inside the soft limits, retract to clearance itself.
    run = runFindZero(probe, zeroSnapshot(-8, 2, 0, false, true, 40), -11);
    QVERIFY2(run.zeroSet, qPrintable(probe.error()));
    QCOMPARE(run.transcript.value(2), QByteArray("G90 G53 G0 Z-6.000000"));
    QCOMPARE(run.transcript.value(5), QByteArray("G92 Z5.000000"));
    // Without soft limits, clearance above machine Z 0 is not clamped.
    run = runFindZero(probe, zeroSnapshot(0.0004, 0, 0, false, false, 40), -3);
    QCOMPARE(run.transcript.value(2), QByteArray("G90 G53 G0 Z2.000000"));
    // Clearly above the envelope: refused before any motion.
    commands.clear();
    QVERIFY(!probe.beginFindZero(zeroSnapshot(1, 0, 0, false, true, 40)));
    QVERIFY(!probe.busy());
    QVERIFY2(probe.error().contains("above the soft limits"), qPrintable(probe.error()));
    QCOMPARE(commands.size(), 0);
    // A corrupted $20 must not silently drop the clamp.
    QtGrbl::MachineSnapshot corrupted;
    QString error;
    QVERIFY(!corrupted.consume("$20=1x", &error));
    QVERIFY(error.contains("$20"));
    QVERIFY(!probe.beginFindZero(corrupted));
    QCOMPARE(commands.size(), 0);
    // Not idle (or incomplete): refused too.
    auto running = zeroSnapshot(-4);
    QVERIFY(running.consume("<Run|MPos:10.123,-20.765,-4>"));
    QVERIFY(!probe.beginFindZero(running));
    QCOMPARE(commands.size(), 0);
}
// Retracting to clearance must always lift off the contact, never move into
// the plate or workpiece.
void TestProbeController::findZeroRequiresClearanceAbovePlate()
{
    TestSupport::ProbeHarness probe;
    QSignalSpy commands(probe.session(), &QtGrbl::GrblProbeSession::commandRequested);
    const auto state = zeroSnapshot(-4);

    // Without a plate: clearance must be above Z 0.
    probe.setPlateThickness(0);
    for (double bad : { 0.0, -1.0 }) {
        probe.setSafeZ(bad);
        QVERIFY(!probe.beginFindZero(state));
        QVERIFY(!probe.busy());
        QVERIFY2(probe.error().contains("Z 0"), qPrintable(probe.error()));
        QCOMPARE(commands.size(), 0);
    }

    // With a plate: clearance must be above the plate thickness.
    probe.setPlateThickness(5.0);
    // 5.0000001 would format to the contact's own height: no lift at all.
    for (double bad : { 5.0000001, 5.0, 4.9, 0.0, -1.0 }) {
        probe.setSafeZ(bad);
        QVERIFY(!probe.beginFindZero(state));
        QVERIFY(!probe.busy());
        QVERIFY2(probe.error().contains("plate thickness"), qPrintable(probe.error()));
        QCOMPARE(commands.size(), 0);
    }

    // A thousandth above, as typed, is a lift.
    probe.setSafeZ(5.001);
    QVERIFY2(probe.beginFindZero(state), qPrintable(probe.error()));
    probe.abort("done");
    commands.clear();

    // Non-finite clearance is rejected as an invalid configuration.
    auto settings = probe.settings();
    settings.safeZ = std::numeric_limits<double>::quiet_NaN();
    QVERIFY(!probe.session()->beginFindZero(settings, state));
    QVERIFY(!probe.busy());
    QVERIFY(!probe.error().isEmpty());
    QCOMPARE(commands.size(), 0);

    // Above the plate: succeeds and retracts to work Z = safeZ.
    probe.setSafeZ(8.0);
    const auto run = runFindZero(probe, state, -9.0);
    QVERIFY2(run.zeroSet, qPrintable(probe.error()));
    // Contact -9, plate 5 -> work Z 0 at -14 -> clearance Z 8 at -6.
    QCOMPARE(run.transcript.value(2), QByteArray("G90 G53 G0 Z-6.000000"));
}
void TestProbeController::findZeroRejectsBadContact_data()
{
    QTest::addColumn<QByteArray>("report");
    QTest::addColumn<bool>("acknowledge");
    QTest::newRow("unsuccessful") << QByteArray("[PRB:10.123,-20.765,-6:0]") << false;
    QTest::newRow("malformed") << QByteArray("[PRB:nan,-20.765,-6:1]") << false;
    QTest::newRow("moved-x") << QByteArray("[PRB:10.2,-20.765,-6:1]") << false;
    QTest::newRow("above-start") << QByteArray("[PRB:10.123,-20.765,-3.9:1]") << false;
    QTest::newRow("past-travel") << QByteArray("[PRB:10.123,-20.765,-14.1:1]") << false;
    QTest::newRow("missing") << QByteArray("ok-without-report") << true;
    QTest::newRow("probe-touching") << QByteArray("ALARM:4") << false;
    QTest::newRow("no-contact") << QByteArray("ALARM:5") << false;
    QTest::newRow("error") << QByteArray("error:9") << false;
}
void TestProbeController::findZeroRejectsBadContact()
{
    QFETCH(QByteArray, report);
    QFETCH(bool, acknowledge);
    TestSupport::ProbeHarness probe;
    probe.setZeroDistance(10);
    const auto state = zeroSnapshot(-4);
    const auto run = runFindZero(probe, state, -6,
                                 report == "ok-without-report" ? QByteArray("[MSG:x]") : report,
                                 acknowledge);
    QVERIFY(!run.zeroSet);
    QVERIFY(!probe.busy());
    QVERIFY(!probe.findingZero());
    QVERIFY(!probe.error().isEmpty());
    // Nothing after the probe: no retract, and above all no new zero.
    for (const auto &line : run.transcript)
        QVERIFY2(!line.startsWith("G10") && !line.startsWith("G92"), line.constData());
}
void TestProbeController::findZeroIsExclusive()
{
    TestSupport::ProbeHarness probe;
    QVERIFY(probe.configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
    QVERIFY(probe.beginFindZero(zeroSnapshot(-4)));
    QVERIFY(probe.findingZero());
    TestSupport::foundZero(probe, TestSupport::snapshot());
    QVERIFY(!probe.begin(TestSupport::snapshot()));
    QVERIFY(!probe.beginFindZero(zeroSnapshot(-4)));
    probe.setPlateThickness(3);
    probe.setZeroDistance(3);
    QCOMPARE(probe.plateThickness(), 0.0);
    QCOMPARE(probe.zeroDistance(), 10.0);
    probe.abort("cancelled");
    QVERIFY(!probe.findingZero());
    QSignalSpy commands(probe.session(), &QtGrbl::GrblProbeSession::commandRequested);
    probe.commandFinished("G21 G90 G94 M5", true); // Its late ok changes nothing.
    QCOMPARE(commands.size(), 0);
    // A scan does not become a Find Z 0 either.
    QVERIFY(probe.begin(TestSupport::snapshot()));
    QVERIFY(!probe.findingZero());
    QVERIFY(!probe.beginFindZero(zeroSnapshot(-4)));
    probe.abort("cancelled");
    // Out-of-range settings are ignored.
    probe.setPlateThickness(-1);
    probe.setZeroDistance(0);
    QCOMPARE(probe.plateThickness(), 0.0);
    QCOMPARE(probe.zeroDistance(), 10.0);
}
// Find Z 0 from a saved position (GrblEngine::findZeroAtPosition()): the
// controller's settings with an approach height, its bottom and feed, in
// machine mm.
static QtGrbl::ProbeSettings approachSettings(TestSupport::ProbeHarness &probe, double approachZ,
                                              double bottomZ, double approachFeed = 300)
{
    auto settings = probe.settings();
    settings.approachXY = QPointF(10.123, -20.765); // zeroSnapshot()'s machine XY.
    settings.approachZ = approachZ;
    settings.bottomZ = bottomZ;
    settings.approachFeed = approachFeed;
    return settings;
}
void TestProbeController::zeroApproachLines_data()
{
    QTest::addColumn<double>("distance");
    QTest::addColumn<bool>("softLimits");
    QTest::addColumn<QByteArray>("probeLine");
    // Down to the approach height, then no further than the bottom.
    QTest::newRow("bottom") << 12.0 << false << QByteArray("G91 G38.2 Z-8.000000 F80.000000");
    // A shorter probe distance stays as it is.
    QTest::newRow("distance") << 5.0 << false << QByteArray("G91 G38.2 Z-5.000000 F80.000000");
    // The soft-limit clamp still applies, from the approach height: $132=10
    // leaves 2 mm below machine Z -8.
    QTest::newRow("soft-limits") << 12.0 << true << QByteArray();
}
void TestProbeController::zeroApproachLines()
{
    QFETCH(double, distance);
    QFETCH(bool, softLimits);
    QFETCH(QByteArray, probeLine);
    TestSupport::ProbeHarness probe;
    probe.setZeroDistance(distance);
    probe.setFeedRate(80);
    const auto state = zeroSnapshot(-4.2, 0, 0, false, softLimits, softLimits ? 10 : 0);
    QVERIFY(state.ready());
    const auto settings = approachSettings(probe, -8, -16);
    const auto run = runFindZero(probe, state, -9.5, { }, true, &settings);
    QVERIFY2(run.zeroSet, qPrintable(probe.error() + " | " + run.transcript.join(" | ")));
    const auto &t = run.transcript;
    QCOMPARE(t.value(0), QByteArray("G21 G90 G94 M5"));
    // A probe toward machine Z -8 that does not fail without contact, in work
    // Z: -8 - (-30.5) with G54 Z -30.5 and no G92 or tool length offset.
    QCOMPARE(t.value(1), QByteArray("G90 G38.3 Z22.500000 F300.000000"));
    if (!probeLine.isEmpty()) {
        QCOMPARE(t.value(2), probeLine);
    } else {
        QVERIFY2(t.value(2).startsWith("G91 G38.2 Z-"), t.value(2).constData());
        const double travel = -TestSupport::word(t.value(2), 'Z');
        QVERIFY2(travel > 1.99 && travel < 2, t.value(2).constData());
    }
}
// The retract goes to the probe clearance (work Z = safeZ) above the new
// zero, not back to the approach height, and a G92 Z is set there.
void TestProbeController::zeroApproachRetractsToClearance()
{
    TestSupport::ProbeHarness probe;
    probe.setZeroDistance(12);
    probe.setPlateThickness(0.5);
    probe.setSafeZ(5);
    const auto state = zeroSnapshot(-4.2, 7.25);
    const auto settings = approachSettings(probe, -8, -16);
    const auto run = runFindZero(probe, state, -11.3, { }, true, &settings);
    QVERIFY2(run.zeroSet, qPrintable(probe.error() + " | " + run.transcript.join(" | ")));
    const auto &t = run.transcript;
    // The work Z counts the G92 Z too: -8 - (-30.5 + 7.25).
    QCOMPARE(t.value(1), QByteArray("G90 G38.3 Z15.250000 F300.000000"));
    QCOMPARE(t.value(2), QByteArray("G91 G38.2 Z-8.000000 F100.000000"));
    // Contact -11.3, plate 0.5 -> zero -11.8 -> clearance 5 at machine Z -6.8.
    QCOMPARE(t.value(3), QByteArray("G90 G53 G0 Z-6.800000"));
    QCOMPARE(t.value(4), QByteArray("G4 P0"));
    QCOMPARE(t.value(5), QByteArray("G10 L2 P0 Z-11.800000"));
    // At the clearance height: work Z = -6.8 - (-11.3) + 0.5 = 5.
    QCOMPARE(t.value(6), QByteArray("G92 Z5.000000"));
    QCOMPARE(t.value(7), state.restoreModes());
    QCOMPARE(t.size(), 8);
    QVERIFY(TestSupport::near(probe.zeroReference().machineZ, -11.8, 1e-9));
    // A contact below the bottom is past the probe's travel: no zero.
    const auto past = runFindZero(probe, state, -16.1, { }, true, &settings);
    QVERIFY(!past.zeroSet);
    QVERIFY(!probe.busy());
    for (const auto &line : past.transcript)
        QVERIFY2(!line.startsWith("G10") && !line.startsWith("G92"), line.constData());
}
// The clearance retract never rises above a height known to be clear: the
// Z-top switch sits at machine Z 0 after homing pulled off by $27.
void TestProbeController::zeroRetractStaysBelowCeiling()
{
    TestSupport::ProbeHarness probe;
    probe.setSafeZ(10);
    probe.setPlateThickness(0);
    probe.setZeroDistance(12);
    // Homed: no higher than the envelope top (contact -8 + 10 = 2 -> -1).
    auto settings = probe.settings();
    settings.ceilingZ = -1;
    auto run = runFindZero(probe, zeroSnapshot(-5), -8, { }, true, &settings);
    QVERIFY2(run.zeroSet, qPrintable(probe.error()));
    QCOMPARE(run.transcript.value(2), QByteArray("G90 G53 G0 Z-1.000000"));
    // Started inside the pull-off band: back to the start, never lower.
    run = runFindZero(probe, zeroSnapshot(-0.5), -3, { }, true, &settings);
    QVERIFY2(run.zeroSet, qPrintable(probe.error()));
    QCOMPARE(run.transcript.value(2), QByteArray("G90 G53 G0 Z-0.500000"));
    // Below the ceiling: the clearance itself.
    run = runFindZero(probe, zeroSnapshot(-20), -25, { }, true, &settings);
    QCOMPARE(run.transcript.value(2), QByteArray("G90 G53 G0 Z-15.000000"));
    // Not homed ($20=0, no ceiling): machine Z means nothing, not clamped.
    run = runFindZero(probe, zeroSnapshot(-5), -8);
    QVERIFY2(run.zeroSet, qPrintable(probe.error()));
    QCOMPARE(run.transcript.value(2), QByteArray("G90 G53 G0 Z2.000000"));
    // From a saved position: no higher than where the descent started.
    const auto approach = approachSettings(probe, -8, -16);
    run = runFindZero(probe, zeroSnapshot(-4.2, 7.25), -11.3, { }, true, &approach);
    QVERIFY2(run.zeroSet, qPrintable(probe.error() + " | " + run.transcript.join(" | ")));
    QCOMPARE(run.transcript.value(3), QByteArray("G90 G53 G0 Z-4.200000"));
    // At that height: work Z = -4.2 - (-11.3) + 0 = 7.1.
    QCOMPARE(run.transcript.value(6), QByteArray("G92 Z7.100000"));
    // A non-finite ceiling (other than NaN) is a broken configuration.
    settings.ceilingZ = std::numeric_limits<double>::infinity();
    QVERIFY(!probe.session()->beginFindZero(settings, zeroSnapshot(-5)));
    QVERIFY(!probe.busy());
}
// Something in the way above the saved position (a longer tool, thicker
// stock, a clamp): the descent's G38.3 stops on contact. Find Z 0 ends with
// the reason, back at the height the descent started from and with the modes
// restored, without the probe, a new zero or a reset; the contact is not
// taken as the zero.
void TestProbeController::zeroApproachContactAborts()
{
    TestSupport::ProbeHarness probe;
    probe.setZeroDistance(12);
    const auto state = zeroSnapshot(-4.2, 0, 0, false, true, 50);
    const auto settings = approachSettings(probe, -8, -16);
    QSignalSpy ended(probe.session(), &QtGrbl::GrblProbeSession::endedWithError);
    QSignalSpy aborted(probe.session(), &QtGrbl::GrblProbeSession::abortRequested);
    const auto run = runFindZero(probe, state, -11.3, { }, true, &settings, -6.1);
    QVERIFY(!run.zeroSet);
    QVERIFY(!probe.busy());
    QVERIFY2(probe.error().contains("in the way"), qPrintable(probe.error()));
    QCOMPARE(ended.size(), 1);
    QCOMPARE(aborted.size(), 0);
    QVERIFY(!probe.zeroFound());
    const QByteArrayList expected{ "G21 G90 G94 M5", "G90 G38.3 Z22.500000 F300.000000",
                                   "G90 G53 G0 Z-4.200000", "G4 P0", state.restoreModes() };
    QCOMPARE(run.transcript, expected);
}
// The descent always reports (PRB ...:0 or :1) before its ok: an ok without
// one is not trusted.
void TestProbeController::zeroApproachNeedsReport()
{
    TestSupport::ProbeHarness probe;
    const auto state = zeroSnapshot(-4.2);
    const auto settings = approachSettings(probe, -8, -16);
    QByteArrayList requests;
    connect(probe.session(), &QtGrbl::GrblProbeSession::commandRequested, this,
            [&](const QByteArray &command) { requests.append(command); });
    QVERIFY(probe.session()->beginFindZero(settings, state));
    probe.commandFinished(requests.value(0), true);
    QVERIFY(requests.value(1).startsWith("G90 G38.3"));
    probe.commandFinished(requests.value(1), true);
    QVERIFY(!probe.busy());
    QVERIFY(!probe.error().isEmpty());
    QCOMPARE(requests.size(), 2);
}
// Already at the approach height (an approach capped at the top): no
// descent, since GRBL refuses a G38.3 to where it is (error:37).
void TestProbeController::zeroApproachAtStartSkipsDescent()
{
    TestSupport::ProbeHarness probe;
    probe.setZeroDistance(12);
    probe.setFeedRate(80);
    const auto state = zeroSnapshot(-4.2);
    const auto settings = approachSettings(probe, -4.2, -16);
    const auto run = runFindZero(probe, state, -11.3, { }, true, &settings);
    QVERIFY2(run.zeroSet, qPrintable(probe.error() + " | " + run.transcript.join(" | ")));
    QCOMPARE(run.transcript.value(1), QByteArray("G91 G38.2 Z-11.800000 F80.000000"));
    for (const auto &line : run.transcript)
        QVERIFY2(!line.contains("G38.3"), line.constData());
}
// Only downward, at a usable feed, to a bottom below the approach height:
// otherwise refused before any line.
void TestProbeController::zeroApproachRefusedUpward()
{
    TestSupport::ProbeHarness probe;
    const auto state = zeroSnapshot(-4.2);
    QSignalSpy commands(probe.session(), &QtGrbl::GrblProbeSession::commandRequested);
    const auto refused = [&](const QtGrbl::ProbeSettings &settings) {
        const bool started = probe.session()->beginFindZero(settings, state);
        if (started)
            probe.abort("started");
        return !started && !probe.busy() && !probe.error().isEmpty() && commands.isEmpty();
    };
    QVERIFY(refused(approachSettings(probe, -3, -16)));
    QVERIFY2(probe.error().contains("above"), qPrintable(probe.error()));
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    QVERIFY(refused(approachSettings(probe, -8, -16, 0)));
    QVERIFY(refused(approachSettings(probe, -8, -16, -100)));
    QVERIFY(refused(approachSettings(probe, -8, -16, nan)));
    QVERIFY(refused(approachSettings(probe, -8, -16, inf)));
    QVERIFY(refused(approachSettings(probe, -8, nan)));
    QVERIFY(refused(approachSettings(probe, -8, -8)));
    QVERIFY(refused(approachSettings(probe, -8, -7)));
    QVERIFY(refused(approachSettings(probe, -inf, -16)));
    // At the current height (within the report tolerance) it may start.
    QVERIFY(probe.session()->beginFindZero(approachSettings(probe, -4.199, -16), state));
    probe.abort("done");
}
// The snapshot is fresher than the GUI's check: moved away from the entry's
// XY (a jog the GUI had not seen yet), the descent is refused before any line.
void TestProbeController::zeroApproachRefusedAwayFromXY()
{
    TestSupport::ProbeHarness probe;
    const auto state = zeroSnapshot(-4.2);
    QSignalSpy commands(probe.session(), &QtGrbl::GrblProbeSession::commandRequested);
    auto settings = approachSettings(probe, -8, -16);
    settings.approachXY = QPointF(10.123 + 0.5, -20.765);
    QVERIFY(!probe.session()->beginFindZero(settings, state));
    QVERIFY(!probe.busy());
    QVERIFY2(probe.error().contains("moved"), qPrintable(probe.error()));
    settings.approachXY = QPointF(10.123, -20.765 - 0.01);
    QVERIFY(!probe.session()->beginFindZero(settings, state));
    // Unknown XY with an approach: refused too.
    settings.approachXY = QPointF(qQNaN(), qQNaN());
    QVERIFY(!probe.session()->beginFindZero(settings, state));
    QCOMPARE(commands.size(), 0);
    // Within the report tolerance it starts.
    settings.approachXY = QPointF(10.123 + 0.001, -20.765 - 0.001);
    QVERIFY2(probe.session()->beginFindZero(settings, state), qPrintable(probe.error()));
    probe.abort("done");
}
// Without an approach height (NaN, the default) Find Z 0 starts here, as
// it always did.
void TestProbeController::zeroWithoutApproachUnchanged()
{
    QtGrbl::ProbeSettings defaults;
    QVERIFY(std::isnan(defaults.approachZ));
    QVERIFY(std::isnan(defaults.bottomZ));
    QVERIFY(std::isnan(defaults.approachXY.x()) && std::isnan(defaults.approachXY.y()));
    TestSupport::ProbeHarness probe;
    probe.setZeroDistance(12);
    probe.setFeedRate(80);
    const auto state = zeroSnapshot(-4.2);
    const auto run = runFindZero(probe, state, -11.3);
    QVERIFY(run.zeroSet);
    QCOMPARE(run.transcript.value(1), QByteArray("G91 G38.2 Z-12.000000 F80.000000"));
    QCOMPARE(run.transcript.value(2), QByteArray("G90 G53 G0 Z-6.300000"));
    for (const auto &line : run.transcript)
        QVERIFY2(!line.contains("G38.3"), line.constData());
}

// Clearance and depth are work Z: without a found zero the scan is refused
// before any command.
void TestProbeController::scanNeedsFoundZero()
{
    TestSupport::ProbeHarness probe;
    QVERIFY(probe.configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
    QSignalSpy commands(probe.session(), &QtGrbl::GrblProbeSession::commandRequested);
    QSignalSpy zeroFound(&probe, &QtGrbl::GrblProbeController::zeroFoundChanged);
    QVERIFY(!probe.zeroFound());
    QVERIFY(!probe.begin(TestSupport::snapshot()));
    QVERIFY(!probe.busy());
    QCOMPARE(commands.size(), 0);
    QVERIFY(probe.error().contains("Find Z 0"));
    TestSupport::foundZero(probe, TestSupport::snapshot());
    QVERIFY(probe.zeroFound());
    QCOMPARE(zeroFound.size(), 1);
    probe.forgetZero();
    QVERIFY(!probe.zeroFound());
    QCOMPARE(zeroFound.size(), 2);
    probe.forgetZero(); // Already forgotten: no signal.
    QCOMPARE(zeroFound.size(), 2);
    QVERIFY(!probe.begin(TestSupport::snapshot()));
    QVERIFY(TestSupport::completeScan(probe, TestSupport::snapshot()));
}
void TestProbeController::scanRefusesChangedZero_data()
{
    QTest::addColumn<int>("coordinateSystem");
    QTest::addColumn<double>("zShift"); // Reference machine Z minus the snapshot's offset.
    QTest::addColumn<bool>("accepted");
    QTest::newRow("same") << 54 << 0.0 << true;
    QTest::newRow("report-rounding") << 54 << 0.0015 << true;
    // G10/G92/G43.1 since, or a reset that cleared G92 or the tool length.
    QTest::newRow("offset-moved") << 54 << 0.05 << false;
    QTest::newRow("offset-moved-down") << 54 << -1.0 << false;
    QTest::newRow("other-frame") << 55 << 0.0 << false;
}
void TestProbeController::scanRefusesChangedZero()
{
    QFETCH(int, coordinateSystem);
    QFETCH(double, zShift);
    QFETCH(bool, accepted);
    TestSupport::ProbeHarness probe;
    QVERIFY(probe.configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
    const auto state = TestSupport::snapshot();
    auto offset = state.offset;
    offset[2] += zShift;
    TestSupport::foundZero(probe, offset, coordinateSystem);
    QSignalSpy commands(probe.session(), &QtGrbl::GrblProbeSession::commandRequested);
    QCOMPARE(probe.begin(state), accepted);
    QCOMPARE(probe.busy(), accepted);
    QCOMPARE(probe.zeroFound(), accepted); // A stale zero is forgotten.
    if (accepted) {
        probe.abort("done");
    } else {
        QCOMPARE(commands.size(), 0);
        QVERIFY(probe.error().contains("changed"));
    }
}
// The scan probes the Find Z 0 spot before the grid: within 0.1 mm (plus
// rounding) of work Z 0 it goes on, further it aborts with nothing stored.
void TestProbeController::scanChecksZeroFirst_data()
{
    QTest::addColumn<double>("checkZ"); // Work Z the spot reads.
    QTest::addColumn<bool>("accepted");
    QTest::newRow("on-zero") << 0.0 << true;
    QTest::newRow("within-up") << 0.09 << true;
    QTest::newRow("within-down") << -0.1 << true;
    QTest::newRow("plate-left-in-place") << 1.5 << false;
    QTest::newRow("too-high") << 0.15 << false;
    QTest::newRow("too-low") << -0.15 << false;
}
void TestProbeController::scanChecksZeroFirst()
{
    QFETCH(double, checkZ);
    QFETCH(bool, accepted);
    TestSupport::ProbeHarness probe;
    QVERIFY(probe.configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
    const auto state = TestSupport::snapshot();
    // A Find Z 0 at work (7, 3), outside the grid.
    probe.setZeroReference({ 54, state.offset[2],
                             QPointF(7 + state.offset[0], 3 + state.offset[1]) });
    QByteArrayList requests;
    connect(probe.session(), &QtGrbl::GrblProbeSession::commandRequested, this,
            [&](const QByteArray &command) { requests.append(command); });
    QSignalSpy aborted(probe.session(), &QtGrbl::GrblProbeSession::abortRequested);
    QSignalSpy failed(probe.session(), &QtGrbl::GrblProbeSession::endedWithError);
    QVERIFY(probe.begin(state));
    double x = state.position[0];
    double y = state.position[1];
    int probes = 0;
    for (int next = 0; probe.busy() && next < requests.size() && next < 1000; ++next) {
        const auto command = requests[next];
        if (command.startsWith("G0 X")) {
            x = TestSupport::word(command, 'X');
            y = TestSupport::word(command, 'Y');
        }
        if (command.startsWith("G38.2")) {
            const double z = probes++ == 0 ? checkZ : TestSupport::plane(x, y);
            probe.receiveResponse("[PRB:" + TestSupport::number(x + state.offset[0]) + ","
                                  + TestSupport::number(y + state.offset[1]) + ","
                                  + TestSupport::number(z + state.offset[2]) + ":1]");
        }
        probe.commandFinished(command, true);
    }
    // Raise to clearance first, then the spot, at clearance.
    QCOMPARE(requests.value(0), QByteArray("G21 G90 G94 M5"));
    QCOMPARE(requests.value(1), QByteArray("G0 Z5.000000"));
    QCOMPARE(requests.value(2), QByteArray("G4 P0"));
    QCOMPARE(requests.value(3), QByteArray("G0 X7.000000 Y3.000000"));
    QCOMPARE(requests.value(5), QByteArray("G38.2 Z-2.000000 F100.000000"));
    QVERIFY(!probe.busy());
    QCOMPARE(probe.hasMap(), accepted);
    if (accepted) {
        QCOMPARE(probes, 7); // The check, then 3 x 2 grid points.
        QCOMPARE(probe.progress(), 1.0);
        // The check is not a sample: the map holds the surface only.
        QVERIFY(TestSupport::near(probe.map().value(0, 0), TestSupport::plane(0, 0), 1e-9));
        QCOMPARE(failed.size(), 0);
    } else {
        QCOMPARE(probes, 1); // No grid point is probed.
        QCOMPARE(probe.progress(), 0.0);
        QVERIFY2(probe.error().contains("Z zero check failed"), qPrintable(probe.error()));
        QVERIFY(probe.zeroFound()); // Checked again on the next scan.
        // GRBL is stopped after the probe: back to clearance and the modes,
        // with no abort (whose stop would reset GRBL and clear G92/TLO).
        QCOMPARE(failed.size(), 1);
        QCOMPARE(requests.mid(6), (QByteArrayList{ "G0 Z5.000000", "G4 P0",
                                                    state.restoreModes() }));
    }
    QCOMPARE(aborted.size(), 0);
}
// Work Z 0 is the Find Z 0 surface: clearance must lie above what the check
// accepts and depth below it, or rapids cross the surface and the check
// cannot reach it.
void TestProbeController::scanNeedsRoomAroundZero_data()
{
    QTest::addColumn<double>("clearance");
    QTest::addColumn<double>("depth");
    QTest::addColumn<bool>("accepted");
    QTest::newRow("room") << 0.2 << -0.2 << true;
    QTest::newRow("clearance-at-zero") << 0.0 << -2.0 << false;
    QTest::newRow("clearance-within-check") << 0.1 << -2.0 << false;
    QTest::newRow("depth-at-zero") << 5.0 << 0.0 << false;
    QTest::newRow("depth-within-check") << 5.0 << -0.1 << false;
    QTest::newRow("clearance-below-zero") << -1.0 << -2.0 << false;
}
void TestProbeController::scanNeedsRoomAroundZero()
{
    QFETCH(double, clearance);
    QFETCH(double, depth);
    QFETCH(bool, accepted);
    TestSupport::ProbeHarness probe;
    QVERIFY(probe.configure(0, 0, 2, 1, 3, 2, clearance, depth, 100));
    const auto state = TestSupport::snapshot({ 0, 0, -2 });
    TestSupport::foundZero(probe, state);
    QSignalSpy commands(probe.session(), &QtGrbl::GrblProbeSession::commandRequested);
    QCOMPARE(probe.begin(state), accepted);
    if (!accepted) {
        QCOMPARE(commands.size(), 0);
        QVERIFY2(probe.error().contains("Clearance must be above"), qPrintable(probe.error()));
    }
    probe.abort("done");
}
// The spot is kept in machine coordinates: after an XY re-zero (G92 X/Y,
// G10 L20 X/Y) the check still probes where Find Z 0 touched.
void TestProbeController::zeroCheckFollowsMachineXY()
{
    TestSupport::ProbeHarness probe;
    QVERIFY(probe.configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
    const auto state = TestSupport::snapshot();
    // Find Z 0 touched at work (7, 3) when the XY offset was 5 mm and 2 mm
    // larger than now.
    probe.setZeroReference({ 54, state.offset[2],
                             QPointF(7 + state.offset[0] + 5, 3 + state.offset[1] + 2) });
    QByteArrayList requests;
    connect(probe.session(), &QtGrbl::GrblProbeSession::commandRequested, this,
            [&](const QByteArray &command) { requests.append(command); });
    QVERIFY(probe.begin(state));
    for (int next = 0; next < requests.size() && !requests.last().startsWith("G0 X"); ++next)
        probe.commandFinished(requests[next], true);
    QCOMPARE(requests.last(), QByteArray("G0 X12.000000 Y5.000000"));
    probe.abort("done");
    // A non-finite reference is no zero.
    probe.setZeroReference({ 54, std::numeric_limits<double>::quiet_NaN(), QPointF() });
    QVERIFY(!probe.zeroFound());
}

// The session scans the grid it was started with. A grid changed here before
// the facade heard the scan had started gives way to the map's.
void TestProbeController::scanCompletionAdoptsItsGrid()
{
    TestSupport::ProbeHarness probe;
    QVERIFY(probe.configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
    QtGrbl::StoredHeightMap stored;
    QVERIFY(stored.map.setRect({ 0, 0, 4, 3 }));
    QVERIFY(stored.map.setSize({ 5, 4 }));
    QSignalSpy grid(&probe, &QtGrbl::GrblProbeController::gridSizeChanged);
    QSignalSpy dimensions(&probe, &QtGrbl::GrblProbeController::dimentionsChanged);
    emit probe.session()->scanCompleted(stored);
    QVERIFY(probe.gridSize() == QtGrbl::GridSize({ 5, 4 }));
    QCOMPARE(probe.dimentions(), QRectF(0, 0, 4, 3));
    QCOMPARE(grid.size(), 1);
    QCOMPARE(dimensions.size(), 1);

    // Only the grid differs: the area is not announced again.
    QVERIFY(stored.map.setSize({ 3, 3 }));
    emit probe.session()->scanCompleted(stored);
    QVERIFY(probe.gridSize() == QtGrbl::GridSize({ 3, 3 }));
    QCOMPARE(grid.size(), 2);
    QCOMPARE(dimensions.size(), 1);
}

void TestProbeController::accessoriesBlockProbing_data()
{
    QTest::addColumn<QByteArray>("accessories");
    QTest::addColumn<bool>("accepted");
    QTest::newRow("off") << QByteArray("M5 M9") << true;
    QTest::newRow("spindle-cw") << QByteArray("M3 M9") << false;
    QTest::newRow("spindle-ccw") << QByteArray("M4 M9") << false;
    QTest::newRow("mist") << QByteArray("M5 M7") << false;
    QTest::newRow("flood") << QByteArray("M5 M8") << false;
    QTest::newRow("both") << QByteArray("M3 M7 M8") << false;
}
void TestProbeController::accessoriesBlockProbing()
{
    QFETCH(QByteArray, accessories);
    QFETCH(bool, accepted);
    const auto state =
            TestSupport::snapshot({ 0, 0, 5 }, false, "G0 G54 G17 G21 G90 G94", 120, accessories);
    QVERIFY(state.ready());
    TestSupport::ProbeHarness probe;
    QVERIFY(probe.configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
    TestSupport::foundZero(probe, state.offset, 54);
    QSignalSpy commands(probe.session(), &QtGrbl::GrblProbeSession::commandRequested);
    QCOMPARE(probe.begin(state), accepted);
    if (accepted) {
        probe.abort("done");
        return;
    }
    QVERIFY(!probe.busy());
    QVERIFY(probe.zeroFound()); // Refused, not forgotten.
    QVERIFY2(probe.error().contains("spindle and coolant"), qPrintable(probe.error()));
    QVERIFY(!probe.beginFindZero(state));
    QVERIFY(!probe.busy());
    QCOMPARE(commands.size(), 0); // No M5, no G38.2.
}

void TestProbeController::snapshotAccessoryReportCountsAsOn_data()
{
    QTest::addColumn<QByteArray>("accessories");
    QTest::addColumn<QByteArray>("field");
    QTest::addColumn<bool>("spindleOn");
    QTest::addColumn<bool>("coolantOn");
    // A status report's A: field turns an output on in the snapshot...
    QTest::newRow("A:S") << QByteArray("M5 M9") << QByteArray("|A:S") << true << false;
    QTest::newRow("A:C") << QByteArray("M5 M9") << QByteArray("|A:C") << true << false;
    QTest::newRow("A:F") << QByteArray("M5 M9") << QByteArray("|A:F") << false << true;
    QTest::newRow("A:M") << QByteArray("M5 M9") << QByteArray("|A:M") << false << true;
    // ...an empty field, the tool-change letter alone, or no field leave them off...
    QTest::newRow("A:") << QByteArray("M5 M9") << QByteArray("|A:") << false << false;
    QTest::newRow("A:T") << QByteArray("M5 M9") << QByteArray("|A:T") << false << false;
    QTest::newRow("no A") << QByteArray("M5 M9") << QByteArray() << false << false;
    // ...and none of them clears what the [GC:] report turned on.
    QTest::newRow("M3 A:") << QByteArray("M3 M9") << QByteArray("|A:") << true << false;
    QTest::newRow("M3 A:T") << QByteArray("M3 M9") << QByteArray("|A:T") << true << false;
    QTest::newRow("M3 A:F") << QByteArray("M3 M9") << QByteArray("|A:F") << true << true;
    QTest::newRow("M3 no A") << QByteArray("M3 M9") << QByteArray() << true << false;
    QTest::newRow("M8 A:") << QByteArray("M5 M8") << QByteArray("|A:") << false << true;
}
void TestProbeController::snapshotAccessoryReportCountsAsOn()
{
    QFETCH(QByteArray, accessories);
    QFETCH(QByteArray, field);
    QFETCH(bool, spindleOn);
    QFETCH(bool, coolantOn);
    auto state =
            TestSupport::snapshot({ 0, 0, 5 }, false, "G0 G54 G17 G21 G90 G94", 120, accessories);
    // A later report at the same position, carrying the row's field.
    QByteArray report = "<Idle|MPos:";
    for (int i = 0; i < 3; ++i) {
        if (i > 0)
            report += ',';
        report += TestSupport::number(state.position[i] + state.offset[i]);
    }
    report += field + '>';
    QString error;
    QVERIFY2(state.consume(report, &error), qPrintable(error));
    QVERIFY(state.ready());
    // Each output on its own: the A: is ORed in, never replaces the [GC:].
    QCOMPARE(state.spindleOn, spindleOn);
    QCOMPARE(state.coolantOn, coolantOn);
    const bool accepted = !spindleOn && !coolantOn;
    TestSupport::ProbeHarness probe;
    QVERIFY(probe.configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
    TestSupport::foundZero(probe, state.offset, 54);
    QSignalSpy commands(probe.session(), &QtGrbl::GrblProbeSession::commandRequested);
    QCOMPARE(probe.begin(state), accepted);
    if (accepted) {
        probe.abort("done");
        QVERIFY(probe.beginFindZero(state));
        probe.abort("done");
        return;
    }
    QVERIFY(!probe.busy());
    QVERIFY(probe.zeroFound()); // Refused, not forgotten.
    QVERIFY2(probe.error().contains("Stop the spindle and coolant before probing"),
             qPrintable(probe.error()));
    QVERIFY(!probe.beginFindZero(state));
    QVERIFY(!probe.busy());
    QCOMPARE(commands.size(), 0); // No M5, no G38.2.
}

// A poll answered while $# streams carries the A: the controller sends once
// after a change; the snapshot's own ? then reports none.
void TestProbeController::snapshotAccessoryReportDuringParameters()
{
    QtGrbl::MachineSnapshot state;
    QString error;
    static constexpr QByteArrayView lines[] = { "$13=0", "$20=0", "$132=0",
                                                "[GC:G0 G54 G17 G21 G90 G94 M5 M9 T0 F120 S0]",
                                                "[G54:0,0,0]", "<Idle|MPos:0,0,5|A:F>",
                                                "[G92:0,0,0]", "[TLO:0]", "<Idle|MPos:0,0,5>" };
    for (const auto line : lines)
        QVERIFY2(state.consume(line.toByteArray(), &error), qPrintable(error));
    QVERIFY(state.ready());
    QVERIFY(!state.spindleOn);
    QVERIFY(state.coolantOn);
    TestSupport::ProbeHarness probe;
    QVERIFY(probe.configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
    TestSupport::foundZero(probe, state.offset, 54);
    QSignalSpy commands(probe.session(), &QtGrbl::GrblProbeSession::commandRequested);
    QVERIFY(!probe.begin(state));
    QVERIFY2(probe.error().contains("Stop the spindle and coolant before probing"),
             qPrintable(probe.error()));
    QVERIFY(!probe.beginFindZero(state));
    QVERIFY(!probe.busy());
    QCOMPARE(commands.size(), 0);
}

static QtGrbl::StoredHeightMap rebindMap()
{
    QtGrbl::StoredHeightMap stored;
    stored.map = TestSupport::map();
    stored.context = TestSupport::snapshot();
    stored.referenceZ = 0;
    stored.zero = QtGrbl::ProbeZeroReference{
        54, 30.125, QPointF(10.123 + TestSupport::ZeroCheckX, -20.765)
    };
    return stored;
}

void TestProbeController::zeroJsonRoundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath("m.json");
    QString error;
    const auto stored = rebindMap();
    QVERIFY(QtGrbl::saveHeightMap(path, stored, &error));
    QtGrbl::StoredHeightMap loaded;
    QVERIFY(QtGrbl::loadHeightMap(path, &loaded, &error));
    QVERIFY(loaded.zero.has_value());
    QCOMPARE(loaded.zero->coordinateSystem, 54);
    QCOMPARE(loaded.zero->machineZ, 30.125);
    QVERIFY(TestSupport::near(loaded.zero->machineXY.x(), stored.zero->machineXY.x(), 1e-12));
    QVERIFY(TestSupport::near(loaded.zero->machineXY.y(), stored.zero->machineXY.y(), 1e-12));

    QFile file(path);
    QVERIFY(file.open(QFile::ReadOnly));
    const auto document = QJsonDocument::fromJson(file.readAll());
    QVERIFY(document.isObject());
    const auto object = document.object();
    QVERIFY(object.contains("zero"));
    const auto zero = object.value("zero").toObject();
    QCOMPARE(zero.value("machineZ").toDouble(), 30.125);
}

void TestProbeController::zeroAbsentInOldFile()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath("m.json");
    QString error;
    auto stored = rebindMap();
    stored.zero = std::nullopt;
    QVERIFY(QtGrbl::saveHeightMap(path, stored, &error));

    QFile file(path);
    QVERIFY(file.open(QFile::ReadOnly));
    const auto document = QJsonDocument::fromJson(file.readAll());
    QVERIFY(document.isObject());
    QVERIFY(!document.object().contains("zero"));

    QtGrbl::StoredHeightMap loaded;
    loaded.zero = rebindMap().zero;
    QVERIFY(QtGrbl::loadHeightMap(path, &loaded, &error));
    QVERIFY(!loaded.zero.has_value());
}

void TestProbeController::zeroInvalidRefused()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath("m.json");
    QString error;
    QVERIFY(QtGrbl::saveHeightMap(path, rebindMap(), &error));

    QFile file(path);
    QVERIFY(file.open(QFile::ReadOnly));
    const auto original = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    QVERIFY(original.contains("zero"));

    const std::function<void(QJsonObject &)> edits[] = {
        [](QJsonObject &zero) { zero.insert("machineZ", QString("nan")); },
        [](QJsonObject &zero) { zero.remove("machineX"); },
        [](QJsonObject &zero) { zero.insert("coordinateSystem", 53); },
    };
    for (const auto &edit : edits) {
        auto object = original;
        auto zero = object.value("zero").toObject();
        edit(zero);
        object.insert("zero", zero);
        QVERIFY(file.open(QFile::WriteOnly | QFile::Truncate));
        const auto bytes = QJsonDocument(object).toJson();
        QCOMPARE(file.write(bytes), qint64(bytes.size()));
        file.close();

        QtGrbl::StoredHeightMap target;
        target.referenceZ = 7;
        error.clear();
        QVERIFY(!QtGrbl::loadHeightMap(path, &target, &error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(target.referenceZ, 7);
    }
}

// The session refused a re-bind: nothing armed or enabled, an error, no pending signal.
static bool rebindRefused(const QtGrbl::GrblProbeSession &session, const QSignalSpy &pending)
{
    return !session.rebindPending() && !session.compensating() && !session.error().isEmpty()
        && pending.isEmpty();
}

void TestProbeController::rebindRefusedWithoutZero()
{
    TestSupport::ProbeHarness probe;
    auto *session = probe.session();
    QSignalSpy pending(session, &QtGrbl::ProbeSession::rebindPendingChanged);
    session->rebindCompensation(rebindMap());
    QVERIFY(rebindRefused(*session, pending));
}

void TestProbeController::rebindRefusedElsewhere()
{
    const auto map = rebindMap();
    const QtGrbl::ProbeZeroReference elsewhere{ 54, 25.0,
                                                map.zero->machineXY + QPointF(0.2, 0) };
    const QtGrbl::ProbeZeroReference otherWcs{ 55, 25.0, map.zero->machineXY };
    for (const auto &reference : { elsewhere, otherWcs }) {
        TestSupport::ProbeHarness probe;
        auto *session = probe.session();
        session->setZeroReference(reference);
        QSignalSpy pending(session, &QtGrbl::ProbeSession::rebindPendingChanged);
        session->rebindCompensation(map);
        QVERIFY(rebindRefused(*session, pending));
    }
}

void TestProbeController::rebindRefusedMapWithoutZero()
{
    TestSupport::ProbeHarness probe;
    auto *session = probe.session();
    auto map = rebindMap();
    session->setZeroReference(QtGrbl::ProbeZeroReference{ 54, 25.0, map.zero->machineXY });
    map.zero = std::nullopt;
    QSignalSpy pending(session, &QtGrbl::ProbeSession::rebindPendingChanged);
    session->rebindCompensation(map);
    QVERIFY(rebindRefused(*session, pending));
}

// Arms a re-bind of map (rebindMap() by default) to a zero found at reference.
static void armRebind(TestSupport::ProbeHarness &probe, const QtGrbl::ProbeZeroReference &reference,
                      QtGrbl::StoredHeightMap map = rebindMap())
{
    probe.session()->setZeroReference(reference);
    probe.session()->rebindCompensation(map);
}
static QtGrbl::ProbeZeroReference refoundZero()
{
    return { 54, 25.0, rebindMap().zero->machineXY };
}

void TestProbeController::rebindAccepted()
{
    TestSupport::ProbeHarness probe;
    auto *session = probe.session();
    session->setZeroReference(refoundZero());
    QSignalSpy pending(session, &QtGrbl::ProbeSession::rebindPendingChanged);
    session->rebindCompensation(rebindMap());
    QVERIFY(session->rebindPending());
    QVERIFY(session->compensating());
    QVERIFY(session->compensation().map.isValid());
    QCOMPARE(pending.size(), 1);
    QVERIFY(pending.at(0).at(0).toBool());
}

void TestProbeController::rebindPendingCleared()
{
    using Clearer = std::function<bool(TestSupport::ProbeHarness &)>;
    const auto state = TestSupport::snapshot();
    // begin() needs the zero found at its Find Z 0 spot for state.
    const QtGrbl::ProbeZeroReference scanZero{
        54, state.offset[2], QPointF(TestSupport::ZeroCheckX + state.offset[0], state.offset[1])
    };
    const struct
    {
        const char *name;
        QtGrbl::ProbeZeroReference zero;
        Clearer clear;
    } cases[] = {
        { "forgetZero", refoundZero(),
          [](auto &probe) { probe.session()->forgetZero(); return true; } },
        { "setCompensation", refoundZero(),
          [](auto &probe) { probe.session()->setCompensation(false); return true; } },
        { "setZeroReference", refoundZero(),
          [](auto &probe) { probe.session()->setZeroReference(refoundZero()); return true; } },
        { "beginFindZero", refoundZero(),
          [state](auto &probe) { return probe.beginFindZero(state); } },
        { "begin", scanZero, [state](auto &probe) { return probe.begin(state); } },
    };
    for (const auto &test : cases) {
        TestSupport::ProbeHarness probe;
        QVERIFY(probe.configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
        auto map = rebindMap();
        map.zero = test.zero;
        armRebind(probe, test.zero, map);
        QVERIFY2(probe.session()->rebindPending(), test.name);
        QSignalSpy pending(probe.session(), &QtGrbl::ProbeSession::rebindPendingChanged);
        QVERIFY2(test.clear(probe), test.name);
        QVERIFY2(!probe.session()->rebindPending(), test.name);
        QVERIFY2(!pending.isEmpty(), test.name);
        QVERIFY2(!pending.last().at(0).toBool(), test.name);
    }
}

void TestProbeController::rebindAdoptedAtJobStart()
{
    TestSupport::ProbeHarness probe;
    auto *session = probe.session();
    armRebind(probe, refoundZero());
    QSignalSpy rebound(session, &QtGrbl::ProbeSession::compensationRebound);
    QSignalSpy pending(session, &QtGrbl::ProbeSession::rebindPendingChanged);
    auto context = TestSupport::snapshot();
    context.offset[2] = 25.0005;
    QVERIFY(session->matchCompensation(context));
    QVERIFY(!session->rebindPending());
    QCOMPARE(rebound.size(), 1);
    const auto map = qvariant_cast<QtGrbl::StoredHeightMap>(rebound.at(0).at(0));
    QVERIFY(TestSupport::near(map.context.offset[2], 25.0005, 1e-12));
    QVERIFY(map.zero.has_value());
    QVERIFY(TestSupport::near(map.zero->machineZ, 25.0, 1e-12));
    QVERIFY(TestSupport::near(session->compensation().context.offset[2], 25.0005, 1e-12));
    QVERIFY(session->compensationMatches(context));
    QVERIFY(!pending.isEmpty());
    QVERIFY(!pending.last().at(0).toBool());
}

void TestProbeController::rebindRefusedAtJobStart()
{
    const char *const names[] = { "Z offset too far", "X offset moved", "other WCS" };
    for (int test = 0; test < 3; ++test) {
        TestSupport::ProbeHarness probe;
        auto *session = probe.session();
        armRebind(probe, refoundZero());
        QSignalSpy rebound(session, &QtGrbl::ProbeSession::compensationRebound);
        auto context = TestSupport::snapshot();
        context.offset[2] = 25.0005;
        if (test == 0)
            context.offset[2] = 25.01;
        else if (test == 1)
            context.offset[0] += 0.01;
        else
            context.coordinateSystem = 55;
        QVERIFY2(!session->matchCompensation(context), names[test]);
        QVERIFY2(session->rebindPending(), names[test]);
        QVERIFY2(rebound.isEmpty(), names[test]);
    }
}

void TestProbeController::matchWithoutRebind()
{
    TestSupport::ProbeHarness probe;
    auto *session = probe.session();
    session->setCompensation(true, rebindMap());
    const auto context = TestSupport::snapshot();
    QCOMPARE(session->matchCompensation(context), session->compensationMatches(context));
    QVERIFY(session->matchCompensation(context));
    auto moved = context;
    moved.offset[2] = 25.0005;
    QCOMPARE(session->matchCompensation(moved), session->compensationMatches(moved));
    QVERIFY(!session->matchCompensation(moved));
}

void TestProbeController::canRebindRules()
{
    TestSupport::ProbeHarness probe;
    emit probe.session()->scanCompleted(rebindMap());
    QVERIFY(probe.hasMap());
    QVERIFY(probe.mapZero().has_value());
    QVERIFY(!probe.canRebind());

    const auto sameXY = rebindMap().zero->machineXY;
    probe.setZeroReference(refoundZero());
    QVERIFY(probe.canRebind());
    probe.setZeroReference(QtGrbl::ProbeZeroReference{ 54, 25.0, sameXY + QPointF(0.2, 0) });
    QVERIFY(!probe.canRebind());
    probe.setZeroReference(QtGrbl::ProbeZeroReference{ 55, 25.0, sameXY });
    QVERIFY(!probe.canRebind());

    TestSupport::ProbeHarness withoutZero;
    auto stored = rebindMap();
    stored.zero = std::nullopt;
    emit withoutZero.session()->scanCompleted(stored);
    QVERIFY(withoutZero.hasMap());
    QVERIFY(!withoutZero.mapZero().has_value());
    withoutZero.setZeroReference(refoundZero());
    QVERIFY(!withoutZero.canRebind());
}

void TestProbeController::needsRebindRules()
{
    TestSupport::ProbeHarness probe;
    emit probe.session()->scanCompleted(rebindMap());
    QVERIFY(probe.hasMap());
    QVERIFY(probe.mapZero().has_value());
    const auto sameXY = rebindMap().zero->machineXY;

    probe.setZeroReference(refoundZero());
    QVERIFY(probe.needsRebind());
    probe.setZeroReference(QtGrbl::ProbeZeroReference{ 54, 30.125, sameXY });
    QVERIFY(!probe.needsRebind());
    probe.setZeroReference(QtGrbl::ProbeZeroReference{ 54, 30.126, sameXY });
    QVERIFY(!probe.needsRebind());
}

// Recovery counts every new zero, also one that replaces a found zero.
void TestProbeController::zeroEstablishedEveryTime()
{
    TestSupport::ProbeHarness probe;
    QSignalSpy established(&probe, &QtGrbl::GrblProbeController::zeroEstablished);
    QSignalSpy foundChanged(&probe, &QtGrbl::GrblProbeController::zeroFoundChanged);
    probe.setZeroReference(refoundZero());
    probe.setZeroReference(refoundZero());
    QCOMPARE(established.size(), 2);
    QCOMPARE(foundChanged.size(), 1);
    probe.forgetZero();
    QCOMPARE(established.size(), 2);
}

void TestProbeController::rebindMirrorsAndRequests()
{
    TestSupport::ProbeHarness probe;
    emit probe.session()->scanCompleted(rebindMap());
    QVERIFY(probe.hasMap());
    QVERIFY(probe.mapZero().has_value());
    probe.setZeroReference(refoundZero());

    QSignalSpy changed(&probe, &QtGrbl::GrblProbeController::rebindChanged);
    QSignalSpy requested(&probe, &QtGrbl::GrblProbeController::rebindRequested);
    emit probe.session()->rebindPendingChanged(true);
    QVERIFY(probe.rebindPending());
    QVERIFY(!changed.isEmpty());
    emit probe.session()->rebindPendingChanged(false);
    QVERIFY(!probe.rebindPending());

    probe.rebind();
    QCOMPARE(requested.size(), 1);
    const auto map = qvariant_cast<QtGrbl::StoredHeightMap>(requested.takeFirst().at(0));
    QVERIFY(map.zero.has_value());
    QCOMPARE(map.zero->machineZ, 30.125);
    QVERIFY(map.map.isValid());
}

void TestProbeController::mapZeroKeptAndDropped()
{
    TestSupport::ProbeHarness probe;
    emit probe.session()->scanCompleted(rebindMap());
    QVERIFY(probe.mapZero().has_value());

    QSignalSpy requested(&probe, &QtGrbl::GrblProbeController::compensationRequested);
    probe.setEnabled(true);
    QVERIFY(!requested.isEmpty());
    const auto enabledMap = qvariant_cast<QtGrbl::StoredHeightMap>(requested.last().at(1));
    QVERIFY(enabledMap.zero.has_value());
    QCOMPARE(enabledMap.zero->machineZ, 30.125);

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(probe.save(QUrl::fromLocalFile(dir.filePath("m.json"))));
    TestSupport::ProbeHarness loaded;
    QVERIFY(loaded.load(QUrl::fromLocalFile(dir.filePath("m.json"))));
    QVERIFY(loaded.mapZero().has_value());
    QCOMPARE(loaded.mapZero()->machineZ, 30.125);

    probe.clear();
    QVERIFY(!probe.mapZero().has_value());

    emit probe.session()->scanCompleted(rebindMap());
    QVERIFY(probe.mapZero().has_value());
    probe.setGridSize({ 4, 4 });
    QVERIFY(!probe.mapZero().has_value());
}

void TestProbeController::mapReboundUpdatesMap()
{
    TestSupport::ProbeHarness probe;
    emit probe.session()->scanCompleted(rebindMap());
    QVERIFY(probe.hasMap());

    auto rebound = rebindMap();
    rebound.context.offset[2] = 25.0;
    rebound.zero->machineZ = 25.0;

    QSignalSpy reboundSpy(&probe, &QtGrbl::GrblProbeController::mapRebound);
    emit probe.session()->compensationRebound(rebound);
    QCOMPARE(reboundSpy.size(), 1);
    QVERIFY(probe.mapZero().has_value());
    QVERIFY(TestSupport::near(probe.mapZero()->machineZ, 25.0, 1e-9));

    auto context = TestSupport::snapshot();
    context.offset[2] = 25.0;
    QVERIFY(probe.matches(context));
}

QTEST_MAIN(TestProbeController)

#include "test_probecontroller.moc"
