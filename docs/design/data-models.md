# Data models

## Response routing and validity

`GrblFamilyBackend` (hardware thread) classifies each reply once (`GrblResponse`)
and parses it with `machine/grblparsers.*` under the dialect in effect:
status reports to `MachineStatus` (`statusReported`), `[GC:` lines to
`ModalState` (`modalStateReported`), `$n=` lines to `SettingValue`
(`settingReported`). `GrblEngine` connects them, queued, to
`GrblStatus::apply()`, `GrblGCodeState::apply()` and
`GrblSettingsModel::applySetting()`; the models no longer read GRBL text from the
backend. `parseRawData()` stays as parser + `apply()` (GRBL 1.1 dialect) for tests.
The console receives every line. During an owned operation, responses also feed
`MachineSnapshot` (the same parsers; `$13`, modal state, WCS/G92/TLO with the
identity's axis count, and a fresh Idle position, in mm) or the probe session.

The backend also derives `MachineParameters` through the dialect after each
`$n=` (`parametersChanged`): report inches (`$13`), soft limits (`$20`), homing
(`$22`: GRBL `== 1`, grblHAL bit 0), homing directions and seek rate
(`$23`/`$25`), steps/mm, max rates and travel (`$100`–`$132`). The engine, jog
controller, travel planner and `GrblPositionTracker` read these instead of
parsing `$22`/`$13` or looking up settings rows. Any disconnect resets them.

`src/grbl/grblabstractdatamodel.{h,cpp}` keeps an explicit validity flag:
`apply()` sets it and emits `isValidChanged` after every applied report, even
when validity stays true (`GrblStateMachine` runs its live transitions on it);
`clear()` emits it only when the model was valid. `parseRawData()` skips a line
equal to the last valid one. `clear()` does not reset the derived model's cached
property values. UI code must respect validity rather than treating stale
coordinates/modes as a fresh machine report.

## Status and modal state

`GrblParsers::parseStatus()` reads `<...>`, splitting state and fields
on `|`; `GrblStatus::apply()` (`grblstatus.{h,cpp}`) shows the result. The
dialect maps the state name (grblHAL `Tool` → Hold, keeping `stateName`); the
sub-state (`Hold:0`) is kept apart.
Recognized fields are `MPos`, `WPos`, `WCO`, `FS` and `F` (feed without variable
spindle); `A` is parsed for the backend's `$G` refresh and the probe snapshot,
not shown; the other GRBL 1.1 fields (`Bf`, `Ln`, `Pn`, `Ov`) and those the
dialect lists (`ignoresStatusField()`, grblHAL's extras) are ignored quietly, and
unknown fields warn. Only the state decides validity: an unknown state
rejects the report and applies nothing, while a malformed optional field is
skipped with a warning. Fields are read into temporaries and applied together,
with one `posChanged` per report. Position fields take X/Y/Z from three or more values and ignore extra
axes. Coordinates maintain `WPos = MPos - WCO` and `MPos = WPos + WCO`, using
the last position type to recompute the other. GRBL sends `WCO` only every
10-30 reports, so the derived position is flagged unknown (`mPosKnown`/
`wPosKnown`) until a `WCO` arrives, and both stay unknown until some report
carries a valid `MPos` or `WPos` (a malformed one keeps the last position); `clear()` (via `resetData()`) forgets the
cached offset and positions. Integration tests cover these cases. Snapshot calculations for
probing use explicit report-unit conversion; the UI status model displays the
controller's report units.

`GrblParsers::parseModalState()` reads `[GC:...]` with one constant token table
(code, field, value) and a `switch` on the field; `GrblGCodeState::apply()`
(`grblgcodestate.{h,cpp}`) shows it. `G40`/`G91.1` are accepted and
ignored (GRBL 1.1 never reports them). `F`, `S`, and `T` update feed rate, spindle speed and tool
number directly. Words the dialect lists (`ignoresModalWord()`, grblHAL's extras) are skipped
silently; other unknown tokens warn. A report without the closing `]` is
rejected. GRBL omits program flow (M0/M1/M2/M30) unless one is in effect and may
report both M7 and M8, so each report resets `programMode` to `ProgramRunning`
and builds `coolantState` (including `CoolantMistAndFlood`) from its tokens.
G38.2–G38.5 are motion modes; G54–G59 set `coordinateSystem` 54–59 and
G59.1–G59.3 (grblHAL) 591–593 (`wcsWord()`/`wcsFromWord()`, the one encoding of
the snapshot, height maps and the compensator). `$G` carries no
tool length offset, so the model has none. The `*String` properties give the
code and a short name, or `-` while invalid, and also notify on `isValidChanged`.
Update the parser's token table, the `switch`, `ModalState` and the QML
properties/notify signals together when extending modal-state support.

## Settings

`grblsettingsmodel.{h,cpp}` holds `SettingDescriptor` rows, the received values
and pending user edits. The backend sends the descriptors (`settingsDescribed`):
the dialect's built-in table (GRBL 1.1 `$0`–`$132`, `machine/grblbuiltinsettings.cpp`,
source texts with `translated = true`, translated when read so a language change
applies), or grblHAL's `$ES`/`$EG` descriptors with GRBL's translated name and
unit overlaid for GRBL's ids (type, options, decimals and limits stay from
`$ES`). A disconnect or a choice change sends the choice's built-in table again.
Rows follow the descriptors; a reported id without one becomes a `String` row
named `$<id>`. Types: `Bool`, `Bitfield`, `ExclusiveBitfield`, `RadioButtons`,
`AxisMask`, `Integer`, `Decimal`, `String`, `Password`, `IPv4`
(`GrblSettingsModel::SettingType`, equal to `SettingDescriptor::Type`).
`value(id)` returns the controller's number only after it was received. QML
delegates in `Settings/` use roles `type`, `data` (a `SettingData` gadget: `id`,
`code` as its former name, `name`, `unit`, `value`), `isValid`, `isChanged`, the
descriptor roles (`group`, `groupName`, `rebootRequired`, `options`, `decimals`)
and the write-only `userValue`. Unread rows show empty; decimals show the
reported text (`80.000`). `userValue` text is parsed as a C-locale number
without group separators (`1,500` is rejected, not read as 1500) and stored as
the setting's canonical text (decimals at its precision, `0`/`1` for Bool).
Empty, half-typed, negative or out-of-range text (the descriptor's limits; GRBL:
bytes at most 255, `$0` at least 3) counts as no edit, so Apply never writes 0
for a cleared field. Only a reset (null) or a choice (switch, labelled bits)
refreshes `data`, so the field being typed in is not overwritten. An edit equal
to the controller's value is no edit, and a readback equal to the edit clears it
(emitting `hasChangesChanged`). `changes()` gives the edits;
`GrblFamilyBackend::applySettings()` writes them in the dialect's `writeOrder()`
(`$22` before `$20`: GRBL refuses `$20=1` while homing is off, and that error
would drop the rest of the batch), then `$$`. A malformed readback changes
nothing. On every disconnect (`GrblEngine::forgetConnection()`, also a cancelled
handshake) `clear()` drops the received values, staged edits and undescribed rows
and emits `settingUpdated` for every code. String, Password and IPv4 text that is
not printable ASCII or that `grblLine()` would change (comments, `;`, `?`, `!`,
`~`, surrounding blanks) is no edit: the transport would send another value.
Known gap: `groupName`/`rebootRequired` are not shown in the view.

`serialize(All)` combines edits with saved values; `Changed` emits edits only;
`Saved` emits only the controller's values, all in the dialect's `writeOrder()`
(`setDialect()`, set by the engine on identification and disconnect; GRBL 1.1's
otherwise). Values are stored without their
line ending. A row's `data` is the setting with any edited value in place, so a
redrawn delegate keeps its name and unit. `GrblEngine::applySettings()` hands the backend
the changes, then `$$` to reread (asked again if a line is refused, since the
error discards the queue); it refuses (and the dialog's Apply is
disabled) unless GRBL is Idle or Alarm and no operation or stop is running. `saveSettings()` writes `serialize(All)`, CRLF-joined,
to the URL's local file.
Jog limits/feed follow `MachineParameters`; see [UI state](ui-state.md).

## Numeric display

`digitalnumberdisplay.{h,cpp}` rounds a finite value to `after` decimals and
gives the final strings: `integerText` (blank cells of `spacingSize` spaces, the
sign once it is below zero after rounding, digits, point) and `decimalText`, with
one `textChanged` signal. It supports 1–10 integer places and 1–9 fractional
places; anything else, or a value that does not fit, sets `fits=false` and the
QML shows dashes. Rounding carries into the integer part. This is display formatting only;
probe maps and machining calculations retain their separate double precision.
The state-machine suite covers these boundaries because the real jog panel uses
this display, including initially zero axis limits.

## Console and shared infrastructure

`grblconsole.{h,cpp}` is a `QAbstractListModel` over plain `Record` values
(type, timestamp, text) in a `std::deque`, plus input history. The newest 5000
records are kept (the oldest 500 are dropped at once); the input history
keeps 500 entries. User commands default to `Front` and go to the backend
(`sendConsoleCommand()`), which sends a lone `?`, `!` or `~` as a realtime byte.
The backend classifies its records (`commandSent`/`responseReceived` with
`isStatus`: the `?` poll and status reports); `noStatus` (default on) hides
them, shown they are `Status` records that keep their direction. `writeNote()`
adds the app's own records (the firmware mismatch warning), never sent. `save()` writes the records it holds (so at most the
newest 5000) through `QSaveFile`, one line each: timestamp, `>` sent or `<`
received, trimmed text. Serial records write bytes outside printable ASCII
(realtime commands, stray CRs) as `\xNN`; notes (`Record::serial` false) write
their printable characters, Latin-1 letters included, as UTF-8. There is no continuous log file.

`ConsoleOutput.qml` reads the roles `type`, `timestamp` and `log`, and compares
`type` with the `GrblConsoleRecord.Command`/`Response`/`Status` enum (a QML
namespace in `grblconsolerecord.h`). Keep those names stable.

## Code mappers

`GrblErrorCodeMapper` and `GrblAlarmCodeMapper` (QML singletons, GUI thread) keep
their API (`getString()`, `getDetails()`). They look up the identified dialect's
translated table (`machine/grblcodetexts.cpp`, contexts are the mappers' names;
GRBL 1.1 alarms 1–10, 10 from the firmware's CSV), then the connection's
enumerated `$EE`/`$EA` texts (English; grblHAL codes beyond GRBL's), then
"Unknown error/alarm". The engine sets the dialect on `identified` and the
descriptions on `codesDescribed`, and clears both on disconnect (back to GRBL
1.1's table). `changed()` follows those and a language change;
`GrblMessagePopup` re-reads on it.
