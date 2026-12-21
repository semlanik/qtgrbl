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

#include <QElapsedTimer>
#include <QtTest>

#include <atomic>
#include <cmath>
#include <initializer_list>

#include "../testsupport.h"
#include "grbljobresume.h"
#include "grbljobrules.h"
#include "machine/machinetypes.h"

using namespace QtGrbl;

// One source line per item, '\n' after each.
static QByteArray program(std::initializer_list<const char *> lines)
{
    QByteArray result;
    for (const char *line : lines) {
        result += line;
        result += '\n';
    }
    return result;
}

// The plan of a GUI preview: no machine known.
static ResumePlan preview(const QByteArray &source, int startLine, JobStart start = { },
                          const JobRules &rules = grbl11JobRules())
{
    start.startLine = startLine;
    return planResume(source, rules, start, ResumeContext{ });
}

// The plan with the machine known as `snapshot`.
static ResumePlan known(const QByteArray &source, int startLine, const MachineSnapshot &snapshot,
                        JobStart start = { }, bool homed = false)
{
    start.startLine = startLine;
    ResumeContext context;
    context.machineKnown = true;
    context.snapshot = snapshot;
    context.homed = homed;
    return planResume(source, grbl11JobRules(), start, context);
}

// Lines 1-12: cut at Z-1 with M3 S12000, M8, F600; line 8 enters at (10, 0, -1).
static QByteArray plainProgram()
{
    return program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "M3 S12000", "M8", "G1 Z-1 F600",
                     "G1 X10", "G1 Y10", "G1 X0", "G0 Z5", "M5 M9", "M2" });
}

// Three passes along Y 0 from X 0 to X 10: Z -1 (line 5), Z -2 (line 9), Z -3 (line 13).
static QByteArray passesProgram()
{
    return program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "G1 Z-1 F100", "G1 X10", "G0 Z5",
                     "G0 X0 Y0", "G1 Z-2", "G1 X10", "G0 Z5", "G0 X0 Y0", "G1 Z-3",
                     "G1 X10" });
}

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

// A machine with soft limits on ($20=1, travel 100 mm on X/Y and 50 mm on Z: the machine
// position must stay in [-travel, 0]); G54 offset `wcs`, at work (0, 0, 2).
static MachineSnapshot limited(const Numeric::Position &wcs)
{
    MachineSnapshot state;
    state.consume("$13=0");
    state.consume("$20=1");
    state.consume("$130=100");
    state.consume("$131=100");
    state.consume("$132=50");
    state.consume("[GC:G0 G54 G17 G21 G90 G94 M5 M9 T0 F0 S0]");
    state.consume("[G54:" + TestSupport::number(wcs[0]) + "," + TestSupport::number(wcs[1]) + ","
                  + TestSupport::number(wcs[2]) + "]");
    state.consume("[G92:0,0,0]");
    state.consume("[TLO:0]");
    state.consume("<Idle|MPos:" + TestSupport::number(wcs[0]) + ","
                  + TestSupport::number(wcs[1]) + "," + TestSupport::number(wcs[2] + 2) + ">");
    return state;
}

// Lines 1-6: an arc at line 5, line 6 continues it without a motion word.
static QByteArray arcProgram(const QByteArray &lineSix = "X4 Y0 I1 J0")
{
    return program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "G1 Z-1 F600", "G2 X2 Y0 I1 J0",
                     lineSix.constData() });
}

class TestResumeplan : public QObject
{
    Q_OBJECT
private slots:
    void contractsCompile() { QVERIFY(true); }
    void restoresSpeedAndTool();
    void lineOneRestoresFrame();
    void plainPreview();
    void plainKnownAboveSafeZ();
    void plainKnownBelowSafeZ();
    void pauseOff();
    void inchFile();
    void relativeFile();
    void inverseTimeFile();
    void mistAndFlood();
    void spindleOffWithSpeed();
    void compensatedPreview();
    void arcPrefix();
    void arcOwnMotionWord();
    void arcSkipsG92();
    void arcPrefixOverflow();
    void refuseLineOutOfRange();
    void refuseAfterProgramEnd();
    void refuseUnknownEntry();
    void refuseProbeEntry();
    void refuseUnknownFrame();
    void refuseSafeZ();
    void refuseNoDefaultSafeZ();
    void refuseParameters();
    void refuseLineLimit();
    void refuseRestoreUnhomed();
    void refuseWorkZeroChanged();
    void refuseSpindleOrCoolantOn();
    void refuseSoftLimits();
    void refuseOffMap();
    void lineOneRecovery();
    void warnings();
    void previousRetract();
    void scalingCodes();
    void restoreFrameG55();
    void restoreFrameOneAxis();
    void fileG92Replayed();
    void nearestOnLine();
    void nearestOnArc();
    void nearestHugeArc();
    void nearestFrameLine();
    void nearestStepDowns();
    void nearestZLevelsMerged();
    void nearestUnknownSkipped();
    void nearestMaxResults();
    void nearestCancel();
    void skipBlankAndComment();
    void previewFrameLines();
    void fileFrameReplay();
};

