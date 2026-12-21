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

#pragma once

#include "../ProbeControl/grblnumeric.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QMetaType>
#include <QSet>
#include <QString>
#include <QStringList>

#include <array>
#include <cstdint>
#include <limits>
#include <optional>

namespace QtGrbl {

// The vocabulary the UI, the engine and the GUI models share with any controller backend
// (design: docs/superpowers/specs/2026-12-19-selectable-controller-backend-design.md, §5.1).
// Everything here is a plain value: it crosses from the hardware thread to the GUI thread in
// queued signals.

// The machine state every backend maps its own states onto. The values equal
// GrblStatus::GrblState (static_assert in grblstatus.h), so the StatePolicy names stay.
enum class MachineState : uint8_t {
    Idle,
    Run,
    Hold,
    Jog,
    Alarm,
    Door,
    Check,
    Home,
    Sleep,
    Invalid = 255
};

// The transport's state for the status indicator; equals GrblSerial::Status.
enum class TransportStatus : uint8_t {
    Unknown, // Not connected
    Idle, // No command in flight
    Busy, // A command awaits its reply
    Error, // An error was reported; clear it to go on
    Alarm // An alarm was reported; a reset is required
};

struct MachineIdentity
{
    // The dialect in use ("grbl", "grblhal"); empty while not identified.
    QString dialectId;
    // What the banner or [FIRMWARE:] says, whatever dialect is forced.
    QString detectedDialectId;
    QString firmware; // "Grbl", "grblHAL"
    QString version; // "1.1h"
    QString build; // "20190825"
    QStringList options; // [OPT:] letters and [NEWOPT:] tokens
    QString axes = QStringLiteral("XYZ"); // [AXS:] letters, else XYZ
};

// What a job may contain for the dialect in effect. Codes are G or M code × 10
// (G38.2 → 382, M6 → 60), as GCodeStatisticsBuilder counts them.
struct JobRules
{
    QString dialectName = QStringLiteral("GRBL 1.1"); // For warnings.
    int lineLimit = 79; // Effective characters the controller keeps per line.
    int commandLimit = 126; // Transport cap, with room for realtime bytes.
    QHash<int, int> gModalGroups; // G code × 10 → modal group.
    QHash<int, int> mModalGroups; // M code × 10 → modal group.
    QSet<int> unmodelledCodes; // G code × 10 accepted but not modelled by statistics.
    QString valueLetters = QStringLiteral("FIJKLNPRSTXYZ"); // Accepted non-G/M letters.
};

struct MachineCapabilities
{
    int coordinateSystems = 6; // G54-G59, or 9 with G59.1-G59.3.
    bool jogCancel = true;
    bool settingDescriptions = false; // $ES/$EG
    bool codeDescriptions = false; // $EA/$EE
    JobRules job;
};

// Spindle on (either direction), flood, mist: what a report's A: and a [GC:] are
// compared on. Inline: test_probecontroller compiles the parsers without the library.
struct OutputState
{
    bool spindle = false;
    bool flood = false;
    bool mist = false;
};

inline constexpr bool operator==(const OutputState &a, const OutputState &b)
{
    return a.spindle == b.spindle && a.flood == b.flood && a.mist == b.mist;
}

inline constexpr bool operator!=(const OutputState &a, const OutputState &b)
{
    return !(a == b);
}

struct Accessories
{
    bool spindleCw = false;
    bool spindleCcw = false;
    bool flood = false;
    bool mist = false;
    bool toolChangePending = false;

    constexpr OutputState outputs() const { return { spindleCw || spindleCcw, flood, mist }; }
};

// One status report. Positions are XYZ in report units; extra axes are dropped.
struct MachineStatus
{
    MachineState state = MachineState::Invalid; // Invalid for an unknown state name.
    int subState = -1;
    QByteArray stateName; // As reported ("Tool"), for display and diagnostics.
    std::optional<Numeric::Position> machinePosition;
    std::optional<Numeric::Position> workPosition;
    std::optional<Numeric::Position> workOffset;
    std::optional<double> feed;
    std::optional<double> spindle;
    // Absent field: nullopt, unknown. GRBL 1.1 sends A: only with Ov: (every 10th to
    // 20th report, and the one after an output change), grblHAL also on a change;
    // neither means "off" by leaving it out.
    std::optional<Accessories> accessories;
};

// The parser state ([GC:]) as GrblGCodeState shows it. The enum values equal
// GrblGCodeState's enums (static_assert in grblgcodestate.h).
struct ModalState
{
    // Values of spindleState and coolantState (GrblGCodeState's enums, static_assert
    // in grblgcodestate.h).
    static constexpr int SpindleOnCw = 0;
    static constexpr int SpindleOnCcw = 1;
    static constexpr int SpindleStop = 2;
    static constexpr int CoolantMist = 0;
    static constexpr int CoolantFlood = 1;
    static constexpr int CoolantOff = 2;
    static constexpr int CoolantMistAndFlood = 3;

