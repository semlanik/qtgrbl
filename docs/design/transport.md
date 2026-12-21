# Transport and command flow

Sources: `src/grbl/QtGrbl/grblserial.{h,cpp}`, `machine/grblfamilybackend.{h,cpp}`
(hardware thread), `machine/grbl{11,hal}dialect.cpp`, `grblengine.{h,cpp}` and
`grblconnection.{h,cpp}` (GUI facades), `src/grbl/qtgrblcommon.h`;
[probing](probing.md) describes owned operations.

`GrblFamilyBackend` (the `MachineBackend` of the GRBL family; it replaced
`GrblController`) owns its `GrblSerial` as a child; there is no serial singleton,
tests reach it through `GrblFamilyBackend::serial()`. Facades call the backend
only through `MachineBackend` requests and hear it through value signals. What
differs between GRBL 1.1 and grblHAL is a `GrblDialect` (immutable static, any
thread): state names, held/stopped states for the deadlines and the stop, status
fields and `[GC:]` words ignored silently, built-in settings, write order,
`MachineParameters`, code texts, alarm effects and the alarms that reset the
controller. The backend hands the dialect in effect to `GrblSerial` and
`GrblPositionTracker` and sets the transport's line limits from its `JobRules`.

`GrblSerial` opens a selected port at 115200 baud, 8N1 with no flow control.
Transport `Idle/Busy/Error/Alarm` differs from reported machine state and the QML
connection lifecycle. `connectPort(index)` opens the port by name from the
displayed `portList`, not by index into a fresh enumeration, which shifts
when adapters come and go. C++ `connectPortName()` also permits local PTY simulation.

| Priority | Behavior |
| --- | --- |
| `Back` | Clean, append LF, queue at the end |
| `Front` | Clean, append LF, prepend; reverse batches to preserve their order |
| `Realtime` | Write the bytes immediately, without LF or waiting for ok |

Text is split into lines with `grblLines()` as GRBL does: `\r` and `\n` both
end a line (CRLF counts once). This applies to files, the compensator and
queued console text, so a pasted multi-line entry becomes several lines.
Queued lines are cleaned with `grblLine()` (`qtgrblcommon.h`): comments are
removed as GRBL parses them, then `?`, `!`, `~`, control characters and bytes
≥ 0x80 are dropped, because GRBL acts on those anywhere in the stream (a `!`
in a comment holds the feed; UTF-8 text can hit 0x84, the safety door). Lines
left empty are skipped. Cleaning is idempotent, so the backend builds jobs
from cleaned lines and acknowledgements still match. Strings are encoded as
UTF-8, and the console sends a lone `?`, `!` or `~` as a realtime byte. A
line GRBL would overflow is refused before sending (job preflight, compensated
output, console queue as error:11): GRBL keeps 79 characters, not counting
spaces, control characters, `/` and comments (`grblEffectiveLength()`); the
126-byte bound is only the serial buffer. Both come from the dialect's
`JobRules` (`setLineLimits()`); grblHAL uses 126 for both until its buffer is
verified.
`processQueue()` dispatches one command while Idle
and enforces the 126-byte limit including LF. Active command and Busy state are
installed before writing. Full writes emit `commandSent`; failed/oversized sends
report failure. There is no streaming window: one line is in flight at a time.

Each complete line is classified once into a `GrblResponse` (`grblresponse.h`:
kind, error/alarm code, status state and sub-state, `[MSG:]` text). The
transport, backend, stop, probe session and position tracker read those
fields instead of matching prefixes; status, `$G`, `$#` and `$$` parsers still
get the raw line. Lines first emit `responseReceived` (raw, for the console),
then `replyReceived` (parsed, for the backend). Trimmed `ok` acknowledges
only a Busy active command, clears it and emits `commandFinished(command,true)`
before attempting the next queued line. Handlers may synchronously enqueue the
next owned command. The reader drains all available lines, including several
acknowledgements/reports delivered in one callback.