void TestResumeplan::restoresSpeedAndTool()
{
    const QByteArray source = program({ "G21 G90 G94", "T3", "G0 Z5", "G0 X0 Y0",
                                        "M3 S12000", "G1 Z-1 F600", "M5", "G1 X2", "G1 Y2" });
    const ResumePlan plain = preview(source, 9);
    QVERIFY(plain.valid);
    QVERIFY(!plain.preamble.isEmpty());
    QCOMPARE(plain.preamble.last(), QByteArray("G21 G90 G94 F600.000000 S12000.000000 T3 G1"));

    const HeightMap map = TestSupport::map();
    ResumeContext context;
    context.map = &map;
    context.referenceZ = 0.5;
    JobStart start;
    start.startLine = 9;
    const ResumePlan compensated = planResume(source, grbl11JobRules(), start, context);
    QVERIFY(compensated.valid);
    QVERIFY(!compensated.preamble.isEmpty());
    QCOMPARE(compensated.preamble.last(), QByteArray("S12000.000000 T3"));
}

void TestResumeplan::lineOneRestoresFrame()
{
    JobStart start;
    start.coordinateSystem = 54;
    start.startG92 = { 1, 2, 3 };
    start.startTlo = 4;
    start.restoreAxes = 7;
    start.expectedWcsOffset = Numeric::Position{ 10.123, -20.765, 30.125 };
    const ResumePlan plan = known(plainProgram(), 1, TestSupport::snapshot({ 0, 0, 5 }), start,
                                  true);
    QVERIFY(plan.valid);
    QCOMPARE(plan.preamble, (QByteArrayList{
        "G21 G90 G94 G17 G54",
        "G43.1 Z4.000000",
        "G92 X-1.000000 Y-2.000000 Z-2.000000"
    }));
}

void TestResumeplan::plainPreview()
{
    const ResumePlan plan = preview(plainProgram(), 8);
    QVERIFY(plan.valid);
    QCOMPARE(plan.startLine, 8);
    QVERIFY(TestSupport::near(plan.defaultSafeZ, 5.0));
    QVERIFY(TestSupport::near(plan.entryZ, -1.0));
    QVERIFY(TestSupport::near(plan.entry.position[0], 10.0));
    QVERIFY(TestSupport::near(plan.entry.position[1], 0.0));
    QVERIFY(TestSupport::near(plan.entry.position[2], -1.0));
    QCOMPARE(plan.preamble, (QByteArrayList{
        "G21 G90 G94 G17 G54",
        "G0 Z5.000000",
        "G0 X10.000000 Y0.000000",
        "M0",
        "M3 S12000.000000",
        "G4 P2.000000",
        "M8",
        "G0 Z0.000000",
        "G1 Z-1.000000 F100.000000",
        "G21 G90 G94 F600.000000 G1"
    }));
}

void TestResumeplan::plainKnownAboveSafeZ()
{
    const ResumePlan plan = known(plainProgram(), 8, TestSupport::snapshot({ 0, 0, 10 }));
    QVERIFY(plan.valid);
    QCOMPARE(plan.preamble, (QByteArrayList{
        "G21 G90 G94 G17 G54",
        "G0 X10.000000 Y0.000000",
        "M0",
        "M3 S12000.000000",
        "G4 P2.000000",
        "M8",
        "G0 Z0.000000",
        "G1 Z-1.000000 F100.000000",
        "G21 G90 G94 F600.000000 G1"
    }));
}

void TestResumeplan::plainKnownBelowSafeZ()
{
    const ResumePlan plan = known(plainProgram(), 8, TestSupport::snapshot({ 0, 0, 2 }));
    QVERIFY(plan.valid);
    QCOMPARE(plan.preamble, (QByteArrayList{
        "G21 G90 G94 G17 G54",
        "G0 Z5.000000",
        "G0 X10.000000 Y0.000000",
        "M0",
        "M3 S12000.000000",
        "G4 P2.000000",
        "M8",
        "G0 Z0.000000",
        "G1 Z-1.000000 F100.000000",
        "G21 G90 G94 F600.000000 G1"
    }));
}

void TestResumeplan::pauseOff()
{
    JobStart start;
    start.pauseBeforePlunge = false;
    const ResumePlan plan = preview(plainProgram(), 8, start);
    QVERIFY(plan.valid);
    QCOMPARE(plan.preamble, (QByteArrayList{
        "G21 G90 G94 G17 G54",
        "G0 Z5.000000",
        "G0 X10.000000 Y0.000000",
        "M3 S12000.000000",
        "G4 P2.000000",
        "M8",
        "G0 Z0.000000",
        "G1 Z-1.000000 F100.000000",
        "G21 G90 G94 F600.000000 G1"
    }));
}

void TestResumeplan::inchFile()
{
    const ResumePlan plan = preview(program({ "G20 G90 G94", "G0 Z0.2", "G0 X0 Y0", "M3 S12000",
                                              "M8", "G1 Z-0.04 F24", "G1 X0.4", "G1 Y0.4" }), 8);
    QVERIFY(plan.valid);
    QCOMPARE(plan.preamble, (QByteArrayList{
        "G21 G90 G94 G17 G54",
        "G0 Z5.080000",
        "G0 X10.160000 Y0.000000",
        "M0",
        "M3 S12000.000000",
        "G4 P2.000000",
        "M8",
        "G0 Z-0.016000",
        "G1 Z-1.016000 F100.000000",
        "G20 G90 G94 F24.000000 G1"
    }));
}

