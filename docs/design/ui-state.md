# UI state and jogging

## Connection lifecycle

Source: `src/grbl/QtGrbl/GrblStateMachine/GrblStateMachine.qml`.

```text
disconnected -> connecting: openPort -> portReady (3 s) -> readStatus (1 s)
                                      -> identify (2 s) -> readSettings (4 s)
                                      -> readGCodeState -> connected
                           readStatus (Jog/Check) -> readSettings
                           readStatus (Run/Hold/Door/Home/Sleep) -> connected
connecting / connected -> disconnecting -> disconnected
```

`disconnected` refreshes ports and invalidates engine status/modal data.
`openPort` calls `serial.connectPort()` and follows `isConnectedChanged`.
`serial` is `GrblConnection`: the port opens in the hardware thread, and of
a quick Connect, Cancel, Connect only the last request's outcome is announced
(every attempt is answered, a failed one too).
`readStatus` polls status. A controller that was not reset on open may be busy:
Hold/Door/Sleep suspend GRBL's line processing, Home blocks it and Run rejects
`$$`. Then the machine connects at once with `queriesDeferred`, and `$$`/`$G` run on
the first entry to idle/alarm/jog/check. Idle or Alarm (`acceptsIdentify()`:
`$I` needs them, `system.c`) goes to `identify`, which calls `engine.identify()`
and advances on `engine.identified` or after `identifyDelay` (2 s). Jog/Check
skip it; `idle` and `alarm` entry call `identify()` later while not identified
(`identifyLate()`, after the deferred queries). `readSettings` (also the
`statusDelay` fallback without a valid report) asks for `$$` and advances on
`engine.settingsLoaded` or after `settingsDelay` (4 s); `readGCodeState` asks
for `$G` and waits for modal-state validity. QML only says what it wants: the
backend orders the queries (`$I` and the enumerations first, see
[Transport](transport.md#identification)), so a fallback cannot reorder them.
A 15 s deadline bounds the complete handshake (3 + 1 + 2 + 4 s of fallbacks and
the enumerations). Timeout closes the port and
returns to disconnected, retaining `connectionError` for the last-error panel.
Starting a new connection clears that error. Cancellation also works before
an open result; disconnecting handles an already-closed port without waiting
for a signal that will never arrive.

Connecting and connected both handle unexpected connection loss. Connected
entry starts status polling; exit clears settings and stops polling. Any
disconnect resets `identified`, `firmware` and `settingsLoaded`. Polling
continues in Hold so front-panel resume and state changes remain observable.

`stateForMachine()` maps Idle/Run/Alarm/Hold/Jog/Door/Check/Home/Sleep consistently
for initial and live states; an invalid report maps to unknown. Live transitions
listen to `grblStatus.isValidChanged`, emitted after parsing and on clear, rather
than an enum-only signal: reconnect can restore a valid Idle report without
changing the cached enum. A guard avoids reentering an unchanged state on every
poll. Idle-only controls remain disabled until a fresh valid Idle report.

Do not conflate transport status (`Idle`, `Busy`, `Error`, etc.), reported machine
state (`GrblStatus::GrblState`), and the QML lifecycle state. They serve different
purposes and do not always transition together. The root's `serial`, `engine`
and timing properties allow `tests/statemachine/` to exercise the actual QML
component with fake I/O and shorter waits, without rewriting the state graph.

## Firmware choice

`BackendSelection` (`machine/backendselection.{h,cpp}`, QML singleton) holds the
choice: `choices` (Auto, GRBL, grblHAL from `MachineBackendRegistry`), `selected`
/ `selectedIndex` (saved in `appearance.ini` as `connection/backend`, default and
unknown values `auto`), `detected` (display name of the identity's
`detectedDialectId`, empty until identified, cleared on disconnect) and
`mismatch` (a forced choice the controller contradicts: warning text, else
empty). Setting it calls `setDialectChoice()` on the backend, which accepts it
only while disconnected. The toolbar's `backendSelector` (`Main.qml`, 5 cells,
left of `portSelector`) follows `StatePolicy.allowed: "disconnected"`; a mismatch
colours it `Theme.redPencil`, shows the warning as its tooltip (a `HoverHandler`
on its cell, since the disabled selector gets no hover) and writes it to the
console once per connection. A forced choice wins over the detection: QtGrbl then
follows the chosen dialect. `GrblEngine.firmware` ("grblHAL 1.1f") is not shown
yet; it is empty for a compatibility-level grblHAL board (no `[FIRMWARE:]`) under
a forced grblHAL choice. The choice labels are not translated.

## Control policies and UI composition

`src/policystatemachine/PolicyStateMachine.qml` extends Qt's QML state machine
with `currentState`. `PolicyState.qml` registers named state entry/exit in
`StatePolicyCollection`, restoring the previous name on exit.

`statepolicy.{h,cpp}` implements attached `StatePolicy.allowed` and `.forbidden`
strings, split on `|` once when set. An empty allow list permits an item; otherwise any active
allowed state permits it. Any active forbidden state overrides that result.
Nested active states participate together. Policies set `QQuickItem::enabled`;
they do not gate C++ calls or change visibility. Evaluation occurs on policy
registration and changes to either policy string. State entry/exit updates are
coalesced into one queued evaluation after the complete state-machine step,
preventing temporary disablement (and lost button grabs) between two allowed
states such as Idle and Jog. Signal connections use the policy as sender and
collection as context; destroying a policy disconnects its callbacks. Expired policy pointers are pruned on add.

`src/grbl/QtGrbl/Main.qml` composes side toolbars, status/modal displays, jog
controls, console, file/settings/probe dialogs and the lifecycle state machine.
For new controls, bind the C++ action and applicable policy together. Reset
(soft reset) is enabled in every connected state: it is the only exit from Sleep and
the abort for homing. Hold covers idle, running, jog and unknown (not the
handshake, homing, door, sleep or check, where it does nothing). Resume covers hold and door (Door:0 awaits cycle start); the
console covers idle, alarm and check so `$C` can be left again. Focus returns
to the console when it moves to a control that edits no text, unless the
alarm/error popup, the settings dialog or the probe dialog is open (they take
focus, so Escape closes them, and give it back when closed); other text fields
keep it. A pressed control keeps focus until
released: losing it mid-press cancels a button's click and a held jog. The
console also takes focus back when it is enabled again (after a jog or a job),
so a released button never keeps it. The central
preview area shows `WorkEnvelopeView`: the tool at MPos (times 25.4 when
`jog.reportInches`, `$13`), clipped to the view; a zero or unknown travel
shows no envelope. The left panel's Work zero section holds Reset to 0,
Return to 0 and Find Z 0 in one row, idle only (`StatePolicy`), so the jog
section stays in view. Find Z 0 and Probe grid need `accessoriesOff`, a substate
of `idle` entered while the last `$G` reads `M5` and `M9`; `accessoriesOn` covers
a running spindle or coolant and an unread modal state. In Idle the modal state is
GRBL's output: QtGrbl sends no override bytes, and outputs switched elsewhere
(grblHAL keypads, MPG) reach `$G` through the backend's `A:`-triggered refresh. The poll transition's guard tests
`active`, since `currentState` then names the substate. Find Z 0 is also off
while `GrblEngine.busy` (Start or a scan reads the snapshot in Idle). It uses the plate thickness, probe distance,
feed and the clearance it retracts to from the probe dialog, which keeps each as
soon as it is edited (see
[Probing](probing.md)).

The left panel's last section is Positions (`JogControl/PositionsView.qml`)
over `GrblEngine.positions` (entries in machine mm). Save position calls
`GrblEngine::savePosition()`, which stores the reported MPos in mm
(`machinePosition()`) and refuses, with the error set, unless homed, Idle, not
busy and `mPosKnown`. The button follows `StatePolicy` "idle" on a wrapper and
needs `GrblEngine.homed`, `grblStatus.mPosKnown` and `!busy`. A row has the
name (a `TextField`, renamed on `editingFinished`; an empty name restores the
old one), Go, Keep (persistent) and delete (off for a kept row, unkeep first,
and while busy so rows keep their numbers), over two labelled lines: MPOS
(small, dimmed) over WPOS (MPos minus the current offset,
`grblStatus.mPos − wPos`), each X/Y/Z a letter and its value, in the report
units shown as MM/IN beside Save. The lines are a constant `Repeater` model, so
status polls only rebind their texts. Go follows `StatePolicy` "idle" on a wrapper; the button itself needs
no activity and an empty `GrblEngine.travelError(row)`: the planner
`goToPosition()` uses (`planPositionTravel()`: homed, limits known, the entry
within the envelope and not above the top, Z homing up, 1 mm above the plate,
clearance above the plate),
re-read whenever `travelRevision` changes (homing, a setting, the jog feed,
the probe configuration, the language). Its tooltip, hovered through a
`HoverHandler` beside it, says what is missing. When a `GoToPosition` activity
returns to None with `GrblEngine.error` empty (a cancel or failure leaves its
reason there first), `probeNowPopup` (a `GrblPopup` with a second button) asks
"Plate in place, clip on?": "Probe now" (the `accessoriesOff` policy and
`!busy`, as Find Z 0) calls `findZeroAtPosition()` for the entry travelled to,
"Not now" only closes. The two are separate operations: nothing is active
while the prompt is open, and the engine refuses Probe now if the tool has
moved since. Any refused action during the travel (e.g. another operation
started) sets the error too, so it suppresses the prompt: fail-safe, the user
can still press Find Z 0. The heading collapses the section (kept in
`appearance.ini`). The section is not part of the window's minimum height:
Save and the list live in the rest of the panel, the list in whole rows that
scroll, none at the minimum height. Each `SideToolbar` collapses with its
`BookmarkTab` (on the panel's inner edge; `collapsed` gives the panel zero
width, so the preview takes the space and the tab stays on the window edge).
A `SideToolbar` `footer` is fixed to the panel's bottom, one cell above the
window edge, and the content ends two cells above it while it is
visible. The right panel's Job section (`JobControl/JobView.qml`) holds file
selection, idle only: the button's text is the selected path, elided in the
middle, with the whole path in its tooltip (or "Select file…"), and View
file, an eye with a tooltip, is beside it. Start from… is on the next line. View file opens `JobFileDialog`, a list over `GrblEngine.job` bound
only while it is open (its cached lines and filter are dropped on close). Its
filter is a case-insensitive regular expression matched in the background
(`GrblJobFile::filter`, at most `MaximumFilterMatches` line numbers kept); the
rows switch to the matching lines when the pass ends. A line number, or Go to
line, clears the filter and centres and marks that line among all lines.
Below them, boxed like the G-code state panel ("File statistics", its note
READING n%, ERROR, or NO FILE), are the scan's statistics (dashes while no file
is scanned, each row capped at two wrapped lines with a tooltip for the full
text), counted as the backend would stream
the file under the `JobRules` in effect (the engine passes the backend's
`capabilitiesChanged` rules to `GrblJobFile`, which re-scans when they differ;
a scan keeps the rules it started with): commands, `$` lines, tools and M6, spindle, coolant, feed range,
G0/G1/G2-3/G38/G4 counts, a rough run time (feed moves at their F, G4,
G93; rapids at `GrblEngine.maxRates` (`MachineParameters`, `$110`–`$112`), once read, otherwise
"+ rapids"; no acceleration; G0 summed per group of moves by axes moved
and the furthest one, so sequential retracts and transits add up; "—" without
timed moves), units and programmed X/Y/Z extents (end points and
the outermost points of arcs, `Numeric::arcExtremes()`, shared with the
compensator; work coordinates, mm). `area` is the X/Y part for the probe dialog:
an axis counts only from the first time the file positions it
(`setStartUnknown()`), and `relativeStart` marks a file whose moves depend on
where the tool stood; `movesWorkZero` one that moves in X or Y after changing
their work zero itself (G92, G92.1, G10, a second system);
`coordinateSystem` is the first one it selects before them. A line the rules reject (GRBL 1.1h: unsupported G/M codes such as
M6, G81–G89, G41/G42, G43, G64; modal-group conflicts; repeated words; an
explicit G2/G3/G38.x without axis words; arcs without an in-plane axis;
negative F/N/P/S/T; T over 255) adds no moves or extents, and its modes
(G90/G91, G20/G21, plane, motion) do not apply, as in GRBL, and is flagged in
`jobWarnings`, which name the rules' `dialectName` (M6 still updates the
tool-change count and tool list so CAM intent stays visible; M7 stays accepted
for `ENABLE_M7` builds). grblHAL's rules (`machine/grbljobrules.cpp`) also accept
G59.1–G59.3, G61.1/G64, G43, G98/G99, G50/G51, M6 (counted as a tool change),
M56 and M62–M68, the letters E, H, Q and the identity's extra axes; G5/G5.1,
G33, G73, G76 and G81–G89 are accepted but not modelled: such lines (and the
axis-only lines of a canned cycle) count in `unmodelledLines`, a warning, and add
no moves, times or extents. Known limits: a canned cycle leaves the tracked
position unchanged; extra-axis words are accepted but not modelled. A file over
the job limits (`GrblMaximumJobFileSize`, `GrblMaximumJobLines`) or with lines
the backend refuses (`GrblParsers::jobLineRefused()`: over the rules'
`lineLimit`, shown as `lineBufferChars`, or a NUL byte; `grblJobLineRefused()`
in `qtgrblcommon.h` is its GRBL 1.1 wrapper) is flagged, since Start would
refuse it. Only regular files are selected or
scanned: a device or FIFO could block or never end. The scan and filter run in
the background, one at a time (`GrblJobFile::startTask()`), tracked by explicit
`ScanPhase` and `FilterPhase` enums; a new selection cancels the old within a
64 KiB read (and `match()` checks cancel on every line). Sparse index entries
are placed every `IndexStride` lines or `IndexByteStride` bytes so GUI-thread
`chunk()` reads stay bounded even on giant newline-less lines. `GrblJobFile`
watches the selected file and its directory with a 200 ms debounce
(`QFileSystemWatcher`, without letting unrelated directory traffic postpone a
pending check), and `Main` calls `refresh()` on window activation for remote
shares; `chunk()` and `match()` also re-check size and mtime as a fallback.
`JobFileDialog` and `GrblSettingsView` are modal `Popup`s so dismissing them
outside cannot click controls underneath. `ProbeDialog` is modal only while
`!GrblEngine.busy`: while probing it lets presses through, so the toolbar's
Hold, Resume and Reset stay reachable, and Escape or Close hide it while the
probing goes on (shown in the Operation panel); it can be opened again at any
time, its settings disabled while busy. Select file follows
`StatePolicy` "idle" on a wrapper and `GrblEngine.busy` on the button, as Find
Z 0.
Side panels do not scroll. The window's `minimumHeight` is the larger of
the two panels' minimums (`SideToolbar.heightFor()`): the left panel's is all
its sections down to Jog (Positions below it takes only leftover room); the
right panel's is its sections with the work log at
`ConsoleOutput.minimumHeight` (heading, buttons and five rows).
Above the work log, "Tools" (`ToolsSection.qml`) folds away helpers that need no
state policy: "Probe surface…", enabled once a job file is read or while a probe
runs (see [Probing](probing.md)), and Import PCB…; a click on its heading shows them, and `toolsCollapsed` in
`appearance.ini` keeps the choice, folded at first. Open, it takes up to three
of the log's five fewest rows, so the minimum height stays.
The work log is the right panel's last section and takes the rest of its
height (`SideToolbar.availableHeight`) in whole rows; its records scroll.
The right panel's footer is `OperationView`, a boxed "Operation" panel:
`connectionError`, else `GrblEngine.error`, else what runs, by
`GrblEngine.activity` (`GrblActivity`: the job's file name, the grid scan,
Find Z 0 or "Moving to" the saved position's name, one line elided in the
middle), then the progress bar (scan or job)
and Cancel. The bar follows `jobProgress`, estimated time done ÷ total for a
job. While an operation runs the note shows `GrblEngine.elapsedSeconds` and,
when `remainingSeconds` ≥ 0, the time left and the finish time
(`00:12:34 · ≈ 25 min (14:35)`, formatted by `Duration.js`); otherwise it
says CONNECTION or ERROR. The engine's clock starts when the activity leaves
`None` and keeps its final value; time in Hold or Door counts in elapsed but
not in the speed factor (run time ÷ estimated time done) that scales the
job's remaining estimate. A grid scan uses its probe progress; Find Z 0 and
travel show elapsed only (a scan's progress counts once its session is busy,
not a stored map's). Remaining shows after 2 % and 30 s of run time; from
99 h on it reads "> 99 h" without a finish time. `BlueprintPanel` elides a
note too long for the room after its title. It is always shown at
one height: dashes stand in for the note and text, the bar is empty and Cancel
is disabled while nothing runs. With `keepFooter` (the right panel sets it
while an operation runs or an error is shown) a collapsed panel keeps its
footer, laid over the preview where the panel was.
The main window is frameless (`Qt.FramelessWindowHint`): `WindowControls` draws
minimize, maximize/restore and close at the top right, the top grid row
(`windowMoveArea`) moves the window and double-click maximizes, and edge
handles resize it while not maximized. Side panel groups other than the two
boxed views carry a `BlueprintSection` heading.

## Job recovery

`GrblEngine.recovery` (`GrblJobRecovery`, `JobControl/grbljobrecovery.*`, GUI
thread) keeps the checkpoint of the running or last interrupted job in
`AppDataLocation/job-checkpoint.json` (`grbljobcheckpoint.*`: versioned JSON via
`QSaveFile`, file size/mtime/SHA-256, start frame, compensation, last
acknowledged and safe resume lines, stop position). It follows the backend's job
signals only: `jobStarted` writes a `running` checkpoint, line updates are
written at most every 2 s, an interruption writes at once, completion removes
it, and `GrblEngine` shutdown flushes it. A `running` checkpoint found at startup
is a `HostLost` interruption. Planning (`preview()`), the nearest-move search
(stop or current position, one candidate per Z level; a checkpoint's current
position is the machine position in the job's start frame, since a stop's reset selects
G54; the stop position is searched in the frame of the line acknowledged when it was
reported, among moves of that same frame, and not at all when the next command changes the
frame or no source line of a recovery (any start line) was acknowledged yet) and file hashing run on
its own one-thread pool with generation counters and cancel flags; `start()`
re-checks the file (again whenever its size or time changed) and emits
`startRequested`, which the engine turns into
`startFrom()`. Nothing starts automatically.

`JobView` shows an "Interrupted" strip (Recover…, Discard) while
`recovery.available`, and *Start from…* (not busy, file ready; the dialog
lists what blocks a start). `JobRecoveryDialog`
(modal) shows the stop, blockers (not connected/idle, homing needed, file
missing or changed, compensation off, map needing re-bind), the line (suggested,
previous retract, picked in `JobFileDialog` via `pickingLine`, or nearest),
safe Z, approach margin, plunge feed, spin-up and the `M0` pause, the plan's
warnings and the laser-mode (`$32=1`) warning; its Start follows `StatePolicy`
"idle". `JobFileDialog`'s *Start from this line…* opens it in from-line mode.
`OperationView` shows "Running %1 (from line %2)". Tests:
`tests/jobrecovery/`, `tests/transport/test_job_recovery_integration.cpp`,
`tests/statemachine/test_recoveryui.cpp`.

## Jogging

`JogControl/grbljogcontroller.{h,cpp}` builds `JogRequest`s (Interactive kind),
which the backend formats (`GrblParsers::formatJog()`) to three decimal places,
with feed `F`. Its limits, feed default and report units come from
`MachineParameters` (`setParameters()`), never from settings rows. The
direction buttons send relative `$J=G21G91` moves:
before homing, machine coordinates are only the power-up position (MPos 0). A
button jog runs until released and covers the axis travel (settings
130/131/132), or 10 mm while the travel is unknown. Once homed (a `$H`
acknowledged with `$22` set, until a position-losing alarm, the power-up lock,
a `$22` change or a disconnect; `$X` alone does not count), or whenever soft
limits are on (`$20=1`: GRBL then refuses, with error:15, any jog target
outside the envelope, homed or not), it stops a margin inside GRBL's envelope
[-travel, 0]. ALARM:2 (soft limit) and ALARM:4/5 (probe failure, e.g. Find
Z 0 out of reach) keep the position, so they keep "homed"; any other ALARM:
code, an Alarm state with no ALARM: line before it (the power-up lock), or
a reboot (a startup banner no 0x18 of ours asked for, even while already in
Alarm) clears it. These rules are one explicit state (`MachineReference` in
`JogControl/grblmachinereference.h`: NotHomed, Homed, AlarmAnnounced,
HomedInAlarm) moved by `nextMachineReference()`, whose whole state × event
table `machineReferenceTransitions` tests. The backend's `GrblPositionTracker`
holds that state, fed by replies (status state names), acknowledgements and
`MachineParameters::homingEnabled` (`$22` as the dialect reads it); which alarms
keep the position is the dialect's `alarmEffect()` (GRBL 2, 4, 5; grblHAL also
12–14; unknown codes lose it); the jog controller reads the engine's mirrors `homed()`
and `homingEnabled()`.
The margin is 1 mm, or a quarter of a travel shorter than 4 mm. It is measured from the reported
MPos (converted from inches when `$13` is set); an axis already at that edge
does not move. "Jog to" sends absolute `$J=G21G53` machine coordinates; the
envelope limits it shows are negative travel and minus that margin (both 0 when the travel
is 0 or unknown). The homing seek rate (`$25`) supplies the feed when it changes,
so a typed feed stays until then (fallback 250, also for `$25=0` or unknown:
GRBL rejects F0). A "Jog to" field
with a group separator (`1,500`) is invalid, and the controller refuses a target
that is not a plain number rather than read it as 0. "Jog to" is
refused, and its button disabled, until `jog.limitsKnown` (all of `$130`–`$132`
positive). Direction flags reject opposing directions on one axis. The
buttons follow the work-envelope view: Left/Right are −X/+X, Back/Front (the
up/down arrows) are +Y/−Y, Up/Down are +Z/−Z. There is no per-axis inversion
setting yet.