`ALARM:`/`error:` set transport codes/status, drop queued/active commands and emit
failure. Errors send no feed hold: a rejected line while idle would leave GRBL
in Hold, and a running session is stopped by the backend (hold, then reset
once stopped). A queued line over the 126-byte limit is reported as GRBL
reports its own line overflow, `error:11`. It drops the queue like any error,
and clearing it resumes sending. An `error:` during an alarm (GRBL's
error:9 lockout) keeps status Alarm: `clearError()` then only dismisses the code,
and the alarm's soft reset (`clearAlarm()`) clears both. The UI shows both in the
single `GrblMessagePopup`, whose content follows the condition raised last. A
disconnect clears both codes (closing the popup); clearing them with no port
open only dismisses them. A startup banner (`Grbl ` or `GrblHAL `) drops stale
commands and returns transport to Idle, except after an alarm: GRBL comes back
locked (e.g. ALARM:3 after a reset during motion), so Alarm and its code
stay until `clearAlarm()`. `clearAlarm()` acts whenever an alarm code is set. Serial-port errors close the port.
Writing `0x18` (any reset) drops the queue and the active line and, unless in
Alarm, holds the queue (Unknown) until the banner: GRBL empties its line buffer
at once, so a line written behind the reset would run after it, and a stale
`ok` would pair with the wrong line.
A banner is expected after our `0x18` and after GRBL's own resets, the alarms
the dialect's `alarmResetsController()` lists: GRBL 1.1 3 and 6–10 (a failed
homing, 10 the dual-axis one, resets it, `limits.c`; ALARM:3 comes from a
reset), grblHAL 3 and 6–9 (its 10 is E-stop; unverified on hardware, an
unexpected banner is the safe direction), and `[MSG:Disabled]`
(`$C` off) or `[MSG:Restoring defaults]` (`$RST`) precede one. A hard or soft
limit (ALARM:1/2) does not: GRBL cancels that reset, prints
`[MSG:Reset to continue]` and waits for ours. Any other banner is a reboot (power, board reset, the port opening):
`GrblSerial::controllerRebooted`, passed by the backend to its
`GrblPositionTracker`, says the machine position is lost, and the backend
identifies the controller again (it may be other firmware).
Disconnect clears ownership and buffers. `NoError` notifications are ignored.

## Owned probing and file sessions

`acquire(owner)` succeeds only while connected, Idle, unowned and with no pending
commands. `sendOwnedCommand()` accepts that owner's command; normal queued calls
are rejected until release. Realtime status/hold/reset remain available.
`claim(owner)` takes ownership in any state (unless someone else owns it): a
manual stop holds it from the hold until its reset, so no console or jog line
reaches GRBL while it decelerates.

The backend sequences fresh snapshot queries and routes acknowledgements to its
probe session or file sender. A file that cannot be opened
is reported through `error` when selected (a good one clears it). Files rewind
and preflight before streaming;
compensation failure cannot send a partial transformed job. Streaming sends one
line per acknowledgement, then a `G4 P0`: GRBL acknowledges a line once it is
planned, before the cycle starts, so a status reply queued meanwhile still says
Idle, while a dwell is acknowledged only after all planned motion. A job
ending in M2/M30 gets no dwell: program end waits for the motion itself, and a
dwell after it would clear the program-end state `$G` reports. The backend
then waits for a reported Idle before releasing.

Before streaming, the lines as sent are timed with `GCodeStatisticsBuilder`,
started from the snapshot (modal state, and G0 at the `$110`–`$112` max rates
it reads from `$$`). Each acknowledgement emits `jobEstimateChanged(done,
total)`: done stops 15 lines short of the acknowledged one (GRBL's planner
buffer, `BLOCK_BUFFER_SIZE − 1`), and the final `ok` makes it the total.
`jobProgress` is done ÷ total, or lines acknowledged when nothing is timed.

