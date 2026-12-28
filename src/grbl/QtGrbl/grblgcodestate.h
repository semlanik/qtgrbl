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

#pragma once

#include "machine/machinetypes.h"

#include "grblabstractdatamodel.h"

#include <QByteArray>
#include <QObject>
#include <QtQmlIntegration>

namespace QtGrbl {
class GrblGCodeState : public GrblAbstractDataModel
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(int toolNumber READ toolNumber NOTIFY toolNumberChanged)
    Q_PROPERTY(qreal spindleSpeed READ spindleSpeed NOTIFY spindleSpeedChanged)
    Q_PROPERTY(qreal feedRate READ feedRate NOTIFY feedRateChanged)
    Q_PROPERTY(QtGrbl::GrblGCodeState::MotionMode motionMode READ motionMode WRITE setMotionMode
                   NOTIFY motionModeChanged);
    Q_PROPERTY(QtGrbl::GrblGCodeState::PlaneSelect planeSelect READ planeSelect WRITE setPlaneSelect
                   NOTIFY planeSelectChanged)
    Q_PROPERTY(QtGrbl::GrblGCodeState::DistanceMode distanceMode READ distanceMode WRITE
                   setDistanceMode NOTIFY distanceModeChanged)
    Q_PROPERTY(QtGrbl::GrblGCodeState::FeedRateMode feedRateMode READ feedRateMode WRITE
                   setFeedRateMode NOTIFY feedRateModeChanged)
    Q_PROPERTY(QtGrbl::GrblGCodeState::UnitsMode unitsMode READ unitsMode WRITE setUnitsMode NOTIFY
                   unitsModeChanged)
    Q_PROPERTY(int coordinateSystem READ coordinateSystem NOTIFY coordinateSystemChanged)
    Q_PROPERTY(QtGrbl::GrblGCodeState::ProgramMode programMode READ programMode WRITE setProgramMode
                   NOTIFY programModeChanged)
    Q_PROPERTY(QtGrbl::GrblGCodeState::SpindleState spindleState READ spindleState WRITE
                   setSpindleState NOTIFY spindleStateChanged)
    Q_PROPERTY(QtGrbl::GrblGCodeState::CoolantState coolantState READ coolantState WRITE
                   setCoolantState NOTIFY coolantStateChanged)

    // Display text: the G/M code and a short name, or "-" while the state is
    // not read. Each also changes with isValid and the language (retranslate()).
    Q_PROPERTY(QString motionModeString READ motionModeString NOTIFY motionModeChanged)
    Q_PROPERTY(QString planeSelectString READ planeSelectString NOTIFY planeSelectChanged)
    Q_PROPERTY(QString distanceModeString READ distanceModeString NOTIFY distanceModeChanged)
    Q_PROPERTY(QString feedRateModeString READ feedRateModeString NOTIFY feedRateModeChanged)
    Q_PROPERTY(QString unitsModeString READ unitsModeString NOTIFY unitsModeChanged)
    Q_PROPERTY(QString programModeString READ programModeString NOTIFY programModeChanged)
    Q_PROPERTY(QString spindleStateString READ spindleStateString NOTIFY spindleStateChanged)
    Q_PROPERTY(QString coolantStateString READ coolantStateString NOTIFY coolantStateChanged)

public:
    enum MotionMode {
        RapidPositioning,
        LinearInterpolation,
        CircularInterpolationCW,
        CircularInterpolationCCW,
        CancelCannedCycle,
        ProbeToward, // G38.2
        ProbeTowardNoError, // G38.3
        ProbeAway, // G38.4
        ProbeAwayNoError // G38.5
    };
    Q_ENUM(MotionMode)

    enum PlaneSelect { XYPlane, ZXPlane, YZPlane };
    Q_ENUM(PlaneSelect)

    enum DistanceMode { AbsoluteProgramming, IncrementalProgramming };
    Q_ENUM(DistanceMode)

    enum FeedRateMode { InverseTime, PerMinute };
    Q_ENUM(FeedRateMode)

    enum UnitsMode { Inches, Millimeters };
    Q_ENUM(UnitsMode)

    // GRBL reports M0/M1/M2/M30 only while one is in effect; otherwise the
    // program is running normally.
    enum ProgramMode {
        ProgramRunning,
        CompulsoryStop,
        OptionalStop,
        EndOfProgram,
        EndOfProgramWithReturn
    };
    Q_ENUM(ProgramMode)

    enum SpindleState { SpindleOnCW, SpindleOnCCW, SpindleStop };
    Q_ENUM(SpindleState)

    enum CoolantState {
        CoolantMist,
        CoolantFlood,
        CoolantOff,
        CoolantMistAndFlood // "M7 M8"
    };
    Q_ENUM(CoolantState)

    explicit GrblGCodeState(const QByteArray &stateData = { }, QObject *parent = nullptr);
    virtual ~GrblGCodeState() = default;

    int toolNumber() const { return m_toolNumber; }

    qreal spindleSpeed() const { return m_spindleSpeed; }