    bool valid = false;
    int motionMode = 0; // GrblGCodeState::MotionMode
    int planeSelect = 0; // GrblGCodeState::PlaneSelect
    int distanceMode = 0; // GrblGCodeState::DistanceMode
    int feedRateMode = 1; // GrblGCodeState::FeedRateMode
    int unitsMode = 1; // GrblGCodeState::UnitsMode
    int programMode = 0; // GrblGCodeState::ProgramMode
    int spindleState = SpindleStop; // GrblGCodeState::SpindleState
    int coolantState = CoolantOff; // GrblGCodeState::CoolantState
    int coordinateSystem = 54; // 54-59, 591-593 for G59.1-G59.3
    int toolNumber = 0;
    double feedRate = 0;
    double spindleSpeed = 0;

    constexpr OutputState outputs() const
    {
        return { spindleState == SpindleOnCw || spindleState == SpindleOnCcw,
                 coolantState == CoolantFlood || coolantState == CoolantMistAndFlood,
                 coolantState == CoolantMist || coolantState == CoolantMistAndFlood };
    }
};

struct SettingValue
{
    int id = -1;
    QString value;
};

struct SettingGroup
{
    int id = 0;
    int parent = 0;
    QString name;
};

struct SettingDescriptor
{
    enum class Type : uint8_t {
        Bool,
        Bitfield,
        ExclusiveBitfield,
        RadioButtons,
        AxisMask,
        Integer,
        Decimal,
        String,
        Password,
        IPv4
    };
    int id = -1;
    int group = 0;
    QString name;
    QString unit;
    Type type = Type::String;
    QStringList options; // Labels for bitfield, radio and axis-mask types.
    int decimals = 0; // From a format such as "#0.000"; 0 for integers.
    int maximumLength = 0; // From a format such as "x(32)"; 0 when unlimited.
    std::optional<double> minimum;
    std::optional<double> maximum;
    bool rebootRequired = false;
    bool translated = false; // Name and unit come from the app's translated table.
};

struct CodeText
{
    QString message;
    QString details;
};
// Per connection, from $EA/$EE: code → text, as the firmware sends it.
using CodeDescriptions = QHash<int, CodeText>;

// What the app needs from the settings, in mm and mm/min. An axis value <= 0 is unknown.
struct MachineParameters
{
    bool reportInches = false; // $13
    bool softLimits = false; // $20
    bool homingEnabled = false; // $22 as the dialect reads it
    int homingDirectionMask = 0; // $23
    double homingSeekRate = 0; // $25, the default jog feed
    std::array<double, 3> stepsPerMm{}; // $100-$102
    std::array<double, 3> maxRate{}; // $110-$112
    std::array<double, 3> maxTravel{}; // $130-$132
};

// Motion the jog and travel controllers ask for; the backend writes the command.
struct JogRequest
{
    // Interactive: GrblJogController's buttons ("$J=G21G91 X-10.000 F250.000").
    // Travel: planPositionTravel()'s steps ("$J=G21G53Z-1.000000F500.000000").
    enum class Kind : uint8_t { Interactive, Travel };
    enum class Mode : uint8_t { Incremental, MachineAbsolute };
    Kind kind = Kind::Interactive;
    Mode mode = Mode::Incremental;
    std::array<std::optional<double>, 3> axes; // mm
    double feed = 0; // mm/min
};

// How a job starts (design: docs/superpowers/orchestrator/2026-12-20-job-recovery, §5.1).
// The default is a normal start of the whole file. Lengths mm, feeds mm/min, work
// coordinates of the entry's coordinate system.
struct JobStart
{
    // 1-based source line; 1 = the whole file.
    int startLine = 1;
    // Work Z for the retract and the XY travel; NaN = the plan's default.
    double safeZ = std::numeric_limits<double>::quiet_NaN();
    // Rapid down to the entry Z plus this, then feed.
    double approachMargin = 1.0;
    double plungeFeed = 100; // > 0
    double spinupSeconds = 2.0; // 0..30, G4 after M3/M4
    bool pauseBeforePlunge = true; // M0 above the entry, spindle off
    // The coordinate system the original job started in; 0 = the fresh snapshot's.
    int coordinateSystem = 0;
    // The checkpoint's line-1 G92 offset and TLO, and on which axes they are the start
    // frame (bit 0 X, 1 Y, 2 Z; Z covers G92 Z and TLO; needs homing). 0 = all axes start
    // from the fresh snapshot's frame.
    Numeric::Position startG92{ };
    double startTlo = 0;
    int restoreAxes = 0;
    // Recovery: the starting WCS's offset when the job started. X/Y of the fresh offset
    // must match it; unset for starts from a line without a checkpoint.
    std::optional<Numeric::Position> expectedWcsOffset;
    // Recovery: the SHA-256 (lower-case hex) of the file as checked; the backend refuses
    // other bytes. Empty: not checked (start from a line, a changed file the user accepted).
    QByteArray expectedSha256;

