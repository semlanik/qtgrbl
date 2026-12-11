# Data models

## Response routing and validity

`GrblController` (hardware thread) passes status, `$G` and setting replies to
`GrblEngine::receiveReport()` by queued signal, which routes them by `GrblResponse` kind:
`[GC:` lines to `GrblGCodeState`, complete `<...>` reports to `GrblStatus`, and
`$n=` lines to `GrblSettingsModel::parseItemData()`, each as the raw line. Setting
numbers outside its table (grblHAL's `$356`...) are ignored, not wrapped. The console
also receives every line. During an owned operation, responses also feed `MachineSnapshot` or the probe
controller before normal UI parsing. This separate snapshot captures `$13`, modal
state, WCS/G92/TLO and a fresh Idle position; it converts reporting units to mm.

`src/grbl/grblabstractdatamodel.{h,cpp}` defines `parseRawData()`: identical raw
input is ignored; new input is stored, parsed, cleared on failure, then
`isValidChanged` is emitted. `isValid` means the raw buffer is nonempty.
`clear()` clears that buffer, not the derived model's cached property values.
UI code must respect validity rather than treating stale coordinates/modes as a
fresh machine report.

## Status and modal state

`src/grbl/QtGrbl/grblstatus.{h,cpp}` parses `<...>\r\n`, splitting state and fields
on `|`. State suffixes such as `Hold:0` are dropped before enum lookup.
Recognized fields are `MPos`, `WPos`, `WCO`, `FS` and `F` (feed without variable
spindle); the other GRBL 1.1 fields (`Bf`, `Ln`, `Pn`, `Ov`, `A`) are ignored
quietly, and unknown fields warn. Only the state decides validity: an unknown state
rejects the report and applies nothing, while a malformed optional field is
skipped with a warning. Fields are read into temporaries and applied together,
with one `posChanged` per report. Position fields use X/Y/Z and ignore extra
axes. Coordinates maintain `WPos = MPos - WCO` and `MPos = WPos + WCO`, using
the last position type to recompute the other. GRBL sends `WCO` only every
10-30 reports, so the derived position is flagged unknown (`mPosKnown`/
`wPosKnown`) until a `WCO` arrives, and both stay unknown until some report
carries a valid `MPos` or `WPos` (a malformed one keeps the last position); `clear()` (via `resetData()`) forgets the
cached offset and positions. Integration tests cover these cases. Snapshot calculations for
probing use explicit report-unit conversion; the UI status model displays the
controller's report units.

`grblgcodestate.{h,cpp}` parses `[GC:...]` with one constant token table
(code, field, value) and a `switch` on the field. `G40`/`G91.1` are accepted and
ignored (GRBL 1.1 never reports them). `F`, `S`, and `T` update feed rate, spindle speed and tool
number directly. Unknown tokens warn. A report without the closing `]` is
rejected. GRBL omits program flow (M0/M1/M2/M30) unless one is in effect and may
report both M7 and M8, so each report resets `programMode` to `ProgramRunning`
and builds `coolantState` (including `CoolantMistAndFlood`) from its tokens.
G38.2–G38.5 are motion modes; G54–G59 set `coordinateSystem`. `$G` carries no
tool length offset, so the model has none. The `*String` properties give the
code and a short name, or `-` while invalid, and also notify on `isValidChanged`.
Update the token table, the `switch` and the QML properties/notify signals
together when extending modal-state support.

## Settings

`grblsettingsmodel.{h,cpp}` owns raw received values and pending user edits.
One constant table, sorted by `$` code, describes the supported settings (type
`Bool`, `Int`, `Float` or `Mask`, name, unit, default); rows follow that order, and
values live in the model instance. `value(code)` returns GRBL's value only after it
has been received. QML delegates in `Settings/` use roles `type`, `data`,
`isValid`, `isChanged`, and the write-only `userValue` role. `userValue` text is
parsed as a C-locale number without group separators (`1,500` is rejected, not
read as 1500) and stored as a number. Empty, half-typed, negative (GRBL
rejects those) or out-of-range text, integers and masks above 255 (GRBL stores them in a
byte) or `$0` below 3 (error:6), counts as no edit, so
Apply never writes 0 for a cleared field. Only a reset (null) refreshes `data`,
so the field being typed in is not overwritten. Float edits are rounded to the precision
GRBL reports (0 decimals for `$30`/`$31`, else 3). An edit equal to the
controller's value is no edit, and a readback equal to the edit clears it
(emitting `hasChangesChanged`). Edits are written `$22` before `$20`: GRBL refuses `$20=1` while homing is
off, and that error would drop the rest of the batch. A malformed readback (`$100=abc`, a bool above
1, an integer outside 0–255) is ignored without changing anything. The QML fields also have
validators with a lower bound of 0, and 0–255 for integers and masks, all in
the C locale. Those validators still accept group separators, so the model is
the check that counts. On disconnect
`clear()` drops the received values and the staged edits and emits
`settingUpdated` for every code, so the jog controller falls back to unknown
travel (0) and the default feed.

`serialize(All)` combines edits with saved values; `Changed` emits edits only;
`Saved` emits only the controller's values. Values are stored without their
line ending. A row's `data` is the setting with any edited value in place, so a
redrawn delegate keeps its name and unit. `GrblEngine::applySettings()` hands the controller
changed lines, then `$$` to reread (asked again if a line is refused, since the
error discards the queue); it refuses (and the dialog's Apply is
disabled) unless GRBL is Idle or Alarm and no operation or stop is running. `saveSettings()` writes `serialize(All)`, CRLF-joined,
to the URL's local file.
Jog limits/feed react to `settingUpdated`; see [UI state](ui-state.md).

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
keeps 500 entries. User commands default to `Front`; a lone `?`, `!` or `~` is
sent as a realtime byte. Sent `?` is hidden; received status lines can be
filtered with `noStatus`. `save()` writes the records it holds (so at most the
newest 5000) through `QSaveFile`, one line each: timestamp, `>` sent or `<`
received, trimmed text with bytes outside printable ASCII (realtime commands,
stray CRs) written as `\xNN`. There is no continuous log file.

`ConsoleOutput.qml` reads the roles `type`, `timestamp` and `log`, and compares
`type` with the `GrblConsoleRecord.Command`/`Response`/`Status` enum (a QML
namespace in `grblconsolerecord.h`). Keep those names stable.
