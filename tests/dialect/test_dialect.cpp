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

#include "grblgcodestate.h"
#include "grblmachinereference.h"
#include "grblmachinesnapshot.h"
#include "grblstatus.h"
#include "machine/grbldialect.h"
#include "machine/grbldialects.h"
#include "machine/grbljobrules.h"
#include "machine/grblparsers.h"
#include "qtgrblcommon.h"

#include <QFile>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QtTest>

#include <cmath>

// Parsers and dialects of the GRBL family (design §5.3, §6 Reports; plan task T2).
// Parser functions (parse*, format*, wcs*, axes*, jobLine*) run against LocalDialect below,
// never against the real dialects, so plan task I1 can run them before I2a/I2b. Dialect
// functions are grblDialect* (GRBL 1.1, I2a) and grblHalDialect* (grblHAL, I2b).

using namespace QtGrbl;
using AlarmEffect = GrblDialect::AlarmEffect;

namespace {

// A dialect with the states and ignored status fields / [GC:] words the design lists:
// GRBL 1.1's states plus grblHAL's Tool (as Hold), GRBL's unused fields (Bf Ln Pn Ov) and
// grblHAL's extra status fields and [GC:] words (research.md, verified from report.c).
class LocalDialect final : public GrblDialect
{
public:
    QString id() const override { return QStringLiteral("local"); }
    QString displayName() const override { return QStringLiteral("Local"); }
    bool ownsBanner(QByteArrayView) const override { return false; }
    bool ownsBuildInfo(const QList<QByteArray> &) const override { return false; }
    MachineIdentity identity(const QList<QByteArray> &) const override { return {}; }
    MachineCapabilities capabilities(const MachineIdentity &) const override { return {}; }
    MachineState state(QByteArrayView name) const override
    {
        static const QHash<QByteArray, MachineState> states = {
            { "Idle", MachineState::Idle },   { "Run", MachineState::Run },
            { "Hold", MachineState::Hold },   { "Jog", MachineState::Jog },
            { "Alarm", MachineState::Alarm }, { "Door", MachineState::Door },
            { "Check", MachineState::Check }, { "Home", MachineState::Home },
            { "Sleep", MachineState::Sleep }, { "Tool", MachineState::Hold },
        };
        return states.value(name.toByteArray(), MachineState::Invalid);
    }
    bool holdsMotion(QByteArrayView name, int) const override
    {
        return name == "Hold" || name == "Door" || name == "Tool";
    }
    bool stoppedForReset(QByteArrayView name, int subState) const override
    {
        return (name == "Hold" && subState == 0) || name == "Tool";
    }
    bool ignoresStatusField(QByteArrayView key) const override
    {
        static const QList<QByteArray> keys = { "Bf", "Ln",  "DTG", "SP1", "S", "Pn",  "Ov",
                                                "WCS", "Sc", "AR",  "MPG", "H", "D",  "T",
                                                "P",  "TLR", "In",  "FW",  "$C" };
        return keys.contains(key.toByteArray());
    }
    bool ignoresModalWord(QByteArrayView word) const override
    {
        static const QList<QByteArray> words = {
            "G40",   "G91.1", "G92", "G7",  "G8",  "G66", "G95", "G96",   "G97",
            "G41",   "G42",   "G41.1", "G42.1", "G43", "G43.1", "G43.2", "G49", "G98",
            "G99",   "G50",   "G51", "M60", "M6",  "M50", "M51", "M53",   "M56"
        };
        return words.contains(word.toByteArray());
    }
    QList<SettingDescriptor> builtInSettings() const override { return {}; }
    QList<SettingValue> writeOrder(QList<SettingValue> changes) const override
    {
        return changes;
    }
    MachineParameters parameters(const QHash<int, QString> &) const override { return {}; }
    std::optional<CodeText> errorText(int) const override { return std::nullopt; }
    std::optional<CodeText> alarmText(int) const override { return std::nullopt; }
    AlarmEffect alarmEffect(int) const override { return AlarmEffect::PositionLost; }
    bool alarmResetsController(int) const override { return false; }
};

const LocalDialect &localDialect()
{
    static const LocalDialect dialect;
    return dialect;
}

// A reply transcript from tests/data/grblhal, without the closing "ok" and empty lines.
QList<QByteArray> transcript(const char *name)
{
    QFile file(QStringLiteral(QTGRBL_DIALECT_DATA_DIR "/") + QLatin1StringView(name));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QList<QByteArray> lines;
    const auto all = file.readAll().split('\n');
    for (const auto &raw : all) {
        const auto line = raw.trimmed();
        if (!line.isEmpty() && line != "ok")
            lines.append(line);
    }
    return lines;
}

bool near(double a, double b)
{
    return std::abs(a - b) < 1e-9;
}

bool positionIs(const std::optional<Numeric::Position> &position, double x, double y, double z)
{
    return position && near((*position)[0], x) && near((*position)[1], y)
            && near((*position)[2], z);
}

QList<int> ids(const QList<SettingValue> &values)
{
    QList<int> result;
    for (const auto &value : values)
        result.append(value.id);
    return result;
}

QList<SettingValue> settingValues(const QList<int> &settingIds)
{
    QList<SettingValue> result;
    for (const int id : settingIds)
        result.append(SettingValue{ id, QString::number(id) });
    return result;
}

bool sameRules(const JobRules &a, const JobRules &b)
{
    return a.dialectName == b.dialectName && a.lineLimit == b.lineLimit
            && a.commandLimit == b.commandLimit && a.gModalGroups == b.gModalGroups
            && a.mModalGroups == b.mModalGroups && a.unmodelledCodes == b.unmodelledCodes
            && a.valueLetters == b.valueLetters;
}

JogRequest jogRequest(JogRequest::Kind kind, JogRequest::Mode mode, std::optional<double> x,
                      std::optional<double> y, std::optional<double> z, double feed)
{
    JogRequest request;
    request.kind = kind;
    request.mode = mode;
    request.axes = { x, y, z };
    request.feed = feed;
    return request;
}

// GRBL 1.1's identity as the $I fixture gives it.
MachineIdentity grblIdentity()
{
    MachineIdentity identity;
    identity.dialectId = QStringLiteral("grbl");
    identity.detectedDialectId = QStringLiteral("grbl");
    identity.firmware = QStringLiteral("Grbl");
    identity.version = QStringLiteral("1.1h");
    identity.build = QStringLiteral("20190825");
    identity.options = QStringList{ "V", "L" };
    return identity;
}

// grblHAL's identity as the $I fixture gives it: four axes, enumerations available.
MachineIdentity grblHalIdentity(bool enums = true)
{
    MachineIdentity identity;
    identity.dialectId = QStringLiteral("grblhal");
    identity.detectedDialectId = QStringLiteral("grblhal");
    identity.firmware = QStringLiteral("grblHAL");
    identity.version = QStringLiteral("1.1f");
    identity.build = QStringLiteral("20240402");
    identity.options = QStringList{ "V", "N", "M", "S", "L", "RT+", "HOME", "TC" };
    if (enums)
        identity.options.append(QStringLiteral("ENUMS"));
    identity.axes = QStringLiteral("XYZA");
    return identity;
}

// The settings every parameter reads, as GRBL 1.1 reports them.
QHash<int, QString> parameterSettings(const QString &homing)
{
    return {
        { 13, "1" },         { 20, "1" },         { 22, homing },     { 23, "3" },
        { 25, "500.000" },   { 100, "80.000" },   { 101, "81.000" },  { 102, "400.000" },
        { 110, "1000.000" }, { 111, "1100.000" }, { 112, "500.000" }, { 130, "300.000" },
        { 131, "200.000" },  { 132, "50.000" },
    };
}

} // namespace

class DialectTest : public QObject
{
    Q_OBJECT
private slots:
    // Parsers, with LocalDialect.
    void parseStatusFields();
    void parseStatusSubStates_data();
    void parseStatusSubStates();
    void parseStatusAxes_data();
    void parseStatusAxes();
    void parseStatusAccessories();
    void parseEmptyAccessories();
    void parseAccessoriesLetters_data();
    void parseAccessoriesLetters();
    void modalOutputs_data();
    void modalOutputs();
    void parseStatusUnknownState();
    void parseStatusMalformedPosition();
    void parseStatusGrblHalFieldsSilent();
    void parseModalState();
    void parseModalStateWcs_data();
    void parseModalStateWcs();
    void parseModalStateGrblHalWordsSilent();
    void parseModalStateMalformed_data();
    void parseModalStateMalformed();
    void parseSetting_data();
    void parseSetting();
    void parseSettingRejects_data();
    void parseSettingRejects();
    void parseBuildInfoGrbl();
    void parseBuildInfoGrblHal();
    void parseBuildInfoCompat();
    void parseSettingDescriptionFixture();
    void parseSettingDescriptionTypes();
    void parseSettingDescriptionMissingFields();
    void parseSettingDescriptionMalformed_data();
    void parseSettingDescriptionMalformed();
    void parseSettingDescriptionBadLimits();
    void parseSettingGroupFixture();
    void parseSettingGroupMalformed_data();
    void parseSettingGroupMalformed();
    void parseCodeDescriptionFixture();
    void parseCodeDescriptionMissingFields();
    void parseCodeDescriptionMalformed_data();
    void parseCodeDescriptionMalformed();
    void formatJog_data();
    void formatJog();
    void wcsWord_data();
    void wcsWord();
    void wcsFromWord_data();
    void wcsFromWord();
    void wcsRoundTrip();
    void jobLineRefusedMatchesGrbl();
    void jobLineRefusedByRules();
    void axesStrictCount();
    void axesExtraValues();
    void axesScale();
    void axesRejects();

    // GUI models and MachineSnapshot over parsed reports (plan I1).
    void parseApplyStatusMatchesParseRawData();
    void parseApplyStatusSignalsEveryReport();
    void parseApplyStatusInvalidState();
    void parseApplyStatusClear();
    void parseApplyStatusWco();
    void parseApplyGCodeStateMatchesParseRawData();
    void parseApplyGCodeStateSignalsEveryReport();
    void parseApplyGCodeStateG59_1();
    void parseSnapshotFourAxes();
    void parseSnapshotFourAxesStrict();
    void parseSnapshotG59_1();
    void parseSnapshotTloList();
    void parseSnapshotTloScalar();

    // GRBL 1.1 dialect.
    void grblDialectLookup();
    void grblDialectOwnsBanner();
    void grblDialectOwnsBuildInfo();
    void grblDialectIdentity();
    void grblDialectCapabilities();
    void grblDialectStates();
    void grblDialectHoldsMotion();
    void grblDialectStoppedForReset();
    void grblDialectIgnoredFields();
    void grblDialectAlarmEffects();
    void grblDialectAlarmResetsController();
    void grblDialectParameters();
    void grblDialectWriteOrder();
    void grblDialectCodeTexts();

    // grblHAL dialect.
    void grblHalDialectOwnsBanner();
    void grblHalDialectOwnsBuildInfo();
    void grblHalDialectIdentity();
    void grblHalDialectIdentityCompat();
    void grblHalDialectCapabilities();
    void grblHalDialectStates();
    void grblHalDialectHoldsMotion();
    void grblHalDialectStoppedForReset();
    void grblHalDialectIgnoredFieldsAndWords();
    void grblHalDialectAlarmEffects();
    void grblHalDialectAlarmResetsController();
    void grblHalDialectParameters();
    void grblHalDialectWriteOrder();
    void grblHalDialectCodeTexts();

    // Both dialects (grblHAL delegates).
    void homingDirectionMaskBounded_data();
    void homingDirectionMaskBounded();
    void bannerOwnershipTrimmed();
};

// --- Parsers ---------------------------------------------------------------------------