void TestResumeplan::relativeFile()
{
    const ResumePlan plan = preview(program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "M3 S12000",
                                              "G1 Z-1 F600", "G91", "G1 X10", "G1 Y10" }), 8);
    QVERIFY(plan.valid);
    QCOMPARE(plan.preamble, (QByteArrayList{
        "G21 G90 G94 G17 G54",
        "G0 Z5.000000",
        "G0 X10.000000 Y0.000000",
        "M0",
        "M3 S12000.000000",
        "G4 P2.000000",
        "G0 Z0.000000",
        "G1 Z-1.000000 F100.000000",
        "G21 G91 G94 F600.000000 G1"
    }));
}

void TestResumeplan::inverseTimeFile()
{
    const ResumePlan plan = preview(program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "M3 S12000",
                                              "G1 Z-1 F600", "G93", "G1 X10 F2", "G1 Y10 F2" }),
                                    8);
    QVERIFY(plan.valid);
    QCOMPARE(plan.preamble, (QByteArrayList{
        "G21 G90 G94 G17 G54",
        "G0 Z5.000000",
        "G0 X10.000000 Y0.000000",
        "M0",
        "M3 S12000.000000",
        "G4 P2.000000",
        "G0 Z0.000000",
        "G1 Z-1.000000 F100.000000",
        "G21 G90 G93"
    }));
}

void TestResumeplan::mistAndFlood()
{
    const ResumePlan plan = preview(program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "M3 S12000",
                                              "M7", "M8", "G1 Z-1 F600", "G1 X10", "G1 Y10" }), 9);
    QVERIFY(plan.valid);
    QCOMPARE(plan.preamble, (QByteArrayList{
        "G21 G90 G94 G17 G54",
        "G0 Z5.000000",
        "G0 X10.000000 Y0.000000",
        "M0",
        "M3 S12000.000000",
        "G4 P2.000000",
        "M7",
        "M8",
        "G0 Z0.000000",
        "G1 Z-1.000000 F100.000000",
        "G21 G90 G94 F600.000000 G1"
    }));
}

void TestResumeplan::spindleOffWithSpeed()
{
    const ResumePlan plan = preview(program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "M3 S12000",
                                              "G1 Z-1 F600", "M5", "G1 X10", "G1 Y10" }), 8);
    QVERIFY(plan.valid);
    QCOMPARE(plan.preamble, (QByteArrayList{
        "G21 G90 G94 G17 G54",
        "G0 Z5.000000",
        "G0 X10.000000 Y0.000000",
        "M0",
        "G0 Z0.000000",
        "G1 Z-1.000000 F100.000000",
        "G21 G90 G94 F600.000000 S12000.000000 G1"
    }));
    bool spindleWarning = false;
    for (const auto &warning : plan.warnings) {
        if (warning.second.contains(u"spindle", Qt::CaseInsensitive)) {
            spindleWarning = true;
            break;
        }
    }
    QVERIFY(spindleWarning);
}

void TestResumeplan::compensatedPreview()
{
    const HeightMap map = TestSupport::map();
    ResumeContext context;
    context.map = &map;
    context.referenceZ = 0.5;
    JobStart start;
    start.startLine = 7;
    const ResumePlan plan = planResume(program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "M3 S12000",
                                                 "G1 Z-1 F600", "G1 X2", "G1 Y2" }),
                                       grbl11JobRules(), start, context);
    QVERIFY(plan.valid);
    QVERIFY(TestSupport::near(plan.entryZ, -1 + TestSupport::plane(2, 0) - 0.5, 1e-9));
    QCOMPARE(plan.preamble, (QByteArrayList{
        "G21 G90 G94 G17 G54",
        "G0 Z5.000000",
        "G0 X2.000000 Y0.000000",
        "M0",
        "M3 S12000.000000",
        "G4 P2.000000",
        "G0 Z-0.176543",
        "G1 Z-1.176543 F100.000000"
    }));
}

void TestResumeplan::arcPrefix()
{
    const ResumePlan plan = preview(arcProgram(), 6);
    QVERIFY(plan.valid);
    QCOMPARE(plan.prefixedLine, 6);
    QCOMPARE(plan.prefix, QByteArray("G2 "));
    QCOMPARE(plan.preamble, (QByteArrayList{
        "G21 G90 G94 G17 G54",
        "G0 Z5.000000",
        "G0 X2.000000 Y0.000000",
        "M0",
        "G0 Z0.000000",
        "G1 Z-1.000000 F100.000000",
        "G21 G90 G94 F600.000000"
    }));
}

void TestResumeplan::arcOwnMotionWord()
{
    const ResumePlan plan = preview(arcProgram("G3 X4 Y0 I1 J0"), 6);
    QVERIFY(plan.valid);
    QCOMPARE(plan.prefixedLine, 0);
    QVERIFY(plan.prefix.isEmpty());
    // GRBL drops '/' anywhere (protocol.c): "G/3" is its own motion word too.
    const ResumePlan slashed = preview(arcProgram("G/3 X4 Y0 I1 J0"), 6);
    QVERIFY(slashed.valid);
    QCOMPARE(slashed.prefixedLine, 0);
    // A grblHAL canned cycle is a motion of its own (the rules' motion group).
    JobStart start;
    start.startLine = 6;
    const ResumePlan cycle = planResume(arcProgram("G81 X4 Y0 Z-2 R1"), halRules(), start,
                                        ResumeContext{ });
    QVERIFY2(cycle.valid, qPrintable(cycle.error));
    QCOMPARE(cycle.prefixedLine, 0);
    // A G number past int range (GRBL refuses it) converts nothing out of range.
    const ResumePlan huge = preview(arcProgram("G100000000000000000000 X4 Y0 I1 J0"), 6);
    QCOMPARE(huge.prefixedLine, 6);
}