The jog panel permits both idle and jog, keeping pressed-button handling
available while the machine jogs. `jogImpl()` permits Idle or Jog machine states
as last shown and hands the request to `GrblEngine::sendJog()`; timing is
`GrblJogSequencer`'s, in the hardware thread, which checks the state again.
Targets are millimetres, so the jog selects G21; GRBL restores modal units after.
`GrblJogSequencer` runs a per-jog state machine (`Idle`, `AwaitingAck`,
`CancelBeforeAck`, `Active`, `Cancelling`) so GRBL sees at most one `0x85` per
jog: in GRBL 1.1h, finishing a cancelled jog runs `st_reset() -> st_go_idle() ->
delay_ms($1)` before setting `STATE_IDLE`, so a second `0x85` landing in that
window leaves `EXEC_MOTION_CANCEL` to run in `STATE_IDLE` and traps GRBL in
`protocol_exec_rt_suspend()`. `GrblFamilyBackend::jog()` refuses presses while
disconnected, owned by a session/stop, or in `Error`/`Alarm`/`Unknown` so an
unaccepted line cannot leave the sequencer awaiting an `ok`. A release before
the jog's `ok` withdraws the exact queued `$J=` line (e.g. behind a `G4` dwell)
without sending `0x85`, or otherwise waits in `CancelBeforeAck` and sends one
`0x85` on `ok` — or on a `Jog` status report if `ok` was lost (`Cancelling`).
Once `Cancelling`, further presses and releases are ignored (no second `0x85`
and no delayed queued jog) until a fresh non-`Jog` status report returns
`Active`/`Cancelling` to `Idle`; status polling stays active while `Cancelling`
and every status report is forwarded to the sequencer. A feed hold (`!`) moves
an in-flight jog to `Cancelling` (or keeps `CancelBeforeAck` if still unacked,
so Resume cannot run a released jog uncancelled) without sending `0x85`, and
`cancel()` in `Idle` sends `0x85` only when GRBL reported `Jog`. A failed line
(`error:`), `ALARM:`, stop, reset, reboot or disconnect clears any unacked jog
and returns to `Idle`.