void DialectTest::parseStatusFields()
{
    const auto status = GrblParsers::parseStatus(
            "<Idle|MPos:1.000,2.500,-3.000|FS:500,8000|WCO:0.500,0.000,-1.000>",
            localDialect());
    QCOMPARE(status.state, MachineState::Idle);
    QCOMPARE(status.subState, -1);
    QCOMPARE(status.stateName, QByteArray("Idle"));
    QVERIFY(positionIs(status.machinePosition, 1, 2.5, -3));
    QVERIFY(!status.workPosition); // Not in the report: the GUI model derives it.
    QVERIFY(positionIs(status.workOffset, 0.5, 0, -1));
    QVERIFY(status.feed);
    QCOMPARE(*status.feed, 500.0);
    QVERIFY(status.spindle);
    QCOMPARE(*status.spindle, 8000.0);
    QVERIFY(!status.accessories);

    // "F:feed" without a variable spindle; WPos instead of MPos; a CR LF line end, as
    // GrblStatus::parseData() trims today.
    const auto work = GrblParsers::parseStatus("<Run|WPos:-1.000,0.000,2.000|F:250>\r\n",
                                               localDialect());
    QCOMPARE(work.state, MachineState::Run);
    QVERIFY(!work.machinePosition);
    QVERIFY(positionIs(work.workPosition, -1, 0, 2));
    QVERIFY(!work.workOffset);
    QVERIFY(work.feed);
    QCOMPARE(*work.feed, 250.0);
    QVERIFY(!work.spindle);
}

void DialectTest::parseStatusSubStates_data()
{
    QTest::addColumn<QByteArray>("line");
    QTest::addColumn<MachineState>("state");
    QTest::addColumn<int>("subState");
    QTest::addColumn<QByteArray>("stateName");
    QTest::newRow("Hold:0") << QByteArray("<Hold:0|MPos:0.000,0.000,0.000>")
                            << MachineState::Hold << 0 << QByteArray("Hold");
    QTest::newRow("Hold:1") << QByteArray("<Hold:1|MPos:0.000,0.000,0.000>")
                            << MachineState::Hold << 1 << QByteArray("Hold");
    QTest::newRow("Door:4") << QByteArray("<Door:4|MPos:0.000,0.000,0.000>")
                            << MachineState::Door << 4 << QByteArray("Door");
    QTest::newRow("Alarm:11") << QByteArray("<Alarm:11|MPos:0.000,0.000,0.000>")
                              << MachineState::Alarm << 11 << QByteArray("Alarm");
    QTest::newRow("Tool") << QByteArray("<Tool|MPos:0.000,0.000,0.000>") << MachineState::Hold
                          << -1 << QByteArray("Tool");
    QTest::newRow("Jog") << QByteArray("<Jog|MPos:0.000,0.000,0.000>") << MachineState::Jog
                         << -1 << QByteArray("Jog");
}

void DialectTest::parseStatusSubStates()
{
    QFETCH(QByteArray, line);
    QFETCH(MachineState, state);
    QFETCH(int, subState);
    QFETCH(QByteArray, stateName);
    const auto status = GrblParsers::parseStatus(line, localDialect());
    QCOMPARE(status.state, state);
    QCOMPARE(status.subState, subState);
    // The name without its sub-state: the dialect hooks take both apart.
    QCOMPARE(status.stateName, stateName);
    QVERIFY(positionIs(status.machinePosition, 0, 0, 0));
}

void DialectTest::parseStatusAxes_data()
{
    QTest::addColumn<QByteArray>("line");
    QTest::newRow("3 axes") << QByteArray("<Idle|MPos:1.000,2.000,3.000|WCO:0.100,0.200,0.300>");
    QTest::newRow("4 axes")
            << QByteArray("<Idle|MPos:1.000,2.000,3.000,4.000|WCO:0.100,0.200,0.300,0.400>");
    QTest::newRow("5 axes") << QByteArray(
            "<Idle|MPos:1.000,2.000,3.000,4.000,5.000|WCO:0.100,0.200,0.300,0.400,0.500>");
    QTest::newRow("6 axes") << QByteArray("<Idle|MPos:1.000,2.000,3.000,4.000,5.000,6.000"
                                          "|WCO:0.100,0.200,0.300,0.400,0.500,0.600>");
}

void DialectTest::parseStatusAxes()
{
    QFETCH(QByteArray, line);
    // Three or more values whatever the identity; XYZ kept, the rest dropped.
    const auto status = GrblParsers::parseStatus(line, localDialect());
    QCOMPARE(status.state, MachineState::Idle);
    QVERIFY(positionIs(status.machinePosition, 1, 2, 3));
    QVERIFY(positionIs(status.workOffset, 0.1, 0.2, 0.3));
}

void DialectTest::parseStatusAccessories()
{
    // GRBL 1.1 letters S (CW), C (CCW), F (flood), M (mist); grblHAL adds T (tool change).
    const auto on = GrblParsers::parseStatus("<Run|MPos:0.000,0.000,0.000|FS:500,8000|A:SFM>",
                                             localDialect());
    QCOMPARE(on.state, MachineState::Run);
    QVERIFY(on.accessories);
    QVERIFY(on.accessories->spindleCw);
    QVERIFY(!on.accessories->spindleCcw);
    QVERIFY(on.accessories->flood);
    QVERIFY(on.accessories->mist);
    QVERIFY(!on.accessories->toolChangePending);

    const auto tool = GrblParsers::parseStatus("<Tool|MPos:0.000,0.000,0.000|A:CT>",
                                               localDialect());
    QCOMPARE(tool.state, MachineState::Hold);
    QVERIFY(tool.accessories);
    QVERIFY(!tool.accessories->spindleCw);
    QVERIFY(tool.accessories->spindleCcw);
    QVERIFY(!tool.accessories->flood);
    QVERIFY(!tool.accessories->mist);
    QVERIFY(tool.accessories->toolChangePending);

    // No A: field: nullopt, meaning the outputs are unknown, not "all off".
    const auto unknown = GrblParsers::parseStatus("<Idle|MPos:0.000,0.000,0.000|FS:0,0>",
                                                  localDialect());
    QCOMPARE(unknown.state, MachineState::Idle);
    QVERIFY(!unknown.accessories);
}

void DialectTest::parseEmptyAccessories()
{
    // An A: field without letters is present: every output reported off.
    const auto status = GrblParsers::parseStatus("<Idle|MPos:0,0,0|A:>", localDialect());
    QCOMPARE(status.state, MachineState::Idle);
    QVERIFY(status.accessories);
    QVERIFY(!status.accessories->spindleCw);
    QVERIFY(!status.accessories->spindleCcw);
    QVERIFY(!status.accessories->flood);
    QVERIFY(!status.accessories->mist);
    QVERIFY(!status.accessories->toolChangePending);
    QVERIFY(status.accessories->outputs() == OutputState{});
}

void DialectTest::parseAccessoriesLetters_data()
{
    QTest::addColumn<QByteArray>("letters");
    QTest::addColumn<bool>("spindleCw");
    QTest::addColumn<bool>("spindleCcw");
    QTest::addColumn<bool>("flood");
    QTest::addColumn<bool>("mist");
    QTest::addColumn<bool>("toolChange");
    QTest::newRow("SFMT") << QByteArray("SFMT") << true << false << true << true << true;
    QTest::newRow("C") << QByteArray("C") << false << true << false << false << false;
    QTest::newRow("empty") << QByteArray("") << false << false << false << false << false;
    // grblHAL's E (encoder error) is no output.
    QTest::newRow("E") << QByteArray("E") << false << false << false << false << false;
}

void DialectTest::parseAccessoriesLetters()
{
    QFETCH(QByteArray, letters);
    QFETCH(bool, spindleCw);
    QFETCH(bool, spindleCcw);
    QFETCH(bool, flood);
    QFETCH(bool, mist);
    QFETCH(bool, toolChange);
    const auto accessories = GrblParsers::parseAccessories(letters);
    QCOMPARE(accessories.spindleCw, spindleCw);
    QCOMPARE(accessories.spindleCcw, spindleCcw);
    QCOMPARE(accessories.flood, flood);
    QCOMPARE(accessories.mist, mist);
    QCOMPARE(accessories.toolChangePending, toolChange);
    // Either spindle direction is the spindle output; T is no output.
    const auto outputs = accessories.outputs();
    QCOMPARE(outputs.spindle, spindleCw || spindleCcw);
    QCOMPARE(outputs.flood, flood);
    QCOMPARE(outputs.mist, mist);
}

void DialectTest::modalOutputs_data()
{
    QTest::addColumn<int>("spindleState");
    QTest::addColumn<int>("coolantState");
    QTest::addColumn<bool>("spindle");
    QTest::addColumn<bool>("flood");
    QTest::addColumn<bool>("mist");
    QTest::newRow("M3 M9") << ModalState::SpindleOnCw << ModalState::CoolantOff << true << false
                           << false;
    QTest::newRow("M4 M9") << ModalState::SpindleOnCcw << ModalState::CoolantOff << true << false
                           << false;
    QTest::newRow("M5 M9") << ModalState::SpindleStop << ModalState::CoolantOff << false << false
                           << false;
    QTest::newRow("M5 M7") << ModalState::SpindleStop << ModalState::CoolantMist << false << false
                           << true;
    QTest::newRow("M5 M8") << ModalState::SpindleStop << ModalState::CoolantFlood << false << true
                           << false;
    QTest::newRow("M5 M7 M8") << ModalState::SpindleStop << ModalState::CoolantMistAndFlood
                              << false << true << true;
}

void DialectTest::modalOutputs()
{
    QFETCH(int, spindleState);
    QFETCH(int, coolantState);
    QFETCH(bool, spindle);
    QFETCH(bool, flood);
    QFETCH(bool, mist);
    ModalState modal;
    modal.spindleState = spindleState;
    modal.coolantState = coolantState;
    const auto outputs = modal.outputs();
    QCOMPARE(outputs.spindle, spindle);
    QCOMPARE(outputs.flood, flood);
    QCOMPARE(outputs.mist, mist);
}

void DialectTest::parseStatusUnknownState()
{
    const auto unknown = GrblParsers::parseStatus("<Bogus|MPos:0.000,0.000,0.000>",
                                                  localDialect());
    QCOMPARE(unknown.state, MachineState::Invalid);
    const auto notStatus = GrblParsers::parseStatus("ok", localDialect());
    QCOMPARE(notStatus.state, MachineState::Invalid);
    const auto truncated = GrblParsers::parseStatus("<Idle|MPos:0.0", localDialect());
    QCOMPARE(truncated.state, MachineState::Invalid);
}

void DialectTest::parseStatusMalformedPosition()
{
    // A malformed optional field is skipped; the state still counts (GrblStatus today).
    const auto status = GrblParsers::parseStatus("<Idle|MPos:1.000,2.000|FS:10,0>",
                                                 localDialect());
    QCOMPARE(status.state, MachineState::Idle);
    QVERIFY(!status.machinePosition);
    QVERIFY(status.feed);
    QCOMPARE(*status.feed, 10.0);

    const auto nan = GrblParsers::parseStatus("<Idle|WPos:1.000,nan,3.000|FS:0,0>",
                                              localDialect());
    QCOMPARE(nan.state, MachineState::Idle);
    QVERIFY(!nan.workPosition);
}

void DialectTest::parseStatusGrblHalFieldsSilent()
{
    // Fields the dialect ignores are parsed silently.
    QTest::failOnWarning(QRegularExpression(".*"));
    const auto status = GrblParsers::parseStatus(
            "<Idle|MPos:1.000,2.000,3.000,4.000|Bf:35,1023|Ln:12|FS:0,0|Pn:P"
            "|WCO:0.000,0.000,-1.000,0.000|Ov:100,100,100|A:T|MPG:0|H:1,7|D:0|Sc:|TLR:0"
            "|FW:grblHAL|T:3|AR>",
            localDialect());
    QCOMPARE(status.state, MachineState::Idle);
    QVERIFY(positionIs(status.machinePosition, 1, 2, 3));
    QVERIFY(positionIs(status.workOffset, 0, 0, -1));
    QVERIFY(status.accessories);
    QVERIFY(status.accessories->toolChangePending);
}

