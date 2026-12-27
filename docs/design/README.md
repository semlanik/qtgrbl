# Design context for agents

These notes describe the current working tree, including probing and file
surface compensation. Start with [AGENTS.md](../../AGENTS.md), then read one note and its named
source files. Most tasks should not require loading this whole directory.

| Note | Scope |
| --- | --- |
| [Architecture](architecture.md) | Runtime ownership (backend host, registry, facades), module dependencies, extension points |
| [Transport](transport.md) | Command and response flow, dialect hooks, identification, ordering, limits, recovery caveats |
| [Data models](data-models.md) | Parser validity, coordinates, settings, console models |
| [UI and state](ui-state.md) | Connection states, control policies, jog behavior |
| [Probing](probing.md) | Grid acquisition, persistence, interpolation and G-code compensation |
| [PCB import](pcb-import.md) | Gerber and drill files to G-code: library, dialog, command line tool, rules to keep |
| [Build and checks](build-and-checks.md) | Dependencies, build commands, actual test coverage |
| [Backend audit](backend-audit.md) | Where protocol knowledge sat outside the backend, and its state after the selectable-backend work |

Use the source anchors to verify details before edits. Statements marked as gaps
describe existing implementation limitations; they do not authorize unrelated
fixes. The notes intentionally avoid line numbers, exhaustive API lists, and
machine-specific build paths so they stay cheap to maintain.

After a change, refresh affected contracts and gaps. Do not append task histories,
raw model transcripts, or build logs. For local delegation, keep raw artifacts
outside the repository and return only the useful findings to the parent context.
