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

#include "machine/grbldialects.h"
#include "machine/grblparsers.h"

#include <QLoggingCategory>

Q_STATIC_LOGGING_CATEGORY(GCodeStateTrace, "qtgrbl.gcodestate", QtWarningMsg)

namespace QtGrbl {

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

void GrblGCodeState::parseData(const QByteArray &data)
{
    qCDebug(GCodeStateTrace) << "GrblGCodeState::parseData" << data;
    const auto state = GrblParsers::parseModalState(data, grbl11Dialect());
    apply(state.value_or(ModalState{}));
}

void GrblGCodeState::apply(const ModalState &state)
{
    if (!state.valid) {
        setValid(false);
        emit isValidChanged();
        return;
    }
    setValid(true);
    setMotionMode(MotionMode(state.motionMode));
    setCoordinateSystem(state.coordinateSystem);
    setPlaneSelect(PlaneSelect(state.planeSelect));
    setDistanceMode(DistanceMode(state.distanceMode));
    setFeedRateMode(FeedRateMode(state.feedRateMode));
    setUnitsMode(UnitsMode(state.unitsMode));
    setProgramMode(ProgramMode(state.programMode));
    setSpindleState(SpindleState(state.spindleState));
    setCoolantState(CoolantState(state.coolantState));
    setToolNumber(state.toolNumber);
    setFeedRate(state.feedRate);
    setSpindleSpeed(state.spindleSpeed);
    emit isValidChanged();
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

QString GrblGCodeState::wcsWord(int system)
{
    return QString::fromLatin1(GrblParsers::wcsWord(system));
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

} // namespace QtGrbl
