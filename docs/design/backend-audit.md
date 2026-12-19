# Controller-backend leak audit

Where code outside the controller backend knows the GRBL protocol, and which task of the
selectable-backend plan removes it (or why it stays). Produced in Wave 0 from:

```sh
rg -n '"\$[0-9A-Z#]|0x18|0x85|\[PRB|\[GC:|GrblResponse|GrblSerial|grblJobLineRefused|GrblLineBufferChars|"ALARM|alarmKeepsPosition|GrblController' src/grbl tests
```

The backend side (`grblcontroller.*` → `machine/grblfamilybackend.*`, `grblserial.*`,
`grblresponse.h`, `grblpositiontracker.*`, `JogControl/grbljogsequencer.*`,
`JogControl/grblmachinereference.h`, `ProbeControl/grblprobesession.*`,
`ProbeControl/grblmachinesnapshot.*`) is GRBL by design and not listed row by row.

| Where | Leak | Task | Resolution |
| --- | --- | --- | --- |
| `grblengine.{h,cpp}` | owns `GrblController`, connects its signals, `receiveReport(GrblResponse)`, `attach(GrblSerial *)`, `"$H"`, `"$X"`, `"$G"` | I6 (rename), I7 | engine holds `MachineBackend *`; requests become `home()`, `unlock()`, `refreshModalState()` |
| `grblengine.cpp` | max rates and travel inputs read `GrblSettingsModel::value(110…132)` | I7 | `setParameters(MachineParameters)` |
| `JogControl/grbljogcontroller.cpp:43-64` | writes `$J=G21G91…`/`$J=G21G53…`; limits from `$130-$132` | I1 (`formatJog`), I7 | `JogRequest` + `MachineParameters` |
| `JogControl/grblpositiontravel.cpp:101-114` | writes `$J=G21G53Z…F…` | I1, I7 | Travel-kind `JogRequest`s |
| `grblconnection.{h,cpp}` | includes `grblserial.h`; `attach(GrblSerial *)`, `GrblSerial::Status` | I7 | `attach(MachineBackend *)`, `TransportStatus` (equal values, `static_assert`) |
| `grblconsole.cpp:82-98` | classifies `?` and `<…>` itself | I7 (+ `tests/console`) | backend passes `isStatus` |
| `src/grbl/main.cpp:58-72` | `GrblSerial::instance()`, wires serial ↔ console/engine | I7 | `MachineBackendHost` |
| `JobControl/grblgcodestatistics.cpp:393-398`, `ProbeControl/grblgcodecompensator.cpp:140` | `grblJobLineRefused()`, `GrblLineBufferChars`, GRBL G/M whitelist | I3 | `JobRules`; `grblJobLineRefused()` stays as the GRBL-rules wrapper (`tests/jobfile`) |
| `ProbeControl/grblheightmapstore.cpp:111` | WCS 54-59 only | I3 | 54-59 and 591-593 |
| `grblstatus.cpp`, `grblgcodestate.cpp` | parse `<…>` and `[GC:]` text | I1 | `GrblParsers` + `apply()` |
| `grblsettingsmodel.cpp` | `$n=` parsing, built-in `$0-$132` table, `$22` before `$20` | I4, I6 | descriptors + `SettingValue`; write order in the dialect |
| `grblpositiontracker.cpp` | parses `$22=` | I6 (+ `tests/response`) | `MachineParameters::homingEnabled` |
| `JogControl/grblmachinereference.h:93` | `alarmKeepsPosition()` 2, 4, 5 | I6 | `GrblDialect::alarmEffect()` |
| `grblerrorcodemapper.cpp`, `grblalarmcodemapper.cpp` | GRBL 1.1 texts only | I5 | `grblErrorText()/grblAlarmText()` + enumerated texts |
| `GCodeStateView.qml:31` | note `"$G"` | stays | the label of the GRBL family's command; fine for both dialects |
| `JobControl/JobView.qml:187` | "GRBL" line-buffer warning | I3 | statistics' `dialectName`/`lineBufferChars` |
| `GrblStatusIndicator.qml`, `Main.qml`, `ProbeDialog.qml`, `GrblStateMachine.qml`, `GrblMessagePopup.qml` | QML singleton `GrblSerial` | stays | QML name of `GrblConnection`, kept (AGENTS.md: preserve QML names) |
| `grblactivity.h:33`, `PositionsView.qml:103`, `JobControl/grblgcodestatistics.cpp:393` | comments naming `GrblController` | I8 | reworded |
| `tests/statemachine` `jobRunTimeRow`, `tests/transport` `jogToRefusesGroupedNumber` | settings lines drive max rates/limits | T5, T4 | also `setParameters()` |
| `tests/transport/test_probing_integration.cpp` | `GrblSerial::instance()`, `controller()` | I7 | `TestSupport::serial(host)`, `familyBackend(host)` |
| `tests/review/test_review.cpp` (untracked) | private members of controller/serial | orchestrator | updated in the main tree at the gates |

I8 updates this table to the final state.
