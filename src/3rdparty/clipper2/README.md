# Clipper2

Polygon union, difference and offsetting by Angus Johnson, Boost Software License 1.0
(`LICENSE`). It does not use Boost.

- Source: https://github.com/AngusJohnson/Clipper2, tag `Clipper2_2.0.1`,
  commit `21ebba05db8894f0c7217ad35ea518080f324946`, directory `CPP/Clipper2Lib`.
- Unmodified, built with `USINGZ` (see `CMakeLists.txt`). Only the engine and offset sources are here: `RectClip` and `Triangulate`, declared
  in the headers, do not link. The headers include each other, so all are kept but
  `clipper.export.h`.

To update, copy the same files from a newer tag and change this note.
