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

// Job recovery (design: docs/superpowers/orchestrator/2026-12-20-job-recovery; notes:
// docs/design/ui-state.md § Job recovery).

#include <QtTest>

#include <cmath>

#include "../testsupport.h"
#include "grblgcodestatistics.h"
#include "grbljobrules.h"
#include "grblmachinesnapshot.h"
#include "machine/machinetypes.h"

using namespace QtGrbl;

// The $# lines of G55..G59.3 (G54 comes from TestSupport::snapshot()).
static QList<QByteArray> wcsDump()
{
    return { "[G55:1,2,3]", "[G56:4,5,6]", "[G57:0,0,0]", "[G58:0,0,0]",
             "[G59:7,8,9]", "[G59.1:1,1,1]", "[G59.2:2,2,2]", "[G59.3:3,3,3]" };
}

// grblHAL's job rules, for the dialect-specific cases.
static JobRules halRules()
{
    MachineIdentity identity;
    identity.dialectId = QStringLiteral("grblhal");
    identity.detectedDialectId = QStringLiteral("grblhal");
    identity.firmware = QStringLiteral("grblHAL");
    identity.version = QStringLiteral("1.1f");
    identity.build = QStringLiteral("20250101");
    return grblHalJobRules(identity);
}

static GCodeStatisticsBuilder fed(const QList<QByteArray> &lines, int wcs = 54)
{
    GCodeStatisticsBuilder builder;
    builder.setUnanchoredStart(wcs);
    for (const QByteArray &line : lines) {
        builder.addLine(line);
    }
    return builder;
}

static GCodeStatisticsBuilder fedFrom(const MachineSnapshot &start,
                                      const QList<QByteArray> &lines)
{
    GCodeStatisticsBuilder builder;
    builder.setStart(start);
    for (const QByteArray &line : lines) {
        builder.addLine(line);
    }
    return builder;
}

class TestModalstate : public QObject
{
    Q_OBJECT
private slots:
    void contractsCompile() { QVERIFY(true); }

    void tloAndG92Delta()
    {
        auto toolLength = fed({"G0 X0 Y0 Z0", "G91", "G43.1 Z2"});
        QVERIFY(toolLength.modal().tlo.has_value());
        QCOMPARE(toolLength.modal().tlo.value(), 2.0);

        auto origin = fedFrom(TestSupport::snapshot({{0, 0, 5}}),
                              {"G0 X10", "G92 X0"});
        QCOMPARE(origin.modal().g92Delta[0], 10.0);
        QCOMPARE(origin.modal().position[0], 0.0);
        QVERIFY(origin.modal().known[0]);

        origin.addLine("G92.1");
        QVERIFY(origin.modal().g92Absolute[0]);
        QCOMPARE(origin.modal().g92Delta[0], 0.0); // G92.1 drops the file's earlier G92.
    }

    void lastMoveLineAndArc()
    {
        auto builder = fed({"G0 X0 Y0 Z1", "G1 X10 Y0 F100"});
        QCOMPARE(builder.lastMove().kind, GCodeMove::Linear);
        QCOMPARE(builder.lastMove().from[0], 0.0);
        QCOMPARE(builder.lastMove().from[1], 0.0);
        QCOMPARE(builder.lastMove().from[2], 1.0);
        QCOMPARE(builder.lastMove().to[0], 10.0);
        QCOMPARE(builder.lastMove().to[1], 0.0);
        QCOMPARE(builder.lastMove().to[2], 1.0);
        QVERIFY(builder.lastMove().known);

        builder.addLine("G2 X20 Y0 I5 J0");
        QCOMPARE(builder.lastMove().kind, GCodeMove::Arc);
        QCOMPARE(builder.lastMove().centre[0], 15.0);
        QCOMPARE(builder.lastMove().centre[1], 0.0);
        QCOMPARE(builder.lastMove().centre[2], 1.0);
        QVERIFY(builder.lastMove().clockwise);
        QCOMPARE(builder.lastMove().plane, 17);
        QCOMPARE(builder.lastMove().to[0], 20.0);
        QCOMPARE(builder.lastMove().to[1], 0.0);
        QCOMPARE(builder.lastMove().to[2], 1.0);

        builder.addLine("G3 X10 Y0 I-5 J0");
        QCOMPARE(builder.lastMove().kind, GCodeMove::Arc);
        QVERIFY(!builder.lastMove().clockwise);

        auto fresh = fed({});
        fresh.addLine("G1 X1 F100");
        QVERIFY(!fresh.lastMove().known);
        QVERIFY(fresh.modal().known[0]);
        QVERIFY(!fresh.modal().known[1]);
        QVERIFY(!fresh.modal().known[2]);
    }

