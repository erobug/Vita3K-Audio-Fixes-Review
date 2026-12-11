# Tests

Standalone checks for behaviour that cannot be reached from a running game. Twenty-seven sources:
eighteen that assert, and three probes. No dependency on the emulator build (only `ffmpeg_probe.c`,
`mp3_frame_size_test.cpp` and `aac_duration_test.cpp` link FFmpeg).

**622 assertions in total, all passing as of the R41 drain-test-quality round** across 27 suites. Every suite
has a `run-*.bat`. The count grew in R30 because the R30 review found that the suites added
in earlier rounds did not actually cover the behaviours those rounds had changed:

- `envelope_release_test.cpp` 12 -> 41. The model still used the per-sample `fReleaseScale`
  decrement that production had replaced with counter-plus-fraction rebasing, and it had no
  coverage for release durations above `INT32_MAX` ms, which is where the R30 narrowing bug
  lived.
- `scheduler_release_test.c` 24 -> 51. Three new cases pin the mute gate (a bypassed envelope
  with a player that reports completion must still withhold the block), the snapshot recheck
  (a voice released by an earlier callback is skipped, while one a later Play restarted is
  not), and that `FINALIZING` keeps running.

**Every suite here is an independent model of the production logic, not code linked against
Vita3K.** That is the structural weakness the R30 review identified: a model can drift and
still print PASS, and both files above had in fact drifted. Realigning them was a
prerequisite for the new assertions to mean anything.

Because of that, `run-negative-control.bat` exists. It reverts the three R30 behaviours in a
scratch copy of the models, rebuilds them, and expects the suites to go red:

```text
envelope   3 durations x 4 assertions   the int32 narrowing
scheduler  1 assertion                  the !finished mute gate
scheduler  3 assertions                 the missing snapshot recheck
```

16 assertions fail against the reverted models. Anything that passes in both directions is
not testing what it claims to test. The runner is excluded from `_all_suites.bat`, since its
failures are the expected outcome rather than a regression.

Two runners were repaired in R27 as well. `run-codec-partly-decode-test.bat` and
`run-lifecycle-test.bat` had neither `setlocal` nor a captured exit code: the batch returned
whatever `cl.exe` last set, so a test executable that reported failures and exited non-zero
still looked like a clean run. Both now isolate the vcvars64 environment, keep the test's own
exit code, and delete their artefacts. The harness that runs all of them also stopped appending
`RUNNER_EXIT` to the runner's own log (that append races the parent's redirect handle and
silently lost the line for whichever suites finished first); exit codes now go to a separate
`_exits.txt`.