Cancellation discards unsent commands. An active snapshot query retains its
pending acknowledgement so it cannot acknowledge a later command accidentally.
After motion/session commands, cancellation sends a feed hold (`!`); the operation ends at once, but the controller keeps
the transport until it has reset the controller. GRBL runs Ctrl-X from its
serial interrupt and raises ALARM:3, losing position, if anything still
moves, whereas `!` only takes effect in its main loop (`mc_reset()`,
`protocol.c`). So Ctrl-X waits for a status report showing the motion has
stopped: `Hold:0`, `Door:0`, `Door:1`, `Check` or `Sleep`, not
`Run`, `Hold:1`, `Jog`, `Door:2` or `Door:3` (the dialect's
`stoppedForReset()`; grblHAL's `Tool` counts as stopped). An `Alarm` report ends the stop
without a reset, as an `ALARM:` line does (the alarm stopped and locked GRBL),
and disables compensation, since the position may be lost. `Idle` counts only once `Jog` was
seen (a held jog ends in Idle): an Idle report already in flight when `!` went
out may precede motion. A welcome banner (already reset), a
user Reset or a disconnect ends the wait; with no stopped report for 10 s the
backend resets anyway. The startup banner then regains Idle, or keeps an
alarm. A banner that aborts an operation starts no stop at all: the
controller has already reset and dropped its buffer. Neither does an `ALARM:`
line (and one ends a stop in progress without its reset): the alarm has stopped
and locked GRBL, and a reset would also clear G92 and the tool length offset;
the user's Reset unlocks it. A new operation or a Resume started meanwhile is refused. Map
compensation stays enabled through a cancel and this own reset (the hold kept
the position; Start re-checks the offsets), so a second Start cannot silently
run the file uncompensated. An `ALARM:` line, any other welcome banner, a user
Reset or a disconnect disables it (`GrblPositionTracker::compensationLost`,
which also knows the stop's own reset). The stop is one state
(`StopState`: None, Holding, HoldingSawJog); status polling runs while the UI
asks for it, a session is watched or a stop waits, derived from those states.
While GRBL reports `Hold` or `Door` (grblHAL also `Tool`: the dialect's
`holdsMotion()`) each status report (polled every 200 ms)
restarts the line deadline, as the probe session's: a hold of any length
leaves the full interval when it ends. Hardware faults
and disconnects likewise abort the operation.

Travel to a saved position (`GrblEngine::goToPosition()` plans it with
`planPositionTravel()` as Travel-kind `JogRequest`s,
`GrblFamilyBackend::travel()` runs them) is an operation of
two `$J=G21G53` jogs: Z to the top, then XY. After the same snapshot it sends
each jog as an owned line, with no `G4 P0` (GRBL refuses G-code while it jogs,
error:9). A step ends on an Idle report at its target within
`positionTolerance()`, read with the snapshot's status parser. Idle away from
the target ends it with an error once the jog's ok came, and is ignored
before it (GRBL sets Jog before it writes the ok, `jog.c`). The step's jog is tracked by the backend's
`GrblJogSequencer` (`track()`), so a cancel or Stop sends at most one `0x85`,
once GRBL has the line (on its ok or a Jog report), with no hold and no reset.
Alarms and banners end it as any operation, without a cancel. The raise runs at
`$112`, the XY move at `min($110, $111)` (the jog feed when unknown). It runs as
`GrblActivity::GoToPosition` and ends Idle at the top above the entry, with no
error; a cancel or a failure sets the error before the activity returns to
None, which is how the UI tells them apart (the "Probe now" prompt).

On quit (`aboutToQuit`, before static destructors close the port)
`MachineBackendHost::shutdown()` waits for `GrblFamilyBackend::shutdown()`, which aborts any session. If motion may be planned (session
lines sent, not just the `$$`/`$G`/`$#` queries; a stop wait; or Run reported)
it runs the hold-then-reset stop for up to 3 s: a held GRBL keeps the rest of
the job planned, and a later Resume would run it. A hold that has not
completed by then (still decelerating) is left without a reset, which would
lose the position. A jog gets only `!`, which cancels it and flushes the
planner. Then it waits up to 500 ms for the bytes to be written and
disconnects. The spindle keeps running.

Deadlines: the snapshot queries have 10 s. If one times out while GRBL still
answers status, its newline was lost: the backend sends a bare newline
(`GrblSerial::resync()`). GRBL answers an empty line with `ok` (`protocol.c`),
which completes the query and frees the transport. It does so only when the
status is Idle, Alarm or Check: held, asleep or waiting for planner space GRBL
still has the query and answers it later, and a newline would add an `ok` for
the next command. `resync()` also sends nothing unless the active command is
`$$`, `$G`, `$#`, `$I` or one of grblHAL's `$EA/$EE/$EG/$ES`. A reset would also free it,
but `gc_init()` clears the G92 work offset. While probing or streaming, the
backend polls status, and any reply from GRBL restarts a 30 s silence
watchdog. GRBL serves `?` while it runs, holds, dwells or waits for planner
space; only homing is silent (`limits.c`), so a streamed `$H` line (any case,
spaces ignored, as GRBL parses it) suspends the watchdog, and no line received
meanwhile (`[MSG:]`, `[echo:]`) restarts it; it resumes with the next line sent
once the homing line is acknowledged. Each streamed line must be acknowledged within 300 s, plus the length
of a `G4` dwell (P in seconds). Each `Hold` or `Door` report restarts that
deadline and the probe session's per-command deadline, because the machine is
waiting for the user (M0, feed hold, safety door); when the hold ends they have
their full interval. Hold and Resume themselves no longer touch the deadlines. A `Run`, `Jog` or
`Home` report restarts the line deadline: GRBL holds the `ok` while its planner
is full or for a syncing line as long as the machine moves, so the deadline only
expires while GRBL is Idle and still owes an `ok` (a lost acknowledgement).

`clearCommandQueue()` notifies the backend and sends `0x85` at realtime priority.
Engine stop aborts active sessions. With none (a console move, Return to 0)
it clears the queue and runs the same hold-then-reset stop; M5/M0 would wait for
the planned motion, and `0x85` cancels only a jog. Jog controller cancellation sends realtime `0x85`, so it is not held
behind a line awaiting `ok`; it is outside file compensation. Outside sessions the
backend re-queries `$G` (Front) after each accepted non-`$` line or `$H` (any
case or spacing, which
runs the `$N` startup lines), when a job or probe session completes, and after a
startup banner (queued, since the serial layer clears its queue for that line;
an identification pending then goes first). The
welcome also repeats a `requestSettings()` whose `$$` was never acknowledged
(sent while GRBL was locked, then dropped by the unlocking reset). While Idle
and accepting lines, a status report whose `A:` outputs (spindle, flood, mist)
differ from the last `[GC:]` asks for `$G` once per distinct `A:` value: grblHAL
keypads, MPG streams and coolant overrides change the outputs and the modal
state without a line from QtGrbl. An absent `A:` means nothing (GRBL 1.1 sends
it only with `Ov:`); the dedupe is cleared by a modal change, a failed command,
a cleared queue, a reset banner (which also forgets the reported state) and a
disconnect. Status polling sends realtime `?` every 200 ms
while anyone needs it: the UI (`subscribeStatusUpdate()` while connected), a
session's watchdog or a stop wait. Each ending drops only its own need. These tests establish host protocol behavior, not physical CNC
stop distances or firmware recovery on a real machine.


## Job recovery (backend side)

`MachineBackend::startFile(path, JobStart)` runs a whole file, or a resume
(`JobStart::isRecovery()`), as the same `GrblActivity::Job`: there is no second
state machine. `GrblFamilyBackend::prepareRecovery()` re-reads the file, refuses
an unhomed machine when the job's start frame must be restored, and calls the
pure planner `planResume()` (`JobControl/grbljobresume.*`, any thread) with the
fresh snapshot. The plan's preamble (frame and baseline modes, Z retract to safe
Z, XY rapid to the entry, an optional `M0` pause (spindle still off), spindle/coolant
with a spin-up dwell, a rapid to the approach height, `G1` plunge at the plunge feed, the exact modal restore; never a bare
`G2`/`G3`: the first arc line gets its word as a prefix) is sent before the tail,
compensated through `GCodeCompensator` when the job was. Each sent line keeps
its source line (`m_jobSourceLines`, 0 for generated lines). The backend emits
`jobStarted(JobStartReport)` before the first line, `jobLinesChanged(acked,
resume)` per acknowledgement (resume walks back `PlannedLines` = 15 source lines,
GRBL's planner buffer), `jobInterrupted(JobInterruption, reason)` first in
`abortOperation()` (stop, reset, alarm, error, disconnect, shutdown) and
`jobCompleted()` before `operationCompleted`. Known limits: the planner starts
from GRBL's reset defaults plus the recorded WCS, so a file relying on modes set
before the job (a console `G20`) is not reproduced; relative moves, G28/G53 and
probing before the entry make its position unknown and are refused.

## Identification

`identify()` (the handshake's `identify` state, or `idle`/`alarm` entry while not
identified) runs once per connection, again after a reboot. It is a step enum
(`IdentifyStep`: None, Pending, BuildInfo, Enumerations, Done), never an owned
query, so a lost reply cannot wedge the queue. `$I` is queued at `Back` when the
last state is Idle, Alarm or still unknown (a board that resets on open); else it
stays Pending until an Idle/Alarm report. Lines before its `ok` are the build
info. The dialect is then the forced choice, else the one owning the build info
(`[FIRMWARE:grblHAL]`), else the one owning this connection's banner, else
GRBL 1.1; `detectedDialectId` keeps what the firmware said whatever the choice.
The backend emits `identified` and `capabilitiesChanged` (and the dialect's
built-in settings if the dialect changed). grblHAL with `ENUMS` then queues
`$EA $EE $EG $ES` at `Back` (texts and setting descriptors, sent to the GUI by
`codesDescribed`/`settingsDescribed`; a refused one ends them with what was read).
Wire order: `$I [$EA $EE $EG $ES] $$ $G`.

While identifying, `requestSettings()` and `refreshModalState()` only record
themselves in a waiting list (settings before modal state, each once) and are
sent at `Back` when Done; once Done they keep `Front`. Settings read before the
identification (connected while moving, or before a reboot) are read again
with the descriptors. A refused `$I` (`error:`) identifies with no build info
(dialect from the banner, choice or default; no retry); one failed by an alarm is
asked again after the unlock. An identification query silent for 3 s (each query
sent and each reply line restart it) with the transport still busy is resynced as
a timed-out snapshot query: its `ok` then ends the step. A queue drop, alarm or
banner while `$I` or an enumeration is in flight puts the step back to Pending and
drops what the enumerations read so far; only an
unexpected banner (`controllerRebooted`) re-identifies a Done connection, and
grblHAL then re-reads its enumerations. A disconnect or `setDialectChoice()`
(disconnected only) forgets identity, enumerations, descriptors, settings and
parameters and goes back to the choice's defaults (Auto: GRBL 1.1), emitting
`capabilitiesChanged` and the built-in `settingsDescribed`.

Known gaps: the queue sends nothing while the transport is in Alarm (after an
`ALARM:` line), so `$I` waits there as `$$` always has; the unlock's reset drops
it and its banner retries it (the firmware would
answer `$I` in alarm, `system.c`). A compatibility-level grblHAL board (no
`[FIRMWARE:]` line) under a forced grblHAL choice has an empty firmware text.