    void sideEffectsPerLine()
    {
        auto origin = fed({"G92 X0"});
        QVERIFY(origin.lastSideEffects().testFlag(GCodeSideEffect::OriginSet));
        QCOMPARE(origin.lastSideEffects(),
                 GCodeSideEffects(GCodeSideEffect::OriginSet));

        auto system = fed({"$H"});
        QVERIFY(system.lastSideEffects().testFlag(GCodeSideEffect::System));
        QCOMPARE(system.lastSideEffects(), GCodeSideEffects(GCodeSideEffect::System));

        auto move = fed({"G1 X1 F100"});
        QVERIFY(move.lastSideEffects() == GCodeSideEffects());

        GCodeStatisticsBuilder hal;
        hal.setJobRules(halRules());
        hal.setUnanchoredStart(54);
        hal.addLine("G92 X0 M6 T2");
        QVERIFY(hal.lastSideEffects().testFlag(GCodeSideEffect::OriginSet));
        QVERIFY(hal.lastSideEffects().testFlag(GCodeSideEffect::ToolChange));
    }

    void toolChangeAndEnd()
    {
        GCodeStatisticsBuilder builder;
        builder.setJobRules(grbl11JobRules());
        builder.setUnanchoredStart(54);
        builder.addLine("M6 T2");
        QVERIFY(builder.lastSideEffects().testFlag(GCodeSideEffect::ToolChange));
        QCOMPARE(builder.modal().tool, 2);

        GCodeStatisticsBuilder hal;
        hal.setJobRules(halRules());
        hal.setUnanchoredStart(54);
        hal.addLine("G81 X1 Y1 Z-1 R1 F100");
        QCOMPARE(hal.modal().motion, -1);
        QVERIFY(hal.lastSideEffects().testFlag(GCodeSideEffect::Unmodelled));

        builder.addLine("M2");
        QVERIFY(builder.modal().programEnded);

        GCodeStatisticsBuilder fresh;
        fresh.addLine("M30");
        QVERIFY(fresh.modal().programEnded);
    }

    void motionModes()
    {
        auto builder = fed({"G1 X1 F100"});
        QCOMPARE(builder.modal().motion, 1);

        builder.addLine("G2 X1 Y0 I0.5 J0");
        QCOMPARE(builder.modal().motion, 2);

        builder.addLine("G3 X1 Y0 I0.5 J0");
        QCOMPARE(builder.modal().motion, 3);

        builder.addLine("G0 X0");
        QCOMPARE(builder.modal().motion, 0);

        builder.addLine("G80");
        QCOMPARE(builder.modal().motion, 80);

        builder.addLine("G18");
        QCOMPARE(builder.modal().plane, 18);

        builder.addLine("G19");
        QCOMPARE(builder.modal().plane, 19);

        builder.addLine("G17");
        QCOMPARE(builder.modal().plane, 17);
    }

    void unitsDistanceFeed()
    {
        GCodeStatisticsBuilder fresh;
        QCOMPARE(fresh.modal().feed, 0.0);

        auto builder = fedFrom(TestSupport::snapshot(), {"G20"});
        QVERIFY(builder.modal().inches);

        builder.addLine("G21");
        QVERIFY(!builder.modal().inches);

        builder.addLine("G91");
        QVERIFY(builder.modal().relative);

        builder.addLine("G90");
        QVERIFY(!builder.modal().relative);

        builder.addLine("G93");
        QVERIFY(builder.modal().inverseTime);

        builder.addLine("G94");
        QVERIFY(!builder.modal().inverseTime);

        builder.addLine("G1 X1 F600");
        QCOMPARE(builder.modal().feed, 600.0);

        builder.addLine("G20");
        builder.addLine("G1 X1 F10");
        QCOMPARE(builder.modal().feed, 254.0);
    }

    void wcsSelection()
    {
        QCOMPARE(fed({"G54"}).modal().coordinateSystem, 54);
        QCOMPARE(fed({"G55"}).modal().coordinateSystem, 55);
        QCOMPARE(fed({"G56"}).modal().coordinateSystem, 56);
        QCOMPARE(fed({"G57"}).modal().coordinateSystem, 57);
        QCOMPARE(fed({"G58"}).modal().coordinateSystem, 58);
        QCOMPARE(fed({"G59"}).modal().coordinateSystem, 59);
        // G59.1-G59.3 are grblHAL's: GRBL 1.1 has six systems (settings.h N_COORDINATE_SYSTEM)
        // and refuses the line.
        QCOMPARE(fed({"G59.1"}).modal().coordinateSystem, 54);
        for (const auto &[word, system] : { std::pair{ "G59.1", 591 }, { "G59.3", 593 } }) {
            GCodeStatisticsBuilder hal;
            hal.setJobRules(halRules());
            hal.setUnanchoredStart(54);
            hal.addLine(word);
            QCOMPARE(hal.modal().coordinateSystem, system);
        }
        QCOMPARE(fed({}, 55).modal().coordinateSystem, 55);
    }