    bool isResume() const { return startLine > 1; }
    // A resume, or a recovery from line 1 that still needs the WCS, frame and machine
    // checks. JobStart{} is neither: a normal start stays byte-identical.
    bool isRecovery() const
    {
        return isResume() || coordinateSystem != 0 || restoreAxes != 0
            || expectedWcsOffset.has_value();
    }
};

// Why a job that sent lines ended unfinished.
enum class JobInterruption : uint8_t {
    Stopped, // stop(), cancelOperation()
    ControllerAlarm, // ALARM: line or Alarm report
    ControllerError, // error:, unexpected ok, refused line, timeout, queue cleared
    ControllerReset, // a welcome banner (reboot, power) or the user's Reset
    Disconnected,
    AppClosing, // MachineBackend::shutdown()
};

// Emitted just before a job's first line is sent.
struct JobStartReport
{
    QString path;
    int startLine = 1;
    int sourceLines = 0; // The file's last source line number.
    int coordinateSystem = 54; // The job's starting WCS (JobStart's, else the snapshot's).
    Numeric::Position wcsOffset{ }; // That WCS's offset, mm.
    // The frame at the file's line 1, mm: per axis the restored start frame or the fresh
    // snapshot's (ResumePlan::lineOneG92/lineOneTlo). A full job: the snapshot's.
    Numeric::Position g92{ };
    double tlo = 0;
    bool homed = false;
    bool compensated = false;
    // A recovery: a preamble restoring the entry frame runs before the first source line.
    bool recovery = false;
    QString dialectId;
};

// Registers every type above for queued connections. Idempotent.
void registerMachineTypes();

} // namespace QtGrbl

Q_DECLARE_METATYPE(QtGrbl::MachineState)
Q_DECLARE_METATYPE(QtGrbl::TransportStatus)
Q_DECLARE_METATYPE(QtGrbl::MachineIdentity)
Q_DECLARE_METATYPE(QtGrbl::JobRules)
Q_DECLARE_METATYPE(QtGrbl::MachineCapabilities)
Q_DECLARE_METATYPE(QtGrbl::MachineStatus)
Q_DECLARE_METATYPE(QtGrbl::ModalState)
Q_DECLARE_METATYPE(QtGrbl::SettingValue)
Q_DECLARE_METATYPE(QtGrbl::SettingGroup)
Q_DECLARE_METATYPE(QtGrbl::SettingDescriptor)
Q_DECLARE_METATYPE(QtGrbl::CodeText)
Q_DECLARE_METATYPE(QtGrbl::MachineParameters)
Q_DECLARE_METATYPE(QtGrbl::JogRequest)
Q_DECLARE_METATYPE(QtGrbl::JobStart)
Q_DECLARE_METATYPE(QtGrbl::JobInterruption)
Q_DECLARE_METATYPE(QtGrbl::JobStartReport)
