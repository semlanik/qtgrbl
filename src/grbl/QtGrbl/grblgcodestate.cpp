/*
 * MIT License
 *
 * Copyright (c) 2020 Alexey Edelev <semlanik@gmail.com>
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
#include "qtgrblcommon.h"

#include <QLoggingCategory>


Q_STATIC_LOGGING_CATEGORY(GCodeStateTrace, "qtgrbl.gcodestate", QtWarningMsg)

namespace QtGrbl {

namespace {
// The modal group a $G token sets, and the value it sets it to.
enum class Field : uint8_t {
    Motion,
    CoordinateSystem,
    Plane,
    Distance,
    FeedRateMode,
    Units,
    Program,
    Spindle,
    Coolant,
    Ignored,
};
struct Token
{
    const char *code;
    Field field;
    int value;
};
// clang-format off: one token per line, kept as a table.
constexpr Token Tokens[] = {
    { "G0",    Field::Motion,           GrblGCodeState::RapidPositioning },
    { "G1",    Field::Motion,           GrblGCodeState::LinearInterpolation },
    { "G2",    Field::Motion,           GrblGCodeState::CircularInterpolationCW },
    { "G3",    Field::Motion,           GrblGCodeState::CircularInterpolationCCW },
    { "G38.2", Field::Motion,           GrblGCodeState::ProbeToward },
    { "G38.3", Field::Motion,           GrblGCodeState::ProbeTowardNoError },
    { "G38.4", Field::Motion,           GrblGCodeState::ProbeAway },
    { "G38.5", Field::Motion,           GrblGCodeState::ProbeAwayNoError },
    { "G80",   Field::Motion,           GrblGCodeState::CancelCannedCycle },
    { "G54",   Field::CoordinateSystem, 54 },
    { "G55",   Field::CoordinateSystem, 55 },
    { "G56",   Field::CoordinateSystem, 56 },
    { "G57",   Field::CoordinateSystem, 57 },
    { "G58",   Field::CoordinateSystem, 58 },
    { "G59",   Field::CoordinateSystem, 59 },
    { "G17",   Field::Plane,            GrblGCodeState::XYPlane },
    { "G18",   Field::Plane,            GrblGCodeState::ZXPlane },
    { "G19",   Field::Plane,            GrblGCodeState::YZPlane },
    { "G90",   Field::Distance,         GrblGCodeState::AbsoluteProgramming },
    { "G91",   Field::Distance,         GrblGCodeState::IncrementalProgramming },
    { "G93",   Field::FeedRateMode,     GrblGCodeState::InverseTime },
    { "G94",   Field::FeedRateMode,     GrblGCodeState::PerMinute },
    { "G20",   Field::Units,            GrblGCodeState::Inches },
    { "G21",   Field::Units,            GrblGCodeState::Millimeters },
    { "M0",    Field::Program,          GrblGCodeState::CompulsoryStop },
    { "M1",    Field::Program,          GrblGCodeState::OptionalStop },
    { "M2",    Field::Program,          GrblGCodeState::EndOfProgram },
    { "M30",   Field::Program,          GrblGCodeState::EndOfProgramWithReturn },
    { "M3",    Field::Spindle,          GrblGCodeState::SpindleOnCW },
    { "M4",    Field::Spindle,          GrblGCodeState::SpindleOnCCW },
    { "M5",    Field::Spindle,          GrblGCodeState::SpindleStop },
    { "M7",    Field::Coolant,          GrblGCodeState::CoolantMist },
    { "M8",    Field::Coolant,          GrblGCodeState::CoolantFlood },
    { "M9",    Field::Coolant,          GrblGCodeState::CoolantOff },
    // The only modes GRBL has (cutter compensation off, incremental arc
    // centres): GRBL 1.1 does not report them, other firmware may.
    { "G40",   Field::Ignored,          0 },
    { "G91.1", Field::Ignored,          0 },
};
// clang-format on

const Token *findToken(QByteArrayView code)
{
    for (const auto &token : Tokens) {
        if (code == QByteArrayView(token.code))
            return &token;
    }
    return nullptr;
}
}

GrblGCodeState::GrblGCodeState(const QByteArray &stateData, QObject *parent)
    : GrblAbstractDataModel(parent), m_motionMode(CancelCannedCycle), m_planeSelect(XYPlane),
      m_distanceMode(AbsoluteProgramming), m_feedRateMode(PerMinute), m_feedRate(0),
      m_toolNumber(0), m_unitsMode(Millimeters), m_coordinateSystem(54), m_programMode(ProgramRunning), m_spindleState(SpindleStop),
      m_spindleSpeed(0), m_coolantState(CoolantOff)
{
    // The display strings read "-" until the state is valid, so they change
    // with isValid as well as with their value.
    // isValidChanged follows every report; re-announce only on a real change.
    connect(this, &GrblAbstractDataModel::isValidChanged, this, [this] {
        if (m_wasValid == isValid())
            return;
        m_wasValid = isValid();
        retranslate();
    });
    parseRawData(stateData);
}

void GrblGCodeState::retranslate()
{
    // Bindings re-read every display string. GrblStateMachine also follows
    // the spindle and coolant signals; its guards re-check the state, so a
    // language switch with nothing changed moves it nowhere.
    emit motionModeChanged();
    emit planeSelectChanged();
    emit distanceModeChanged();
    emit feedRateModeChanged();
    emit unitsModeChanged();
    emit programModeChanged();
    emit spindleStateChanged();
    emit coolantStateChanged();
}

bool GrblGCodeState::parseData()
{
    auto stateData = m_raw;
    qCDebug(GCodeStateTrace) << "GrblGCodeState::parseData";

    if (!stateData.startsWith(GCodeStatePrefix)) {

        return false;
    }

    stateData = stateData.trimmed();
    // A complete report ends with ']': a line cut short by a noisy link would
    // otherwise lose the last character of its last value.
    if (!stateData.endsWith(GCodeStatePostfix)) {
        qWarning() << "Incomplete G-code state report" << stateData;
        return false;
    }
    int dataLen = stateData.size() - GCodeStatePrefix.size() - GCodeStatePostfix.size();
    if (dataLen <= 0) {
        return false;
    }

    stateData = stateData.mid(GCodeStatePrefix.size(), dataLen);
    auto params = stateData.split(' ');
    // Tokens GRBL leaves out when not in effect: program flow (M0/M1/M2/M30)
    // and the coolant pair (M7 and M8 can both be on; M9 when neither is).
    ProgramMode programMode = ProgramRunning;
    bool mist = false;
    bool flood = false;
    for (auto param : params) {
        if (param.isEmpty()) {
            continue;
        }

        bool ok = false;
        switch (param[0]) {
        case 'S': {
            qreal val = param.mid(1, param.size() - 1).toDouble(&ok);
            if (ok) {
                setSpindleSpeed(val);
            } else {
                qWarning() << "Invalid spindle speed value received from machine: " << param;
            }
        }
            continue;
        case 'F': {
            qreal val = param.mid(1, param.size() - 1).toDouble(&ok);
            if (ok) {
                setFeedRate(val);
            } else {
                qWarning() << "Invalid feed rate value received from machine: " << param;
            }
        }
            continue;
        case 'T': {
            qreal val = param.mid(1, param.size() - 1).toInt(&ok);
            if (ok) {
                setToolNumber(val);
            } else {
                qWarning() << "Invalid tool number received from machine: " << param;
            }
        }
            continue;
        default:
            break;
        }

        const auto *token = findToken(param);
        if (!token) {
            qWarning() << "Unknown token in G-code state report" << param;
            continue;
        }
        qCDebug(GCodeStateTrace) << "Token" << param << "sets field" << int(token->field)
                                 << "to" << token->value;
        switch (token->field) {
        case Field::Motion:
            setMotionMode(MotionMode(token->value));
            break;
        case Field::CoordinateSystem:
            setCoordinateSystem(token->value);
            break;
        case Field::Plane:
            setPlaneSelect(PlaneSelect(token->value));
            break;
        case Field::Distance:
            setDistanceMode(DistanceMode(token->value));
            break;
        case Field::FeedRateMode:
            setFeedRateMode(FeedRateMode(token->value));
            break;
        case Field::Units:
            setUnitsMode(UnitsMode(token->value));
            break;
        case Field::Program:
            programMode = ProgramMode(token->value);
            break;
        case Field::Spindle:
            setSpindleState(SpindleState(token->value));
            break;
        case Field::Coolant:
            mist = mist || token->value == CoolantMist;
            flood = flood || token->value == CoolantFlood;
            break;
        case Field::Ignored:
            break;
        }
    }

    setProgramMode(programMode);
    setCoolantState(mist && flood ? CoolantMistAndFlood
                        : mist    ? CoolantMist
                        : flood   ? CoolantFlood
                                  : CoolantOff);
    return true;
}

void GrblGCodeState::setToolNumber(int toolNumber)
{
    if (m_toolNumber == toolNumber)
        return;

    m_toolNumber = toolNumber;
    emit toolNumberChanged();
}

void GrblGCodeState::setSpindleSpeed(qreal spindleSpeed)
{
    if (qFuzzyCompare(m_spindleSpeed, spindleSpeed))
        return;

    m_spindleSpeed = spindleSpeed;
    emit spindleSpeedChanged();
}

void GrblGCodeState::setFeedRate(qreal feedRate)
{
    if (qFuzzyCompare(m_feedRate, feedRate))
        return;

    m_feedRate = feedRate;
    emit feedRateChanged();
}

void GrblGCodeState::setMotionMode(QtGrbl::GrblGCodeState::MotionMode motionMode)
{
    if (m_motionMode == motionMode)
        return;

    m_motionMode = motionMode;
    emit motionModeChanged();
}

void GrblGCodeState::setPlaneSelect(QtGrbl::GrblGCodeState::PlaneSelect planeSelect)
{
    if (m_planeSelect == planeSelect)
        return;

    m_planeSelect = planeSelect;
    emit planeSelectChanged();
}

void GrblGCodeState::setDistanceMode(QtGrbl::GrblGCodeState::DistanceMode distanceMode)
{
    if (m_distanceMode == distanceMode)
        return;

    m_distanceMode = distanceMode;
    emit distanceModeChanged();
}

void GrblGCodeState::setFeedRateMode(QtGrbl::GrblGCodeState::FeedRateMode feedRateMode)
{
    if (m_feedRateMode == feedRateMode)
        return;

    m_feedRateMode = feedRateMode;
    emit feedRateModeChanged();
}

void GrblGCodeState::setUnitsMode(QtGrbl::GrblGCodeState::UnitsMode unitsMode)
{
    if (m_unitsMode == unitsMode)
        return;

    m_unitsMode = unitsMode;
    emit unitsModeChanged();
}

void GrblGCodeState::setCoordinateSystem(int coordinateSystem)
{
    if (m_coordinateSystem == coordinateSystem)
        return;

    m_coordinateSystem = coordinateSystem;
    emit coordinateSystemChanged();
}

void GrblGCodeState::setProgramMode(QtGrbl::GrblGCodeState::ProgramMode programMode)
{
    if (m_programMode == programMode)
        return;

    m_programMode = programMode;
    emit programModeChanged();
}

void GrblGCodeState::setSpindleState(QtGrbl::GrblGCodeState::SpindleState spindleState)
{
    if (m_spindleState == spindleState)
        return;

    m_spindleState = spindleState;
    emit spindleStateChanged();
}

void GrblGCodeState::setCoolantState(QtGrbl::GrblGCodeState::CoolantState coolantState)
{
    if (m_coolantState == coolantState)
        return;

    m_coolantState = coolantState;
    emit coolantStateChanged();
}

namespace {
// A G/M code followed by its translated name, e.g. "G1 linear".
QString display(bool valid, const char *code, const QString &name = { })
{
    if (!valid)
        return QStringLiteral("-");
    const QString text = QString::fromLatin1(code);
    return name.isEmpty() ? text : text.isEmpty() ? name : text + u' ' + name;
}
}

QString GrblGCodeState::motionModeString() const
{
    switch (m_motionMode) {
    case RapidPositioning:
        return display(isValid(), "G0", tr("rapid"));
    case LinearInterpolation:
        return display(isValid(), "G1", tr("linear"));
    case CircularInterpolationCW:
        return display(isValid(), "G2", tr("arc CW"));
    case CircularInterpolationCCW:
        return display(isValid(), "G3", tr("arc CCW"));
    case CancelCannedCycle:
        return display(isValid(), "G80", tr("no motion"));
    case ProbeToward:
        return display(isValid(), "G38.2", tr("probe"));
    case ProbeTowardNoError:
        return display(isValid(), "G38.3", tr("probe"));
    case ProbeAway:
        return display(isValid(), "G38.4", tr("probe away"));
    case ProbeAwayNoError:
        return display(isValid(), "G38.5", tr("probe away"));
    }
    return display(isValid(), "?");
}

QString GrblGCodeState::planeSelectString() const
{
    switch (m_planeSelect) {
    case XYPlane:
        return display(isValid(), "G17 XY");
    case ZXPlane:
        return display(isValid(), "G18 ZX");
    case YZPlane:
        return display(isValid(), "G19 YZ");
    }
    return display(isValid(), "?");
}

QString GrblGCodeState::distanceModeString() const
{
    switch (m_distanceMode) {
    case AbsoluteProgramming:
        return display(isValid(), "G90", tr("absolute"));
    case IncrementalProgramming:
        return display(isValid(), "G91", tr("incremental"));
    }
    return display(isValid(), "?");
}

QString GrblGCodeState::feedRateModeString() const
{
    switch (m_feedRateMode) {
    case InverseTime:
        return display(isValid(), "G93", tr("inverse time"));
    case PerMinute:
        return display(isValid(), "G94", tr("per minute"));
    }
    return display(isValid(), "?");
}

QString GrblGCodeState::unitsModeString() const
{
    switch (m_unitsMode) {
    case Inches:
        return display(isValid(), "G20", tr("inch"));
    case Millimeters:
        return display(isValid(), "G21", tr("mm"));
    }
    return display(isValid(), "?");
}

QString GrblGCodeState::programModeString() const
{
    switch (m_programMode) {
    case ProgramRunning:
        return display(isValid(), "", tr("running"));
    case CompulsoryStop:
        return display(isValid(), "M0", tr("paused"));
    case OptionalStop:
        return display(isValid(), "M1", tr("optional stop"));
    case EndOfProgram:
        return display(isValid(), "M2", tr("end"));
    case EndOfProgramWithReturn:
        return display(isValid(), "M30", tr("end"));
    }
    return display(isValid(), "?");
}

QString GrblGCodeState::spindleStateString() const
{
    switch (m_spindleState) {
    case SpindleOnCW:
        return display(isValid(), "M3", tr("CW"));
    case SpindleOnCCW:
        return display(isValid(), "M4", tr("CCW"));
    case SpindleStop:
        return display(isValid(), "M5", tr("off", "spindle"));
    }
    return display(isValid(), "?");
}

QString GrblGCodeState::coolantStateString() const
{
    switch (m_coolantState) {
    case CoolantMist:
        return display(isValid(), "M7", tr("mist"));
    case CoolantFlood:
        return display(isValid(), "M8", tr("flood"));
    case CoolantMistAndFlood:
        return display(isValid(), "M7 M8", tr("mist, flood"));
    case CoolantOff:
        return display(isValid(), "M9", tr("off", "coolant"));
    }
    return display(isValid(), "?");
}

// Wave 0 stubs (contract only).

void GrblGCodeState::apply(const ModalState &) { }

} // namespace QtGrbl