    void spindleCoolantTool()
    {
        GCodeStatisticsBuilder fresh;
        QCOMPARE(fresh.modal().tool, -1);

        auto builder = fed({"M3 S12000"});
        QCOMPARE(builder.modal().spindle, 3);
        QCOMPARE(builder.modal().spindleSpeed, 12000.0);

        builder.addLine("M5");
        QCOMPARE(builder.modal().spindle, 5);
        QCOMPARE(builder.modal().spindleSpeed, 12000.0);

        builder.addLine("M4 S500");
        QCOMPARE(builder.modal().spindle, 4);
        QCOMPARE(builder.modal().spindleSpeed, 500.0);

        builder.addLine("M8");
        QVERIFY(builder.modal().flood);

        builder.addLine("M7");
        QVERIFY(builder.modal().mist);
        QVERIFY(builder.modal().flood);

        builder.addLine("M9");
        QVERIFY(!builder.modal().mist);
        QVERIFY(!builder.modal().flood);

        builder.addLine("T3");
        QCOMPARE(builder.modal().tool, 3);
    }

    void anchorsAbsolute()
    {
        auto builder = fed({});
        QVERIFY(!builder.modal().known[0]);
        QVERIFY(!builder.modal().known[1]);
        QVERIFY(!builder.modal().known[2]);

        builder.addLine("G0 X5");
        QVERIFY(builder.modal().known[0]);
        QCOMPARE(builder.modal().position[0], 5.0);
        QVERIFY(!builder.modal().known[1]);
        QVERIFY(!builder.modal().known[2]);

        builder.addLine("G0 Y2 Z3");
        QVERIFY(builder.modal().known[0]);
        QVERIFY(builder.modal().known[1]);
        QVERIFY(builder.modal().known[2]);
    }

    void relativeOnUnknown()
    {
        auto unknown = fed({"G91", "G0 X5"});
        QVERIFY(!unknown.modal().known[0]);

        auto known = fed({"G0 X1 Y1 Z1", "G91", "G0 X5"});
        QVERIFY(known.modal().known[0]);
        QCOMPARE(known.modal().position[0], 6.0);
    }

    void g92Anchors()
    {
        auto builder = fed({"G92 X0"});
        QVERIFY(builder.modal().known[0]);
        QCOMPARE(builder.modal().position[0], 0.0);

        auto started = fedFrom(TestSupport::snapshot(), {});
        QVERIFY(started.modal().known[0]);
        QVERIFY(started.modal().known[1]);
        QVERIFY(started.modal().known[2]);
        QCOMPARE(started.modal().position[0], 0.0);
        QCOMPARE(started.modal().position[1], 0.0);
        QCOMPARE(started.modal().position[2], 5.0);
    }

    void wcsChangeClears()
    {
        auto builder = fed({"G0 X1 Y2 Z3"});
        builder.addLine("G55");

        QVERIFY(!builder.modal().known[0]);
        QVERIFY(!builder.modal().known[1]);
        QVERIFY(!builder.modal().known[2]);
        QCOMPARE(builder.modal().coordinateSystem, 55);
        QVERIFY(builder.lastSideEffects().testFlag(GCodeSideEffect::WcsChange));

        // Selecting the active system again changes nothing.
        auto same = fed({"G0 X1 Y2 Z3"});
        same.addLine("G54");
        QVERIFY(same.modal().known[0] && same.modal().known[1] && same.modal().known[2]);
        QVERIFY(!same.lastSideEffects().testFlag(GCodeSideEffect::WcsChange));
    }