| File | Covers | Cases |
|---|---|---|
| `lifecycle_test.cpp` | R5 liveness registry: stamps, reuse, system gate, rack release, zero-length release | 14 |
| `lifecycle_order_test.cpp` | R6 lock order: no guest access before the gate, reuse after address recycling | 17 |
| `patch_lifecycle_test.cpp` | R8/R9 patch gate: both ends validated under the lock, re-read after waiting, miss means destroyed, cross-system refused; R37 adds the full staged-volume lifecycle and the wrap guard; R38 adds a replacement at the released destination's address, where an address-only sweep clears a slot the generation-aware one leaves alone; the last round makes the generation required rather than falling back to the address, and pins the three facts the rule rests on | 84 |
| `ffmpeg_probe.c` | The bundled FFmpeg's MP3 output format (planar? bytes per sample?). A probe, not a test: it prints what it finds and asserts nothing | -- |
| `mp3_frame_size_test.cpp` | Real MPEG-1/2/2.5 bitstreams: frame sizes and budget fit. R31 adds the header-to-sample-count mapping applied to real header bytes, and a measured mismatch: a mono MPEG-1 stream decoded under an MPEG-2 declaration yields 1152 samples against a 1152-byte budget. R32 adds the channel mode from real headers, and measures both halves of the AAC finding: at 192 kHz avcodec_open2() fails while a mono swresample context still initialises. R33 adds a real 48 kHz to 24 kHz conversion: 2048 samples become 1024, both 42.7 ms, where pass-through would be 85.3 ms | 56 |
| `envelope_release_test.cpp` | Release ramp: start gain, completion, and silence for the rest of the block; release durations across the whole `uint32` range, and a duration change mid-ramp | 41 |
| `envelope_replay_test.cpp` | Release state across playback cycles: an interrupted release must not silence the voice when it plays again | 9 |
| `envelope_lifecycle_test.cpp` | Point-index clamping before use, and pause/resume leaving a mid-release ramp alone | 14 |
| `scheduler_release_test.c` | A ramping release keeps the voice queued for every block it lasts; downstream modules still see the last block; a bypassed envelope does not own the release; a release owner that cannot run this pass is treated as no owner; the abandoned-release mute gate, snapshot skipping, and FINALIZING staying runnable | 51 |
| `envelope_segment_test.c` | Segment rewind on replay, steady amplitude for an all-instant loop, the player keeping its position while a release ramps; segment progress over a 1000000 ms point, run against the pre-fix float accumulator; the per-block clamp bound, which must not round the length through float; and the sub-sample carry across an instant point; and elapsed time dropped when a point's duration is edited to zero | 32 |
| `module_pass_test.c` | Biquad history cleared only on a transition into ACTIVE, so a reused voice does not filter the previous playback into the new one; a zero wet level attenuating rather than returning early; `Comb::init` keeping damping below 1, and how much of the diffusion range that ceiling re-tunes | 20 |
| `rack_addressing_test.cpp` | Rack base alignment refused before placement-new; the raw-pointer lookup key, and why the two `Ptr` spellings disagree on the page-table path | 11 |
| `rack_release_wait_test.cpp` | `sceNgsRackRelease`'s synchronous wait predicated on "scheduler idle or closing": the second-update interleaving, spurious wakeups, and teardown winning | 12 |
| `decoder_lock_drain_test.cpp` | The decoder lock being recursive so ClearContext from decode cannot deadlock; a failing flush propagated; the pre-send drain and its capacity guard; `sceAudiodecPartlyDecode` taking the same lock as the other two entry points | 24 |
| `codec_partly_decode_test.cpp` | The four findings of the A-8 review, which no existing test covered: PartlyDecode rejecting a non-ATRAC9 handle (and the scratch-span overrun that the missing check allowed), a broken resampler no longer claiming drainable output, the ATRAC9 size query not counting as progress, and `DecodeNFrames` continuing to the next slot when the backlog fills one. Also pins the ordering inside `has_drainable_output()` -- `frame_feedable` returns before `resampler_broken` is consulted. R31 adds an MP3 packet from the other MPEG version: the old shape reported success with no PCM written, the new one refuses it before the ES is consumed. R32 adds the room a drain leaves behind, a still-pending backlog, the multi-slot case, and the ATRAC9 flush model | 67 |
| `probe_tail_energy.c` | Measurement: comb tail energy over 2 s at each candidate damping ceiling. A probe -- explains why 0.95 and not "just below 1" | -- |
| `probe_pole_corner.c` | Measurement: the one-pole corner each candidate coefficient produces. A probe -- shows "just below 1" sits at 0 Hz | -- |
| `boundary_math_test.c` | The numeric and boundary findings of the second through fourth review rounds: the rack size wrap and its saturation guard, the `patch_bytes` multiply that wraps before the wide accumulator sees it, the bandpass-zero DC leak, `std::clamp` passing NaN through in four reverb fields, an envelope release whose float32 step falls below the ulp, and the voice-count bound that stops `init_rack` sizing a host container from an unvalidated guest count | 84 |

Run with the matching `.bat`, from a Developer Command Prompt.

`run-ffmpeg-probe.bat` and `run-mp3-frame-size-test.bat` link against the emulator's own FFmpeg,
so they need a Vita3K checkout. Both read `FFDIR` and only fall back to a sibling `../Vita3K`
when it is unset; set it before running if your checkout lives elsewhere:

```
set FFDIR=D:\src\Vita3K
run-mp3-frame-size-test.bat
```

The other twelve runners need only the MSVC toolchain.

