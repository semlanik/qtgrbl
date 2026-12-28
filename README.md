<img src="src/grbl/res/icon/qtgrbl-256.png" alt="QtGrbl" width="96">

# QtGrbl

QtGrbl is a desktop controller for CNC machines running
[GRBL](https://github.com/gnea/grbl) 1.1 or [grblHAL](https://github.com/grblHAL/core)
firmware over a serial port. It is written in C++17 and QML on Qt 6, and is
styled like a technical drawing.

Development and testing are done on Linux with GRBL 1.1h; grblHAL support is
tested against a simulator, not yet on a real board.

> **Safety:** QtGrbl moves real machines. Check limits, probe wiring and the
> clearance and depth values before running a probe or a program, and keep the
> emergency stop within reach.

## Features

![QtGrbl main window](readme/main_window.png)

### Connection and status

Pick a serial port, connect and follow the machine state, the work and machine
positions, and the active G-code modal state (motion, plane, distance, feed
mode, units, program, spindle, coolant).

The firmware selector left of the port list picks the firmware: **Auto** (the
default) identifies it on connect (`$I`), **GRBL** or **grblHAL** force one.
The choice is saved with the app settings; a forced choice that the controller
contradicts is marked red and noted in the work log.

### Machine control

Homing, feed hold and resume, stop, soft reset and alarm unlock. Buttons are
enabled only in the machine states where they are safe to use.

### Jogging and work zero

Jog to typed X/Y/Z positions in machine coordinates, within the travel set by
`$130`–`$132`, or hold a jog button to move until it is released. Zero the work position at the current point (`G92`), or return to
work zero (lift to Z 5 mm, move in XY, then down to Z0; the units and distance
mode in effect are restored afterwards). **Find Z 0** probes down onto a touch
plate at the current XY and stores the surface as Z 0 in the active work
coordinate system (`G10 L2`), so it survives a reset.

### Running programs

Select a G-code file in the Job panel and stream it to the controller. Before
running it, the panel shows what the file asks of the machine: size, lines and
commands, tools and tool changes, spindle direction and speed, coolant, the
feed range, rapid, linear and arc moves, probing and dwells, units, the X/Y/Z
extents and the program end. Files Start would refuse (too large, or with lines
longer than the firmware's line buffer, 79 characters on GRBL, or holding NUL
bytes) are flagged, as are commands the firmware does not accept.

**View file** (the eye beside the file) opens the whole program with line numbers. A regular-expression
filter narrows it to the matching lines; clicking a line number clears the
filter and jumps to that line. Files of any size open without being loaded
into memory: they are scanned in the background and read on demand.

![G-code file viewer filtered to comments and M/T codes](readme/job_file.png)

### Importing circuit boards

**Import PCB…** under **Tools** in the right panel turns the Gerber and drill files of a board (from
KiCad, for example) into G-code: isolation milling of one copper side, one drilling
file per diameter, and the outline with holding tabs. Pick the copper layer and the
outline and drill files beside it are found, and tools are picked from your toolkit for
the isolation, the outline and each hole size. A preview shows the paths and warns where
the bit does not fit between copper. The files are saved, by default in `gcode` beside the
Gerbers, and each can then be selected as the job. X0 Y0 is the board's lower
left corner. The same conversion is available on the command line as `qtgrbl-pcb`
(see `--help`). Slots are not supported yet.

### Toolkit

**Toolkit** in the main toolbar keeps the V-bits, end mills and drills you own, with their
dimensions and what each is suitable for. A drawing shows the tool with the dimensions you
enter marked on it. The import of circuit boards offers only the tools that suit the
operation, and needs one for each: without it no files are made.

### GRBL settings

Read the `$$` settings, edit them with their units, apply only the changed
values, and save a copy to a `.sgrbl` file. On grblHAL the settings list, types
and limits come from the controller (`$ES`).

![GRBL settings dialog](readme/settings.png)

### Height-map probing

With a job file selected, **Probe surface…** in the Tools section shows the area
the file needs and suggests a grid for it; both can be edited. Probe the grid with
`G38.2` after Find Z 0, view the surface in 3D,
save and load maps, and optionally have G-code files compensated for the
measured surface before they are streamed.

![Probe surface and compensate G-code dialog](readme/probe.png)

### Work log and command line

Every command and reply, except status reports, is logged with a timestamp and
can be saved to a file. Raw GRBL commands can be typed directly.

### Alarms and errors

Alarm and error codes are shown with their descriptions until they are
cleared; grblHAL's own codes use the texts the controller reports.

### Themes and languages

Blueprint, dark and light themes; English, German and Russian interface, both
switchable at runtime.

![Blueprint, dark and light themes](readme/main_window_carousel.gif)

## Requirements

- CMake 3.21 or newer and a C++17 compiler.
- Qt 6.10 or newer with Core, Gui, Qml, Quick, QuickControls2, QuickShapes,
  Quick3D, Scxml, SerialPort and LinguistTools; Test to build the tests.
- At run time, the QtQml.StateMachine and Qt Quick Controls, Dialogs and
  Layouts QML modules.

## Build and run

```sh
git clone https://github.com/semlanik/qtgrbl.git
cd qtgrbl
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/src/grbl/qtgrbl
```

For a Qt installed outside the system paths, add
`-DCMAKE_PREFIX_PATH=/path/to/Qt/<version>/<kit>`. Add `-DBUILD_TESTING=OFF` to
build only the application.

On Linux, the user needs access to the serial device, usually through the
`dialout` or `uucp` group.

The `grbl` submodule holds the firmware sources. It serves as the protocol
reference and is not needed for the build; fetch it with
`git submodule update --init` if you want it.

## Tests

```sh
ctest --test-dir build --output-on-failure
```

The tests never touch hardware. They cover the height-map math and G-code
compensation, the probe controller and the 3D view, G-code file statistics and
the file viewer model, the connection state machine and its UI policies, the
machine backend interface, the protocol parsers and both firmware dialects.
On Linux they also run integration tests against a simulated GRBL and grblHAL
on a pseudo-terminal.

## Translations

The interface follows the system language, and the language buttons next to the
theme switch it at runtime. The choice is saved with the theme. Catalogues
live in `src/grbl/i18n`. After changing user-visible text, refresh them with:

```sh
cmake --build build --target update_translations
```

Then translate the new entries in `qtgrbl_de.ts` and `qtgrbl_ru.ts`, for example
with Qt Linguist.

## Project layout

| Path | Contents |
| --- | --- |
| `src/grbl` | The application: `main.cpp`, fonts, icons and translations |
| `src/grbl/QtGrbl` | Serial transport, GRBL models, engine, probing, the job file panel and the main QML UI |
| `src/grbl/QtGrbl/machine` | The machine backend interface and host, the GRBL-family backend, its GRBL 1.1 and grblHAL dialects, protocol parsers and job rules |
| `src/grbl/Blueprint`, `src/grbl/BlueprintTheme` | The Qt Quick Controls style and its theme |
| `src/policystatemachine` | State-based enable/disable policies for controls |
| `tests` | Unit, UI and protocol-simulator tests |
| `docs/design` | Design notes on architecture, transport, models, UI state and probing |
| `grbl` | GRBL firmware (submodule) |

C++ code is formatted with the `.clang-format` in the repository root.

## License

MIT; see [LICENSE](LICENSE).