    void storedAndMachineMoves()
    {
        auto stored = fed({"G0 X1 Y2 Z3"});
        stored.addLine("G28 Z5");
        QVERIFY(stored.modal().known[0]);
        QVERIFY(stored.modal().known[1]);
        QVERIFY(!stored.modal().known[2]);
        QVERIFY(stored.lastSideEffects().testFlag(GCodeSideEffect::StoredMove));

        // Without axis words G28 moves every axis (gcode.c).
        auto home = fed({"G0 X1 Y2 Z3"});
        home.addLine("G28");
        QVERIFY(!home.modal().known[0] && !home.modal().known[1] && !home.modal().known[2]);

        auto stored30 = fed({"G0 X1 Y2 Z3"});
        stored30.addLine("G30 X1");
        QVERIFY(!stored30.modal().known[0]);

        auto machine = fed({"G0 X1 Y2 Z3"});
        machine.addLine("G53 G0 Z-1");
        QVERIFY(!machine.modal().known[2]);
        QVERIFY(machine.lastSideEffects().testFlag(GCodeSideEffect::MachineMove));

        auto probe = fed({"G0 X1 Y2 Z3"});
        probe.addLine("G38.2 Z-10 F100");
        QVERIFY(!probe.modal().known[2]);
        QVERIFY(probe.lastSideEffects().testFlag(GCodeSideEffect::Probe));
        QCOMPARE(probe.modal().motion, 382);
    }

    void frameUnknownCases()
    {
        auto offset = fed({"G0 X1 Y2 Z3"});
        offset.addLine("G10 L2 P0 X5");
        QVERIFY(offset.modal().frameUnknown);
        QVERIFY(!offset.modal().known[0]);

        // G10 on another system (P2 = G55 while in G54) leaves the frame and position alone.
        auto other = fed({"G0 X1 Y2 Z3"});
        other.addLine("G10 L2 P2 X5");
        QVERIFY(!other.modal().frameUnknown);
        QVERIFY(other.modal().known[0]);
        QVERIFY(other.lastSideEffects().testFlag(GCodeSideEffect::OffsetWrite));

        auto origin = fed({"G0 X1"});
        origin.addLine("G92 Y0");
        QVERIFY(origin.modal().frameUnknown);

        GCodeStatisticsBuilder toolLength;
        toolLength.setJobRules(halRules());
        toolLength.setUnanchoredStart(54);
        toolLength.addLine("G0 X1 Y2 Z3");
        toolLength.addLine("G43 H1");
        QVERIFY(toolLength.modal().frameUnknown);
        QVERIFY(toolLength.lastSideEffects().testFlag(GCodeSideEffect::ToolLength));

        GCodeStatisticsBuilder scaling;
        scaling.setJobRules(halRules());
        scaling.setUnanchoredStart(54);
        scaling.addLine("G0 X1 Y2 Z3");
        scaling.addLine("G51 X2 Y2");
        QVERIFY(scaling.modal().frameUnknown);
        QVERIFY(scaling.lastSideEffects().testFlag(GCodeSideEffect::Scaling));

        GCodeStatisticsBuilder noScaling;
        noScaling.setJobRules(halRules());
        noScaling.setUnanchoredStart(54);
        noScaling.addLine("G0 X1 Y2 Z3");
        noScaling.addLine("G50");
        QVERIFY(!noScaling.modal().frameUnknown);

        auto plain = fed({"G0 X1 Y2 Z3", "G1 X5 F100"});
        QVERIFY(!plain.modal().frameUnknown);
    }

    void snapshotWcsTable()
    {
        MachineSnapshot snapshot = TestSupport::snapshot();
        const Numeric::Position originalOffset = snapshot.offset;
        for (const QByteArray &line : wcsDump())
            QVERIFY(snapshot.consume(line));

        QVERIFY(snapshot.ready());
        for (bool known : snapshot.wcsKnown) {
            QVERIFY(known);
        }
        const Numeric::Position &g55 = snapshot.wcsOffsets[MachineSnapshot::wcsIndex(55)];
        QCOMPARE(g55[0], 1.0);
        QCOMPARE(g55[1], 2.0);
        QCOMPARE(g55[2], 3.0);
        const Numeric::Position &g593 = snapshot.wcsOffsets[MachineSnapshot::wcsIndex(593)];
        QCOMPARE(g593[0], 3.0);
        QCOMPARE(g593[1], 3.0);
        QCOMPARE(g593[2], 3.0);
        for (int axis = 0; axis < 3; ++axis) {
            QCOMPARE(snapshot.offset[axis], originalOffset[axis]);
        }

        QCOMPARE(MachineSnapshot::wcsIndex(54), 0);
        QCOMPARE(MachineSnapshot::wcsIndex(59), 5);
        QCOMPARE(MachineSnapshot::wcsIndex(591), 6);
        QCOMPARE(MachineSnapshot::wcsIndex(593), 8);
        QCOMPARE(MachineSnapshot::wcsIndex(60), -1);
    }