void DialectTest::parseModalState()
{
    const auto state = GrblParsers::parseModalState(
            "[GC:G0 G54 G17 G21 G90 G94 M5 M9 T0 F0 S0]", localDialect());
    QVERIFY(state);
    QVERIFY(state->valid);
    QCOMPARE(state->motionMode, int(GrblGCodeState::RapidPositioning));
    QCOMPARE(state->coordinateSystem, 54);
    QCOMPARE(state->planeSelect, int(GrblGCodeState::XYPlane));
    QCOMPARE(state->unitsMode, int(GrblGCodeState::Millimeters));
    QCOMPARE(state->distanceMode, int(GrblGCodeState::AbsoluteProgramming));
    QCOMPARE(state->feedRateMode, int(GrblGCodeState::PerMinute));
    QCOMPARE(state->programMode, int(GrblGCodeState::ProgramRunning));
    QCOMPARE(state->spindleState, int(GrblGCodeState::SpindleStop));
    QCOMPARE(state->coolantState, int(GrblGCodeState::CoolantOff));
    QCOMPARE(state->toolNumber, 0);
    QCOMPARE(state->feedRate, 0.0);
    QCOMPARE(state->spindleSpeed, 0.0);

    const auto busy = GrblParsers::parseModalState(
            "[GC:G38.2 G55 G18 G20 G91 G93 M1 M4 M7 M8 T2 F125.5 S12000]\r\n", localDialect());
    QVERIFY(busy);
    QVERIFY(busy->valid);
    QCOMPARE(busy->motionMode, int(GrblGCodeState::ProbeToward));
    QCOMPARE(busy->coordinateSystem, 55);
    QCOMPARE(busy->planeSelect, int(GrblGCodeState::ZXPlane));
    QCOMPARE(busy->unitsMode, int(GrblGCodeState::Inches));
    QCOMPARE(busy->distanceMode, int(GrblGCodeState::IncrementalProgramming));
    QCOMPARE(busy->feedRateMode, int(GrblGCodeState::InverseTime));
    QCOMPARE(busy->programMode, int(GrblGCodeState::OptionalStop));
    QCOMPARE(busy->spindleState, int(GrblGCodeState::SpindleOnCCW));
    QCOMPARE(busy->coolantState, int(GrblGCodeState::CoolantMistAndFlood));
    QCOMPARE(busy->toolNumber, 2);
    QCOMPARE(busy->feedRate, 125.5);
    QCOMPARE(busy->spindleSpeed, 12000.0);
}

void DialectTest::parseModalStateWcs_data()
{
    QTest::addColumn<QByteArray>("word");
    QTest::addColumn<int>("system");
    QTest::newRow("G54") << QByteArray("G54") << 54;
    QTest::newRow("G57") << QByteArray("G57") << 57;
    QTest::newRow("G59") << QByteArray("G59") << 59;
    QTest::newRow("G59.1") << QByteArray("G59.1") << 591;
    QTest::newRow("G59.2") << QByteArray("G59.2") << 592;
    QTest::newRow("G59.3") << QByteArray("G59.3") << 593;
}

void DialectTest::parseModalStateWcs()
{
    QFETCH(QByteArray, word);
    QFETCH(int, system);
    QTest::failOnWarning(QRegularExpression(".*"));
    const auto state = GrblParsers::parseModalState(
            "[GC:G1 " + word + " G17 G21 G90 G94 M3 M9 T0 F500 S1000]", localDialect());
    QVERIFY(state);
    QVERIFY(state->valid);
    QCOMPARE(state->coordinateSystem, system);
    QCOMPARE(state->motionMode, int(GrblGCodeState::LinearInterpolation));
    QCOMPARE(state->spindleState, int(GrblGCodeState::SpindleOnCW));
}

void DialectTest::parseModalStateGrblHalWordsSilent()
{
    // grblHAL's extra words (research.md), ignored by the dialect, parse silently.
    QTest::failOnWarning(QRegularExpression(".*"));
    const auto state = GrblParsers::parseModalState(
            "[GC:G2 G59.1 G17 G21 G90 G94 G40 G49 G98 G51:XYZ G92 M5 M8 T1 F300. S0.]",
            localDialect());
    QVERIFY(state);
    QVERIFY(state->valid);
    QCOMPARE(state->motionMode, int(GrblGCodeState::CircularInterpolationCW));
    QCOMPARE(state->coordinateSystem, 591);
    QCOMPARE(state->coolantState, int(GrblGCodeState::CoolantFlood));
    QCOMPARE(state->toolNumber, 1);
    QCOMPARE(state->feedRate, 300.0);
}

void DialectTest::parseModalStateMalformed_data()
{
    QTest::addColumn<QByteArray>("line");
    QTest::newRow("empty") << QByteArray();
    QTest::newRow("not a report") << QByteArray("[G54:0.000,0.000,0.000]");
    QTest::newRow("no words") << QByteArray("[GC:]");
    QTest::newRow("cut short") << QByteArray("[GC:G0 G54 G17 G21 G90 G94 M5 M9 T0 F0 S");
}

void DialectTest::parseModalStateMalformed()
{
    QFETCH(QByteArray, line);
    QVERIFY(!GrblParsers::parseModalState(line, localDialect()));
}

void DialectTest::parseSetting_data()
{
    QTest::addColumn<QByteArray>("line");
    QTest::addColumn<int>("id");
    QTest::addColumn<QString>("value");
    QTest::newRow("$0") << QByteArray("$0=10") << 0 << QStringLiteral("10");
    QTest::newRow("$100") << QByteArray("$100=80.000") << 100 << QStringLiteral("80.000");
    QTest::newRow("$22 bitfield") << QByteArray("$22=5") << 22 << QStringLiteral("5");
    QTest::newRow("CR LF") << QByteArray("$132=50.000\r\n") << 132 << QStringLiteral("50.000");
    QTest::newRow("grblHAL string") << QByteArray("$300=grblHAL") << 300
                                    << QStringLiteral("grblHAL");
}

void DialectTest::parseSetting()
{
    QFETCH(QByteArray, line);
    QFETCH(int, id);
    QFETCH(QString, value);
    const auto setting = GrblParsers::parseSetting(line);
    QVERIFY(setting);
    QCOMPARE(setting->id, id);
    QCOMPARE(setting->value, value);
}

void DialectTest::parseSettingRejects_data()
{
    QTest::addColumn<QByteArray>("line");
    QTest::newRow("empty") << QByteArray();
    QTest::newRow("ok") << QByteArray("ok");
    QTest::newRow("startup line") << QByteArray("$N0=G21");
    QTest::newRow("no id") << QByteArray("$=5");
    QTest::newRow("letters") << QByteArray("$abc=1");
    QTest::newRow("no value") << QByteArray("$100");
    QTest::newRow("help") << QByteArray("$$");
    QTest::newRow("modal state") << QByteArray("[GC:G0 G54 G17 G21 G90 G94 M5 M9 T0 F0 S0]");
}

void DialectTest::parseSettingRejects()
{
    QFETCH(QByteArray, line);
    QVERIFY(!GrblParsers::parseSetting(line));
}

void DialectTest::parseBuildInfoGrbl()
{
    const auto lines = transcript("grbl11-buildinfo.txt");
    QCOMPARE(lines.size(), 2);
    const auto info = GrblParsers::parseBuildInfo(lines);
    QCOMPARE(info.version, QStringLiteral("1.1h"));
    QCOMPARE(info.build, QStringLiteral("20190825"));
    QCOMPARE(info.info, QStringLiteral("Shop mill"));
    // [OPT:] letters, one entry each; the block and buffer sizes are not options.
    QVERIFY(info.options.contains(QStringLiteral("V")));
    QVERIFY(info.options.contains(QStringLiteral("L")));
    QVERIFY(!info.options.contains(QStringLiteral("15")));
    QVERIFY(info.firmware.isEmpty());
    QVERIFY(info.axes.isEmpty());
}

void DialectTest::parseBuildInfoGrblHal()
{
    const auto lines = transcript("buildinfo.txt");
    QCOMPARE(lines.size(), 9);
    const auto info = GrblParsers::parseBuildInfo(lines);
    QCOMPARE(info.version, QStringLiteral("1.1f"));
    QCOMPARE(info.build, QStringLiteral("20240402"));
    QVERIFY(info.info.isEmpty());
    QVERIFY(info.options.contains(QStringLiteral("V")));
    QVERIFY(info.options.contains(QStringLiteral("S")));
    QVERIFY(info.options.contains(QStringLiteral("ENUMS")));
    QVERIFY(info.options.contains(QStringLiteral("RT+")));
    QVERIFY(info.options.contains(QStringLiteral("TC")));
    QCOMPARE(info.firmware, QStringLiteral("grblHAL"));
    QCOMPARE(info.axes, QStringLiteral("XYZA"));
}

void DialectTest::parseBuildInfoCompat()
{
    // grblHAL at compatibility level >= 1: no [NEWOPT:], [AXS:] or [FIRMWARE:].
    const auto lines = transcript("buildinfo-compat.txt");
    QCOMPARE(lines.size(), 2);
    const auto info = GrblParsers::parseBuildInfo(lines);
    QCOMPARE(info.version, QStringLiteral("1.1f"));
    QCOMPARE(info.build, QStringLiteral("20240402"));
    QVERIFY(info.options.contains(QStringLiteral("N")));
    QVERIFY(!info.options.contains(QStringLiteral("ENUMS")));
    QVERIFY(info.firmware.isEmpty());
    QVERIFY(info.axes.isEmpty());
}

void DialectTest::parseSettingDescriptionFixture()
{
    const auto lines = transcript("es.txt");
    QCOMPARE(lines.size(), 17);
    QHash<int, SettingDescriptor> settings;
    for (const auto &line : lines) {
        const auto descriptor = GrblParsers::parseSettingDescription(line);
        QVERIFY2(descriptor, line.constData());
        QVERIFY2(!descriptor->translated, line.constData());
        settings.insert(descriptor->id, *descriptor);
    }
    QCOMPARE(settings.size(), 17);

    const auto pulse = settings.value(0);
    QCOMPARE(pulse.group, 4);
    QCOMPARE(pulse.name, QStringLiteral("Step pulse time"));
    QCOMPARE(pulse.unit, QStringLiteral("microseconds"));
    QCOMPARE(pulse.type, SettingDescriptor::Type::Decimal);
    QCOMPARE(pulse.decimals, 1);
    QVERIFY(pulse.minimum);
    QCOMPARE(*pulse.minimum, 2.0);
    QVERIFY(!pulse.maximum);
    QVERIFY(pulse.rebootRequired);

    const auto idle = settings.value(1);
    QCOMPARE(idle.type, SettingDescriptor::Type::Integer);
    QCOMPARE(idle.decimals, 0);
    QVERIFY(!idle.minimum);
    QVERIFY(idle.maximum);
    QCOMPARE(*idle.maximum, 65535.0);
    QVERIFY(!idle.rebootRequired);

    QCOMPARE(settings.value(2).type, SettingDescriptor::Type::AxisMask);
    QCOMPARE(settings.value(2).unit, QStringLiteral("axes"));
    QCOMPARE(settings.value(13).type, SettingDescriptor::Type::Bool);
    QVERIFY(settings.value(13).unit.isEmpty());

    const auto report = settings.value(10);
    QCOMPARE(report.type, SettingDescriptor::Type::Bitfield);
    QCOMPARE(report.options.size(), 12);
    QCOMPARE(report.options.at(0), QStringLiteral("Position in machine coordinate"));
    QCOMPARE(report.options.at(3), QStringLiteral("Feed & speed"));

    const auto homing = settings.value(22);
    QCOMPARE(homing.group, 19);
    QCOMPARE(homing.type, SettingDescriptor::Type::Bitfield);
    QCOMPARE(homing.options.size(), 8);
    QCOMPARE(homing.options.first(), QStringLiteral("Enable"));

    const auto mode = settings.value(32);
    QCOMPARE(mode.type, SettingDescriptor::Type::RadioButtons);
    QCOMPARE(mode.options,
             (QStringList{ QStringLiteral("Normal"), QStringLiteral("Laser mode"),
                           QStringLiteral("Lathe mode") }));
    QVERIFY(mode.rebootRequired);

    const auto resolution = settings.value(100);
    QCOMPARE(resolution.group, 44);
    QCOMPARE(resolution.unit, QStringLiteral("step/mm"));
    QCOMPARE(resolution.type, SettingDescriptor::Type::Decimal);
    QCOMPARE(resolution.decimals, 3);
    QCOMPARE(settings.value(103).unit, QStringLiteral("step/deg"));

    const auto host = settings.value(300);
    QCOMPARE(host.type, SettingDescriptor::Type::String);
    QCOMPARE(host.maximumLength, 64);
    QVERIFY(host.rebootRequired);
    QCOMPARE(settings.value(301).type, SettingDescriptor::Type::Password);
    QCOMPARE(settings.value(301).maximumLength, 32);
    QCOMPARE(settings.value(302).type, SettingDescriptor::Type::IPv4);

    const auto tolerance = settings.value(340);
    QCOMPARE(tolerance.decimals, 1);
    QVERIFY(tolerance.minimum);
    QCOMPARE(*tolerance.minimum, 0.0);
    QVERIFY(tolerance.maximum);
    QCOMPARE(*tolerance.maximum, 100.0);
    QVERIFY(!tolerance.rebootRequired);
}