Both FFmpeg runners `pushd` to their own directory and `popd` on every exit path, so they
compile in place without leaving the caller's working directory changed.

## What these tests prove, and what they do not

The lifecycle tests **reproduce the decision logic** in standalone C rather than linking the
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

## Evidence tiers

The review keeps asking how much a passing suite proves. This is the honest answer, per suite,
and it does not change unless a suite starts linking production code.

| Tier | What it means | Suites |
|---|---|---|
| 1. Independent model | A re-implementation of the production logic, compiled on its own. A drift from production shows as PASS. | `boundary_math_test`, `decoder_lock_drain_test`, `envelope_lifecycle_test`, `envelope_release_test`, `envelope_replay_test`, `envelope_segment_test`, `lifecycle_order_test`, `lifecycle_test`, `module_pass_test`, `patch_lifecycle_test`, `rack_addressing_test`, `rack_release_wait_test`, `scheduler_release_test`, `codec_partly_decode_test` |
| 2. Real data / real library | Calls the real FFmpeg (or feeds real bitstreams), so the *library* behaviour is measured; the surrounding control flow is still a model. | `mp3_frame_size_test`, and the probes `ffmpeg_probe`, `probe_pole_corner`, `probe_tail_energy` |
| 3. Production integration | Links the emulator's own translation units. | **none** |
| 4. In game | A packaged build played on hardware. | A+C `4612-ed130dc0`, `4614-d72cfe01` |

Two consequences worth stating rather than hiding:

- **`test_flush_discards_frame` and the Atrac9 slot model are tier 1.** They describe the state
  transition that `flush()` and `receive()` must have; they do not execute either function. The
  R34 review is right that this is insufficient to prove the production implementation.
- **`envelope_segment_test` cases 6-9 are tier 1.** The arithmetic in them (the float stall at
  524288, the 127 ms clamp gap, the sub-sample carry) is reproducible and the numbers came from
  real measurements, but the code under test is a copy.

Why not link production: `envelope.cpp` needs the NGS module, scheduler and rack types, and
`atrac9.cpp` needs the LibAtrac9 decoder handle. Neither links into a standalone `cl` invocation
without pulling in the emulator's object graph, which the harness deliberately does not do. A
future seam would be to move the pure helpers (the clamp bound, the counter rebase, the padding
skip) into header-only functions that both sides include; that is a refactor of production code,
not a test change, and it is not in this round.

## Remaining gaps

The MP3 sizing question is now covered by `mp3_frame_size_test.cpp`: it builds Layer III input
for MPEG-1, MPEG-2 and MPEG-2.5 and runs it through the real decoder, which reports 1152 / 576 /
576 samples per frame. What is still **not** covered:

- **Non-silent audio.** The frames are constructed, so their headers, sizes and output format are
  real but the spectrum is not. Nothing here says anything about decoded sound quality.
- **Encoder-produced files.** The bundled FFmpeg has no MP3 encoder (`--disable-everything`, with
  only `--enable-decoder=mp3`), so no real-world bitstream is exercised: no variable bitrate, no
  joint stereo variants, no bit reservoir stress.
- **The production path.** These tests call FFmpeg the way `receive()` does but never go through
  `Mp3DecoderState`, so they cannot show that the export path uses these bounds.
- **ClearContext.** `sceAudiodecClearContext` is still not triggered from inside a game; only its
  code path is covered by reading.

---

## `patch_lifecycle_test.cpp` — Patch 两端与所有权（84 项）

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
| 8 | **R10:** a routing whose ends sit in different systems is not registered, so PatchAccess refuses it |
| 9 | **R10:** the same system with two racks registers and is accepted |

Section 1 keeps R7's wrong sequence beside R8's, so the defect is visible rather than merely
asserted. Section 4 models the owner-held invariant and explicitly does **not** prove C++
destructor order -- that comes from member declaration order in `PatchAccess`.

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

---

## `mp3_frame_size_test.cpp` — real bitstreams, all three MPEG versions (56 checks)

This closes the gap R4 raised: previously the MP3 work was only justified by the
capacity arithmetic, which says nothing about what the real decoder emits.

