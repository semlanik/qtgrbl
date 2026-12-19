# Controller-backend leak audit

Where code outside the controller backend knew the GRBL protocol, which task of the
selectable-backend plan removed it (or why it stays), and the state after the
implementation. Produced in Wave 0 and rechecked after it from:

```sh
rg -n '"\$[0-9A-Z#]|0x18|0x85|\[PRB|\[GC:|GrblResponse|GrblSerial|grblJobLineRefused|GrblLineBufferChars|"ALARM|alarmKeepsPosition|GrblController' src/grbl tests
```

The backend side (`grblcontroller.*`, now `machine/grblfamilybackend.*`; `grblserial.*`,
`grblresponse.h`, `grblpositiontracker.*`, `JogControl/grbljogsequencer.*`,
`JogControl/grblmachinereference.h`, `ProbeControl/grblprobesession.*`,
`ProbeControl/grblmachinesnapshot.*`) is GRBL by design and not listed row by row.

| Where | Leak | Task | Status |
| --- | --- | --- | --- |
| `grblengine.{h,cpp}` | owned `GrblController`, connected its signals, `receiveReport(GrblResponse)`, `attach(GrblSerial *)`, `"$H"`, `"$X"`, `"$G"` | I6, I7 | Done: `attach(MachineBackend *)`; `home()`, `unlock()`, `refreshModalState()`; `tests/backend` `engineLeakScan` checks the sources |
| `grblengine.cpp` | max rates and travel inputs read `GrblSettingsModel::value(110…132)` | I7 | Done: `setParameters(MachineParameters)` |
| `JogControl/grbljogcontroller.cpp` | wrote `$J=G21G91…`/`$J=G21G53…`; limits from `$130-$132` | I1, I7 | Done: `JogRequest` (formatted by `GrblParsers::formatJog()`) + `MachineParameters` |
| `JogControl/grblpositiontravel.cpp` | wrote `$J=G21G53Z…F…` | I1, I7 | Done: Travel-kind `JogRequest`s |
| `grblconnection.{h,cpp}` | included `grblserial.h`; `attach(GrblSerial *)`, `GrblSerial::Status` | I7 | Done: `attach(MachineBackend *)`, `Status` equal to `TransportStatus` |
| `grblconsole.cpp` | classified `?` and `<…>` itself | I7 | Done: the backend passes `isStatus`; Status records keep their direction |
| `src/grbl/main.cpp` | the `GrblSerial` singleton (`instance()`), wired serial ↔ console/engine | I7 | Done: `MachineBackendHost`; no serial singleton |
| `JobControl/grblgcodestatistics.cpp`, `ProbeControl/grblgcodecompensator.cpp` | `grblJobLineRefused()`, `GrblLineBufferChars`, GRBL G/M whitelist | I3 | Done: `JobRules`, `GrblParsers::jobLineRefused()`; `grblJobLineRefused()` stays as the GRBL-rules wrapper (`tests/jobfile`); `GrblLineBufferChars` stays the GRBL 1.1 rules' value and the statistics' default |
| `ProbeControl/grblheightmapstore.cpp` | WCS 54-59 only | I3 | Done: 54-59 and 591-593 through `Numeric::wcsWord()` |
| `grblstatus.cpp`, `grblgcodestate.cpp` | parsed `<…>` and `[GC:]` text | I1 | Done: `GrblParsers` + `apply()`; `parseRawData()` kept for tests |
| `grblsettingsmodel.cpp` | `$n=` parsing, built-in `$0-$132` table, `$22` before `$20` | I4, I6 | Done: descriptors + `SettingValue`, table in `machine/grblbuiltinsettings.cpp`, `parseItemData()` through `GrblParsers::parseSetting()`, Apply in the dialect's `writeOrder()`. Left: `serialize()` (`.sgrbl` export) keeps its own `$22`-before-`$20` order |
| `grblpositiontracker.cpp` | parsed `$22=` | I6 | Done: `MachineParameters::homingEnabled` (backend side) |
| `JogControl/grblmachinereference.h` | `alarmKeepsPosition()` 2, 4, 5 | I6 | Done: the tracker asks `GrblDialect::alarmEffect()`; `alarmKeepsPosition()` stays as the GRBL table both dialects build on |
| `grblerrorcodemapper.cpp`, `grblalarmcodemapper.cpp` | GRBL 1.1 texts only | I5 | Done: dialect texts (`machine/grblcodetexts.cpp`) + enumerated texts; `changed()` |
| `GCodeStateView.qml` | note `"$G"` | stays | the label of the GRBL family's command; fine for both dialects |
| `JobControl/JobView.qml` | "GRBL" line-buffer warning | I3 | Done: statistics' `dialectName`/`lineBufferChars`/`unmodelledLines` |
| `GrblStatusIndicator.qml`, `Main.qml`, `ProbeDialog.qml`, `GrblStateMachine.qml`, `GrblMessagePopup.qml` | QML singleton `GrblSerial` | stays | QML name of `GrblConnection`, kept (AGENTS.md: preserve QML names) |
| `grblactivity.h`, `PositionsView.qml`, `JobControl/grblgcodestatistics.{h,cpp}`, `qtgrblcommon.h`, `machine/grbl11dialect.cpp` | comments naming `GrblController` | I8 | Done: reworded. Left: `machine/grbldialect.h` (Wave 0 contract) and test comments still name `grblcontroller.cpp`/`GrblController` historically |
| `tests/statemachine` `jobRunTimeRow`, `tests/transport` `jogToRefusesGroupedNumber` | settings lines drove max rates/limits | T5, T4 | Done: also `setParameters()` |
| `tests/transport/test_probing_integration.cpp` | the `GrblSerial` singleton, `controller()` | I7 | Done: `TestSupport::serial(host)`, `TestSupport::familyBackend(host)` |
| `tests/review/test_review.cpp` (untracked) | private members of controller/serial | orchestrator | updated in the main tree at the gates |

Protocol knowledge that stays outside the backend by design: `qtgrblcommon.h` (line
cleaning and splitting as GRBL parses, `$H`/`$X` recognition, `GCodeStatePrefix`,
the GRBL 1.1 line limit), `GrblJogController`'s comment on the one-`0x85` rule, the
console's `\xNN` escaping of realtime bytes, and `GrblSettingsModel`'s `$<id>=`
export format.