void DialectTest::parseSettingDescriptionTypes()
{
    // Data types 0-9 (research.md) in the order of SettingDescriptor::Type.
    using Type = SettingDescriptor::Type;
    const QList<Type> types = { Type::Bool,     Type::Bitfield,     Type::ExclusiveBitfield,
                                Type::RadioButtons, Type::AxisMask, Type::Integer,
                                Type::Decimal,  Type::String,       Type::Password,
                                Type::IPv4 };
    for (int type = 0; type < types.size(); ++type) {
        const QByteArray line = "[SETTING:900|1|Setting||" + QByteArray::number(type) + "|||]";
        const auto descriptor = GrblParsers::parseSettingDescription(line);
        QVERIFY2(descriptor, line.constData());
        QCOMPARE(descriptor->id, 900);
        QCOMPARE(descriptor->type, types.at(type));
    }
    const auto exclusive =
            GrblParsers::parseSettingDescription("[SETTING:901|1|Choice||2|One,Two,Three|||]");
    QVERIFY(exclusive);
    QCOMPARE(exclusive->type, Type::ExclusiveBitfield);
    QCOMPARE(exclusive->options.size(), 3);
}

void DialectTest::parseSettingDescriptionMissingFields()
{
    // The trailing fields (format, min, max, reboot, null allowed) are optional.
    const auto inches = GrblParsers::parseSettingDescription("[SETTING:13|1|Report in inches||0]");
    QVERIFY(inches);
    QCOMPARE(inches->id, 13);
    QCOMPARE(inches->group, 1);
    QCOMPARE(inches->name, QStringLiteral("Report in inches"));
    QCOMPARE(inches->type, SettingDescriptor::Type::Bool);
    QVERIFY(inches->options.isEmpty());
    QVERIFY(!inches->minimum);
    QVERIFY(!inches->maximum);
    QVERIFY(!inches->rebootRequired);

    const auto resolution = GrblParsers::parseSettingDescription(
            "[SETTING:100|44|X-axis travel resolution|step/mm|6|#####0.000]");
    QVERIFY(resolution);
    QCOMPARE(resolution->type, SettingDescriptor::Type::Decimal);
    QCOMPARE(resolution->decimals, 3);
    QVERIFY(!resolution->minimum);
    QVERIFY(!resolution->maximum);
    QVERIFY(!resolution->rebootRequired);
}

void DialectTest::parseSettingDescriptionMalformed_data()
{
    QTest::addColumn<QByteArray>("line");
    QTest::newRow("empty") << QByteArray();
    QTest::newRow("ok") << QByteArray("ok");
    QTest::newRow("no fields") << QByteArray("[SETTING:]");
    QTest::newRow("bad id") << QByteArray("[SETTING:abc|1|Name||0|||]");
    QTest::newRow("bad group") << QByteArray("[SETTING:13|x|Name||0|||]");
    QTest::newRow("cut short") << QByteArray("[SETTING:13|1|Report in inches||0||");
    QTest::newRow("group line") << QByteArray("[SETTINGGROUP:1|0|General]");
}

void DialectTest::parseSettingDescriptionMalformed()
{
    QFETCH(QByteArray, line);
    QVERIFY(!GrblParsers::parseSettingDescription(line));
}

void DialectTest::parseSettingDescriptionBadLimits()
{
    // The design does not say whether a bad number drops the line or only the field; either
    // way it never becomes a limit or a type it does not name.
    const auto limits =
            GrblParsers::parseSettingDescription("[SETTING:340|1|Tolerance|%|6|##0.0|abc|1e]");
    if (limits) {
        QVERIFY(!limits->minimum);
        QVERIFY(!limits->maximum);
    }
    const auto type = GrblParsers::parseSettingDescription("[SETTING:341|1|Odd||zz|||]");
    if (type)
        QCOMPARE(type->type, SettingDescriptor::Type::String);
    const auto range = GrblParsers::parseSettingDescription("[SETTING:342|1|Odd||42|||]");
    if (range)
        QCOMPARE(range->type, SettingDescriptor::Type::String);
    // A well-formed line next to them still parses.
    QVERIFY(GrblParsers::parseSettingDescription("[SETTING:13|1|Report in inches||0|||]"));
}

void DialectTest::parseSettingGroupFixture()
{
    const auto lines = transcript("eg.txt");
    QCOMPARE(lines.size(), 10);
    QHash<int, SettingGroup> groups;
    for (const auto &line : lines) {
        const auto group = GrblParsers::parseSettingGroup(line);
        QVERIFY2(group, line.constData());
        groups.insert(group->id, *group);
    }
    QCOMPARE(groups.size(), 10);
    QCOMPARE(groups.value(0).name, QStringLiteral("Root"));
    QCOMPARE(groups.value(0).parent, 0);
    QCOMPARE(groups.value(19).name, QStringLiteral("Homing"));
    QCOMPARE(groups.value(44).parent, 43);
    QCOMPARE(groups.value(44).name, QStringLiteral("X-axis"));
}

void DialectTest::parseSettingGroupMalformed_data()
{
    QTest::addColumn<QByteArray>("line");
    QTest::newRow("empty") << QByteArray();
    QTest::newRow("bad id") << QByteArray("[SETTINGGROUP:x|0|General]");
    QTest::newRow("bad parent") << QByteArray("[SETTINGGROUP:1|y|General]");
    QTest::newRow("cut short") << QByteArray("[SETTINGGROUP:1|0|General");
    QTest::newRow("setting line") << QByteArray("[SETTING:1|0|General]");
}

void DialectTest::parseSettingGroupMalformed()
{
    QFETCH(QByteArray, line);
    QVERIFY(!GrblParsers::parseSettingGroup(line));
}

void DialectTest::parseCodeDescriptionFixture()
{
    const auto alarms = transcript("ea.txt");
    QCOMPARE(alarms.size(), 18);
    for (int i = 0; i < alarms.size(); ++i) {
        const auto alarm = GrblParsers::parseCodeDescription(alarms.at(i), 'A');
        QVERIFY2(alarm, alarms.at(i).constData());
        QCOMPARE(alarm->first, i + 1);
        QVERIFY(!alarm->second.message.isEmpty());
        QVERIFY(!alarm->second.details.isEmpty());
        // The kind must match the line.
        QVERIFY(!GrblParsers::parseCodeDescription(alarms.at(i), 'E'));
    }
    const auto homing = GrblParsers::parseCodeDescription(alarms.at(10), 'A');
    QVERIFY(homing);
    QCOMPARE(homing->first, 11);
    QCOMPARE(homing->second.message, QStringLiteral("Homing required"));
    QCOMPARE(homing->second.details,
             QStringLiteral("Homing required. Execute homing command ($H) to continue."));

    const auto errors = transcript("ee.txt");
    QCOMPARE(errors.size(), 12);
    for (const auto &line : errors) {
        QVERIFY2(GrblParsers::parseCodeDescription(line, 'E'), line.constData());
        QVERIFY(!GrblParsers::parseCodeDescription(line, 'A'));
    }
    const auto first = GrblParsers::parseCodeDescription(errors.first(), 'E');
    QVERIFY(first);
    QCOMPARE(first->first, 1);
    QCOMPARE(first->second.message, QStringLiteral("Expected command letter"));
    QCOMPARE(first->second.details,
             QStringLiteral("G-code words consist of a letter and a value. "
                            "Letter was not found."));
    const auto setting = GrblParsers::parseCodeDescription(errors.last(), 'E');
    QVERIFY(setting);
    QCOMPARE(setting->first, 53);
}

void DialectTest::parseCodeDescriptionMissingFields()
{
    const auto bare = GrblParsers::parseCodeDescription("[ALARMCODE:10|EStop]", 'A');
    QVERIFY(bare);
    QCOMPARE(bare->first, 10);
    QCOMPARE(bare->second.message, QStringLiteral("EStop"));
    QVERIFY(bare->second.details.isEmpty());

    const auto empty = GrblParsers::parseCodeDescription("[ERRORCODE:20|Unsupported command|]",
                                                         'E');
    QVERIFY(empty);
    QCOMPARE(empty->first, 20);
    QCOMPARE(empty->second.message, QStringLiteral("Unsupported command"));
    QVERIFY(empty->second.details.isEmpty());
}

void DialectTest::parseCodeDescriptionMalformed_data()
{
    QTest::addColumn<QByteArray>("line");
    QTest::addColumn<char>("kind");
    QTest::newRow("empty") << QByteArray() << 'A';
    QTest::newRow("ok") << QByteArray("ok") << 'E';
    QTest::newRow("bad code") << QByteArray("[ALARMCODE:x|Hard limit|Details]") << 'A';
    QTest::newRow("no code") << QByteArray("[ERRORCODE:|Message|Details]") << 'E';
    QTest::newRow("cut short") << QByteArray("[ALARMCODE:1|Hard limit|Details") << 'A';
    QTest::newRow("other report") << QByteArray("[SETTINGGROUP:1|0|General]") << 'A';
}

void DialectTest::parseCodeDescriptionMalformed()
{
    QFETCH(QByteArray, line);
    QFETCH(char, kind);
    QVERIFY(!GrblParsers::parseCodeDescription(line, kind));
}

void DialectTest::formatJog_data()
{
    using Kind = JogRequest::Kind;
    using Mode = JogRequest::Mode;
    QTest::addColumn<JogRequest>("request");
    QTest::addColumn<QByteArray>("line");
    // GrblJogController::jog(): spaced words, 3 decimals (tests/response/test_response.cpp).
    QTest::newRow("button X-")
            << jogRequest(Kind::Interactive, Mode::Incremental, -10, std::nullopt, std::nullopt,
                          500)
            << QByteArray("$J=G21G91 X-10.000 F500.000");
    QTest::newRow("button X+")
            << jogRequest(Kind::Interactive, Mode::Incremental, 10, std::nullopt, std::nullopt,
                          500)
            << QByteArray("$J=G21G91 X10.000 F500.000");
    QTest::newRow("button Z-")
            << jogRequest(Kind::Interactive, Mode::Incremental, std::nullopt, std::nullopt, -28,
                          500)
            << QByteArray("$J=G21G91 Z-28.000 F500.000");
    QTest::newRow("button Z room")
            << jogRequest(Kind::Interactive, Mode::Incremental, std::nullopt, std::nullopt,
                          -27.883, 500)
            << QByteArray("$J=G21G91 Z-27.883 F500.000");
    QTest::newRow("button Z room 2")
            << jogRequest(Kind::Interactive, Mode::Incremental, std::nullopt, std::nullopt,
                          -27.745, 500)
            << QByteArray("$J=G21G91 Z-27.745 F500.000");
    // The default feed (grbljogcontroller.cpp DefaultFeedRate) and the design's example.
    QTest::newRow("default feed")
            << jogRequest(Kind::Interactive, Mode::Incremental, -10, std::nullopt, std::nullopt,
                          250)
            << QByteArray("$J=G21G91 X-10.000 F250.000");
    // Diagonal: X, then Y, then Z, as GrblJogController::jog() appends them.
    QTest::newRow("diagonal")
            << jogRequest(Kind::Interactive, Mode::Incremental, 1.5, -2.25, 3, 250)
            << QByteArray("$J=G21G91 X1.500 Y-2.250 Z3.000 F250.000");
    // GrblJogController::jogImpl(x, y, z): machine coordinates, every axis.
    QTest::newRow("button to position")
            << jogRequest(Kind::Interactive, Mode::MachineAbsolute, -1, -2, -3, 250)
            << QByteArray("$J=G21G53 X-1.000 Y-2.000 Z-3.000 F250.000");
    // planPositionTravel(): Numeric::format(), no spaces (tests/positions/test_positions.cpp,
    // tests/transport/test_probing_integration.cpp).
    QTest::newRow("travel raise")
            << jogRequest(Kind::Travel, Mode::MachineAbsolute, std::nullopt, std::nullopt, -1, 500)
            << QByteArray("$J=G21G53Z-1.000000F500.000000");
    QTest::newRow("travel raise slow")
            << jogRequest(Kind::Travel, Mode::MachineAbsolute, std::nullopt, std::nullopt, -1, 300)
            << QByteArray("$J=G21G53Z-1.000000F300.000000");
    QTest::newRow("travel move")
            << jogRequest(Kind::Travel, Mode::MachineAbsolute, -10, -20, std::nullopt, 1000)
            << QByteArray("$J=G21G53X-10.000000Y-20.000000F1000.000000");
    QTest::newRow("travel move fast")
            << jogRequest(Kind::Travel, Mode::MachineAbsolute, -10, -20, std::nullopt, 2000)
            << QByteArray("$J=G21G53X-10.000000Y-20.000000F2000.000000");
}

