# Build and checks

Use CMake 3.21+, C++17 and Qt 6.10+ with Core, Quick, QuickControls2,
QuickShapes, LinguistTools, SerialPort, Scxml, Quick3D, Qml and Test. Runtime QML plugins include
QtQml.StateMachine and Quick Controls/Dialogs/Layouts. Firmware is not built.

```sh
cmake -S . -B /tmp/qtgrbl-build -DCMAKE_BUILD_TYPE=Debug
cmake --build /tmp/qtgrbl-build -j4
ctest --test-dir /tmp/qtgrbl-build --output-on-failure
QT_QPA_PLATFORM=offscreen timeout 5s /tmp/qtgrbl-build/src/grbl/qtgrbl
```

The UI smoke test should reach its event loop without import/object errors;
exit 124 from timeout is expected. Run it with `QT_FORCE_STDERR_LOGGING=1`:
otherwise Qt may log to the system journal and the output looks clean even
when QML warnings occur. Expected output is empty. Policy, state-machine and `$G`
traces are off by default; enable them with
`QT_LOGGING_RULES="qtgrbl.policy.debug=true;qtgrbl.statemachine.debug=true;qtgrbl.gcodestate.debug=true"`.
For offscreen screenshots add `QT_QUICK_BACKEND=rhi QSG_RHI_BACKEND=opengl`: the
default software renderer draws `Shape` outlines (dashed `DashedRect`) that lie wholly
outside a clipping list, so scrolled dialogs look broken when they are not. Do not select or connect a hardware port.
Pass `-DCMAKE_PREFIX_PATH=/path/to/Qt/<version>/<kit>` for a non-system kit.
Use `-DBUILD_TESTING=OFF` to build the application without QtTest dependencies.

## Translations

Every user-visible string goes through `qsTr()` in QML, `tr()` in QObject
classes, or `QCoreApplication::translate()` / `QT_TRANSLATE_NOOP` with an explicit
context elsewhere (code tables, `MachineSnapshot`, `GCodeCompensator`).
Translate descriptions only: G/M codes, axis letters, `$` setting numbers and protocol
text stay literal. After changing text, refresh the catalogue with
`cmake --build /tmp/qtgrbl-build --target update_translations`. That updates
`src/grbl/i18n/qtgrbl_en.ts` (English source) and the Russian and German
catalogues, `qtgrbl_ru.ts` and `qtgrbl_de.ts`. New or changed texts in those two arrive
unfinished: translate them, then check that they fit. Fixed-width controls (the
jog row, toolbar buttons) take about 6–12 characters. To add a language, add another
`i18n/qtgrbl_<lang>.ts` to `qt_add_translations`. Then add its code to
`GrblLanguage` and its native two-letter label to `LanguageSelector.qml`.

`GrblLanguage` (QML singleton) owns the language. At startup it installs the
saved choice, else the first supported system UI language, else English. The
`LanguageSelector` beside the theme switches it at runtime: the translators are
swapped, the choice is saved in `appearance.ini`, and the QML engine is
retranslated. QML text in `qsTr()` bindings follows automatically. Text that C++ translates when it is
read must be re-announced on `GrblLanguage::languageChanged`; `GrblEngine` does
this for the G-code state, machine state and settings models. The state text
uses its own notify signal, so a language change is never a machine state
change. Imperatively set text (popup texts, connection errors, engine errors)
keeps the language it was set in unless its owner listens for the change, as
`GrblMessagePopup` does.

Root `include(CTest)` registers these tests:

