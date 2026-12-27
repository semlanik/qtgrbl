# Architecture

## Runtime and ownership

`src/grbl/main.cpp` creates `QGuiApplication`, installs the digital display font,
registers the machine value types, creates one `MachineBackendHost` with the
facades (engine, connection, console) and starts it with
`MachineBackendRegistry::create("grbl-family")`, then creates one
`QQmlApplicationEngine` and loads `QtGrbl/Main`. The host owns the backend and
the worker thread `grbl` it runs in: everything that talks to the controller
lives there. The GUI thread holds the facades, which mirror what the backend
reports through queued signals carrying values (`machine/machinetypes.h`) and
send requests with `QMetaObject::invokeMethod` (direct when both share a
thread, as in tests that start the host unthreaded). On `aboutToQuit`
`MachineBackendHost::shutdown()` runs the backend's `shutdown()` blocking-queued,
moves it back to the main thread and joins the thread.

| Component | Responsibility and ownership |
| --- | --- |
| `MachineBackendHost` (`machine/`) | Owned by `main.cpp`; owns the `MachineBackend` and its thread; `start()` attaches engine, connection, console and `BackendSelection` (engine first: it attaches the probe controller to the backend's `probeSession()`); `replace()` swaps the backend only while disconnected (detach all, delete the old one in its thread, attach the new one); `shutdown()` |
| `MachineBackendRegistry` | Backend families by id (`grbl-family`) and the firmware choices (`auto`, `grbl`, `grblhal`) |
| `MachineBackend` | The interface every facade talks to: transport, handshake (`identify()`, `requestSettings()`), machine commands, operations, normalized reports (`MachineStatus`, `ModalState`, `SettingValue`, `MachineParameters`, identity, capabilities, descriptions) |
| `GrblFamilyBackend` | The GRBL-family backend (hardware thread); owns its `GrblSerial` (a child, no singleton), `GrblPositionTracker`, `GrblProbeSession`, `GrblJogSequencer`; reply routing, identification, operations and job lines, stop sequence, deadlines, 200 ms status polling; what differs per firmware comes from an immutable `GrblDialect` (`grbl11Dialect()`, `grblHalDialect()`, `machine/grbldialects.h`) |
| `GrblSerial` | Hardware thread, owned by the backend; `QSerialPort`, outgoing command queue, active command, transport status and error/alarm codes; line limits and the alarms that reset the controller come from the backend's dialect |
| `GrblEngine` | GUI process singleton and QML facade; follows the attached backend; owns modal G-code state, reported machine status, settings model, jog and probe facades, the selected file and its `GrblJobFile`; mirrors the running operation (`activity`, a `GrblActivity`; `busy` is any), error, job progress, homing, `identified`/`firmware`, `settingsLoaded` and `MachineParameters` |
| `GrblConnection` | GUI process singleton, QML name `GrblSerial`; port list and selection, mirrors transport status/connected/error/alarm of the attached backend, forwards connect and clear requests |
| `GrblConsole` | Process singleton; command/response records as the backend classifies them, the app's notes, interactive input history |
| `BackendSelection` | QML singleton; the persisted firmware choice, the detected firmware and the mismatch warning (see [UI state](ui-state.md)) |
| QML `Main` | Window, toolbars, dialogs, connection state machine and control bindings |
| `GrblJobFile` | GUI thread list model of the selected file (`JobControl/`): a worker-thread scan collects `GCodeStatistics` under the backend's `JobRules` and a sparse line index; rows are read from disk in cached chunks, the file is never held in memory or kept open |
| `GrblJobRecovery` | GUI thread, owned by `GrblEngine` (`recovery`); the job checkpoint on disk from the backend's job signals, resume previews and nearest-line search on its own pool (see [UI state](ui-state.md#job-recovery)) |
| `Toolkit` | GUI thread, QML singleton; the list of the user's tools, kept in `toolkit.json` beside `appearance.ini`; no machine access (see [PCB import](pcb-import.md)) |
| `PcbImportController` | GUI thread, owned by `PcbImportDialog.qml`; runs `PcbCam::generate()` on its own pool and saves the files; no machine access (see [PCB import](pcb-import.md)) |
| `StatePolicyCollection` | Process singleton; active UI state names and attached item-enabling policies |

Facades know only `MachineBackend` (`attach()`/`detach()`, driven by the host);
no GUI-side code includes the transport, `GrblResponse` or writes `$` commands
(`tests/backend` checks the includes). The code mappers, `GrblSettingsModel` and
`GrblJobFile` get the dialect's tables, descriptors and rules through the
engine. Children move with their parent: give timers, sessions and ports in the
hardware thread a parent. Singleton adapters use `QML_FOREIGN` and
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
  |   + PcbCam static library (src/pcbcam; also in the tool qtgrbl-pcb)
  |       + Clipper2 (src/3rdparty/clipper2)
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

Add machine sequencing to `GrblFamilyBackend` (behind a `MachineBackend` request)
and its QML entry to `GrblEngine`; what differs between GRBL 1.1 and grblHAL to
the dialects (`machine/grbl11dialect.cpp`, `machine/grblhaldialect.cpp`);
transport framing/ordering to `GrblSerial`; reply parsing to `machine/grblparsers.*`,
shared by the backend and `MachineSnapshot`. Another firmware family is a new
`MachineBackend` registered in `MachineBackendRegistry`. Keep QML focused on
presentation and state bindings. `GrblEngine.probe` exposes its uncreatable
`GrblProbeController`, which owns measured maps and settings and talks to the
backend's `ProbeSession`; `GrblProbeSession` (hardware side) runs scans
and Find Z 0 and holds the active compensation map; `grblheightmapstore.h` reads
and writes map files; `MachineSnapshot` parses fresh machine
context and `GCodeCompensator` performs transactional file transformation. These
plain calculation/parser components can be tested without hardware. The
backend owns transport sessions and routes acknowledgements. See [probing](probing.md).
