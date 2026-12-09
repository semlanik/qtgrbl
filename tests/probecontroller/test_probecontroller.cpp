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
    void testHeigtMap_data();
    void testHeigtMap();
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
    void wPosAndG55Reporting();
};

void TestProbeController::testHeigtMap_data()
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
        << std::vector<TestPoint>{{1.500 + 1.023, 1.50 + 0.63, 6.75},
                                  {2.250 + 1.023, 1.750 + 0.63, 16.75},
                                  {1.200 + 1.023, 3.400 + 0.63, 44.104},
                                  {2.800 + 1.023, 2.100 + 0.63, 31.189},
                                  {3.500 + 1.023, 0.500 + 0.63, 46.75},
                                  {1.500 + 1.023, 1.500 + 0.63, 6.75},
                                  {1.200 + 1.023, 1.800 + 0.63, 7.56},
                                  {2.000 + 1.023, 1.500 + 0.63, 11.375},
                                  {1.750 + 1.023, 1.250 + 0.63, 7.3125},
                                  {1.500 + 1.023, 2.000 + 0.63, 11.375},
                                  {4.000 + 1.023, 4.000 + 0.63, 128.0},
                                  {2.000 + 1.023, 3.000 + 0.63, 35.0},};
}

void TestProbeController::testHeigtMap()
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
        const auto actual = map.interpolate2D(point.x, point.y);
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
    QVERIFY(std::isnan(map.interpolate2D(0.5, 0.5)));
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
    const double right = map.rect().right(), bottom = map.rect().bottom();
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
        QtGrbl::GrblProbeController probe;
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
        QCOMPARE(positions.size(), 6);
        QVERIFY(positions[0].contains("X0.000000 Y0.000000"));
        QVERIFY(positions[3].contains("X2.000000 Y1.000000"));
        QVERIFY(positions[5].contains("X0.000000 Y1.000000"));
        QVERIFY(TestSupport::near(probe.referenceZ(), 0));
        QVERIFY(TestSupport::near(probe.translate(0.5, 0.25, -0.1), TestSupport::plane(0, 0),
                                  1e-12));
        QVERIFY(std::isnan(probe.translate(3, 0, 0)));
        auto changed = context;
        changed.offset[0] += 0.001;
        QVERIFY(!probe.matches(changed));
        changed = context;
        changed.reportScale = inches ? 1 : 25.4;
        QVERIFY(!probe.matches(changed));
        const auto url = QUrl::fromLocalFile(directory.filePath(inches ? "inch.json" : "mm.json"));
        QVERIFY(probe.save(url));
        QtGrbl::GrblProbeController loaded;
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
    QtGrbl::GrblProbeController probe;
    QByteArray last;
    connect(&probe, &QtGrbl::GrblProbeController::commandRequested, this,
            [&](const QByteArray &line) { last = line; });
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
    QtGrbl::GrblProbeController probe;
    QVERIFY(!probe.configure(0, 0, 1, 1, 2, 2, 0, 1, 100));
    QVERIFY(!probe.configure(0, 0, 1e-9, 1, 2, 2, 5, -1, 100));
    QVERIFY(!probe.configure(0, 0, 1, 1, 2, 2, 5, -1, std::numeric_limits<double>::infinity()));
    QVERIFY(probe.configure(0, 0, 1, 1, 2, 2, 5, -1, 100));
    QSignalSpy commands(&probe, &QtGrbl::GrblProbeController::commandRequested);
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
    QVERIFY(snapshot.consume("[GC:G0 G54 G17 G20 G90 G94 F100]"));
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
void TestProbeController::g21WithInchReports()
{
    QtGrbl::MachineSnapshot snapshot;
    QVERIFY(snapshot.consume("$13=1"));
    QVERIFY(snapshot.consume("[GC:G1 G55 G17 G21 G90 G94 F200]"));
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
    QVERIFY(snapshot.consume("[GC:G0 G54 G17 G21 G90 G94 F100]"));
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
}
void TestProbeController::wPosAndG55Reporting()
{
    QtGrbl::MachineSnapshot snapshot;
    QVERIFY(snapshot.consume("$13=0"));
    QVERIFY(snapshot.consume("[GC:G1 G55 G17 G21 G90 G94 F50]"));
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

QTEST_MAIN(TestProbeController)

#include "test_probecontroller.moc"