    qreal feedRate() const { return m_feedRate; }

    QtGrbl::GrblGCodeState::MotionMode motionMode() const { return m_motionMode; }

    QtGrbl::GrblGCodeState::PlaneSelect planeSelect() const { return m_planeSelect; }

    QtGrbl::GrblGCodeState::DistanceMode distanceMode() const { return m_distanceMode; }

    QtGrbl::GrblGCodeState::FeedRateMode feedRateMode() const { return m_feedRateMode; }

    QtGrbl::GrblGCodeState::UnitsMode unitsMode() const { return m_unitsMode; }

    // Active work coordinate system: 54..59 for G54..G59, 591..593 for G59.1..G59.3.
    int coordinateSystem() const { return m_coordinateSystem; }
    // 54 -> "G54", 591 -> "G59.1"; empty for no system.
    Q_INVOKABLE static QString wcsWord(int system);

    QtGrbl::GrblGCodeState::ProgramMode programMode() const { return m_programMode; }

    QtGrbl::GrblGCodeState::SpindleState spindleState() const { return m_spindleState; }

    QtGrbl::GrblGCodeState::CoolantState coolantState() const { return m_coolantState; }

    QString motionModeString() const;
    QString planeSelectString() const;
    QString distanceModeString() const;
    QString feedRateModeString() const;
    QString unitsModeString() const;
    QString programModeString() const;
    QString spindleStateString() const;
    QString coolantStateString() const;
    // Re-announces every display string, e.g. after a language change.
    void retranslate();

    void setToolNumber(int toolNumber);
    void setSpindleSpeed(qreal spindleSpeed);
    void setFeedRate(qreal feedRate);
    void setMotionMode(QtGrbl::GrblGCodeState::MotionMode motionMode);
    void setPlaneSelect(QtGrbl::GrblGCodeState::PlaneSelect planeSelect);
    void setDistanceMode(QtGrbl::GrblGCodeState::DistanceMode distanceMode);
    void setFeedRateMode(QtGrbl::GrblGCodeState::FeedRateMode feedRateMode);
    void setUnitsMode(QtGrbl::GrblGCodeState::UnitsMode unitsMode);
    void setCoordinateSystem(int coordinateSystem);
    void setProgramMode(QtGrbl::GrblGCodeState::ProgramMode programMode);
    void setSpindleState(QtGrbl::GrblGCodeState::SpindleState spindleState);
    void setCoolantState(QtGrbl::GrblGCodeState::CoolantState coolantState);
    // A parsed [GC:] report; an invalid one invalidates the model and applies nothing.
    void apply(const QtGrbl::ModalState &state);

signals:
    void toolNumberChanged();
    void spindleSpeedChanged();
    void feedRateChanged();
    void motionModeChanged();
    void planeSelectChanged();
    void distanceModeChanged();
    void feedRateModeChanged();
    void unitsModeChanged();
    void coordinateSystemChanged();
    void programModeChanged();
    void spindleStateChanged();
    void coolantStateChanged();

protected:
    void parseData(const QByteArray &data) override;

private:
    int m_toolNumber;
    qreal m_spindleSpeed;
    qreal m_feedRate;
    MotionMode m_motionMode;
    PlaneSelect m_planeSelect;
    DistanceMode m_distanceMode;
    FeedRateMode m_feedRateMode;
    UnitsMode m_unitsMode;
    ProgramMode m_programMode;
    SpindleState m_spindleState;
    CoolantState m_coolantState;
    int m_coordinateSystem;
    bool m_wasValid = false;
};
} // namespace QtGrbl

static_assert(QtGrbl::ModalState{}.spindleState == QtGrbl::GrblGCodeState::SpindleStop
              && QtGrbl::ModalState{}.coolantState == QtGrbl::GrblGCodeState::CoolantOff
              && QtGrbl::ModalState{}.unitsMode == QtGrbl::GrblGCodeState::Millimeters
              && QtGrbl::ModalState{}.feedRateMode == QtGrbl::GrblGCodeState::PerMinute,
              "ModalState defaults must match GrblGCodeState's enums");
static_assert(QtGrbl::ModalState::SpindleOnCw == QtGrbl::GrblGCodeState::SpindleOnCW
              && QtGrbl::ModalState::SpindleOnCcw == QtGrbl::GrblGCodeState::SpindleOnCCW
              && QtGrbl::ModalState::SpindleStop == QtGrbl::GrblGCodeState::SpindleStop
              && QtGrbl::ModalState::CoolantMist == QtGrbl::GrblGCodeState::CoolantMist
              && QtGrbl::ModalState::CoolantFlood == QtGrbl::GrblGCodeState::CoolantFlood
              && QtGrbl::ModalState::CoolantOff == QtGrbl::GrblGCodeState::CoolantOff
              && QtGrbl::ModalState::CoolantMistAndFlood
                      == QtGrbl::GrblGCodeState::CoolantMistAndFlood,
              "ModalState's named values must match GrblGCodeState's enums");