The bundled FFmpeg cannot encode MP3 -- it is built with `--disable-everything` and
enables only `--enable-decoder=mp3`, with no MP3 encoder and no libmp3lame. So the
streams are constructed instead: a valid Layer III frame header per frame (which carries
the version, sample rate and bitrate that decide the frame length) followed by a zeroed
main_data section. The decoder then reports the frame size and format for real.

| Version | Spec frame size | Decoder reported | Budget admitted |
|---|---:|---:|---:|
| MPEG-1 @ 44100 Hz | 1152 | **1152** | all 16 frames |
| MPEG-2 @ 22050 Hz | 576 | **576** | all 16 frames |
| MPEG-2.5 @ 11025 Hz | 576 | **576** | all 16 frames |

It also reproduces the R3 defect on real frames: applying the MPEG-1 bound of 1152 to an
MPEG-2 stream rejects every frame of a stream that decodes perfectly.

**Boundary, stated plainly.** The audio is silence -- frame headers, frame sizes, sample
rates and output format are real, the spectrum is not. That is sufficient for sizing and
format questions and for nothing else. And as with every test here, it calls FFmpeg the
way `receive()` does without going through `Mp3DecoderState`, so it cannot prove the
export path uses these bounds.

### Running

```
run-mp3-frame-size-test.bat
```

Needs the FFmpeg import libraries from a Vita3K build tree; set `FFDIR` to that checkout.

---

## `envelope_release_test.cpp` — release behaviour (41 assertions)

Added because the release wiring had no test, and two of its behaviours were wrong in
ways only a test would show:

| Section | What it pins |
|---|---|
| 1 | `uReleaseMsecs == 0` silences immediately and stays silent |
| 2 | A positive release ramps monotonically over roughly the requested time |
| 3 | Release starts from the live interpolated gain, not the segment's start value |
| 4 | A release finishing mid-block keeps every remaining sample silent |
| 5 | A new release does not inherit the previous one's finished state |

Section 3 is the one that matters most: `fCurrentHeight` holds the segment start until the
segment completes, so a KeyOff mid-Attack used to jump the gain backwards. Measured at the
halfway point of a 1.0-second attack from silence: segment start 0.000, live gain 0.500.

### Running

```
run-envelope-release-test.bat
```

Needs only the MSVC toolchain.

## `aac_duration_test.cpp` — AAC duration self-consistency (5 assertions)

Added in R39 for the one finding on PR #4577 that could not be closed by argument: CodeRabbit's
Major claiming that SBR/HE-AAC output plays at half speed. The thread had stayed open because
the scenario was asserted rather than measured, so this measures what can be measured.

It demuxes a real ADTS stream with `avformat`, decodes it with the same `avcodec-61` Vita3K
ships, and pushes every frame through the two `swresample` configurations in question:

| Config | What it models |
|---|---|
| (A) same rate both sides | what `aac.cpp` does now |
| (B) decoder rate → declared rate | what the earlier commit did |

For each it reports the emitted sample count and the duration those samples represent at the
rate the code would report. Both come out at 49152 samples / 2.048 s for a 2.000 s AAC-LC
stream, so under AAC-LC the two configurations are the *same* conversion and duration cannot
diverge. That is the honest result: the Major's scenario needs the decoder's rate to differ
from the declared rate, which AAC-LC does not do.

**What it does not show.** The shipped encoder has no HE-AAC support (the native `aac` encoder
rejects `-profile:a aac_he`; `aac_mf` exposes no profile option; libfdk_aac is not built in),
so a genuine SBR stream cannot be produced or decoded here. And nothing here establishes what
the guest does with `DecoderQuery::SAMPLE_RATE` — that is the premise CodeRabbit retracted its
finding down to, and only hardware can settle it.

Requires the packaged FFmpeg import libraries and DLLs, like `mp3_frame_size_test.cpp`:

```
run-aac-duration-test.bat
```

## `sbr_duration_model.c` — SBR arithmetic (9 assertions)

The arithmetic half of the same question, kept separate so it is never mistaken for a decode.

