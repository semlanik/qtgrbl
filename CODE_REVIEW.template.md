# QtGrbl code review — YYYY-MM-DD

<!--
How to start a new review file from this template (rotation):
1. Move the current file to the archive, named after its title date (plain
   `mv`: the file is not tracked by git):
     mkdir -p reviews && mv CODE_REVIEW.md reviews/CODE_REVIEW-<old date>.md
   Do the same for REVIEW_PROGRESS.md if it belongs to that review.
2. Copy this template to CODE_REVIEW.md and replace every <placeholder>.
3. Finding IDs continue from the archived file (see "Numbering" below);
   do not restart at 1, so tests and commit messages stay unambiguous.
4. Copy every finding that is still open (deferred, set aside, needs
   hardware check) into "Carried over", with its original ID.
5. Delete these HTML comments, or leave them: they do not render.

tests/review/mark_fixed.py depends on this layout:
- each finding starts with `**<ID>.** ` (bold ID, dot, space);
- the status goes right after it: `**<ID>.** ✅ **Fixed.** …`;
- `## Validation` holds a table and comes before `## Fixes`;
- fix notes are appended at the end of the file.
Keep those headings and the table columns when editing the template.
-->

Findings are numbered per section: **S** safety, **J** jobs and probing,
**U** UI and robustness, **C** cut by the findings limit. Numbering continues
from [`reviews/CODE_REVIEW-<previous date>.md`](reviews/CODE_REVIEW-<previous date>.md),
which ended at S<n>, J<n>, U<n>, C<n>. Tests in `tests/review/test_review.cpp`
are named after the finding: `s<NN>_<whatItChecks>`; the
[Validation](#validation) table maps them.

<!--
One paragraph per review run, newest last. Say: which IDs it produced, what
was reviewed (branch + commit, commit range, or uncommitted changes on top of
a commit), how (`/code-review <level>`, agents, second model), the build/test
state at review time, which findings were dropped and why, and the outcome.
-->

<S…, J…, U…> come from a <first/second/…> review (`/code-review <level>`) of
<branch `dev` at `<commit>` | `<from>..<to>` | the uncommitted <feature> changes
on top of `<commit>`>. All <n> CTest suites and the offscreen smoke test
<pass | fail: …>. Each finding was checked against the code and the `grbl/`
firmware; <dropped: … because …>. <Status: all fixed | open: …>.

## Carried over

<!-- Open findings from the archived file, original IDs kept. Remove the
section if there are none. -->

- ⏸️ **<ID>** (from `reviews/CODE_REVIEW-<date>.md`) **<title>**: <why it is
  still open, what would close it>.
- 🔧 **Needs checking on the machine:** <fixes or features that only a
  hardware run can confirm>.

## Safety: can move the machine wrongly or lose its position

<!--
Finding format. Status markers, placed right after the ID:
  (none)                   open
  ✅ **Fixed.**            fixed (commit in the Fixes section)
  ⏸️ **Deferred: <why>.**  kept open on purpose (maintainer decision, date)
  ❌ **Refuted.**          not a bug; say why under *Verified:*
Severity tags after the status, optional: *(Minor)*, *(Pre-existing)*.
Always cite `path:line`; for controller behaviour cite the firmware
(`grbl/grbl/<file>.c:<line>`). Say which earlier fix a regression comes from.
-->

**S<n>.** **<One-line statement of the defect>**
   (`src/grbl/QtGrbl/<file>.cpp:<line>`, from fix <ID> / `<commit>`).
   <What happens, with a concrete scenario: inputs, state, what the machine
   or UI does, and why that is wrong. Firmware references where relevant.>
   *Fix:* <the suggested change>.
   *Verified:* ✔️ **Confirmed** by `s<nn>_<test>` (<suite>): <what the
   failing test showed>.

## Jobs or probing aborted for no reason

**J<n>.** **<One-line statement of the defect>**
   (`<path>:<line>`).
   <Scenario.>
   *Fix:* <…>.
   *Verified:* <…>.

## UI and robustness

**U<n>.** *(Minor)* **<One-line statement of the defect>**
   (`<path>:<line>`).
   <Scenario.>
   *Fix:* <…>.
   *Verified:* <…>.

## Cut by the findings limit

<!-- Short items the review found but did not write up in full. -->

- (C<n>) <one line>.

## Suggested order

<!-- Keep current: what is done, what is open, and the order to fix the rest
(safety first, then anything other fixes depend on). -->

Done: <IDs>. Open: <IDs, with reason>. Next: <ID> → <ID> → <ID>.

## Validation

`tests/review/test_review.cpp` (ctest name `review`, Linux only) has one test,
or more, per finding. Each test asserts the **correct** behaviour, so it fails
while the finding is present and passes once it is fixed. The tests drive the
real `GrblSerial` and `GrblEngine` against a simulated GRBL 1.1 on a
pseudo-terminal. No hardware port is opened. Findings tested in another suite
(`statemachine`, `probing_integration`, `console`…) name it in the table.

First run on <date> against `<commit>` (<build type>, Qt <version>):
**<n> of <n> failed, so <IDs> were confirmed**. <Later runs.>

```sh
cmake --build build --target test_review
ctest --test-dir build -R review --output-on-failure
```

| # | Test | Before fixes | Now | What the failure showed |
| --- | --- | --- | --- | --- |
| S<n> | `s<nn>_<test>` | FAIL, confirmed | FAIL | <what the test saw on the unfixed code> |

## Fixes

<!--
One entry per fixed finding, appended by mark_fixed.py or by hand:
  **<ID>. <title>** (commit `<hash>`)
  <firmware check if the fix depends on controller behaviour; what changed;
  which tests cover it; what still needs a hardware check>
-->

## Round <n>: <topic> (<uncommitted on `<commit>` | commits `<a>..<b>`>)

<!--
Follow-up rounds: a short review of one change, below the main findings.
Number rounds on from the archived file. Each round gets an evaluation
paragraph once it is handled; do not delete the review text itself.
-->

<Build/test state, what was checked and found sound.> Issues and suggestions:

### Critical / High

1. **<Defect>** (`<path>:<line>`).
   <Scenario.>
   *Fix:* <…>.

### Suggestions

2. **<Suggestion>** (`<path>:<line>`).
   <Why.>

**Round <n> evaluation (<uncommitted | commit `<hash>`>).**
1. ✅ Applied: <what changed, which test>.
2. ❌ Not applied: <why, with the evidence: firmware line, test run…>.