void DialectTest::formatJog()
{
    QFETCH(JogRequest, request);
    QFETCH(QByteArray, line);
    QCOMPARE(GrblParsers::formatJog(request), line);
}

void DialectTest::wcsWord_data()
{
    QTest::addColumn<int>("system");
    QTest::addColumn<QByteArray>("word");
    QTest::newRow("54") << 54 << QByteArray("G54");
    QTest::newRow("55") << 55 << QByteArray("G55");
    QTest::newRow("56") << 56 << QByteArray("G56");
    QTest::newRow("57") << 57 << QByteArray("G57");
    QTest::newRow("58") << 58 << QByteArray("G58");
    QTest::newRow("59") << 59 << QByteArray("G59");
    QTest::newRow("591") << 591 << QByteArray("G59.1");
    QTest::newRow("592") << 592 << QByteArray("G59.2");
    QTest::newRow("593") << 593 << QByteArray("G59.3");
    QTest::newRow("53") << 53 << QByteArray();
    QTest::newRow("60") << 60 << QByteArray();
    QTest::newRow("590") << 590 << QByteArray();
    QTest::newRow("594") << 594 << QByteArray();
    QTest::newRow("0") << 0 << QByteArray();
    QTest::newRow("-54") << -54 << QByteArray();
}

void DialectTest::wcsWord()
{
    QFETCH(int, system);
    QFETCH(QByteArray, word);
    QCOMPARE(GrblParsers::wcsWord(system), word);
}

void DialectTest::wcsFromWord_data()
{
    QTest::addColumn<QByteArray>("word");
    QTest::addColumn<int>("system"); // -1: nullopt
    QTest::newRow("G54") << QByteArray("G54") << 54;
    QTest::newRow("G59") << QByteArray("G59") << 59;
    QTest::newRow("54") << QByteArray("54") << 54;
    QTest::newRow("G59.1") << QByteArray("G59.1") << 591;
    QTest::newRow("G59.3") << QByteArray("G59.3") << 593;
    QTest::newRow("59.2") << QByteArray("59.2") << 592;
    QTest::newRow("empty") << QByteArray() << -1;
    QTest::newRow("G") << QByteArray("G") << -1;
    QTest::newRow("G53") << QByteArray("G53") << -1;
    QTest::newRow("G60") << QByteArray("G60") << -1;
    QTest::newRow("G5") << QByteArray("G5") << -1;
    QTest::newRow("G540") << QByteArray("G540") << -1;
    QTest::newRow("G59.") << QByteArray("G59.") << -1;
    QTest::newRow("G59.0") << QByteArray("G59.0") << -1;
    QTest::newRow("G59.4") << QByteArray("G59.4") << -1;
    QTest::newRow("G591") << QByteArray("G591") << -1;
    QTest::newRow("G58.1") << QByteArray("G58.1") << -1;
    QTest::newRow("M54") << QByteArray("M54") << -1;
}

void DialectTest::wcsFromWord()
{
    QFETCH(QByteArray, word);
    QFETCH(int, system);
    const auto parsed = GrblParsers::wcsFromWord(word);
    if (system < 0) {
        QVERIFY(!parsed);
    } else {
        QVERIFY(parsed);
        QCOMPARE(*parsed, system);
    }
}

void DialectTest::wcsRoundTrip()
{
    const QList<int> systems = { 54, 55, 56, 57, 58, 59, 591, 592, 593 };
    for (const int system : systems) {
        const auto parsed = GrblParsers::wcsFromWord(GrblParsers::wcsWord(system));
        QVERIFY(parsed);
        QCOMPARE(*parsed, system);
    }
}

void DialectTest::jobLineRefusedMatchesGrbl()
{
    // Default rules (GRBL 1.1: 79 / 126) refuse exactly what grblJobLineRefused() does.
    const QList<QByteArray> lines = {
        "G1 X1 Y2",
        QByteArray(79, 'X'),
        QByteArray(80, 'X'),
        "G1 X1 (" + QByteArray(100, 'c') + ")", // A comment does not count.
        QByteArray(60, 'X') + QByteArray(64, ' ') + "Y", // Spaces count for the command size.
        QByteArray(60, 'X') + QByteArray(66, ' ') + "Y",
        QByteArray("G1 X1\0Y2", 8), // A NUL byte.
    };
    const JobRules rules;
    for (const auto &raw : lines) {
        const auto cleaned = grblLine(raw);
        QCOMPARE(GrblParsers::jobLineRefused(raw, cleaned, rules),
                 grblJobLineRefused(raw, cleaned));
    }
    QVERIFY(!GrblParsers::jobLineRefused("G1 X1", grblLine("G1 X1"), rules));
    QVERIFY(GrblParsers::jobLineRefused(QByteArray(80, 'X'), QByteArray(80, 'X'), rules));
}

void DialectTest::jobLineRefusedByRules()
{
    // grblHAL's rules (design D12): line limit = command limit = 126.
    JobRules rules;
    rules.dialectName = QStringLiteral("grblHAL");
    rules.lineLimit = 126;
    rules.commandLimit = 126;
    const QByteArray hundred(100, 'X');
    QVERIFY(!GrblParsers::jobLineRefused(hundred, hundred, rules));
    const QByteArray fits(125, 'X');
    QVERIFY(!GrblParsers::jobLineRefused(fits, fits, rules));
    const QByteArray tooLong(126, 'X'); // With its line end it exceeds the command limit.
    QVERIFY(GrblParsers::jobLineRefused(tooLong, tooLong, rules));
    QVERIFY(GrblParsers::jobLineRefused(QByteArray("G1\0X1", 5), "G1X1", rules));

    // A wider transport: the effective length decides.
    rules.lineLimit = 200;
    rules.commandLimit = 256;
    const QByteArray wide(200, 'X');
    QVERIFY(!GrblParsers::jobLineRefused(wide, wide, rules));
    const QByteArray wider(201, 'X');
    QVERIFY(GrblParsers::jobLineRefused(wider, wider, rules));
}

void DialectTest::axesStrictCount()
{
    Numeric::Position position{ 9, 9, 9 };
    QVERIFY(Numeric::axes("1.000,2.000,3.000", 3, position));
    QVERIFY(positionIs(position, 1, 2, 3));
    // Count 3 stays strict: a fourth value is refused, as Numeric::triplet() does.
    QVERIFY(!Numeric::axes("1.000,2.000,3.000,4.000", 3, position));
    QVERIFY(positionIs(position, 1, 2, 3));
}

void DialectTest::axesExtraValues()
{
    Numeric::Position position{ 9, 9, 9 };
    QVERIFY(Numeric::axes("1.000,2.000,3.000,4.000", 4, position));
    QVERIFY(positionIs(position, 1, 2, 3));
    QVERIFY(Numeric::axes("-1,-2,-3,4,5,6", 6, position));
    QVERIFY(positionIs(position, -1, -2, -3));
    // Exactly count values.
    QVERIFY(!Numeric::axes("7,8,9", 4, position));
    QVERIFY(!Numeric::axes("7,8,9,10,11", 4, position));
    QVERIFY(positionIs(position, -1, -2, -3));
}

void DialectTest::axesScale()
{
    Numeric::Position position{};
    QVERIFY(Numeric::axes("1,2,3", 3, position, 25.4));
    QVERIFY(positionIs(position, 25.4, 50.8, 76.2));
    QVERIFY(Numeric::axes("1,2,3,90", 4, position, 25.4));
    QVERIFY(positionIs(position, 25.4, 50.8, 76.2));
}

void DialectTest::axesRejects()
{
    Numeric::Position position{ 9, 9, 9 };
    QVERIFY(!Numeric::axes("1,2", 3, position));
    QVERIFY(!Numeric::axes("1,2", 2, position)); // Fewer than XYZ is never enough.
    QVERIFY(!Numeric::axes("1,x,3,4", 4, position));
    QVERIFY(!Numeric::axes("1,2,3,inf", 4, position));
    QVERIFY(!Numeric::axes("1,2,3,", 4, position));
    QVERIFY(!Numeric::axes("", 3, position));
    QVERIFY(positionIs(position, 9, 9, 9));
}

// --- GUI models and MachineSnapshot over parsed reports (plan I1) -----------------------

namespace {

Numeric::Position xyzOf(double x, double y, double z)
{
    return Numeric::Position{ x, y, z };
}

// What parseStatus() gives for
// "<Run|MPos:1.000,2.500,-3.000|FS:500,8000|WCO:0.500,0.000,-1.000>".
MachineStatus runStatus()
{
    MachineStatus status;
    status.state = MachineState::Run;
    status.stateName = "Run";
    status.machinePosition = xyzOf(1, 2.5, -3);
    status.workOffset = xyzOf(0.5, 0, -1);
    status.feed = 500;
    status.spindle = 8000;
    return status;
}

MachineStatus idleAt(std::optional<Numeric::Position> machine,
                     std::optional<Numeric::Position> work,
                     std::optional<Numeric::Position> offset)
{
    MachineStatus status;
    status.state = MachineState::Idle;
    status.stateName = "Idle";
    status.machinePosition = machine;
    status.workPosition = work;
    status.workOffset = offset;
    return status;
}

bool coordinatesAre(const GrblCoordinates &coordinates, double x, double y, double z)
{
    return near(coordinates.x(), x) && near(coordinates.y(), y) && near(coordinates.z(), z);
}

// What parseModalState() gives for "[GC:G1 G55 G18 G20 G91 G93 M1 M4 M8 T3 F120.5 S1000]".
ModalState modalState()
{
    ModalState state;
    state.valid = true;
    state.motionMode = GrblGCodeState::LinearInterpolation;
    state.coordinateSystem = 55;
    state.planeSelect = GrblGCodeState::ZXPlane;
    state.unitsMode = GrblGCodeState::Inches;
    state.distanceMode = GrblGCodeState::IncrementalProgramming;
    state.feedRateMode = GrblGCodeState::InverseTime;
    state.programMode = GrblGCodeState::OptionalStop;
    state.spindleState = GrblGCodeState::SpindleOnCCW;
    state.coolantState = GrblGCodeState::CoolantFlood;
    state.toolNumber = 3;
    state.feedRate = 120.5;
    state.spindleSpeed = 1000;
    return state;
}

// $13=0 and a modal report: what the [G..:] lines need first.
bool snapshotModes(MachineSnapshot &snapshot, const QByteArray &wcs = "G54")
{
    return snapshot.consume("$13=0")
            && snapshot.consume("[GC:G0 " + wcs + " G17 G21 G90 G94 M5 M9 T0 F0 S0]");
}

} // namespace

void DialectTest::parseApplyStatusMatchesParseRawData()
{
    GrblStatus parsed;
    parsed.parseRawData("<Run|MPos:1.000,2.500,-3.000|FS:500,8000|WCO:0.500,0.000,-1.000>");
    QVERIFY(parsed.isValid()); // Today's parser.
    GrblStatus applied;
    applied.apply(runStatus());
    QVERIFY(applied.isValid());
    QCOMPARE(applied.grblState(), parsed.grblState());
    QCOMPARE(applied.grblState(), GrblStatus::GrblState::Run);
    QCOMPARE(applied.mPos(), parsed.mPos());
    QCOMPARE(applied.wPos(), parsed.wPos());
    QVERIFY(coordinatesAre(applied.wPos(), 0.5, 2.5, -2));
    QCOMPARE(applied.mPosKnown(), parsed.mPosKnown());
    QCOMPARE(applied.wPosKnown(), parsed.wPosKnown());
    QCOMPARE(applied.feedSpeed(), parsed.feedSpeed());
    QCOMPARE(applied.feedSpeed(), 500.0);
}