Under the review's premise — the guest plays at the reported rate — a 2048-sample SBR frame
emitted at 48 kHz spans 42.67 ms, while a guest that believes the rate is 24 kHz reads 85.33 ms
for it. That factor is exactly 2, so the review's numbers are right and are recorded as right.

It also pins the counter-case: if the guest instead paces by the decoder's own rate, then
pass-through is already correct and *conversion* would halve the duration. Both directions are
asserted on purpose, because a model that only supports one of them is not a model of the
question — it is a restatement of the answer. Which direction applies depends on what the guest
does with the reported value, and only hardware settles that.

```
run-sbr-duration-model.bat
```

Needs only the MSVC toolchain.

## `aac_sbr_observed_test.c` — the SBR case as observed (13 assertions)

The two suites above are models. This one is data: it asserts the stream shapes found in a real
log, from the diagnostic build `4610-2972dfd9`, whose `aac.cpp` sets `input_rate =
out_sample_rate` — the same configuration PR #4577 ships, so these numbers describe shipped
behaviour rather than a modified build.

Three shapes, deduplicated from 87 per-stream log lines across four titles:

| Occurrences | Declared | Decoder reports | Samples/frame |
|---|---|---|---|
| 67 | 24000 Hz / 1 ch | **48000 Hz / 2 ch** | **2048** |
| 17 | 48000 Hz / 1 ch | 48000 Hz / 1 ch | 1024 |
| 3 | 48000 Hz / 2 ch | 48000 Hz / 2 ch | 1024 |

By title: **PCSG01124 has 37 of 38 streams in the SBR shape** — that is the title this work is
for. PCSH00275 is 30 of 30. PCSG00992 and PCSG00786 are 0. The 67 `is_sbr: 1` lines agree
independently with the 67 SBR decodes.

Three things this established that argument alone had not:

1. SBR is not hypothetical here — it is the *dominant* AAC shape in the title being fixed.
2. **The channel count doubles as well as the rate** (1 → 2 ch). Both the review and my own
   reply had discussed only the rate, so the byte arithmetic was understated by a further 2x.
3. The reason recorded for reverting the conversion is contradicted by this data. `aa640f8e`
   wrote that the decoder may report a *lower* rate and converting upward would exceed the PCM
   budget; the observed direction is the opposite, and the budget works out to 2048 sample
   frames for a 2048-frame frame because the caller passes capacity in *frames at the declared
   layout*, not in bytes. One `receive()` delivers it whole.

Point 3 is why the suite asserts `the byte budget is not the failure mechanism` explicitly. It
looks 2x short and is not, and that is exactly the mistake available here.

What it does not say: the log contains no `AAC resample failed` line and no refusal, so nothing
here shows a sample was dropped. The silencing that forced the revert remains unexplained.

```
run-aac-sbr-observed-test.bat
```

Needs only the MSVC toolchain.

## `sbr_semantics_test.cpp` — what the sample count means (9 assertions)

Measures `swr_convert`'s semantics against libswresample rather than arguing about them.

- `out_count` counts **sample frames**, one per channel. 2048 planar frames in produce 2048
  frames out, and the count does not change when the output goes from 1 to 2 channels.
- 2048 frames at 48000 Hz is **42.6667 ms**; the same number read at 24000 Hz is 85.3333 ms,
  ratio exactly 2. So the review's arithmetic is right — the misreading does double the duration.
- Converting 2048 frames from 48 kHz to 24 kHz emits **1008** frames on the first call, not 1024.
  The 16-frame shortfall is the polyphase filter's delay and drains on a later `receive()`. The
  suite asserts 1008 because that is what swr produces; asserting 1024 would encode a number the
  library never returns.

```
run-sbr-semantics-test.bat   (needs the FFmpeg headers under FFDIR)
```

## `sbr_revert_repro_test.cpp` — testing the reason the conversion was reverted (11 assertions)

R33 (`0de85c93`) told the resampler the frame's real rate as input; `aa640f8e` reverted it and
recorded that "the decoder can report a LOWER rate than the guest declared, and converting that up
doubles the sample count past the PCM budget". This drives all three configurations through the
same capacity arithmetic `receive()` uses and checks that claim directly.

