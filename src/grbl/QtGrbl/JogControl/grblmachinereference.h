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

#include <cstdint>

namespace QtGrbl {

// Whether GRBL's machine position can be trusted as homed, so that jogs may
// run to a margin inside the envelope [-travel, 0]. GRBL itself does not say:
// it is followed from the events below.
enum class MachineReference : uint8_t {
    NotHomed, // No $H since the power-up, a reboot, a lost position or a $22 change.
    Homed, // A $H was acknowledged and nothing since lost the position.
    // Homed; an ALARM: line that keeps the position (2, 4, 5) arrived, and
    // GRBL's Alarm state has not been reported yet.
    AlarmAnnounced,
    HomedInAlarm, // Homed, and GRBL is locked by such an alarm.
};

enum class MachineReferenceEvent : uint8_t {
    HomingDone, // $H acknowledged: the cycle has ended.
    Unlocked, // $X acknowledged: the alarm has ended.
    AlarmKeepsPosition, // ALARM:2 (soft limit, held first) or ALARM:4/5 (probe failure).
    AlarmLosesPosition, // Any other ALARM: code: hard limit, reset in motion, failed homing...
    AlarmEntered, // The reported state changed to Alarm.
    NotInAlarm, // The reported state changed to another one: no alarm (left).
    Rebooted, // A startup banner no reset of ours asked for: MPos starts at 0.
    HomingSettingChanged, // $22 changed, or was cleared by a disconnect.
};

constexpr const char *name(MachineReference state)
{
    switch (state) {
    case MachineReference::NotHomed:
        return "NotHomed";
    case MachineReference::Homed:
        return "Homed";
    case MachineReference::AlarmAnnounced:
        return "AlarmAnnounced";
    case MachineReference::HomedInAlarm:
        return "HomedInAlarm";
    }
    return "?";
}

constexpr const char *name(MachineReferenceEvent event)
{
    switch (event) {
    case MachineReferenceEvent::HomingDone:
        return "HomingDone";
    case MachineReferenceEvent::Unlocked:
        return "Unlocked";
    case MachineReferenceEvent::AlarmKeepsPosition:
        return "AlarmKeepsPosition";
    case MachineReferenceEvent::AlarmLosesPosition:
        return "AlarmLosesPosition";
    case MachineReferenceEvent::AlarmEntered:
        return "AlarmEntered";
    case MachineReferenceEvent::NotInAlarm:
        return "NotInAlarm";
    case MachineReferenceEvent::Rebooted:
        return "Rebooted";
    case MachineReferenceEvent::HomingSettingChanged:
        return "HomingSettingChanged";
    }
    return "?";
}

constexpr bool alarmKeepsPosition(int code)
{
    return code == 2 || code == 4 || code == 5;
}

constexpr MachineReference nextMachineReference(MachineReference state, MachineReferenceEvent event)
{
    using S = MachineReference;
    using E = MachineReferenceEvent;
    switch (event) {
    case E::HomingDone:
        return S::Homed;
    case E::AlarmLosesPosition:
    case E::Rebooted:
    case E::HomingSettingChanged:
        return S::NotHomed;
    case E::AlarmKeepsPosition:
        return state == S::Homed ? S::AlarmAnnounced : state;
    case E::AlarmEntered:
        // An Alarm with no ALARM: line before it is the lock after a
        // power-up with $22=1: the position starts at 0.
        if (state == S::AlarmAnnounced)
            return S::HomedInAlarm;
        return state == S::Homed ? S::NotHomed : state;
    case E::NotInAlarm:
    case E::Unlocked:
        // $X ends the alarm, even one whose Alarm report was never polled.
        return state == S::NotHomed ? S::NotHomed : S::Homed;
    }
    return state;
}

} // namespace QtGrbl