void TestResumeplan::arcSkipsG92()
{
    const ResumePlan plan = preview(program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "G1 Z-1 F600",
                                              "G2 X2 Y0 I1 J0", "G92 X2", "X4 Y0 I1 J0" }), 6);
    QVERIFY(plan.valid);
    QCOMPARE(plan.prefixedLine, 7);
    QCOMPARE(plan.prefix, QByteArray("G2 "));
}

void TestResumeplan::arcPrefixOverflow()
{
    const QByteArray x = "X4." + QByteArray(70, '0');
    const ResumePlan plan = preview(arcProgram(x + " Y0 I1 J0"), 6);
    QVERIFY(!plan.valid);
    QVERIFY(!plan.error.isEmpty());
}

void TestResumeplan::refuseLineOutOfRange()
{
    const ResumePlan before = preview(plainProgram(), 0);
    QVERIFY(!before.valid);
    QVERIFY(!before.error.isEmpty());
    const ResumePlan after = preview(plainProgram(), 13);
    QVERIFY(!after.valid);
    QVERIFY(!after.error.isEmpty());
    const ResumePlan noCommand = preview(program({ "G21 G90 G94", "G0 Z5", "(end)", "" }), 3);
    QVERIFY(!noCommand.valid);
    QVERIFY(!noCommand.error.isEmpty());
}

void TestResumeplan::refuseAfterProgramEnd()
{
    const ResumePlan plan = preview(plainProgram() + "G0 X1\n", 13);
    QVERIFY(!plan.valid);
}

void TestResumeplan::refuseUnknownEntry()
{
    const ResumePlan plan = preview(program({ "G21 G90 G94", "G0 X0 Y0", "G1 X1 F100",
                                              "G1 X2" }), 4);
    QVERIFY(!plan.valid);
    QVERIFY(!plan.error.isEmpty());
}

void TestResumeplan::refuseProbeEntry()
{
    const ResumePlan plan = preview(program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0",
                                              "G38.2 Z-10 F50", "G1 X1" }), 5);
    QVERIFY(!plan.valid);
}

void TestResumeplan::refuseUnknownFrame()
{
    const ResumePlan plan = preview(program({ "G21 G90 G94", "G0 X0 Y0", "G92 Z0", "G1 X1 F100",
                                              "G1 X2" }), 5);
    QVERIFY(!plan.valid);
}

void TestResumeplan::refuseSafeZ()
{
    JobStart start;
    start.safeZ = -0.5;
    QVERIFY(!preview(plainProgram(), 8, start).valid);
    start.safeZ = 0;
    QVERIFY(!preview(plainProgram(), 8, start).valid);
    start.safeZ = 0.5;
    QVERIFY(preview(plainProgram(), 8, start).valid);
}

void TestResumeplan::refuseNoDefaultSafeZ()
{
    const QByteArray source = program({ "G21 G90 G94", "G1 X0 Y0 Z-1 F100", "G1 X1", "G1 X2" });
    const ResumePlan plan = preview(source, 4);
    QVERIFY(!plan.valid);
    QVERIFY(!plan.error.isEmpty());
    JobStart start;
    start.safeZ = 5;
    QVERIFY(preview(source, 4, start).valid);
}

void TestResumeplan::refuseParameters()
{
    JobStart start;
    start.plungeFeed = 0;
    QVERIFY(!preview(plainProgram(), 8, start).valid);
    start = JobStart{ };
    start.spinupSeconds = 31;
    QVERIFY(!preview(plainProgram(), 8, start).valid);
    start.spinupSeconds = 30;
    QVERIFY(preview(plainProgram(), 8, start).valid);
    start = JobStart{ };
    start.approachMargin = -1;
    QVERIFY(!preview(plainProgram(), 8, start).valid);
    // Feeds GRBL would not get: infinite, or written as F0.000000.
    for (const double feed : { qInf(), 1e-9, 2e9 }) {
        start = JobStart{ };
        start.plungeFeed = feed;
        QVERIFY(!preview(plainProgram(), 8, start).valid);
    }
    // A safe Z Numeric::format() cannot write: refused, not sent as a bare "Z".
    start = JobStart{ };
    start.safeZ = 2e9;
    const ResumePlan plan = known(plainProgram(), 8, TestSupport::snapshot({ 0, 0, 10 }), start);
    QVERIFY(!plan.valid);
    QVERIFY2(plan.error.contains(QStringLiteral("out of range")), qPrintable(plan.error));
}

void TestResumeplan::refuseLineLimit()
{
    JobRules rules = grbl11JobRules();
    rules.lineLimit = 20;
    QVERIFY(!preview(plainProgram(), 8, JobStart{ }, rules).valid);
}

void TestResumeplan::refuseRestoreUnhomed()
{
    JobStart start;
    start.restoreAxes = 4;
    QVERIFY(!known(plainProgram(), 8, TestSupport::snapshot({ 0, 0, 10 }), start, false).valid);
    QVERIFY(known(plainProgram(), 8, TestSupport::snapshot({ 0, 0, 10 }), start, true).valid);
}