    void withFrameValues()
    {
        MachineSnapshot original = TestSupport::snapshot();
        for (const QByteArray &line : wcsDump())
            QVERIFY(original.consume(line));

        const MachineSnapshot framed = original.withFrame(55, {{0.5, 0, 0}}, 0.25);
        QVERIFY(framed.ready());
        QCOMPARE(framed.coordinateSystem, 55);
        const Numeric::Position expectedOffset = {1.5, 2, 3.25};
        for (int axis = 0; axis < 3; ++axis) {
            QCOMPARE(framed.offset[axis], expectedOffset[axis]);
            const double expectedPosition = original.machine(axis) - framed.offset[axis];
            QVERIFY(std::abs(framed.position[axis] - expectedPosition) < 1e-9);
        }
        QCOMPARE(framed.toolLengthOffset, 0.25);

        MachineSnapshot withoutG56 = TestSupport::snapshot();
        const MachineSnapshot unknown = withoutG56.withFrame(56, {{}}, 0);
        QVERIFY(!unknown.ready());
    }

    void statisticsUnchanged()
    {
        const QList<QByteArray> lines = {
            "G21", "G90", "G0 X0 Y0 Z5", "G1 X10 F100", "G2 X20 Y0 I5 J0",
            "G3 X10 Y0 I-5 J0", "G1 Y10 F200", "G0 Z10", "M3 S1000", "M8",
            "G4 P1", "M5", "M9", "G4 P0.5", "M30"
        };

        // A: the statistics path as before job recovery (no unanchored start, no reads).
        GCodeStatisticsBuilder builderA;
        for (const QByteArray &line : lines)
            builderA.addLine(line);

        GCodeStatisticsBuilder builderB;
        builderB.setUnanchoredStart(54);
        for (const QByteArray &line : lines) {
            builderB.addLine(line);
            builderB.modal();
            builderB.lastMove();
            builderB.lastSideEffects();
        }

        const GCodeStatistics &a = builderA.statistics();
        const GCodeStatistics &b = builderB.statistics();
        QCOMPARE(a.lines, b.lines);
        QCOMPARE(a.commands, b.commands);
        QCOMPARE(a.rapidMoves, b.rapidMoves);
        QCOMPARE(a.linearMoves, b.linearMoves);
        QCOMPARE(a.arcMoves, b.arcMoves);
        QCOMPARE(a.dwells, b.dwells);
        QCOMPARE(a.maxSpindleSpeed, b.maxSpindleSpeed);
        QCOMPARE(a.floodCoolant, b.floodCoolant);
        QCOMPARE(a.minFeed, b.minFeed);
        QCOMPARE(a.maxFeed, b.maxFeed);

        // Pinned against the parser as it is before job recovery.
        QCOMPARE(a.rapidMoves, 2);
        QCOMPARE(a.linearMoves, 2);
        QCOMPARE(a.arcMoves, 2);
        QCOMPARE(a.dwells, 2);
        QCOMPARE(a.maxSpindleSpeed, 1000.0);
        QVERIFY(a.floodCoolant);
        QCOMPARE(a.minFeed, 100.0);
        QCOMPARE(a.maxFeed, 200.0);
    }

    void offsetsClear()
    {
        auto origin = fed({"G0 X1 Y2 Z3"});
        origin.addLine("G92.1");
        QVERIFY(!origin.modal().known[0]);
        QVERIFY(!origin.modal().known[1]);
        QVERIFY(!origin.modal().known[2]);
        QVERIFY(origin.modal().g92Absolute[0]);
        QVERIFY(origin.modal().g92Absolute[1]);
        QVERIFY(origin.modal().g92Absolute[2]);
        QVERIFY(origin.lastSideEffects().testFlag(GCodeSideEffect::OriginSet));

        auto offset = fed({"G0 X1 Y2 Z3"});
        offset.addLine("G10 L20 P0 X0");
        QVERIFY(!offset.modal().known[0]);
        QVERIFY(offset.lastSideEffects().testFlag(GCodeSideEffect::OffsetWrite));

        auto toolLength = fed({"G0 X1 Y2 Z3"});
        toolLength.addLine("G43.1 Z2");
        QVERIFY(!toolLength.modal().known[2]);
        QVERIFY(toolLength.lastSideEffects().testFlag(GCodeSideEffect::ToolLength));
        QVERIFY(toolLength.modal().tlo.has_value());
        QCOMPARE(toolLength.modal().tlo.value(), 2.0);

        auto cleared = fed({"G0 X1 Y2 Z3"});
        cleared.addLine("G49");
        QVERIFY(!cleared.modal().known[2]);
        QVERIFY(cleared.modal().tlo.has_value());
        QCOMPARE(cleared.modal().tlo.value(), 0.0);
    }
};

QTEST_GUILESS_MAIN(TestModalstate)
#include "test_modalstate.moc"
