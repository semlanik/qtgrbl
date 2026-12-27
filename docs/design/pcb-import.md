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
| `QtGrbl/Toolkit` | The user's tools: `tool.h` (types, parameters, limits, checks), `toolfile` (JSON), `Toolkit` (the list, a QML singleton), `ToolkitDialog.qml`, `ToolDrawing.qml` |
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

## Tools

The numbers of a cut (tip, angle, diameters) come from the toolkit only; there is no way to type
them in the import. Feeds, speeds and depths stay with the operation.

- **Which tool suits what:** V-bits and end mills marked for milling isolate, end mills marked for
  milling cut the outline, and drills and tools marked for drilling drill. A drill never mills.
- **A missing tool is an error** for that operation: the preview stays, no files are made
  (`Options::previewOnly`). No outline or no holes: no tool is asked for.
- **Start selection:** the tool used last, else the only suitable one. For a hole size the one used
  last, else the closest diameter; of two equally close the larger, a drill before an end mill, the
  longer cutting length; a V-bit only when nothing else drills.
- **A selected tool that is deleted or loses its mark** leaves the selection empty until the user
  picks another or opens the import again. Nothing takes its place silently.
- Selections are kept by tool id under `pcbImportTools/` in `appearance.ini`, when the user picks
  one and when files are saved.
- **`toolkit.json`** is written whole through `QSaveFile`. A damaged file is renamed (`.bad`) before
  a new one is written; a newer or unreadable one is never replaced, and saving is refused.
- **A generated name** follows the size notation printed on the boxes of bits (no public standard covers
  every type): `V-bit D4*60°*0.1*50L*3F` (shank, angle, tip, overall length, flutes), `End mill
  D1*4*D3.175*38L*2F` (diameter, cutting length, shank, overall length, flutes), `Drill
  D0.65*118°*10*D3.175*38L` (diameter, point angle, cutting length, shank, overall length). It is stored
  when the name is left empty and is not translated.
- A new parameter: its code and limits in `tool.cpp` (`toolParameters()`), its place in the generated
  name (`suggestedToolName()`) and its marker in `ToolDrawing.qml`. The dialog's fields and the file
  follow the list.
- Tool names are the user's text: they never go into G-code.

## Command line

```sh
qtgrbl-pcb --copper board-F_Cu.gtl --outline board-Edge_Cuts.gm1 \
           --drill board-PTH.drl --drill board-NPTH.drl --output gcode
```

`--back` for the back's copper; `--help` lists every option with its default. Exit code 0: done, 1:
an error (nothing written), 2: warnings and `--strict`. Existing files need `--force`.

## Tests

`tests/pcbcam` (`pcb_*`) covers the library and the tool, `tests/toolkit` the tools and
their dialog, `tests/pcbimport` the controller and the import dialog. `tests/data/pcb/rotary_sensor` is a real KiCad board.