void DialectTest::parseApplyStatusSignalsEveryReport()
{
    // GrblStateMachine runs its live transitions on isValidChanged(): every applied report
    // emits it, even an identical one with validity staying true (design §6 GUI models).
    GrblStatus status;
    QSignalSpy valid(&status, &GrblAbstractDataModel::isValidChanged);
    status.apply(runStatus());
    QCOMPARE(valid.size(), 1);
    QVERIFY(status.isValid());
    status.apply(runStatus());
    QCOMPARE(valid.size(), 2);
    QVERIFY(status.isValid());
    status.apply(idleAt(xyzOf(0, 0, 0), std::nullopt, std::nullopt));
    QCOMPARE(valid.size(), 3);
    QCOMPARE(status.grblState(), GrblStatus::GrblState::Idle);
}

void DialectTest::parseApplyStatusInvalidState()
{
    // An unknown state name (MachineStatus{state = Invalid}) invalidates, as parseRawData()
    // does today.
    GrblStatus status;
    status.apply(runStatus());
    QVERIFY(status.isValid());
    QSignalSpy valid(&status, &GrblAbstractDataModel::isValidChanged);
    MachineStatus unknown;
    unknown.stateName = "Bogus";
    unknown.machinePosition = xyzOf(1, 2, 3);
    status.apply(unknown);
    QVERIFY(!status.isValid());
    QCOMPARE(status.grblState(), GrblStatus::GrblState::Invalid);
    QCOMPARE(valid.size(), 1);
    QVERIFY(!status.mPosKnown());
    // The next valid report makes it valid again.
    status.apply(runStatus());
    QVERIFY(status.isValid());
    QCOMPARE(status.grblState(), GrblStatus::GrblState::Run);
}

void DialectTest::parseApplyStatusClear()
{
    GrblStatus status;
    status.apply(runStatus());
    QVERIFY(status.isValid());
    QSignalSpy valid(&status, &GrblAbstractDataModel::isValidChanged);
    // clear() emits only when the model was valid; the explicit flag decides, not the raw
    // text (apply() leaves it empty).
    status.clear();
    QCOMPARE(valid.size(), 1);
    QVERIFY(!status.isValid());
    QCOMPARE(status.grblState(), GrblStatus::GrblState::Invalid);
    QVERIFY(!status.mPosKnown());
    QVERIFY(!status.wPosKnown());
    status.clear();
    QCOMPARE(valid.size(), 1);
}

void DialectTest::parseApplyStatusWco()
{
    GrblStatus status;
    // No WCO yet: only the reported position is known.
    status.apply(idleAt(xyzOf(10, 20, 30), std::nullopt, std::nullopt));
    QVERIFY(status.isValid());
    QVERIFY(status.mPosKnown());
    QVERIFY(!status.wPosKnown());
    // With WCO the work position is derived.
    status.apply(idleAt(xyzOf(10, 20, 30), std::nullopt, xyzOf(1, 2, 3)));
    QVERIFY(status.wPosKnown());
    QVERIFY(coordinatesAre(status.wPos(), 9, 18, 27));
    // GRBL sends WCO only every 10-30 reports: the last one stays in use.
    status.apply(idleAt(xyzOf(11, 20, 30), std::nullopt, std::nullopt));
    QVERIFY(status.wPosKnown());
    QVERIFY(coordinatesAre(status.mPos(), 11, 20, 30));
    QVERIFY(coordinatesAre(status.wPos(), 10, 18, 27));
    // WPos reports: the machine position is derived.
    status.apply(idleAt(std::nullopt, xyzOf(0, 0, 0), std::nullopt));
    QVERIFY(status.mPosKnown());
    QVERIFY(coordinatesAre(status.wPos(), 0, 0, 0));
    QVERIFY(coordinatesAre(status.mPos(), 1, 2, 3));
    // clear() forgets the WCO.
    status.clear();
    status.apply(idleAt(xyzOf(5, 5, 5), std::nullopt, std::nullopt));
    QVERIFY(status.mPosKnown());
    QVERIFY(!status.wPosKnown());
}

void DialectTest::parseApplyGCodeStateMatchesParseRawData()
{
    GrblGCodeState parsed;
    parsed.parseRawData("[GC:G1 G55 G18 G20 G91 G93 M1 M4 M8 T3 F120.5 S1000]");
    QVERIFY(parsed.isValid()); // Today's parser.
    GrblGCodeState applied;
    applied.apply(modalState());
    QVERIFY(applied.isValid());
    QCOMPARE(applied.motionMode(), parsed.motionMode());
    QCOMPARE(applied.coordinateSystem(), parsed.coordinateSystem());
    QCOMPARE(applied.coordinateSystem(), 55);
    QCOMPARE(applied.planeSelect(), parsed.planeSelect());
    QCOMPARE(applied.unitsMode(), parsed.unitsMode());
    QCOMPARE(applied.distanceMode(), parsed.distanceMode());
    QCOMPARE(applied.feedRateMode(), parsed.feedRateMode());
    QCOMPARE(applied.programMode(), parsed.programMode());
    QCOMPARE(applied.spindleState(), parsed.spindleState());
    QCOMPARE(applied.coolantState(), parsed.coolantState());
    QCOMPARE(applied.toolNumber(), parsed.toolNumber());
    QCOMPARE(applied.feedRate(), parsed.feedRate());
    QCOMPARE(applied.spindleSpeed(), parsed.spindleSpeed());
}

void DialectTest::parseApplyGCodeStateSignalsEveryReport()
{
    GrblGCodeState state;
    QSignalSpy valid(&state, &GrblAbstractDataModel::isValidChanged);
    state.apply(modalState());
    QCOMPARE(valid.size(), 1);
    QVERIFY(state.isValid());
    state.apply(modalState());
    QCOMPARE(valid.size(), 2);
    QVERIFY(state.isValid());
    state.clear();
    QCOMPARE(valid.size(), 3);
    QVERIFY(!state.isValid());
    state.clear();
    QCOMPARE(valid.size(), 3);
}

void DialectTest::parseApplyGCodeStateG59_1()
{
    // G59.1-G59.3 are 591-593 (design §5.3), applied and through parseRawData().
    auto extended = modalState();
    extended.coordinateSystem = 591;
    GrblGCodeState applied;
    applied.apply(extended);
    QVERIFY(applied.isValid());
    QCOMPARE(applied.coordinateSystem(), 591);
    GrblGCodeState parsed;
    parsed.parseRawData("[GC:G0 G59.3 G17 G21 G90 G94 M5 M9 T0 F0 S0]");
    QVERIFY(parsed.isValid());
    QCOMPARE(parsed.coordinateSystem(), 593);
}

void DialectTest::parseSnapshotFourAxes()
{
    // A 4-axis grblHAL: [G54:], [G92:] and the report carry four values; XYZ are used.
    MachineSnapshot snapshot;
    snapshot.axisCount = 4;
    QVERIFY(snapshotModes(snapshot));
    QVERIFY(snapshot.consume("[G54:1.000,2.000,3.000,4.000]"));
    QVERIFY(snapshot.consume("[G92:0.000,0.000,0.500,0.000]"));
    QVERIFY(snapshot.consume("[TLO:0.000]"));
    QVERIFY(snapshot.consume("<Idle|MPos:11.000,12.000,13.500,14.000|FS:0,0>"));
    QVERIFY(snapshot.ready());
    QVERIFY(positionIs(snapshot.offset, 1, 2, 3.5));
    QVERIFY(positionIs(snapshot.position, 10, 10, 10));
}

void DialectTest::parseSnapshotFourAxesStrict()
{
    // Exactly axisCount values: GRBL (3) refuses four, a 4-axis machine refuses three.
    MachineSnapshot grbl;
    QCOMPARE(grbl.axisCount, 3);
    QVERIFY(snapshotModes(grbl));
    QVERIFY(!grbl.consume("[G54:1.000,2.000,3.000,4.000]"));
    QVERIFY(!grbl.ready());

    MachineSnapshot hal;
    hal.axisCount = 4;
    QVERIFY(snapshotModes(hal));
    QVERIFY(!hal.consume("[G54:1.000,2.000,3.000]"));
    QVERIFY(!hal.ready());
}

void DialectTest::parseSnapshotG59_1()
{
    // [GC:] selects G59.1: its [G59.1:] line is the offset, not [G59:] or [G54:].
    MachineSnapshot snapshot;
    QVERIFY(snapshotModes(snapshot, "G59.1"));
    QCOMPARE(snapshot.coordinateSystem, 591);
    QVERIFY(snapshot.consume("[G54:9.000,9.000,9.000]"));
    QVERIFY(snapshot.consume("[G59:8.000,8.000,8.000]"));
    QVERIFY(snapshot.consume("[G59.1:1.000,2.000,3.000]"));
    QVERIFY(snapshot.consume("[G92:0.000,0.000,0.000]"));
    QVERIFY(snapshot.consume("[TLO:0.000]"));
    QVERIFY(snapshot.consume("<Idle|MPos:1.000,2.000,3.000|FS:0,0>"));
    QVERIFY(snapshot.ready());
    QVERIFY(positionIs(snapshot.offset, 1, 2, 3));
    QVERIFY(positionIs(snapshot.position, 0, 0, 0));
}

void DialectTest::parseSnapshotTloList()
{
    // grblHAL reports [TLO:] per axis: Z is the third value.
    MachineSnapshot snapshot;
    QVERIFY(snapshotModes(snapshot));
    QVERIFY(snapshot.consume("[G54:0.000,0.000,0.000]"));
    QVERIFY(snapshot.consume("[G92:0.000,0.000,0.000]"));
    QVERIFY(snapshot.consume("[TLO:0.000,0.000,-1.500]"));
    QVERIFY(snapshot.consume("<Idle|MPos:0.000,0.000,-1.500|FS:0,0>"));
    QVERIFY(snapshot.ready());
    QVERIFY(near(snapshot.toolLengthOffset, -1.5));
    QVERIFY(positionIs(snapshot.offset, 0, 0, -1.5));
    QVERIFY(positionIs(snapshot.position, 0, 0, 0));
}

void DialectTest::parseSnapshotTloScalar()
{
    // GRBL 1.1's scalar [TLO:] keeps working.
    MachineSnapshot snapshot;
    QVERIFY(snapshotModes(snapshot));
    QVERIFY(snapshot.consume("[G54:0.000,0.000,0.000]"));
    QVERIFY(snapshot.consume("[G92:0.000,0.000,0.000]"));
    QVERIFY(snapshot.consume("[TLO:-1.500]"));
    QVERIFY(snapshot.consume("<Idle|MPos:0.000,0.000,-1.500|FS:0,0>"));
    QVERIFY(snapshot.ready());
    QVERIFY(near(snapshot.toolLengthOffset, -1.5));
    QVERIFY(positionIs(snapshot.offset, 0, 0, -1.5));
}

// --- GRBL 1.1 ---------------------------------------------------------------------------

void DialectTest::grblDialectLookup()
{
    QCOMPARE(grbl11Dialect().id(), QStringLiteral("grbl"));
    QCOMPARE(grbl11Dialect().displayName(), QStringLiteral("GRBL 1.1"));
    QCOMPARE(grblHalDialect().id(), QStringLiteral("grblhal"));
    QCOMPARE(grblHalDialect().displayName(), QStringLiteral("grblHAL"));
    QCOMPARE(grblDialect(QStringLiteral("grbl")), &grbl11Dialect());
    QCOMPARE(grblDialect(QStringLiteral("grblhal")), &grblHalDialect());
    QVERIFY(!grblDialect(QStringLiteral("auto")));
}

void DialectTest::grblDialectOwnsBanner()
{
    const auto &dialect = grbl11Dialect();
    QVERIFY(dialect.ownsBanner("Grbl 1.1h ['$' for help]"));
    // grblHAL at compatibility level >= 1 announces itself as GRBL.
    QVERIFY(dialect.ownsBanner("Grbl 1.1f ['$' for help]"));
    QVERIFY(!dialect.ownsBanner("GrblHAL 1.1f ['$' or '$HELP' for help]"));
    QVERIFY(!dialect.ownsBanner("[MSG:'$H'|'$X' to unlock]"));
    QVERIFY(!dialect.ownsBanner("ok"));
    QVERIFY(!dialect.ownsBanner(""));
}

void DialectTest::grblDialectOwnsBuildInfo()
{
    // Only grblHAL's [FIRMWARE:grblHAL] claims a build info.
    QVERIFY(!grbl11Dialect().ownsBuildInfo(transcript("buildinfo.txt")));
}

