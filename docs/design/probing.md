# Probing and compensation

Sources: `src/grbl/QtGrbl/ProbeControl/`, `machine/grblfamilybackend.{h,cpp}`,
`machine/probesession.h` and the related
test suites described in [build and checks](build-and-checks.md).

## Workflow and coordinate frame

`GrblEngine.probe` (`GrblProbeController`, GUI thread) owns configuration and
completed maps, and mirrors progress, the found zero and the compensation
switch from the backend's `ProbeSession` (`GrblProbeSession` in the GRBL
family, hardware thread; attached by the engine, `nullptr` disables probing),
which runs the session and
holds its own copy of the active map. Turning compensation on sends the map
along; a finished scan comes back as a value (`scanCompleted`). Progress
returns to 0 whenever the map is dropped (a grid change, a new scan) or a scan
is cancelled; a loaded map shows 100 %. The
probe dialog configures an XY rectangle, columns/rows, absolute work-coordinate
clearance/depth and probe feed. All UI/configuration distances are millimetres.
Probe grid is available only in the `idle` UI state, like Start (not during
the connection handshake), and stays disabled while any field is empty or incomplete (`Number("")`
would be 0) and until Find Z 0 has succeeded (`zeroFound`, see below); the
maximum segment field shows the controller's value again when it rejects an
entry.
Choose clearance above the whole surface and depth below contact. Start with a
stopped machine; scanning explicitly stops the spindle and leaves it stopped.

Probing is a step of the loaded job. "Probe surface…" in Tools opens the dialog
once a job file is read (`job.ready`), and while a probe runs; Probe grid needs
`job.ready` too. Find Z 0 needs no file. `fitProbeGrid()` (`grblprobefit.*`)
suggests a grid from `GCodeStatistics::area` (see [UI and state](ui-state.md)):
1 mm more on each side, points at most 10 mm apart, 3 to 1000 per axis. None for
a file that starts from an unknown position (G91), changes its X/Y work zero before a
move (G92, G10, a second system), has moves the statistics do not follow (canned
cycles) or never moves in X and Y; the dialog says which. The scan runs in the active
coordinate system: while the file selects another, Probe grid is disabled. Rapids count, as the compensator
refuses them outside the map too: a final `G0 X0 Y0` stretches the area to work zero.

The dialog writes the suggestion into its fields only, so loading a file never
drops a map or changes `ProbeSettings`; those change on Probe grid. `filled` holds
the file and suggestion last written: `followFile()` writes again when either
differs, so edits outlast a rescan with the same result, and waits while busy.
**Load grid…** writes the loaded map's area and grid instead. Two warnings, which
block nothing, use `probeAreaCovers()` (`HeightMap::contains()`, as the
compensator): the area entered, or the stored map, does not cover the file. Where
a file cuts beyond the workpiece the user has to shrink the area: a point that
misses ends in ALARM:5.