| Test | Coverage |
| --- | --- |
| `probecontroller` | Cubic regression fixtures; bilinear planes/edges; missing/invalid samples; rectangular serpentine scans; probe-report/ack correlation; cancellation; JSON round trips; report units and work offsets |
| `probefit` | The grid suggested for a file's area: margin, spacing, tiny, huge and refused areas; whether one area covers another |
| `compensation` | Absolute/relative and metric/inch motion; feed modes; linear subdivision; arc planes, R/IJK/full circles/helices; steep surfaces; locale and small-move precision; atomic preflight rejection |
| `arcextremes` | The outermost points an arc passes: both directions, full turns, ends on an axis, refused input |
| `probeview` | Rectangular mesh/line indices; normalized heat heights; flat and large-offset precision; map/controller lifetime; QML creation; pointer grabs during diagonal/direction-changing drags inside a scrolling parent; optional GPU rendering and interaction |
| `statemachine` | Actual lifecycle QML with fake I/O; disconnect/reconnect/cancel; all initial/live machine states; report validity; Hold polling; initialization deadlines; immediate and late-created policies; deferred queries for busy controllers; the `identify` state and late identification; the firmware selector; Main toolbar/console policies; jog panel continuity; positions panel gating, inch conversion and the "Probe now" prompt; zero/nonfinite/overflow display limits |
| `probedialog` | Main.qml with a fake backend: the probe button in Tools, the grid fields filled from the file, kept edits, loaded maps, spacing, warnings, Probe grid |
| `console` | Work-log serialization: line format and order, hidden `?` and status reports, escaped control bytes; saving to local files, overwrite, refusing remote/unwritable targets while keeping an existing file |
| `jobfile` | Line splitting as `grblLines()` (CR, LF, CRLF across read blocks), long-line cut-off, cancellation; statistics (tools, M6, spindle, coolant, feeds in mm/min, motion counts, units, extents with G91/G20/G92/G53/G28/G93/G43.1, GRBL 1.1 unsupported codes/conflicts, refused words and NUL lines); job limits; on-demand rows, line/byte-bounded sparse index and chunk reads on giant lines, bounded cache, no open handle; live watching of edits, atomic renames, removal, and re-creation plus stale-read rescan; non-regular and missing files; regex filter (matches, line numbers, invalid pattern, error clearing, per-line cancel on backtracking regex, reapplied after a rescan, match cap); a 64 MiB file scanned with little resident-memory growth |
| `jobarea` | The X/Y area a file reaches: axes count once positioned, G20, G53/G38.2 left out, relative starts, arcs from an unknown point |
| `response` | `GrblResponse` classification, codes, status states and messages; `GrblPositionTracker` homing, alarms that keep or lose position, `$22`, own/user/unplanned resets, sleep, `$RST`, steps/mm, stop alarms, disconnect |
| `backend` | The facades through `MachineBackend` with a `FakeBackend`: engine requests and mirrors (status, modal state, settings, parameters, identity, capabilities, code texts), connection, console records and notes, probe controller attach, `MachineBackendHost` attach/replace/shutdown, `BackendSelection` persistence and mismatch; a leak scan of the engine sources |
| `dialect` | `GrblParsers` (status, `[GC:]`, `$n=`, `$I`, `$ES`/`$EG`/`$EA`/`$EE`, jog formatting, WCS words, axes), parse-then-apply against `parseRawData()`, four-axis and G59.1 snapshots, both dialects' identification, states, settings, parameters, code texts and alarm effects |
| `jobrules` | GRBL 1.1 rules unchanged, grblHAL rules (codes, groups, limits, letters, unmodelled lines), statistics/compensator/height map under each rules set, re-scan on a rules change |
| `backend_integration` (Linux) | PTY simulator in GRBL 1.1 and grblHAL dialects through the real host and backend: identification order and deferral, `$I` errors and timeouts, reboots, late identification, forced choices, offline descriptions, settings round trip, long lines, four-axis probing, `Tool` stop, reconnect, the mismatch note |
| `pcb_*` | The PCB import library and `qtgrbl-pcb`: parsers and their refusals, geometry against exact shapes, tool paths swept with the bit, tabs, gap warnings, cancellation and limits, the programs against the GRBL 1.1 job rules, a real KiCad board |
| `toolkit_*` | The tool rules and limits, the file and its refusals (damaged, newer, unreadable), the tool list, the dialog and its drawing |
| `pcbimport_tools` | Which tools an import offers and selects, lost and missing tools, their numbers in the G-code, what is stored |
| `pcbimport_controller`, `pcbimport_dialog` | Sibling files, the newest run wins, cancel and destruction, saving and replacing, stored options; the dialog's fields, preview, warnings and when a file may be used as the job |
| `probing_integration` (Linux) | Local PTY GRBL simulator driving real serial and engine code; query/ack ownership; motion barriers; contact report ordering; abort/reset/disconnect; G21 jogs and realtime jog cancel; `$G` refresh after commands and resets; automatic persistence and compensated jobs; rectangular preview buffers; the transport and controller in a worker thread (scan, job, polling, shutdown) |

Tests use temporary files and a local pseudo-terminal, never CNC hardware.
Offscreen platform configuration is attached to tests requiring a GUI application.
The simulator checks protocol flow but cannot establish physical travel limits,
probe wiring, backlash, step resolution, or actual device timing.

For numeric changes, also build in a separate directory with GCC/Clang flags
`-fsanitize=address,undefined,float-divide-by-zero,float-cast-overflow
-fno-omit-frame-pointer` and matching linker sanitizer flags, then run CTest.
The sandbox can prevent LeakSanitizer from inspecting processes; use
`ASAN_OPTIONS=detect_leaks=0` in that environment. Keep address,
undefined-behavior and floating-point diagnostics enabled. Comparisons use
explicit absolute tolerances rather than exact binary equality for computed data.

To exercise the heatmap shader and controls on a working local display/GPU:

```sh
QML_IMPORT_PATH=/tmp/qtgrbl-build/src/grbl:/tmp/qtgrbl-build/src \
QT_QPA_PLATFORM=xcb QT_QUICK_BACKEND=rhi QSG_RHI_BACKEND=opengl \
QTGRBL_RENDER_TEST=1 QTGRBL_RENDER_OUTPUT=/tmp/qtgrbl-probe-heatmap.png \
/tmp/qtgrbl-build/tests/probeview/test_probeview renderView renderDialog
```

Use the platform/backend appropriate to the host. The ordinary `probeview` test
uses an offscreen null RHI backend and skips GPU capture; it verifies geometry,
precision, lifetime, QML construction and pointer dispatch without a GPU. It
defaults to the bundled Fusion control style to avoid host theme dependencies.