void DialectTest::grblDialectIdentity()
{
    const auto lines = transcript("grbl11-buildinfo.txt");
    QVERIFY(!lines.isEmpty());
    const auto identity = grbl11Dialect().identity(lines);
    QCOMPARE(identity.dialectId, QStringLiteral("grbl"));
    QCOMPARE(identity.detectedDialectId, QStringLiteral("grbl"));
    QCOMPARE(identity.firmware, QStringLiteral("Grbl"));
    QCOMPARE(identity.version, QStringLiteral("1.1h"));
    QCOMPARE(identity.build, QStringLiteral("20190825"));
    QVERIFY(identity.options.contains(QStringLiteral("V")));
    QCOMPARE(identity.axes, QStringLiteral("XYZ"));

    // Forced GRBL on a grblHAL: still this dialect. Which firmware the build info belongs to
    // is the backend's question (it asks every dialect's ownsBuildInfo()), so the detected id
    // is not this dialect's to give: tests/transport grblHalForcedGrblDetectsGrblHal.
    const auto forced = grbl11Dialect().identity(transcript("buildinfo.txt"));
    QCOMPARE(forced.dialectId, QStringLiteral("grbl"));

    // $I answered with an error: no build info, still this dialect.
    const auto empty = grbl11Dialect().identity({});
    QCOMPARE(empty.dialectId, QStringLiteral("grbl"));
    QCOMPARE(empty.axes, QStringLiteral("XYZ"));
}

void DialectTest::grblDialectCapabilities()
{
    const auto capabilities = grbl11Dialect().capabilities(grblIdentity());
    QCOMPARE(capabilities.coordinateSystems, 6);
    QVERIFY(capabilities.jogCancel);
    QVERIFY(!capabilities.settingDescriptions);
    QVERIFY(!capabilities.codeDescriptions);
    QCOMPARE(capabilities.job.dialectName, QStringLiteral("GRBL 1.1"));
    QCOMPARE(capabilities.job.lineLimit, 79);
    QCOMPARE(capabilities.job.commandLimit, 126);
    QCOMPARE(capabilities.job.valueLetters, QStringLiteral("FIJKLNPRSTXYZ"));
    QVERIFY(!capabilities.job.gModalGroups.isEmpty());
    QVERIFY(!capabilities.job.mModalGroups.isEmpty());
    QVERIFY(sameRules(capabilities.job, grbl11JobRules()));
}

void DialectTest::grblDialectStates()
{
    const auto &dialect = grbl11Dialect();
    QCOMPARE(dialect.state("Idle"), MachineState::Idle);
    QCOMPARE(dialect.state("Run"), MachineState::Run);
    QCOMPARE(dialect.state("Hold"), MachineState::Hold);
    QCOMPARE(dialect.state("Jog"), MachineState::Jog);
    QCOMPARE(dialect.state("Alarm"), MachineState::Alarm);
    QCOMPARE(dialect.state("Door"), MachineState::Door);
    QCOMPARE(dialect.state("Check"), MachineState::Check);
    QCOMPARE(dialect.state("Home"), MachineState::Home);
    QCOMPARE(dialect.state("Sleep"), MachineState::Sleep);
    // GRBL 1.1 has no Tool state.
    QCOMPARE(dialect.state("Tool"), MachineState::Invalid);
    QCOMPARE(dialect.state("Invalid"), MachineState::Invalid);
    QCOMPARE(dialect.state("Bogus"), MachineState::Invalid);
    QCOMPARE(dialect.state(""), MachineState::Invalid);
}

void DialectTest::grblDialectHoldsMotion()
{
    const auto &dialect = grbl11Dialect();
    QVERIFY(dialect.holdsMotion("Hold", 0));
    QVERIFY(dialect.holdsMotion("Hold", 1));
    QVERIFY(dialect.holdsMotion("Door", 0));
    QVERIFY(dialect.holdsMotion("Door", 3));
    QVERIFY(!dialect.holdsMotion("Run", -1));
    QVERIFY(!dialect.holdsMotion("Jog", -1));
    QVERIFY(!dialect.holdsMotion("Idle", -1));
    QVERIFY(!dialect.holdsMotion("Alarm", 1));
}

void DialectTest::grblDialectStoppedForReset()
{
    // GrblController::receiveStopResponse(): Hold:0, Door:0 and Door:1 are stopped, and
    // nothing moves in Check or Sleep.
    const auto &dialect = grbl11Dialect();
    QVERIFY(dialect.stoppedForReset("Check", -1));
    QVERIFY(dialect.stoppedForReset("Sleep", -1));
    QVERIFY(!dialect.stoppedForReset("Idle", -1));
    QVERIFY(dialect.stoppedForReset("Hold", 0));
    QVERIFY(!dialect.stoppedForReset("Hold", 1));
    QVERIFY(dialect.stoppedForReset("Door", 0));
    QVERIFY(dialect.stoppedForReset("Door", 1));
    QVERIFY(!dialect.stoppedForReset("Door", 2));
    QVERIFY(!dialect.stoppedForReset("Door", 3));
    QVERIFY(!dialect.stoppedForReset("Run", -1));
    QVERIFY(!dialect.stoppedForReset("Jog", -1));
}

void DialectTest::grblDialectIgnoredFields()
{
    // GRBL 1.1 fields the app does not use (GrblStatus::parseStatusField() today).
    const auto &dialect = grbl11Dialect();
    QVERIFY(dialect.ignoresStatusField("Bf"));
    QVERIFY(dialect.ignoresStatusField("Ln"));
    QVERIFY(dialect.ignoresStatusField("Pn"));
    QVERIFY(dialect.ignoresStatusField("Ov"));
    // Used fields are not ignored.
    for (const char *key : { "MPos", "WPos", "WCO", "FS", "F", "A" })
        QVERIFY2(!dialect.ignoresStatusField(key), key);
    // Modes GRBL has but GrblGCodeState does not show (grblgcodestate.cpp: cutter
    // compensation off, incremental arc centres): silent, as today.
    QVERIFY(dialect.ignoresModalWord("G40"));
    QVERIFY(dialect.ignoresModalWord("G91.1"));
}

void DialectTest::grblDialectAlarmEffects()
{
    const auto &dialect = grbl11Dialect();
    for (int code = 1; code <= 9; ++code) {
        const auto expected =
                alarmKeepsPosition(code) ? AlarmEffect::PositionKept : AlarmEffect::PositionLost;
        QCOMPARE(dialect.alarmEffect(code), expected);
    }
    for (const int code : { 0, 10, 11, 12, 99, -1 })
        QCOMPARE(dialect.alarmEffect(code), AlarmEffect::PositionLost);
}

void DialectTest::grblDialectAlarmResetsController()
{
    // GrblSerial expects a banner after alarms 3 and 6-9; the firmware also resets after 10
    // (limits.c: EXEC_ALARM_HOMING_FAIL_DUAL_APPROACH, then mc_reset()).
    const auto &dialect = grbl11Dialect();
    for (const int code : { 3, 6, 7, 8, 9, 10 })
        QVERIFY2(dialect.alarmResetsController(code), QByteArray::number(code).constData());
    for (const int code : { 0, 1, 2, 4, 5, 11 })
        QVERIFY2(!dialect.alarmResetsController(code), QByteArray::number(code).constData());
}

void DialectTest::grblDialectParameters()
{
    const auto &dialect = grbl11Dialect();
    const auto parameters = dialect.parameters(parameterSettings(QStringLiteral("1")));
    QVERIFY(parameters.reportInches);
    QVERIFY(parameters.softLimits);
    QVERIFY(parameters.homingEnabled);
    QCOMPARE(parameters.homingDirectionMask, 3);
    QCOMPARE(parameters.homingSeekRate, 500.0);
    QCOMPARE(parameters.stepsPerMm, (std::array<double, 3>{ 80, 81, 400 }));
    QCOMPARE(parameters.maxRate, (std::array<double, 3>{ 1000, 1100, 500 }));
    QCOMPARE(parameters.maxTravel, (std::array<double, 3>{ 300, 200, 50 }));

    // GRBL reads $22 as on (1) or off; a grblHAL bitfield value is not GRBL's.
    QVERIFY(!dialect.parameters(parameterSettings(QStringLiteral("0"))).homingEnabled);
    QVERIFY(!dialect.parameters(parameterSettings(QStringLiteral("5"))).homingEnabled);

    // Missing settings: unknown (<= 0), off.
    const auto missing = dialect.parameters({});
    QVERIFY(!missing.reportInches);
    QVERIFY(!missing.softLimits);
    QVERIFY(!missing.homingEnabled);
    QVERIFY(missing.homingSeekRate <= 0);
    for (int axis = 0; axis < 3; ++axis) {
        QVERIFY(missing.stepsPerMm[axis] <= 0);
        QVERIFY(missing.maxRate[axis] <= 0);
        QVERIFY(missing.maxTravel[axis] <= 0);
    }
    const auto malformed = dialect.parameters({ { 25, QStringLiteral("abc") } });
    QVERIFY(malformed.homingSeekRate <= 0);
}

void DialectTest::grblDialectWriteOrder()
{
    // $22 (homing) before $20 (soft limits): GRBL refuses $20=1 while homing is off
    // (Grbl11Dialect::writeOrder(), used by the settings model).
    const auto &dialect = grbl11Dialect();
    QCOMPARE(ids(dialect.writeOrder(settingValues({ 13, 20, 21, 22, 100 }))),
             (QList<int>{ 13, 22, 20, 21, 100 }));
    QCOMPARE(ids(dialect.writeOrder(settingValues({ 20, 22 }))), (QList<int>{ 22, 20 }));
    QCOMPARE(ids(dialect.writeOrder(settingValues({ 1, 100, 110 }))),
             (QList<int>{ 1, 100, 110 }));
    // Values travel with their ids.
    const auto ordered = dialect.writeOrder(settingValues({ 20, 22 }));
    QCOMPARE(ordered.size(), 2);
    QCOMPARE(ordered.first().value, QStringLiteral("22"));
}

void DialectTest::grblDialectCodeTexts()
{
    const auto &dialect = grbl11Dialect();
    const auto error = dialect.errorText(1);
    QVERIFY(error);
    QCOMPARE(error->message, QStringLiteral("Expected command letter"));
    QCOMPARE(error->details,
             QStringLiteral("G-code words consist of a letter and a value. "
                            "Letter was not found."));
    const auto alarm = dialect.alarmText(1);
    QVERIFY(alarm);
    QCOMPARE(alarm->message, QStringLiteral("Hard limit triggered"));
    QVERIFY(dialect.alarmText(9));
    // GRBL 1.1h also has alarm 10, dual-axis homing (grbl/system.h); nothing above it.
    const auto dual = dialect.alarmText(10);
    QVERIFY(dual);
    QCOMPARE(dual->message, QStringLiteral("Homing fail"));
    QVERIFY(!dialect.alarmText(11));
}

// --- grblHAL -----------------------------------------------------------------------------

void DialectTest::grblHalDialectOwnsBanner()
{
    const auto &dialect = grblHalDialect();
    QVERIFY(dialect.ownsBanner("GrblHAL 1.1f ['$' or '$HELP' for help]"));
    // Compatibility level >= 1 says "Grbl": that banner is GRBL's (design §8).
    QVERIFY(!dialect.ownsBanner("Grbl 1.1f ['$' for help]"));
    QVERIFY(!dialect.ownsBanner("Grbl 1.1h ['$' for help]"));
    QVERIFY(!dialect.ownsBanner("ok"));
    QVERIFY(!dialect.ownsBanner(""));
}

void DialectTest::grblHalDialectOwnsBuildInfo()
{
    const auto &dialect = grblHalDialect();
    const auto lines = transcript("buildinfo.txt");
    QVERIFY(!lines.isEmpty());
    QVERIFY(dialect.ownsBuildInfo(lines));
    QVERIFY(!dialect.ownsBuildInfo(transcript("buildinfo-compat.txt")));
    QVERIFY(!dialect.ownsBuildInfo(transcript("grbl11-buildinfo.txt")));
    QVERIFY(!dialect.ownsBuildInfo({}));
}

void DialectTest::grblHalDialectIdentity()
{
    const auto lines = transcript("buildinfo.txt");
    QVERIFY(!lines.isEmpty());
    const auto identity = grblHalDialect().identity(lines);
    QCOMPARE(identity.dialectId, QStringLiteral("grblhal"));
    QCOMPARE(identity.detectedDialectId, QStringLiteral("grblhal"));
    QCOMPARE(identity.firmware, QStringLiteral("grblHAL"));
    QCOMPARE(identity.version, QStringLiteral("1.1f"));
    QCOMPARE(identity.build, QStringLiteral("20240402"));
    QVERIFY(identity.options.contains(QStringLiteral("ENUMS")));
    QCOMPARE(identity.axes, QStringLiteral("XYZA"));
}