void TestResumeplan::refuseWorkZeroChanged()
{
    const MachineSnapshot state = TestSupport::snapshot({ 0, 0, 10 });
    JobStart start;
    start.expectedWcsOffset = Numeric::Position{ 10.123 + 0.5, -20.765, 30.125 };
    QVERIFY(!known(plainProgram(), 8, state, start).valid);
    start.expectedWcsOffset = Numeric::Position{ 10.123, -20.765, 30.125 + 0.5 };
    QVERIFY(known(plainProgram(), 8, state, start).valid);
}

void TestResumeplan::refuseSpindleOrCoolantOn()
{
    QVERIFY(!known(plainProgram(), 8, TestSupport::snapshot({ 0, 0, 10 }, false,
                                                            "G0 G54 G17 G21 G90 G94", 120,
                                                            "M3 M9")).valid);
    QVERIFY(!known(plainProgram(), 8, TestSupport::snapshot({ 0, 0, 10 }, false,
                                                            "G0 G54 G17 G21 G90 G94", 120,
                                                            "M5 M8")).valid);
    QVERIFY(known(plainProgram(), 8, TestSupport::snapshot({ 0, 0, 10 }, false,
                                                           "G0 G54 G17 G21 G90 G94", 120,
                                                           "M5 M9")).valid);
}

void TestResumeplan::refuseSoftLimits()
{
    QVERIFY(!known(plainProgram(), 8, limited({ -50, -50, -2 })).valid);
    QVERIFY(!known(plainProgram(), 8, limited({ -5, -50, -40 })).valid);
    QVERIFY(known(plainProgram(), 8, limited({ -50, -50, -40 })).valid);
}

void TestResumeplan::refuseOffMap()
{
    const HeightMap map = TestSupport::map();
    ResumeContext context;
    context.machineKnown = true;
    context.snapshot = TestSupport::snapshot({ 0, 0, 10 });
    context.map = &map;
    JobStart start;
    start.startLine = 8;
    QVERIFY(!planResume(plainProgram(), grbl11JobRules(), start, context).valid);
    start.startLine = 7;
    const QByteArray source = program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "M3 S12000",
                                        "G1 Z-1 F600", "G1 X2", "G1 Y2" });
    QVERIFY(planResume(source, grbl11JobRules(), start, context).valid);
}

void TestResumeplan::lineOneRecovery()
{
    JobStart start;
    start.coordinateSystem = 54;
    start.expectedWcsOffset = Numeric::Position{ 10.123, -20.765, 30.125 };
    const ResumePlan anchored =
            known(plainProgram(), 1, TestSupport::snapshot({ 0, 0, 10 }), start);
    QVERIFY(anchored.valid);
    QCOMPARE(anchored.preamble, (QByteArrayList{ "G21 G90 G94 G17 G54" }));
    const ResumePlan unanchored = known(program({ "G21 G90 G94", "G1 X1 F100", "G1 X2" }), 1,
                                        TestSupport::snapshot({ 0, 0, 10 }), start);
    QVERIFY(unanchored.valid);
}

void TestResumeplan::warnings()
{
    JobStart start;
    start.startLine = 9;
    const ResumePlan plan = planResume(program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "M6 T2",
                                                 "G92 X0", "G10 L2 P2 X0", "G1 Z-1 F600",
                                                 "G1 X10", "G1 Y10" }),
                                       halRules(), start, ResumeContext{ });
    QVERIFY(plan.valid);
    const auto hasLine = [&plan](int line) {
        for (const auto &warning : plan.warnings) {
            if (warning.first == line) {
                return true;
            }
        }
        return false;
    };
    const auto hasText = [&plan](const QString &text) {
        for (const auto &warning : plan.warnings) {
            if (warning.second.contains(text, Qt::CaseInsensitive)) {
                return true;
            }
        }
        return false;
    };
    QVERIFY(hasLine(4));
    QVERIFY(hasLine(5));
    QVERIFY(hasLine(6));
    QVERIFY(hasText(QStringLiteral("T2")));
    QVERIFY(hasText(QStringLiteral("spindle")));
}

void TestResumeplan::previousRetract()
{
    const ResumePlan plan = preview(program({ "G21 G90 G94", "G0 Z8", "G0 X0 Y0", "G1 Z-1 F600",
                                              "G1 X10", "G0 Z3", "G0 X0 Y5", "G1 Z-1",
                                              "G1 X10" }), 9);
    QVERIFY(plan.valid);
    QCOMPARE(plan.previousRetractLine, 6);
    QVERIFY(TestSupport::near(plan.defaultSafeZ, 8));
    QVERIFY(plan.preamble.size() > 1);
    QCOMPARE(plan.preamble.at(1), QByteArray("G0 Z8.000000"));
}

void TestResumeplan::scalingCodes()
{
    JobStart start;
    start.startLine = 6;
    const ResumePlan cancelled = planResume(program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "G50",
                                                      "G1 Z-1 F600", "G1 X10" }),
                                            halRules(), start, ResumeContext{ });
    QVERIFY(cancelled.valid);
    const ResumePlan scaled = planResume(program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0",
                                                   "G51 X2 Y2 Z2", "G1 Z-1 F600", "G1 X10" }),
                                         halRules(), start, ResumeContext{ });
    QVERIFY(!scaled.valid);
}