| Config | in_rate | out_rate | Frames out (first call) | vs budget 2048 |
|---|---|---|---|---|
| A current pass-through | 24000 (wrong) | 24000 | **2048** | exactly full, no headroom |
| B R33 conversion | 48000 (real) | 24000 | **1008** | half tied up, ample room |
| C candidate | 48000 | 24000 | 1008 | same as B |

The revert's mechanism needs `decoder_rate < declared_rate`. Constructing that direction in the
lab **does** reproduce it — 1 ch @24000, 1024 frames → 1 ch @48000 wants 2016 frames and gets
clipped to the 1024-frame capacity. But the observed SBR streams go the other way (48000 > 24000),
where the conversion **halves** the frame count and fits comfortably.

So the recorded mechanism is real in a direction these games do not use, and cannot explain the
silencing. The one difference actually measured between A and B is delivery shape: A retains 0
frames and delivers in one call; B retains 1040 and needs a drain. Whether that is fatal depends
on the guest's drain loop, which is the part still open in the review thread.

```
run-sbr-revert-repro-test.bat   (needs the FFmpeg headers under FFDIR)
```

## `swr_delay_flush_test.cpp` — the delay that never clears (7 assertions)

`swr_get_delay()` is not a count of undelivered audio. On a converting context it holds a residual
value forever, even after every sample it represents has been handed out:

| step | produced | delay after |
|:--|:--|:--|
| feed 2048 @48k → 24k | 1008 | **16** |
| flush (null input) #0 | 16 | **16** |
| flush #1 | 0 | **16** |
| flush #2 | 0 | **16** |

The 16 samples in the filter tail are emitted on the first flush; the reported delay then stays at
16 permanently. Non-converting contexts report 0 throughout, which is why only the downsampling path
was affected.

```
run-swr-delay-flush-test.bat
```

## `aac_drain_stall_sim_test.cpp` — the stall, replayed (7 assertions)

