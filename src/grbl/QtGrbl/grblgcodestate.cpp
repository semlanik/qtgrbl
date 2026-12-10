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

#include <string>
#include <unordered_map>

Q_STATIC_LOGGING_CATEGORY(GCodeStateTrace, "qtgrbl.gcodestate", QtWarningMsg)

namespace QtGrbl {

namespace {
template <typename T>
std::pair<QByteArray, QVariant> make_pair(const char *code, T value)
{
    return { code, QVariant::fromValue<T>(value) };
}

static std::unordered_map<QByteArray, QVariant> valueMap = {
    make_pair("G0", GrblGCodeState::RapidPositioning),
    make_pair("G1", GrblGCodeState::LinearInterpolation),
    make_pair("G2", GrblGCodeState::CircularInterpolationCW),
    make_pair("G3", GrblGCodeState::CircularInterpolationCCW),
    make_pair("G38.2", GrblGCodeState::ProbeToward),
    make_pair("G38.3", GrblGCodeState::ProbeTowardNoError),
    make_pair("G38.4", GrblGCodeState::ProbeAway),
    make_pair("G38.5", GrblGCodeState::ProbeAwayNoError),
    make_pair("G80", GrblGCodeState::CancelCannedCycle),
    make_pair("G54", 54),
    make_pair("G55", 55),
    make_pair("G56", 56),
    make_pair("G57", 57),
    make_pair("G58", 58),
    make_pair("G59", 59),
    make_pair("G17", GrblGCodeState::XYPlane),
    make_pair("G18", GrblGCodeState::ZXPlane),
    make_pair("G19", GrblGCodeState::YZPlane),
    make_pair("G90", GrblGCodeState::AbsoluteProgramming),
    make_pair("G91", GrblGCodeState::IncrementalProgramming),
    make_pair("G91.1", true),
    make_pair("G93", GrblGCodeState::InverseTime),
    make_pair("G94", GrblGCodeState::PerMinute),
    make_pair("G20", GrblGCodeState::Inches),
    make_pair("G21", GrblGCodeState::Millimeters),
    make_pair("G40", true),
    make_pair("M0", GrblGCodeState::CompulsoryStop),
    make_pair("M1", GrblGCodeState::OptionalStop),
    make_pair("M2", GrblGCodeState::EndOfProgram),
    make_pair("M30", GrblGCodeState::EndOfProgramWithReturn),
    make_pair("M3", GrblGCodeState::SpindleOnCW),
    make_pair("M4", GrblGCodeState::SpindleOnCCW),
    make_pair("M5", GrblGCodeState::SpindleStop),
    make_pair("M7", GrblGCodeState::CoolantMist),
    make_pair("M8", GrblGCodeState::CoolantFlood),
    make_pair("M9", GrblGCodeState::CoolantOff)
};
static std::unordered_map<QByteArray, QByteArray> propertyMap = {
    { "G0",    "motionMode"               },
    { "G1",    "motionMode"               },
    { "G2",    "motionMode"               },
    { "G3",    "motionMode"               },
    { "G38.2", "motionMode"               },
    { "G38.3", "motionMode"               },
    { "G38.4", "motionMode"               },
    { "G38.5", "motionMode"               },
    { "G80",   "motionMode"               },
    { "G54",   "coordinateSystem"         },
    { "G55",   "coordinateSystem"         },
    { "G56",   "coordinateSystem"         },
    { "G57",   "coordinateSystem"         },
    { "G58",   "coordinateSystem"         },
    { "G59",   "coordinateSystem"         },
    { "G17",   "planeSelect"              },
    { "G18",   "planeSelect"              },
    { "G19",   "planeSelect"              },
    { "G90",   "distanceMode"             },
    { "G91",   "distanceMode"             },
    { "G91.1", "arcIJKDistanceMode"       },
    { "G93",   "feedRateMode"             },
    { "G94",   "feedRateMode"             },
    { "G20",   "unitsMode"                },
    { "G21",   "unitsMode"                },
    { "G40",   "cutterRadiusCompensation" },
    { "M0",    "programMode"              },
    { "M1",    "programMode"              },
    { "M2",    "programMode"              },
    { "M30",   "programMode"              },
    { "M3",    "spindleState"             },
    { "M4",    "spindleState"             },
    { "M5",    "spindleState"             },
    { "M7",    "coolantState"             },
    { "M8",    "coolantState"             },
    { "M9",    "coolantState"             }
};
}

GrblGCodeState::GrblGCodeState(const QByteArray &stateData, QObject *parent)
    : GrblAbstractDataModel(parent), m_motionMode(CancelCannedCycle), m_planeSelect(XYPlane),
      m_distanceMode(AbsoluteProgramming), m_arcIJKDistanceMode(true), m_feedRateMode(PerMinute),
      m_feedRate(0), m_toolNumber(0), m_unitsMode(Millimeters), m_cutterRadiusCompensation(true),
      m_coordinateSystem(54), m_programMode(ProgramRunning), m_spindleState(SpindleStop),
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
    // Nothing but bindings listens to these; they re-read every display string.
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

        auto found = valueMap.find(param);
        if (found == std::end(valueMap)) {
            qWarning() << "Unknown paramerter received in G-code state string" << param;
            continue;
        }

        auto propertyName = propertyMap.find(param);
        if (propertyName == std::end(propertyMap)) {
            qWarning() << "Paramerter is not found in property map" << param;
            continue;
        }

        if (propertyName->second.isEmpty()) {
            qWarning() << "Paramerter is not supported" << param;
            continue;
        }

        qCDebug(GCodeStateTrace) << "Parameter: " << param << " is mapped to " << propertyName->second
                 << found->second;
        if (propertyName->second == "programMode") {
            programMode = found->second.value<ProgramMode>();
        } else if (propertyName->second == "coolantState") {
            const auto coolant = found->second.value<CoolantState>();
            mist = mist || coolant == CoolantMist;
            flood = flood || coolant == CoolantFlood;
        } else if (propertyName->second == "coordinateSystem") {
            setCoordinateSystem(found->second.toInt());
        } else {
            setProperty(propertyName->second.data(), found->second);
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

void GrblGCodeState::setCutterRadiusCompensation(bool cutterRadiusCompensation)
{
    if (m_cutterRadiusCompensation == cutterRadiusCompensation)
        return;

    m_cutterRadiusCompensation = cutterRadiusCompensation;
    emit cutterRadiusCompensationChanged();
}

void GrblGCodeState::setArcIJKDistanceMode(bool arcIJKDistanceMode)
{
    if (m_arcIJKDistanceMode == arcIJKDistanceMode)
        return;

    m_arcIJKDistanceMode = arcIJKDistanceMode;
    emit arcIJKDistanceModeChanged();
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

} // namespace QtGrbl