void DialectTest::grblHalDialectIdentityCompat()
{
    // Compatibility level >= 1 (no [FIRMWARE:]): forced grblHAL is used. The build info is
    // not grblHAL's own, so the dialect does not claim it; which firmware it is the backend
    // decides across the dialects (design §6), not this dialect.
    const auto compat = grblHalDialect().identity(transcript("buildinfo-compat.txt"));
    QCOMPARE(compat.dialectId, QStringLiteral("grblhal"));
    QVERIFY(compat.detectedDialectId != QStringLiteral("grblhal"));
    QCOMPARE(compat.version, QStringLiteral("1.1f"));
    QCOMPARE(compat.axes, QStringLiteral("XYZ"));

    const auto grbl = grblHalDialect().identity(transcript("grbl11-buildinfo.txt"));
    QCOMPARE(grbl.dialectId, QStringLiteral("grblhal"));
    QVERIFY(grbl.detectedDialectId != QStringLiteral("grblhal"));
}

void DialectTest::grblHalDialectCapabilities()
{
    const auto identity = grblHalIdentity();
    const auto capabilities = grblHalDialect().capabilities(identity);
    QCOMPARE(capabilities.coordinateSystems, 9);
    QVERIFY(capabilities.jogCancel);
    QVERIFY(capabilities.settingDescriptions);
    QVERIFY(capabilities.codeDescriptions);
    QCOMPARE(capabilities.job.dialectName, QStringLiteral("grblHAL"));
    QCOMPARE(capabilities.job.lineLimit, 126); // D12: the transport cap until verified.
    QCOMPARE(capabilities.job.commandLimit, 126);
    QVERIFY(capabilities.job.valueLetters.contains(QLatin1Char('A')));
    QVERIFY(sameRules(capabilities.job, grblHalJobRules(identity)));

    // Without ENUMS there is nothing to enumerate.
    const auto plain = grblHalDialect().capabilities(grblHalIdentity(false));
    QCOMPARE(plain.coordinateSystems, 9);
    QVERIFY(!plain.codeDescriptions);
}

void DialectTest::grblHalDialectStates()
{
    const auto &dialect = grblHalDialect();
    QCOMPARE(dialect.state("Idle"), MachineState::Idle);
    QCOMPARE(dialect.state("Run"), MachineState::Run);
    QCOMPARE(dialect.state("Hold"), MachineState::Hold);
    QCOMPARE(dialect.state("Jog"), MachineState::Jog);
    QCOMPARE(dialect.state("Alarm"), MachineState::Alarm);
    QCOMPARE(dialect.state("Door"), MachineState::Door);
    QCOMPARE(dialect.state("Check"), MachineState::Check);
    QCOMPARE(dialect.state("Home"), MachineState::Home);
    QCOMPARE(dialect.state("Sleep"), MachineState::Sleep);
    QCOMPARE(dialect.state("Tool"), MachineState::Hold); // D9
    QCOMPARE(dialect.state("Bogus"), MachineState::Invalid);
    QCOMPARE(dialect.state(""), MachineState::Invalid);
}

void DialectTest::grblHalDialectHoldsMotion()
{
    const auto &dialect = grblHalDialect();
    QVERIFY(dialect.holdsMotion("Hold", 0));
    QVERIFY(dialect.holdsMotion("Hold", 1));
    QVERIFY(dialect.holdsMotion("Door", 4));
    QVERIFY(dialect.holdsMotion("Tool", -1));
    QVERIFY(!dialect.holdsMotion("Run", -1));
    QVERIFY(!dialect.holdsMotion("Idle", -1));
    QVERIFY(!dialect.holdsMotion("Alarm", 11));
}

void DialectTest::grblHalDialectStoppedForReset()
{
    const auto &dialect = grblHalDialect();
    QVERIFY(dialect.stoppedForReset("Hold", 0));
    QVERIFY(!dialect.stoppedForReset("Hold", 1));
    QVERIFY(dialect.stoppedForReset("Tool", -1));
    QVERIFY(dialect.stoppedForReset("Check", -1));
    QVERIFY(dialect.stoppedForReset("Sleep", -1));
    QVERIFY(!dialect.stoppedForReset("Idle", -1));
    QVERIFY(dialect.stoppedForReset("Door", 0));
    QVERIFY(dialect.stoppedForReset("Door", 1));
    QVERIFY(!dialect.stoppedForReset("Run", -1));
    QVERIFY(!dialect.stoppedForReset("Jog", -1));
}

void DialectTest::grblHalDialectIgnoredFieldsAndWords()
{
    const auto &dialect = grblHalDialect();
    // Every status field grblHAL's report_realtime_status() (core report.c) can send that the
    // app does not use; research.md "grblHAL status fields (verified)". SP<n> is one key per
    // extra spindle (n >= 1); AR may come without a value.
    for (const char *key : { "Bf", "Ln", "DTG", "SP1", "SP2", "S", "Pn", "Ov", "WCS", "Sc",
                             "AR", "MPG", "H", "D", "T", "P", "TLR", "In", "FW", "$C" }) {
        QVERIFY2(dialect.ignoresStatusField(key), key);
    }
    // The fields the app uses.
    for (const char *key : { "MPos", "WPos", "WCO", "FS", "F", "A" })
        QVERIFY2(!dialect.ignoresStatusField(key), key);
    // Every [GC:] word grblHAL's report_gcode_modes() (report.c) can send beyond what
    // GrblGCodeState shows; research.md "grblHAL [GC:] words (verified)".
    for (const char *word : { "G92", "G7", "G8", "G66", "G95", "G96", "G97", "G40", "G41",
                              "G42", "G41.1", "G42.1", "G43", "G43.1", "G43.2", "G49", "G98",
                              "G99", "G50", "G51", "M60", "M6", "M50", "M51", "M53", "M56" }) {
        QVERIFY2(dialect.ignoresModalWord(word), word);
    }
    // Words GrblGCodeState shows are not ignored.
    for (const char *word : { "G0", "G38.2", "G54", "G59.1", "G17", "G21", "G90", "G94", "M3",
                              "M8" }) {
        QVERIFY2(!dialect.ignoresModalWord(word), word);
    }
}

void DialectTest::grblHalDialectAlarmEffects()
{
    const auto &dialect = grblHalDialect();
    for (int code = 1; code <= 9; ++code) {
        const auto expected =
                alarmKeepsPosition(code) ? AlarmEffect::PositionKept : AlarmEffect::PositionLost;
        QCOMPARE(dialect.alarmEffect(code), expected);
    }
    // Design §5.3: lost 10, 11, 15-18; kept 12 (limits engaged), 13 (probe protect),
    // 14 (spindle).
    for (const int code : { 10, 11, 15, 16, 17, 18 })
        QCOMPARE(dialect.alarmEffect(code), AlarmEffect::PositionLost);
    for (const int code : { 12, 13, 14 })
        QCOMPARE(dialect.alarmEffect(code), AlarmEffect::PositionKept);
    for (const int code : { 0, 19, 22, 99, -1 })
        QCOMPARE(dialect.alarmEffect(code), AlarmEffect::PositionLost);
}

void DialectTest::grblHalDialectAlarmResetsController()
{
    // The same set as GRBL (design §5.3, unverified on hardware).
    const auto &dialect = grblHalDialect();
    for (const int code : { 3, 6, 7, 8, 9 })
        QVERIFY2(dialect.alarmResetsController(code), QByteArray::number(code).constData());
    for (const int code : { 1, 2, 4, 5, 10, 11, 12, 13, 14, 15, 16, 17, 18 })
        QVERIFY2(!dialect.alarmResetsController(code), QByteArray::number(code).constData());
}

void DialectTest::grblHalDialectParameters()
{
    const auto &dialect = grblHalDialect();
    // $22 is a bitfield: bit 0 enables homing.
    const auto parameters = dialect.parameters(parameterSettings(QStringLiteral("5")));
    QVERIFY(parameters.homingEnabled);
    QVERIFY(parameters.reportInches);
    QVERIFY(parameters.softLimits);
    QCOMPARE(parameters.homingDirectionMask, 3);
    QCOMPARE(parameters.homingSeekRate, 500.0);
    QCOMPARE(parameters.stepsPerMm, (std::array<double, 3>{ 80, 81, 400 }));
    QCOMPARE(parameters.maxRate, (std::array<double, 3>{ 1000, 1100, 500 }));
    QCOMPARE(parameters.maxTravel, (std::array<double, 3>{ 300, 200, 50 }));
    QVERIFY(dialect.parameters(parameterSettings(QStringLiteral("1"))).homingEnabled);
    QVERIFY(!dialect.parameters(parameterSettings(QStringLiteral("4"))).homingEnabled);
    QVERIFY(!dialect.parameters(parameterSettings(QStringLiteral("0"))).homingEnabled);

    const auto missing = dialect.parameters({});
    QVERIFY(!missing.homingEnabled);
    QVERIFY(missing.homingSeekRate <= 0);
    for (int axis = 0; axis < 3; ++axis) {
        QVERIFY(missing.stepsPerMm[axis] <= 0);
        QVERIFY(missing.maxRate[axis] <= 0);
        QVERIFY(missing.maxTravel[axis] <= 0);
    }
}

void DialectTest::grblHalDialectWriteOrder()
{
    const auto &dialect = grblHalDialect();
    QCOMPARE(ids(dialect.writeOrder(settingValues({ 13, 20, 21, 22, 100 }))),
             (QList<int>{ 13, 22, 20, 21, 100 }));
    QCOMPARE(ids(dialect.writeOrder(settingValues({ 20, 22 }))), (QList<int>{ 22, 20 }));
}

void DialectTest::grblHalDialectCodeTexts()
{
    const auto &dialect = grblHalDialect();
    // 1-38 except 18-19 equal GRBL's: the translated text.
    const auto error = dialect.errorText(1);
    QVERIFY(error);
    QCOMPARE(error->message, QStringLiteral("Expected command letter"));
    // Codes grblHAL defines differently or beyond GRBL: the enumerated text applies.
    QVERIFY(!dialect.errorText(18));
    QVERIFY(!dialect.errorText(19));
    QVERIFY(!dialect.errorText(39));
    QVERIFY(!dialect.errorText(50));
    const auto alarm = dialect.alarmText(1);
    QVERIFY(alarm);
    QCOMPARE(alarm->message, QStringLiteral("Hard limit triggered"));
    QVERIFY(!dialect.alarmText(10));
    QVERIFY(!dialect.alarmText(18));
}

// $23 is a byte of axis bits: a malformed report (too large, negative, fractional, text)
// reads as no axis, never an out-of-range conversion.
void DialectTest::homingDirectionMaskBounded_data()
{
    QTest::addColumn<QString>("dialect");
    QTest::addColumn<QString>("value");
    QTest::addColumn<int>("mask");
    for (const char *id : { "grbl", "grblhal" }) {
        const auto row = [id](const char *value, int mask) {
            QTest::addRow("%s %s", id, value)
                    << QString::fromLatin1(id) << QString::fromLatin1(value) << mask;
        };
        row("3", 3);
        row("255", 255);
        row("1e100", 0);
        row("-1", 0);
        row("2.5", 0);
        row("256", 0);
        row("abc", 0);
    }
}

void DialectTest::homingDirectionMaskBounded()
{
    QFETCH(QString, dialect);
    QFETCH(QString, value);
    QFETCH(int, mask);
    const auto *found = grblDialect(dialect);
    QVERIFY(found);
    QCOMPARE(found->parameters({ { 23, value } }).homingDirectionMask, mask);
}

// A raw banner line with surrounding whitespace or CR belongs to the same dialect as the
// trimmed one, in both dialects.
void DialectTest::bannerOwnershipTrimmed()
{
    QVERIFY(grblHalDialect().ownsBanner("\r GrblHAL 1.1f ['$' or '$HELP' for help]\r\n"));
    QVERIFY(grbl11Dialect().ownsBanner("\r Grbl 1.1h ['$' for help]\r\n"));
    QVERIFY(!grblHalDialect().ownsBanner("\r Grbl 1.1h ['$' for help]\r\n"));
}

QTEST_GUILESS_MAIN(DialectTest)
#include "test_dialect.moc"
