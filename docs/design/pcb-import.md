# PCB import

Turns the Gerber and Excellon files of a circuit board into GRBL 1.1 programs: isolation of
one copper side, one drilling file per diameter, and the outline with tabs. It only makes
files. The import dialog and the command line tool never talk to the machine.

## Parts

| Part | Responsibility |
| --- | --- |
| `src/pcbcam` (`PcbCam`, static library) | Everything from files to G-code: pure functions for any thread, Qt Core and the bundled Clipper2 (`src/3rdparty/clipper2`) only. No exception leaves it |
| `pcbjob.h` | The whole public contract: `Options`, `validate()`, `generate()`, `Result` |
| `optionfields.h` | Every number of `Options` by name: the command line, the settings and the dialog share it |
| `src/pcbcam/cli` (`qtgrbl-pcb`) | The command line tool |
| `QtGrbl/PcbImport` | `PcbImportController` (choices, settings, background run, saving), `PcbPreview`, `PcbImportDialog.qml` |

The way through the library: `gerberlexer` → `gerberparser` (state) → `gerberdrawing` (shapes and
polarity, `aperture`, `aperturemacro`, `macroexpression`); `excellonparser`; `boardoutline` chains
the outline's strokes; `isolation`, `narrowgaps`, `outlinecut` (with `outlinetabs`) and `ordering`
make the paths; `gcodewriter` writes them.

## Rules to keep

- **Geometry** is in integer nanometres, Y up, outer contours counter-clockwise. `Rect64::top`
  is therefore the *smallest* Y.
- **No cut enters what stays.** Every offset adds `Margin` (0.005 mm), which covers the chord errors
  (`ArcTolerance`, `OffsetTolerance`) and the four decimals written. Change them together. The
  tests read the G-code back, sweep it with the bit and compare with exact shapes.
- **A file is refused, not guessed at.** What a parser does not know is an error with its line:
  slots, step and repeat, incremental coordinates, thermal macros, G74 arcs, negative files.
- **Limits** come before memory is used: 32 MiB per file, `MaximumPoints` at every stage,
  `MaximumRawPoints` inside an offset, and 200000 lines per program, as a job may have.
- **No M2 or M30** at the end: GRBL would select G54, and the next file of the set would run in
  another work frame. Tool changes are separate files.
- **Zero** is the lower left corner of the outline's box (of the copper without an outline), for
  every file of a side. The back is mirrored left to right in the same box.
- **Warnings** still give files: gaps the bit does not fit, holes outside the board, a contour
  too short for its tabs. An error gives none.
- G-code comments are English ASCII; messages are translated with `Tr::tr()` (`translation.h`).

## The dialog

Choosing a Gerber file finds the others beside it by their X2 `FileFunction` and the start of
their names. A change converts again after 200 ms in the controller's own thread pool; a
generation counter and a cancel flag let only the newest run's result through, and closing the
dialog cancels it. Options are saved under `pcbImport/` in `appearance.ini`. Saving asks before
it replaces files. "Use as job" selects a saved file under the same conditions as Select file.

## Command line

```sh
qtgrbl-pcb --copper board-F_Cu.gtl --outline board-Edge_Cuts.gm1 \
           --drill board-PTH.drl --drill board-NPTH.drl --output gcode
```

`--back` for the back's copper; `--help` lists every option with its default. Exit code 0: done, 1:
an error (nothing written), 2: warnings and `--strict`. Existing files need `--force`.

## Tests

`tests/pcbcam` (`pcb_*`) covers the library and the tool, `tests/pcbimport` the controller and the
dialog. `tests/data/pcb/rotary_sensor` is a real KiCad board.