void TestResumeplan::restoreFrameG55()
{
    MachineSnapshot state = TestSupport::snapshot({ 0, 0, 5 });
    state.consume("[G55:1,2,-3]");
    const QByteArray source = program({ "G21 G90 G94", "G55", "G0 Z5", "G0 X1 Y1",
                                        "G1 Z-1 F100", "G1 X2" });
    JobStart start;
    start.coordinateSystem = 54;
    start.startG92 = { 1, 2, 3 };
    start.startTlo = 4;
    start.restoreAxes = 7;
    start.expectedWcsOffset = Numeric::Position{ 10.123, -20.765, 30.125 };
    const ResumePlan plan = known(source, 6, state, start, true);
    QVERIFY(plan.valid);
    QVERIFY(plan.preamble.size() >= 3);
    QCOMPARE(plan.preamble[0], QByteArray("G21 G90 G94 G17 G55"));
    QCOMPARE(plan.preamble[1], QByteArray("G43.1 Z4.000000"));
    QCOMPARE(plan.preamble[2], QByteArray("G92 X8.123000 Y-24.765000 Z31.125000"));
    QCOMPARE(plan.entrySnapshot.coordinateSystem, 55);
    QVERIFY(TestSupport::near(plan.entrySnapshot.toolLengthOffset, 4));
    QVERIFY(TestSupport::near(plan.entrySnapshot.offset[0], 2, 1e-9));
    QVERIFY(TestSupport::near(plan.entrySnapshot.offset[1], 4, 1e-9));
    QVERIFY(TestSupport::near(plan.entrySnapshot.offset[2], 4, 1e-9));
    QVERIFY(TestSupport::near(plan.entrySnapshot.position[0], 8.123, 1e-9));
    QVERIFY(TestSupport::near(plan.entrySnapshot.position[1], -24.765, 1e-9));
    QVERIFY(TestSupport::near(plan.entrySnapshot.position[2], 31.125, 1e-9));
    QVERIFY(TestSupport::near(plan.lineOneG92[0], 1, 1e-9));
    QVERIFY(TestSupport::near(plan.lineOneG92[1], 2, 1e-9));
    QVERIFY(TestSupport::near(plan.lineOneG92[2], 3, 1e-9));
    QVERIFY(TestSupport::near(plan.lineOneTlo, 4));
}

void TestResumeplan::restoreFrameOneAxis()
{
    MachineSnapshot state = TestSupport::snapshot({ 0, 0, 5 });
    state.consume("[G55:1,2,-3]");
    const QByteArray source = program({ "G21 G90 G94", "G55", "G0 Z5", "G0 X1 Y1",
                                        "G1 Z-1 F100", "G1 X2" });
    JobStart start;
    start.coordinateSystem = 54;
    start.startG92 = { 1, 2, 3 };
    start.startTlo = 4;
    start.restoreAxes = 1;
    start.expectedWcsOffset = Numeric::Position{ 10.123, -20.765, 30.125 };
    const ResumePlan plan = known(source, 6, state, start, true);
    QVERIFY(plan.valid);
    for (const QByteArray &line : plan.preamble) {
        QVERIFY(!line.startsWith("G43.1"));
    }
    QVERIFY(plan.preamble.contains("G92 X8.123000"));
    QVERIFY(TestSupport::near(plan.lineOneG92[0], 1, 1e-9));
    QVERIFY(TestSupport::near(plan.lineOneG92[1], 0, 1e-9));
    QVERIFY(TestSupport::near(plan.lineOneG92[2], 0, 1e-9));
    QVERIFY(TestSupport::near(plan.lineOneTlo, 0));
}

void TestResumeplan::fileG92Replayed()
{
    const ResumePlan plan = known(program({ "G21 G90 G94", "G0 Z5", "G0 X3 Y0", "G92 X0",
                                            "G1 Z-1 F100", "G1 X1", "G1 X2" }),
                                  7, TestSupport::snapshot({ 0, 0, 5 }));
    QVERIFY(plan.valid);
    QVERIFY(plan.preamble.contains("G92 X-3.000000"));
    for (const QByteArray &line : plan.preamble) {
        QVERIFY(!line.startsWith("G43.1"));
    }
    QVERIFY(TestSupport::near(plan.lineOneG92[0], 0, 1e-9));
    QVERIFY(TestSupport::near(plan.lineOneG92[1], 0, 1e-9));
    QVERIFY(TestSupport::near(plan.lineOneG92[2], 0, 1e-9));
    QVERIFY(TestSupport::near(plan.entrySnapshot.offset[0], 10.123 + 3, 1e-9));
}

void TestResumeplan::nearestOnLine()
{
    const QByteArray source = program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "G1 Z-1 F100",
                                        "G1 X10", "G1 Y10", "G1 X0" });
    const QList<NearestMove> moves = findNearestMoves(source, grbl11JobRules(), 54,
                                                      { 5, 0.2, -1 });
    QVERIFY(!moves.isEmpty());
    QCOMPARE(moves[0].line, 5);
    QVERIFY(TestSupport::near(moves[0].xyDistance, 0.2, 1e-9));
    QVERIFY(TestSupport::near(moves[0].distance, 0.2, 1e-9));
    QVERIFY(TestSupport::near(moves[0].z, -1, 1e-9));
    QCOMPARE(moves[0].kind, GCodeMove::Linear);
}

