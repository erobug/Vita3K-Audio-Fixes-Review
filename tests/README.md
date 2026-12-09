# Tests

Standalone checks for behaviour that cannot be reached from a running game. Three files, no
dependency on the emulator build.

| File | Covers | Cases |
|---|---|---|
| `lifecycle_test.cpp` | R5 liveness registry: stamps, reuse, system gate, rack release, zero-length release | 15 |
| `lifecycle_order_test.cpp` | R6 lock order: no guest access before the gate, reuse after address recycling | 17 |
| `ffmpeg_probe.c` | The bundled FFmpeg's MP3 output format (planar? bytes per sample?) | 5 |

Run with the matching `.bat`, from a Developer Command Prompt. `ffmpeg_probe` also needs the FFmpeg
headers and import libraries; the script expects `VITA3K_ROOT` to point at the checkout.

## What these tests prove, and what they do not

Both lifecycle tests **reproduce the decision logic** in standalone C rather than linking the
emulator. That is deliberate -- the registry is internal to `ngs.cpp` and has no public seam to test
through -- but it bounds what the results mean:

- **Proved:** the rules themselves are correct. A woken waiter is refused; a recycled address is
  rejected by its stamp; a teardown that begins mid-call is caught by the gate; releasing with
  `uReleaseMsecs == 0` silences rather than freezing.
- **Not proved:** that the production code calls these rules. Nothing here would fail if
  `ngs.cpp` stopped calling `still_live()`. That is covered only by reading the code and by the
  builds and runs recorded in `docs/`, and it is the part a reviewer should re-check by eye.

`lifecycle_order_test.cpp` is written as an explicit A/B: it runs the R5 sequence and the R6 sequence
through the same scenario and asserts that R5 reaches the freed object while R6 does not. The R5
branch is there to demonstrate the bug, not to be tested against.

## Known gap

`ffmpeg_probe.c` reports what the bundled decoder produces; it does not decode real MPEG-1,
MPEG-2 or MPEG-2.5 streams. The per-version capacity arithmetic is checked as an expression in
`lifecycle_test.cpp`, not against genuine bitstreams. Decoding three real files remains unverified,
and the README says so.

---

## `patch_lifecycle_test.cpp` — Patch 两端与所有权（19 项）

Covers the patch exports, which had a longer history of mistakes than the voice path:

| Section | What it pins |
|---|---|
| 1 | A destination rack released while the source lives: R8 refuses, R7 wrongly accepts |
| 2 | A fully live patch still gets through |
| 3 | A registry miss means the patch was destroyed, not merely un-routed |
| 4 | The guard reports a usable owner together with `alive` (model only, see the caveat below) |
| 5 | A dead source is refused as well as a dead destination |
| 6 | A patch re-routed while the caller waits on the lock: a liveness-only check passes on the stale snapshot, re-reading the registry does not |
| 7 | A different patch handle does not resolve to an existing record |

Sections 1 and 4 keep R7's wrong sequence beside R8's, so the defect is visible rather
than merely asserted.

**Caveat on section 4.** `PatchAccess` guarantees that the `shared_ptr<SystemHostState>`
outlives the lock through member declaration order (`host` before `held`). This test
models the invariant with plain pointers and a counter; it does **not** exercise C++
destructor ordering. Only reading the class confirms that part.

### Running

```
run-patch-lifecycle-test.bat
```

Needs the MSVC toolchain, no FFmpeg.

---

## What these tests cannot show

All of these tests reproduce decision logic in a standalone model. None of them links
`ngs.cpp` or `codec/`. So they can show that a rule, once implemented, behaves as
described -- and that an earlier wrong ordering does not. They cannot show that the
production code calls the rule, or that the guard is constructed on every path.

In particular, if `SceNgs.cpp` stopped calling `still_live()` or reused the R7 ordering,
every test here would still pass. That linkage has to be established by reading the
export bodies (and by the emulator actually running the title), not by these files.