Feeds the delay above into the actual `0de85c93` control flow (`drain_pending()`, then "if still
drainable, continue only when PCM was written, otherwise break out of the whole call") and runs it
four times:

| config | ES consumed per call | stall breaks |
|:--|:--|:--|
| pass-through 24k→24k | 1, 1, 1, 1 | 0, 0, 0, 0 |
| conversion 48k→24k | 1, 0, 0, 0 | 1, 2, 3, 4 |

One frame is delivered, then every later call breaks before consuming ES and `pcm_size_given` stays
at zero. That is the silence, and it is permanent.

```
run-aac-drain-stall-sim-test.bat
```

Note on scope: this replays the control flow as written, not the shipped binary. It establishes
that the recorded revert reason was wrong and identifies the actual defect; it does not by itself
prove the final fix, which still needs the drain contract reworked and hardware verification.

## `aac_drain_semantics_test.cpp` — the drain fix, against the project's own resampler (25 assertions)

The first suite built against the FFmpeg this project actually links rather than the system
installation. That distinction matters: the system FFmpeg here is 8.x (`swresample-6`,
`avutil-60`), while Vita3K pins `Vita3K/ffmpeg-core` at `eaf918c`, whose
`LIBSWRESAMPLE_VERSION_MAJOR` is 5. Every earlier delay measurement in this repository used the
wrong one. This suite compiles against `external/ffmpeg/include`, links
`build/ci-windows-msvc/external/ffmpeg/lib/swresample.lib`, runs beside `swresample-5.dll` and
`avutil-59.dll`, and asserts that the compile-time and runtime versions agree and that the major
is 5.

### PCM content, not sample counts

An earlier version of this suite compared totals only, which cannot tell "the right audio arrived"
from "the right number of samples arrived, duplicated or reordered". It now:

- gives every packet its own deterministic triangle wave (frequency and phase vary per packet, and
  the two input planes differ), so a repeated or swapped packet is visible in the samples;
- advances the output pointer exactly as `SceAudiodecUser.cpp` does at its line 428, including the
  `remaining` clamp, so the concatenation is the stream a guest would receive;
- builds an independent reference — one resampler, same configuration, same input, no capacity
  limit — and compares the two streams **sample for sample**.

All comparisons pass at `max_diff == 0`. That is not a loosened tolerance: both paths run the same
library on the same samples in the same order, so the arithmetic is bit-identical. A nonzero
tolerance here would hide reordering, which is the failure mode the comparison exists to catch.

One thing that had to be got right first: `swr_convert(NULL, 0)` is a drain, and a drain pushes
silence through the filter. A stream drained between packets is therefore **not** the same signal as
one that never is. The reference is parameterised on the call pattern (`drain_midstream`,
`flush_tail`) and each group uses the pattern its tested path actually produces. Comparing across
patterns produced a `max_diff` of 7368 on an identical sample count — a real difference, not
rounding, and a good demonstration of why the pattern has to match.

### The four groups

- **A, continuous input.** Eight packets through the caller's real control flow. The old
  `swr_get_delay() > 0` query consumes one packet and then stalls; the fixed query consumes all
  eight and delivers exactly 8192 samples, which is `8 x 2048 / 2` for a 48 kHz to 24 kHz
  conversion. Matches the reference sample for sample.

  Two further checks run without the reference at all, because a model that fed the same packet eight
  times would produce a reference that repeats it too — and the comparison would still pass. They are
  kept separate because they prove different things: **A3** requires each packet's slice to be a
  non-constant waveform, and **A4** requires no two of the 28 slice pairs to be identical. A4 is the
  one that catches duplication, and it was verified by sabotage: forcing every packet to use the same
  waveform leaves A2 and A3 passing while A4 fails with 15 identical pairs.
- **B, capacity starvation and recovery.** Four packets are sent and drained, delivering 4080 of the
  4096 samples they produce, so **16 samples are still owed** when the capacity is set to 1 byte —
  below one interleaved sample frame. The call reports success, produces nothing, writes nothing,
  does **not** mark the drain exhausted, and does not count as progress. The same decoder is then
  given a real capacity and those 16 samples come out: the total reaches 4096 and matches the
  reference sample for sample. A further packet after starvation still converts, which is the
  assertion that rules out a permanently stuck decoder.

  The scope is narrow and stated as such: this shows that samples still owed survive a 1-byte call,
  not that a large backlog is recovered. Multi-round recovery under a partial capacity is not
  covered.
- **C, end of stream.** The tail is delivered once, 16 samples for a 48 kHz to 24 kHz conversion,
  and the drain then settles in zero further rounds while `swr_get_delay()` still reports 16. That
  coexistence is the whole point: it is the state the old query could not express. The complete
  stream including the tail matches the reference sample for sample.
- **D, regression.** The non-converting pass-through delivers every sample, reports no residual
  delay, matches its reference, and behaves identically under both queries.

### Assertion audit

The suite has 24 assertions, not 29, because five were removed as duplicates or tautologies rather
than left in to inflate the count:

| Removed | Why |
|:--|:--|
| count-equals-reference (A, B, C, D) | a sample-for-sample match on a size-equal stream already implies it |
| "carries actual audio" | implied by the reference comparison plus the input; it tested the fixture |
| "not left unproductive" | `has_drainable_output() \|\| samples == 0` is true either way — it could never fail |

The suite has 25 assertions after the R41 review added the pairwise slice check (A4). The version
assertion compares major, minor **and micro**: comparing only the first two would let a 5.3.101
runtime pass a check claiming 5.3.100 is what runs.

The tautology was replaced with a real one: send a new packet after starvation and require that it
converts.

### Running

```bat
build-aac-drain-semantics-test.bat
run-aac-drain-semantics-test.bat
```

The binary must sit next to `swresample-5.dll` and `avutil-59.dll`, not the system's 6.x pair, or it
will either fail to start or silently measure a different resampler.

### What it does not show

The control flow around the resampler is a transcription of `SceAudiodecUser.cpp` as it stands, not
the shipped function: `drain_pending()` and the pre-send drain need a guest to drive. The resampler
underneath is real, which is the part the fix is about. Whether the change makes NGS voices play at
the right speed is a hardware question this cannot answer.