void TestResumeplan::nearestOnArc()
{
    const QByteArray source = program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "G1 Z-1 F100",
                                        "G2 X10 Y0 I5 J0" });
    const QList<NearestMove> moves = findNearestMoves(source, grbl11JobRules(), 54,
                                                      { 5, 5.5, -1 });
    QVERIFY(!moves.isEmpty());
    QCOMPARE(moves[0].line, 5);
    QVERIFY(TestSupport::near(moves[0].xyDistance, 0.5, 0.01));
    QCOMPARE(moves[0].kind, GCodeMove::Arc);
}

// Radii whose 0.01 mm chords need no angle (maxStep 0: undefined conversion) or ~10^8
// segments: the count is bounded.
void TestResumeplan::nearestHugeArc()
{
    for (const char *arc : { "G2 X0 Y0 I100000000000000000000 J0",
                             "G2 X0 Y0 I10000000000000 J0" }) {
        const QByteArray source = program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "G1 Z-1 F100",
                                            arc });
        QElapsedTimer timer;
        timer.start();
        const QList<NearestMove> moves = findNearestMoves(source, grbl11JobRules(), 54,
                                                          { 0, 0, -1 });
        QVERIFY2(timer.elapsed() < 1000, arc);
        QVERIFY2(!moves.isEmpty(), arc);
        for (const auto &move : moves)
            QVERIFY2(std::isfinite(move.distance), arc);
    }
}

// A job starting in G54 that switched to G55: a stop after the switch is a G55 point.
void TestResumeplan::nearestFrameLine()
{
    const QByteArray source = program({ "G21 G90 G94 G54", "G0 Z5", "G0 X0 Y0", "G1 Z-1 F100",
                                        "G1 X10", "G0 Z5", "G55", "G0 X0 Y0", "G1 Z-1",
                                        "G1 Y10" });
    // (0, 5, -1) lies on line 10's G55 move, 5 mm off line 5's G54 one.
    const QList<NearestMove> inG55 = findNearestMoves(source, grbl11JobRules(), 54,
                                                      { 0, 5, -1 }, 10, nullptr, 10);
    QVERIFY(!inG55.isEmpty());
    QCOMPARE(inG55.first().line, 10);
    QVERIFY(TestSupport::near(inG55.first().distance, 0.0, 1e-9));
    for (const auto &move : inG55)
        QVERIFY(move.line >= 8);
    const QList<NearestMove> inG54 = findNearestMoves(source, grbl11JobRules(), 54,
                                                      { 0, 5, -1 });
    QVERIFY(!inG54.isEmpty());
    for (const auto &move : inG54)
        QVERIFY(move.line <= 6);

    // The same WCS with another origin: X1 after "G92 X0" is X11 before it, so only the
    // last move holds a stop at work X1 (both pass X1 numerically, at the same Z).
    const QByteArray shifted = program({ "G21 G90 G94", "G0 X0 Y0 Z0", "G1 X10 F100",
                                         "G92 X0", "G1 X1" });
    const QList<NearestMove> afterG92 = findNearestMoves(shifted, grbl11JobRules(), 54,
                                                         { 1, 0, 0 }, 10, nullptr, 5);
    QCOMPARE(afterG92.size(), 1);
    QCOMPARE(afterG92.first().line, 5);
    // Reported while line 3 was the last acknowledged: GRBL may already be parsing the G92
    // (it waits for the planner, answering status) and report in either frame.
    QVERIFY(findNearestMoves(shifted, grbl11JobRules(), 54, { 1, 0, 0 }, 10, nullptr, 3)
                    .isEmpty());
    // The same with a '%' the backend does not send in between.
    const QByteArray delimited = program({ "G21 G90 G94", "G0 X0 Y0 Z0", "G1 X10 F100", "%",
                                           "G92 X0", "G1 X1" });
    QVERIFY(findNearestMoves(delimited, grbl11JobRules(), 54, { 1, 0, 0 }, 10, nullptr, 3)
                    .isEmpty());
    // A frame line the file no longer has (it was truncated): no known frame.
    QVERIFY(findNearestMoves(shifted, grbl11JobRules(), 54, { 1, 0, 0 }, 10, nullptr, 99)
                    .isEmpty());
    // A point in the start frame gets the moves before the G92 only.
    const QList<NearestMove> beforeG92 = findNearestMoves(shifted, grbl11JobRules(), 54,
                                                          { 1, 0, 0 });
    QVERIFY(!beforeG92.isEmpty());
    for (const auto &move : beforeG92)
        QVERIFY(move.line <= 3);
}

void TestResumeplan::nearestStepDowns()
{
    const QList<NearestMove> moves = findNearestMoves(passesProgram(), grbl11JobRules(), 54,
                                                      { 5, 0, -2.2 }, 3);
    QCOMPARE(moves.size(), 3);
    QCOMPARE(moves[0].line, 9);
    QCOMPARE(moves[1].line, 13);
    QCOMPARE(moves[2].line, 5);
    QVERIFY(TestSupport::near(moves[0].distance, 0.2, 1e-9));
    QVERIFY(TestSupport::near(moves[1].distance, 0.8, 1e-9));
    QVERIFY(TestSupport::near(moves[2].distance, 1.2, 1e-9));
    for (const NearestMove &move : moves) {
        QVERIFY(TestSupport::near(move.xyDistance, 0, 1e-9));
    }
}

