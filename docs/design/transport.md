# Transport and command flow

Sources: `src/grbl/QtGrbl/grblserial.{h,cpp}`, `grblengine.{h,cpp}`,
`src/grbl/qtgrblcommon.h`; [probing](probing.md) describes owned operations.

`GrblSerial` opens a selected port at 115200 baud, 8N1 with no flow control.
Transport `Idle/Busy/Error/Alarm` differs from reported machine state and the QML
connection lifecycle. C++ `connectPortName()` also permits local PTY simulation.

| Priority | Behavior |
| --- | --- |
| `Back` | Trim, append LF, queue at the end |
| `Front` | Trim, append LF, prepend; reverse batches to preserve their order |
| `Realtime` | Write trimmed bytes immediately, without LF or waiting for ok |

Blank/full-line comments are skipped after trimming; mixed comment/code blocks
are sent for GRBL to parse. `processQueue()` dispatches one command while Idle
and enforces the 126-byte limit including LF. Active command and Busy state are
installed before writing. Full writes emit `commandSent`; failed/oversized sends
report failure. `GrblRemoteMessageBuffer` is not used as a streaming window.

Complete received lines first emit `responseReceived`. Trimmed `ok` acknowledges
only a Busy active command, clears it and emits `commandFinished(command,true)`
before attempting the next queued line. Handlers may synchronously enqueue the
next owned command. The reader drains all available lines, including several
acknowledgements/reports delivered in one callback.

`ALARM:`/`error:` set transport codes/status, drop queued/active commands and emit
failure; errors also send realtime hold. An `error:` during an alarm (GRBL's
error:9 lockout) keeps status Alarm: `clearError()` then only dismisses the code,
and the alarm's soft reset (`clearAlarm()`) clears both. The UI shows both in the
single `GrblMessagePopup`, whose content follows the condition raised last. A GRBL startup banner drops stale
commands and returns transport to Idle, except after an alarm: GRBL comes back
locked (e.g. ALARM:3 from an abort's reset during motion), so Alarm and its code
stay until `clearAlarm()`. `clearAlarm()` acts whenever an alarm code is set. Serial-port errors close the port.
Disconnect clears ownership and buffers. `NoError` notifications are ignored.

## Owned probing and file sessions

`acquire(owner)` succeeds only while connected, Idle, unowned and with no pending
commands. `sendOwnedCommand()` accepts that owner's command; normal queued calls
are rejected until release. Realtime status/hold/reset remain available.

The engine sequences fresh snapshot queries and routes acknowledgements to its
probe controller or file sender. Files rewind and preflight before streaming;
compensation failure cannot send a partial transformed job. Streaming sends one
line per acknowledgement and waits for final reported Idle before releasing.

Cancellation discards unsent commands. An active snapshot query retains its
pending acknowledgement so it cannot acknowledge a later command accidentally.
After motion/session commands, cancellation sends hold and Ctrl-X, waits for the
startup banner to regain Idle, and disables map compensation. A preflight rejection keeps compensation enabled,
so a second Start cannot silently run the file uncompensated. Hardware faults
and disconnects likewise abort the operation. Current command timeouts are
bounded; see the controller/engine timer setup for exact values.

`clearCommandQueue()` notifies the engine and sends `0x85` at realtime priority.
Engine stop aborts active sessions; for manual use it clears first, then submits
M5/M0. Jog controller cancellation sends realtime `0x85`, so it is not held
behind a line awaiting `ok`; it is outside file compensation. Outside sessions the
engine re-queries `$G` (Front) after each accepted non-`$` line and after the
`Grbl ` welcome (queued, since the serial layer clears its queue for that line). Status polling sends realtime `?` every 200 ms
while subscribed. These tests establish host protocol behavior, not physical CNC
stop distances or firmware recovery on a real machine.
