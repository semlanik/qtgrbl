# Architecture

## Runtime and ownership

`src/grbl/main.cpp` creates `QGuiApplication`, installs the digital display font,
wires the C++ services, creates one `QQmlApplicationEngine`, and loads
`QtGrbl/Main`. Everything that talks to GRBL runs in a worker thread
(`grbl`): `GrblSerial` and `GrblController` move there before the QML engine
loads. The GUI thread holds the facades, which mirror what that thread reports
through queued signals carrying values and send requests with
`QMetaObject::invokeMethod` (direct when both share a thread, as in most tests).
On `aboutToQuit` the engine waits (blocking) for the controller's shutdown, both
objects move back to the main thread for the static destructors, and the
thread is joined.

| Component | Responsibility and ownership |
| --- | --- |
| `GrblEngine` | GUI process singleton and QML facade; owns the controller, modal G-code state, reported machine status, settings model, jog and probe facades, the selected file and its `GrblJobFile`; mirrors the running operation (`activity`, a `GrblActivity`; `busy` is any), error, job progress and homing |
| `GrblController` | Hardware thread; reply routing, operations and job lines, stop sequence, deadlines, 200 ms status polling, `GrblPositionTracker`, `GrblProbeSession`, `GrblJogSequencer` |
| `GrblSerial` | Hardware thread process singleton; owns `QSerialPort`, outgoing command queue, active command, transport status and error/alarm codes |
| `GrblConnection` | GUI process singleton, QML name `GrblSerial`; port list and selection, mirrors status/connected/error/alarm, forwards connect and clear requests |
| `GrblConsole` | Process singleton; command/response records and interactive input history |
| QML `Main` | Window, toolbars, dialogs, connection state machine and control bindings |
| `GrblJobFile` | GUI thread list model of the selected file (`JobControl/`): a worker-thread scan collects `GCodeStatistics` and a sparse line index; rows are read from disk in cached chunks, the file is never held in memory or kept open |
| `StatePolicyCollection` | Process singleton; active UI state names and attached item-enabling policies |

`GrblEngine::attach()` attaches the controller to the transport and connects the
engine's plain commands (home, `$X`, `$G`, return to zero...) to it; the controller sends
status, `$G` and `$n=` replies back (`reportReceived`) for the GUI models.
`main.cpp` connects console input to transport and transport output to console
records; `GrblConnection::attach()` follows the transport. Children move with
their parent: give timers, sessions and ports in the hardware thread a parent. Singleton adapters use `QML_FOREIGN` and
`QmlSingletoneBase` (`src/grbl/qmlsingletonebase.h`): C++ retains ownership and
asserts one QML engine with matching thread affinity. Preserve that assumption
when adding engine instances or moving objects between threads.

## Build boundaries

```text
qtgrbl executable (src/grbl)
  + QtGrbl QML module (URI QtGrbl 1.0; src/grbl/QtGrbl)
  |   + QtGrblCommon shared library (src/grbl)
  |   + BlueprintTheme QML module
  |   + Qt SerialPort / Quick3D
  + Blueprint Quick Controls style (URI Blueprint 1.0; src/grbl/Blueprint)
  |   + BlueprintTheme QML module (URI BlueprintTheme 1.0; src/grbl/BlueprintTheme)
  |   + Qt Quick Controls Basic (fallback style)
  + PolicyStateMachine QML module (URI PolicyStateMachine 1.0)
      + Qt Quick
```

`QtGrblCommon` supplies shared enums/constants and the parser base. `PolicyStateMachine` is a reusable UI policy module; it has no
GRBL transport dependency. QtGrbl module sources and QML files are explicitly
listed in `src/grbl/QtGrbl/CMakeLists.txt`; policy-module files are listed in
`src/policystatemachine/CMakeLists.txt`. Executable resources use `/qtgrbl` prefixes
in `src/grbl/CMakeLists.txt`.

The look is a technical drawing. `BlueprintTheme` holds the `Theme` singleton
(colors, fonts, line widths) and drawing primitives (`DashedRect`,
`BlueprintPaper`, `BlueprintPanel`, and `BlueprintSection`, a panel-style
heading over loose controls); app views import it for their own items.
The `Blueprint` style restyles the Quick Controls the app uses and falls back to
Basic for the rest; `Main.qml` sets a matching palette for those. `main.cpp`
selects the style and registers the bundled fonts (IBM Plex Mono, Architects
Daughter, DSEG14 for the digit readouts). Use `Theme` values instead of literal
colors: `Theme` has three palettes (blueprint, the default; dark; light) under
the same role names, switched with `Theme.setTheme()` from `ThemeSelector` at
the top of the right panel, beside the `LanguageSelector` (see
[Build and checks](build-and-checks.md#translations)). The choice is saved in `appearance.ini` in the app
config folder. The paper grid is a C++ scene-graph item (`BlueprintGrid`):
resizing or a palette change rebuilds vertices, nothing is rasterised. Anything with a visible edge snaps to the 16 px drafting grid: sizes in
whole `Theme.grid` cells, positions from window-relative edges or centres
rounded with `Theme.snap()`; `DashedRect` strokes on the box edge so
neighbouring boxes share a grid line. A solid `DashedRect` is a plain `Rectangle`
covering the same pixels; only a dashed one loads a `Shape`, kept inside an
`Item`: a `Shape` sizes itself from its path, so as a control background
directly it creates layout loops.
Tests keep the Fusion style; only the theme module is needed to load views.

The root CMake project also adds `tests/`. The `grbl/` git submodule contains
firmware and protocol reference material and is not built by the application.

## Extension points

Add machine sequencing to `GrblController` and its QML entry to `GrblEngine`,
transport framing/ordering to `GrblSerial`,
and parsing to the appropriate model. Keep QML focused on presentation and state
bindings. `GrblEngine.probe` exposes its uncreatable `GrblProbeController`, which
owns measured maps and settings; `GrblProbeSession` (hardware side) runs scans
and Find Z 0 and holds the active compensation map; `grblheightmapstore.h` reads
and writes map files; `MachineSnapshot` parses fresh machine
context and `GCodeCompensator` performs transactional file transformation. These
plain calculation/parser components can be tested without hardware. The
controller owns transport sessions and routes acknowledgements. See [probing](probing.md).