The backend acquires exclusive queued-command ownership and queries `$$`, `$G`,
`$#`, then a fresh realtime status. `MachineSnapshot` converts `$13` reporting
units independently of G20/G21 program units. Work offset includes the active
G54–G59 offset (G59.1–G59.3 on grblHAL, `[G59.1:` lines; `[G54:]`, `[G92:]` and
`[PRB:]` carry the identity's axis count, XYZ used), G92 and tool length
(`[TLO:]` a scalar or a list). Invalid/incomplete snapshots abort before
motion. A scan, Find Z 0 or a travel to a saved position is refused before any
query while the last reported state is known and not Idle ("The machine must be
idle"): a held, door-open, sleeping or homing GRBL leaves `$$` unanswered, a
running one refuses it (`error:8`). An unknown state (after a reset banner, or
before the first report) falls through to the snapshot's own `?`. A scan or
Find Z 0 is refused, before any command, while the snapshot's `$G` shows
`M3`/`M4` or `M7`/`M8`, or its status report's `A:` shows an output on (it
closes the window between the two; an absent or empty `A:` never clears the
`$G`): the setup line's `M5` would stop the spindle with no spin-down, and
nothing stops the coolant. The buttons follow the mirrored `$G`
(`accessoriesOff`/`accessoriesOn`); a status report whose `A:` differs from it
while Idle asks for `$G` again (see transport), so a keypad, MPG or override
that switches an output on grblHAL is followed too. A future override sender
in QtGrbl must refresh `$G` after each byte that changes an output. Cancellation during a query preserves its outstanding acknowledgement.

The session sets G21/G90/G94, raises to clearance, probes the Find Z 0
spot once (the zero check below) and then scans rows in serpentine order. `G4 P0` barriers wait for retract/XY motion completion. Each `G38.2` owns
exactly one successful `[PRB:machineXYZ:1]` report; the following `ok` commits its
sample. Reports are converted into the captured work frame and checked against
expected XY/travel. The tolerance is report rounding plus half a step per axis
(`$100`–`$102` from the `$$` snapshot), since GRBL moves to whole steps. Missing, duplicate, malformed or failed reports abort. Final
retraction completes before restoring units/distance/feed/plane. Prior arc/probe modes
restore as G0 because bare G2/G3/G38.x cannot be restored without moving. G1
without a positive feed (F0, G93 after its block, or one that does not write as a
positive 6-decimal number) also restores as G0 with no F: GRBL rejects G1
without a feed (error:22). G0 and G80 are kept. The compensator's final
restore does the same.

Each command has a deadline: G38.2 gets its travel time plus 15 s, other
commands 300 s. Each status report of `Hold` or `Door` restarts it
(`GrblProbeSession::holdReported`; grblHAL's `Tool` too), and the backend's 30 s silence watchdog also
applies (see the transport note).

A map becomes usable only after the entire scan and restoration succeed.
Cancel, timeout, reset, controller errors and disconnects invalidate partial
acquisition. Once motion commands have been sent, abort holds the machine and resets it
once it has stopped (see the transport note).

## Find Z 0

`GrblEngine::findZero()` (the Work zero section's **Find Z 0** and the probe
dialog's) runs a probe session like a scan: same ownership, snapshot, deadlines,
hold handling, and hold-then-reset stop on Cancel. It never touches the map, its
progress or the compensation switch. `GrblProbeSession::beginFindZero()` sends
`G21 G90 G94 M5`, then `G91 G38.2 Z-<distance> F<probe feed>`: relative, since
the old zero may be anything. With soft limits (`$20=1`, `$132` known) the
distance stops short of machine Z -`$132`, because GRBL checks a probe's target
too and answers ALARM:2 with a reset; no room at all is refused before motion.
The return below is checked as well: a start above machine Z 0 by more than the
report tolerance is refused, and clearance must lie a thousandth of a mm above the
plate thickness (above work Z 0 without a plate).
The `[PRB:…:1]` contact must keep XY and lie within the travel. Then
`G90 G53 G0 Z<contact MZ − plate thickness + clearance>` (work Z = clearance
above the new zero), capped at a height known to be clear: from a saved
position, where the run started; when homed with the limits known
(`ProbeSettings::ceilingZ` = `GrblJogController::zLowerLimit()`), the envelope
top off the Z-top switch, unless the run started higher; under soft limits,
machine Z 0. Unhomed without soft limits it is not capped. Then `G4 P0`, and
`G10 L2 P0 Z<contact MZ − TLO − plate thickness>`: the zero goes into the
active G54–G59 (EEPROM), computed from the report, not from where the machine
stopped past the contact. A non-zero G92 Z would move that zero when a soft
reset (any stop or cancel) clears G92, so `G92 Z<retract MZ − contact + plate>` at
the retract height sets it to 0; G92 X/Y stay. The modal restore ends it.
ALARM:4 (already touching) and ALARM:5 (no contact) lock GRBL; nothing follows.
GRBL sends ALARM:5 before its `[PRB:…:0]`, so the session ends on the alarm
and sends no hold. The dialog keeps the clearance, plate thickness, distance and
feed on every edit, so the toolbar button never probes with older values; the
operation progress bar stays at 0 during Find Z 0.

`GrblEngine::findZeroAtPosition(row)` runs it from a saved position's approach
height (`planPositionTravel()`), after `goToPosition(row)`: refused unless the
tool is still at the top above the entry (`MachineSnapshot::positionTolerance`
from the GUI's `$13`/`$100`–`$102`) and the jog feed is positive. The session
(`ProbeSettings::approachXY/approachZ/bottomZ/approachFeed`, NaN = start here)
refuses, against its fresh snapshot, an XY away from the entry (the GUI's report
may be one behind) and an approach above the current Z. After the setup line
the descent is `G90 G38.3 Z<approach in work Z> F<jog feed>` (G53 takes only
G0/G1; work Z = machine Z − the snapshot's WCS + G92 + TLO offset), skipped
when already at the approach height (GRBL refuses a probe to where it is,
error:37). GRBL syncs probing, so its ok comes after the motion and no `G4 P0`
follows, and it always reports `[PRB:…:0|1]` first (`motion_control.c`).
`:0` reached the approach height: the session probes
`min(distance, approach − bottom)` (then the soft-limit clamp), so never below
saved Z − 1 mm, and retracts to the probe clearance (capped as above). `:1` touched something
that rose since the save (a longer tool, thicker stock, a clamp): that report
is never taken as the zero; the session retracts to where the descent started
(`G90 G53 G0`, `G4 P0`), restores the modes and ends with the reason through
`endedWithError` (no hold, no reset: GRBL is idle after a probe). A probe
already triggered raises ALARM:4 (the alarm path). A cancel during the descent
is the same hold-then-reset stop. The approach height is planned when
"Probe now" is pressed (the prompt after a travel, see
[UI and state](ui-state.md)), from the probe distance and plate thickness at
that moment, not when the travel started.

A successful run stores a `ZeroReference`: the active G54–G59, the zero's
machine Z (contact − plate, which is the total Z offset now that G92 Z is 0)
and the contact's machine XY; `zeroFound` turns true. The grid scan requires
it. `begin()` compares it with the scan's fresh snapshot: another coordinate
system, or a total Z offset off by more than `positionTolerance(2)`, means a
G10/G92/G43.1 since (console, job, `$N` lines) or a soft reset, which clears
G92 and the tool length offset (`gc_init()`). The scan is refused and the
zero forgotten. Comparing offsets needs no command parsing.
`GrblPositionTracker` (backend-owned) forgets it where the offsets cannot show
the change, through `positionLost`/`homingCompleted`: disconnect, a
reboot (`controllerRebooted`), an acknowledged `$H` (homing redefines machine
coordinates) or `$100`–`$102` write (steps/mm rescale it), an `ALARM:` that
loses position (all but 2, 4 and 5, as `alarmKeepsPosition()`), an `Alarm`
report during a stop (its `ALARM:` line may be lost), `[MSG:Sleeping]`
(steppers off, then an alarm lock with no `ALARM:` line) and
`[MSG:Restoring defaults]` (`$RST`, whose banner is expected). "Reset to 0"
and console G10/G92 are left to the offset comparison: a `G92 Z0` taken at
the zero itself does not move it.
Clearance must lie above, and depth below, ±(`ZeroCheckTolerance` +
`positionTolerance(2)`): work Z 0 is the Find Z 0 surface, so rapids stay
above what the check accepts and the check can reach it.
The scan's first probe, at the Find Z 0 spot (in the current work frame), is
the zero check: the surface there is work Z 0. Further than
`ZeroCheckTolerance` (0.1 mm) plus `positionTolerance(2)`, the zero is stale
(another bit, lost steps) or the plate is still in place. GRBL has stopped
after that probe, so the scan ends without a hold or reset (which would clear
G92 X/Y and the tool length offset): it retracts to clearance, restores the
modes and ends with the error (`endedWithError`). Nothing is stored, and the
zero is kept, since every scan checks it again.
The check is not a map sample. The grid keeps its own origin: Find Z 0 need
not run at work X0 Y0, and a warped board differs between the two spots.

The new offset changes the total work offset, so `matches()` fails for a map
probed against the old zero and Start refuses it until the grid is probed
again. "Reset to 0" (`G92 X0 Y0 Z0`) afterwards replaces the Z zero again.

## Storage and interpolation

`HeightMap` stores double Z values row-major: `row * columns + column`.
Rectangular grids require at least 2×2 vertices; missing samples are NaN and
cannot form a valid map. Index/allocation bounds and finite rectangle endpoints
are validated. `interpolateBilinear()` is the only interpolation: it drives
machining and stays within the local sample range; the preview draws the samples.
Invalid/uncovered queries return NaN; only roundoff at rectangle edges is clamped.

Maps store measured **work Z**, so generated `Z = nominal Z + measured surface Z`
for the default reference of zero: G-code Z=0 follows the measured surface without
changing the controller's work offsets. The stored reference is zero.
The versioned JSON schema includes mm units, dimensions, row-major heights,
reference Z, work offset, coordinate system (54–59, 591–593) and report precision. `QSaveFile`
commits atomically. Successful scans auto-save to the application's data directory
as `heightmap.json`; explicit Save/Load is available. Startup loads disabled.
Keep the same tool/workpiece; reuse requires a fresh matching frame and reporting
format. Offset comparisons permit floating-point roundoff, not measurement-sized
coordinate shifts.

### Re-binding after a tool change

A new tool changes Z 0, not the surface. When the map has a zero reference and
*Find Z 0* ran again at the map zero's machine X/Y in its WCS
(`probeZeroRebindable()`, `ProbeZeroCheckTolerance`), `canRebind` is true and
`rebindCompensation()` arms a re-bind (`rebindPending`). It is adopted at the
next job start in `GrblProbeSession::matchCompensation()` from the job's fresh
`$#` snapshot (same WCS, scale and X/Y offsets), which emits
`compensationRebound(map)`; the engine saves that map. `needsRebind` tells the
recovery dialog that the found zero's Z differs from the map's. Any new scan or
lost zero drops a pending re-bind.

## Probe view

Load [`tests/data/probe-mesh-demo.json`](../../tests/data/probe-mesh-demo.json)
with **Load grid…** for the synthetic 9×7 surface used by the GPU preview test.

`ProbeView.qml` displays complete scanned or loaded grids. `ProbeDialog` loads it
only while the dialog is visible, so the `View3D` and its multisampled target
are not kept when the dialog is closed (camera and view options reset). `HeightMapSurface`
builds triangles from adjacent row-major samples, centers XY and the height
midpoint in double, then uploads display floats. `minimumHeight`/`maximumHeight`
retain the uncentered work Z minus reference Z for the legend. Normalized height
uses double before upload; flat grids use 0.5. Clearing or destroying the
controller clears geometry, bounds and statistics.

The `probeheatmap.vert/.frag` CustomMaterial snippets map interpolated **height**
to the blue/cyan/green/yellow/red legend, avoiding false colors from RGB
interpolation. UV1 carries column/row indices for antialiased grid lines without
triangle diagonals. These snippets are runtime resources, not standalone qsb
shaders. Drag rotates, wheel zooms, and Top/Reset restore useful orientations.
The rotation MouseArea prevents the surrounding ScrollView from stealing an
active left-button drag, including diagonal motion and leaving/reentering the
viewport. Scrolling outside the viewport remains available.
Z scale exaggerates only the display. This triangle preview does not replace
bilinear machining interpolation or change stored map values. Small dialogs
stack the preview above the configuration in a scrolling panel.

## File compensation

`GCodeCompensator::transform()` preflights transactionally: failure produces no
job output. It tracks unrounded nominal position and emits absolute mm commands
with six decimals, converting units/feed and relative coordinates independently. An
inch program ending in M2/M30 gets `G20` on that line, since program end does
not reset the units. M3/M4/M5 and S on a moving line go on its first segment:
in laser mode GRBL applies them with that block, while a line of their own
syncs (stops) first. A move too short for a segment sends them with its motion
mode (and feed), as under G0 a laser-mode M3 is disabled. T syncs nothing: it
goes, as an integer, on the line before the move.
It includes Z on XY-only moves, splits lines at grid boundaries, and refines both
surface error and segment length. G2/G3 are linearized in G17/G18/G19, including
R/IJK, full circles and helices. The sweep is computed as GRBL's `mc_arc()`
does: travel within 5e-7 rad of zero is a full turn, so rounding in the start
position cannot shrink a circle to a dot. An IJK arc whose end radius differs slightly
from its start radius (GRBL allows it and ends at the target) blends the
radius along the arc, so no chord jumps radially at the end; its grid crossings
are searched between those of the two circles, and its bounds use the larger
radius and the change. Arc grid crossings and compensated curvature
bounds prevent missed ridges; inverse-time segments retain total block duration. Steps shorter than
0.1 µm (a grid line a hair before the end) merge into their neighbour, the
endpoint kept, so no G93 segment gets an absurd feed; in G93 the shortest step
also grows with F × move length / 10^8, keeping each segment's F within 10^8.

Current XY and every compensated path must remain inside coverage. Coordinate
changes (G10/G28/G30/G53/G92 or another WCS), probing inside a compensated file,
and unsupported commands fail with a line-specific error. G49 is allowed only
with zero initial tool length. The engine retains ownership until final Idle;
`ok` alone means accepted, not motion complete. Six-decimal host rounding adds at
most 0.0000005 mm per coordinate; firmware/step/report precision remains device-dependent.