void TestResumeplan::nearestZLevelsMerged()
{
    const QByteArray source = program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "G1 Z-1 F100",
                                        "G1 X10", "G0 Z5", "G0 X0 Y1", "G1 Z-1.005",
                                        "G1 X10" });
    const QList<NearestMove> moves = findNearestMoves(source, grbl11JobRules(), 54,
                                                      { 5, 0.4, -1 });
    QVERIFY(!moves.isEmpty());
    QCOMPARE(moves[0].line, 5);
    for (const NearestMove &move : moves) {
        QVERIFY(move.line != 9);
    }
}

void TestResumeplan::nearestUnknownSkipped()
{
    const QByteArray source = program({ "G21 G90 G94", "G1 X5 F100", "G0 Z5", "G0 X0 Y0",
                                        "G1 Z-1", "G1 X10" });
    const QList<NearestMove> moves = findNearestMoves(source, grbl11JobRules(), 54,
                                                      { 5, 0, -1 });
    QVERIFY(!moves.isEmpty());
    QCOMPARE(moves[0].line, 6);
    for (const NearestMove &move : moves) {
        QVERIFY(move.line != 2);
    }
}

void TestResumeplan::nearestMaxResults()
{
    const QList<NearestMove> moves = findNearestMoves(passesProgram(), grbl11JobRules(), 54,
                                                      { 5, 0, -2.2 }, 1);
    QCOMPARE(moves.size(), 1);
    QCOMPARE(moves[0].line, 9);
}

void TestResumeplan::nearestCancel()
{
    std::atomic_bool cancel{ true };
    const QList<NearestMove> moves = findNearestMoves(passesProgram(), grbl11JobRules(), 54,
                                                      { 5, 0, -2.2 }, 10, &cancel);
    QVERIFY(moves.isEmpty());
}

void TestResumeplan::skipBlankAndComment()
{
    const ResumePlan plan = preview(program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "M3 S12000",
                                              "M8", "G1 Z-1 F600", "G1 X10", "", "(second side)",
                                              "G1 Y10" }),
                                    8);
    QVERIFY(plan.valid);
    QCOMPARE(plan.startLine, 10);
    QVERIFY(TestSupport::near(plan.entry.position[0], 10.0));
    QVERIFY(TestSupport::near(plan.entry.position[1], 0.0));
    QVERIFY(TestSupport::near(plan.entry.position[2], -1.0));
}

void TestResumeplan::previewFrameLines()
{
    JobStart start;
    start.coordinateSystem = 54;
    start.startG92 = { 1, 2, 3 };
    start.startTlo = 4;
    start.restoreAxes = 7;
    const ResumePlan restored = preview(plainProgram(), 8, start);
    QVERIFY(restored.valid);
    QVERIFY(restored.preamble.size() >= 3);
    QCOMPARE(restored.preamble[1], "G43.1 Z4.000000");
    QCOMPARE(restored.preamble[2], "G92 X Y Z");

    const ResumePlan replayed = preview(program({ "G21 G90 G94", "G0 Z5", "G0 X3 Y0", "G92 X0",
                                                  "G1 Z-1 F100", "G1 X1", "G1 X2" }),
                                        7);
    QVERIFY(replayed.valid);
    QVERIFY(replayed.preamble.size() >= 2);
    QCOMPARE(replayed.preamble[1], "G92 X");
}

void TestResumeplan::fileFrameReplay()
{
    const MachineSnapshot state = TestSupport::snapshot({ 0, 0, 5 });

    const ResumePlan replayed = known(program({ "G21 G90 G94", "G43.1 Z2", "G0 Z5", "G0 X0 Y0",
                                                "G1 Z-1 F100", "G1 X1", "G1 X2" }),
                                      7, state);
    QVERIFY(replayed.valid);
    QVERIFY(replayed.preamble.size() >= 2);
    QCOMPARE(replayed.preamble[1], "G43.1 Z2.000000");
    for (const QByteArray &line : replayed.preamble) {
        QVERIFY(!line.startsWith("G92"));
    }

    JobStart start;
    start.coordinateSystem = 54;
    start.startTlo = 4;
    start.restoreAxes = 4;
    start.expectedWcsOffset = Numeric::Position{ 10.123, -20.765, 30.125 };
    const ResumePlan cancelledTlo = known(program({ "G21 G90 G94", "G49", "G0 Z5", "G0 X0 Y0",
                                                    "G1 Z-1 F100", "G1 X1", "G1 X2" }),
                                          7, state, start, true);
    QVERIFY(cancelledTlo.valid);
    for (const QByteArray &line : cancelledTlo.preamble) {
        QVERIFY(!line.startsWith("G43.1"));
    }

    start.startG92 = { 1, 2, 3 };
    start.startTlo = 0;
    start.restoreAxes = 7;
    const ResumePlan cancelledG92 = known(program({ "G21 G90 G94", "G92.1", "G0 Z5", "G0 X0 Y0",
                                                    "G1 Z-1 F100", "G1 X1", "G1 X2" }),
                                          7, state, start, true);
    QVERIFY(cancelledG92.valid);
    for (const QByteArray &line : cancelledG92.preamble) {
        QVERIFY(!line.startsWith("G92"));
    }
    QVERIFY(TestSupport::near(cancelledG92.lineOneG92[0], 1.0));
    QVERIFY(TestSupport::near(cancelledG92.lineOneG92[1], 2.0));
    QVERIFY(TestSupport::near(cancelledG92.lineOneG92[2], 3.0));
}

QTEST_GUILESS_MAIN(TestResumeplan)
#include "test_resumeplan.moc"
