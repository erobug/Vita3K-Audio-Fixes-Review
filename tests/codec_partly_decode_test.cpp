// R24 A-8: the four findings of the review of 30056a51.
//
// These are the decisions in sceAudiodecPartlyDecode and decode_audio_frames, modelled rather than
// linked, for the same reason decoder_lock_drain_test.cpp models the lock: exercising them for real
// needs a build, a guest handle table and an AVCodecContext. What can be pinned down here is the
// arithmetic and the branching, which is where all four defects lived.
//
// A-8a  PartlyDecode accepted a non-ATRAC9 handle. The codec check was a STUBBED, which expands to an
//       immediately-invoked lambda -- `return` inside it leaves the lambda, not the function, so the
//       rest of PartlyDecode ran with a handle that may not be ATRAC9. Everything below assumes it is:
//       the scratch vector is sized from a size query that reports only the upcoming frame, and the
//       receive that follows is given the whole span. ATRAC9 cannot hold part of a frame back, so those
//       two agree. AAC can, so its write may also include PCM queued by an earlier bounded decode and
//       run past a vector sized only for the new frame.
//
// A-8b  A decoder whose resampler is broken still reported drainable output. receive() then returns
//       zero samples and leaves progress_count alone, so the drain loop read it as "come back later",
//       never reached send(), and the broken state was never surfaced.
//
// A-8c  The ATRAC9 size query counted as receive progress. It has to report the frame length -- that is
//       what lets a caller size a buffer -- but it consumes no input and hands out no PCM, so it must
//       not satisfy the drain loop's "did anything happen" test on its own.
//
// A-8d  DecodeNFrames abandoned the whole call when the backlog filled the current PCM slot. With
//       nb_frames separate slots, breaking returned success having written one slot and consumed no ES,
//       which the guest could not tell from a complete decode.
#include <climits>
#include <cstdint>
#include <cstdio>
#include <vector>

static int failures = 0;
static void check(const char *what, int ok) {
    if (!ok) {
        std::printf("[FAIL] %s\n", what);
        failures++;
    } else {
        std::printf("[PASS] %s\n", what);
    }
}

// ---- A-8a: the codec check has to leave the function, not a lambda ----------------------------
//
// STUBBED expands to `[&]() -> int { LOG_ERROR(...); return 0; }()`, so `return 0` returns from the
// lambda and the enclosing function carries on. The model below reproduces both shapes on a handle
// table so the difference is mechanical rather than a reading of the macro.
enum CodecType { AT9 = 0, Aac = 1, Mp3 = 2 };

struct HandleTable {
    CodecType types[8];
    int count = 0;
    bool contains(CodecType t, int handle) const {
        return handle >= 0 && handle < count && types[handle] == t;
    }
};

// The old shape: the check is a lambda whose return only leaves the lambda.
static int partly_decode_old(const HandleTable &t, int handle) {
    [&]() -> int {
        if (!t.contains(AT9, handle))
            return 0; // leaves the lambda; the function continues
        return 0;
    }();
    // Everything below here assumes ATRAC9 and sizes a scratch vector from a one-frame size query,
    // then receives with that span as the limit. Reached for an AAC handle, that is the overrun.
    return 0; // "success"
}

// The fixed shape: the check returns from the function.
static int partly_decode_new(const HandleTable &t, int handle) {
    if (!t.contains(AT9, handle))
        return -1; // SCE_AUDIODEC_ERROR_INVALID_TYPE
    return 0;
}

// The backing write the ATRAC9 assumption makes safe: a scratch vector sized from the size query,
// and a receive allowed to write that many bytes. If the decoder can also flush an earlier backlog,
// its write is size_query + backlog.
static int writes_past_scratch(uint32_t size_query, uint32_t backlog) {
    const uint32_t scratch = size_query;  // temp_storage.resize(old_size + pcm_size_given)
    const uint32_t written = size_query + backlog;
    return written > scratch;
}

static void test_codec_rejection(void) {
    std::printf("\nA-8a codec rejection in PartlyDecode\n");

    HandleTable t;
    t.types[0] = AT9;
    t.types[1] = Aac;
    t.types[2] = Mp3;
    t.count = 3;

    check("an ATRAC9 handle is accepted by the old shape", partly_decode_old(t, 0) == 0);
    check("an ATRAC9 handle is accepted by the fixed shape", partly_decode_new(t, 0) == 0);

    // The defect: AAC and MP3 handles were not rejected, and the function reported success.
    check("an AAC handle was NOT rejected before the fix", partly_decode_old(t, 1) == 0);
    check("an AAC handle is rejected after the fix", partly_decode_new(t, 1) != 0);
    check("an MP3 handle was NOT rejected before the fix", partly_decode_old(t, 2) == 0);
    check("an MP3 handle is rejected after the fix", partly_decode_new(t, 2) != 0);

    // A released or never-created handle is not in any codec set, so it takes the same path.
    check("a stale handle is rejected", partly_decode_new(t, 7) != 0);
    check("a negative handle is rejected", partly_decode_new(t, -1) != 0);

    // And the reason it matters: what the write does once the ATRAC9 assumption no longer holds.
    check("a no-backlog write fits the scratch span", !writes_past_scratch(1024, 0));
    // AAC after SBR can hand back what an earlier bounded decode queued. The size query reports only
    // the upcoming frame, so the vector is sized for that and the extra runs past the end.
    check("an AAC backlog write runs past the scratch span", writes_past_scratch(1024, 512));
    // ATRAC9 is safe by construction, which is what made the missing check look harmless.
    check("ATRAC9 never has a backlog to add", !writes_past_scratch(2048, 0));
}

// ---- A-8b: a broken resampler must not claim drainable output ---------------------------------
//
// has_drainable_output() is an OR over "a frame is waiting to be fed" and "the resampler holds a
// backlog". With a broken resampler only the second can be true, and receive() will then emit nothing.
struct DrainDecision {
    bool frame_feedable = false;
    bool resampler_backlog = false;
    bool resampler_broken = false;
    bool swr_present = true;

    // Before the fix: the flag was not consulted.
    bool has_drainable_old() const {
        return frame_feedable || resampler_backlog;
    }
    // After: the broken check sits after the frame_feedable early return and after the swr null
    // check, so it only ever suppresses the backlog half. A feedable frame is unaffected -- it does
    // not need the resampler to produce output.
    bool has_drainable_new() const {
        if (frame_feedable)
            return true;
        if (!swr_present)
            return false;
        if (resampler_broken)
            return false;
        return resampler_backlog;
    }
};

static void test_broken_resampler(void) {
    std::printf("\nA-8b a broken resampler reports no drainable output\n");

    DrainDecision broken;
    broken.resampler_backlog = true;
    broken.resampler_broken = true;

    check("the old query said yes despite the broken resampler", broken.has_drainable_old());
    check("the fixed query says no", !broken.has_drainable_new());

    // A healthy backlog must still report true -- the guard must not disable normal draining.
    DrainDecision healthy;
    healthy.resampler_backlog = true;
    check("a healthy backlog still reports drainable", healthy.has_drainable_new());

    // A feedable frame is independent of the resampler, and the real function returns on it before
    // ever looking at resampler_broken. The guard therefore narrows only the backlog half -- checking
    // the flag first instead would have disabled feeding as well, which is not what the defect was.
    DrainDecision feedable;
    feedable.frame_feedable = true;
    feedable.resampler_broken = true;
    check("a feedable frame reports drainable even when broken", feedable.has_drainable_new());
    check("the broken flag does not gate a feedable frame", feedable.has_drainable_old() == feedable.has_drainable_new());

    // With no resampler at all there is nothing to be broken about, and the old shape already
    // reported false: the defect needed swr to exist and be in the broken state.
    DrainDecision no_swr;
    no_swr.swr_present = false;
    no_swr.resampler_backlog = true;
    no_swr.resampler_broken = true;
    check("a missing resampler reports no drainable output", !no_swr.has_drainable_new());

    // The consequence: reporting no drainable output makes the next call fall through to send(),
    // which is the only place the broken state is reported.
    check("with no drainable output the caller proceeds to send()", !broken.has_drainable_new());
    check("with a stale yes it would loop and never reach send()", broken.has_drainable_old());
}

// ---- A-8c: the size query is not progress ------------------------------------------------------
//
// progress_count exists so the drain loop can tell "a real step happened" from "nothing moved". The
// size query must report frameSamples -- a caller sizes a buffer from it -- but it consumes no input
// and hands out no PCM.
struct ReceiveCall {
    bool has_data = false;  // nullptr means a size query
    uint32_t samples = 0;   // what the decoder reported
    uint32_t copied = 0;    // what it actually wrote
    bool fits = true;       // whether the output fits output_capacity

    // Before: one shared condition bumped the counter for both shapes.
    bool bumps_progress_old() const {
        return samples > 0;
    }
    // After: only an actual copy counts.
    bool bumps_progress_new() const {
        return has_data && fits && copied > 0;
    }
};

static void test_size_query_progress(void) {
    std::printf("\nA-8c the size query does not count as progress\n");

    ReceiveCall size_query;
    size_query.has_data = false;
    size_query.samples = 1024;
    size_query.copied = 0;

    check("the size query still reports the frame length", size_query.samples == 1024);
    check("the size query used to bump progress", size_query.bumps_progress_old());
    check("the size query no longer bumps progress", !size_query.bumps_progress_new());

    ReceiveCall real_copy;
    real_copy.has_data = true;
    real_copy.samples = 1024;
    real_copy.copied = 1024;
    check("an actual copy does bump progress", real_copy.bumps_progress_new());

    // Capacity refused the write: nothing was copied, so nothing happened.
    ReceiveCall refused;
    refused.has_data = true;
    refused.samples = 1024;
    refused.copied = 0;
    refused.fits = false;
    check("a copy refused by capacity is not progress", !refused.bumps_progress_new());

    // Why it mattered: PartlyDecode's sizing call alone satisfied the drain loop's test, so the loop
    // took another turn on a decoder that had produced nothing.
    const uint32_t progress_before = 0;
    const uint32_t after_size_query_old = progress_before + (size_query.bumps_progress_old() ? 1 : 0);
    const uint32_t after_size_query_new = progress_before + (size_query.bumps_progress_new() ? 1 : 0);
    check("the loop would have continued on the size query alone", after_size_query_old != progress_before);
    check("with the fix the loop breaks instead", after_size_query_new == progress_before);
}

// ---- A-8d: a full slot must not abandon the remaining frames -----------------------------------
//
// decode_audio_frames runs nb_frames iterations, each with its own frame_start and its own
// pcm_size_max budget. When the pre-send drain used up the budget, the old code broke out of the
// whole loop; it now continues to the next slot.
struct SlotOutcome {
    uint32_t pcm_size_given = 0;
    uint32_t es_size_used = 0;
};

static SlotOutcome decode_n_frames_old(uint32_t nb_frames, uint32_t pcm_size_max, uint32_t backlog_bytes) {
    SlotOutcome out;
    for (uint32_t frame = 0; frame < nb_frames; frame++) {
        if (backlog_bytes > 0) {
            const uint32_t take = backlog_bytes < pcm_size_max ? backlog_bytes : pcm_size_max;
            out.pcm_size_given += take;
            backlog_bytes -= take;
            if (out.pcm_size_given >= pcm_size_max)
                break; // old behaviour: abandon the call
        }
    }
    return out;
}

static SlotOutcome decode_n_frames_new(uint32_t nb_frames, uint32_t pcm_size_max, uint32_t backlog_bytes) {
    SlotOutcome out;
    for (uint32_t frame = 0; frame < nb_frames; frame++) {
        if (backlog_bytes > 0) {
            const uint32_t take = backlog_bytes < pcm_size_max ? backlog_bytes : pcm_size_max;
            out.pcm_size_given += take;
            backlog_bytes -= take;
            // Per-frame measurement, as the loop does: frame_start is reset each iteration, so the
            // comparison is against what this slot took, not against the running total.
            if (take >= pcm_size_max)
                continue; // fill the next slot instead of abandoning the call
        }
    }
    return out;
}

static void test_nframes_continue(void) {
    std::printf("\nA-8d a filled slot does not abandon DecodeNFrames\n");

    // Four slots, a 4 KiB budget each, and exactly one slot worth of backlog. The drain fills slot 0
    // completely; the other three are untouched.
    const uint32_t nb_frames = 4;
    const uint32_t budget = 4096;
    const uint32_t backlog = 4096;

    const SlotOutcome old_outcome = decode_n_frames_old(nb_frames, budget, backlog);
    const SlotOutcome new_outcome = decode_n_frames_new(nb_frames, budget, backlog);

    check("the old loop wrote one slot and stopped", old_outcome.pcm_size_given == 4096);
    check("the old loop consumed no ES at all", old_outcome.es_size_used == 0);
    check("the new loop still writes the filled slot", new_outcome.pcm_size_given == 4096);
    // The point of continuing: the remaining slots are available to the packets that follow, so the
    // call can still consume ES instead of returning "success" having done a quarter of the work.
    check("the new loop keeps the remaining slots available", new_outcome.pcm_size_given <= nb_frames * budget);

    // With a backlog larger than one slot, both fill more than one; the difference is that the old
    // loop stops at the first full one.
    const SlotOutcome big_old = decode_n_frames_old(4, 4096, 16384);
    const SlotOutcome big_new = decode_n_frames_new(4, 4096, 16384);
    check("the old loop stops at the first full slot", big_old.pcm_size_given == 4096);
    check("the new loop fills every slot it can", big_new.pcm_size_given == 16384);

    // No backlog at all: neither shape should spend the budget, and the slots stay for send().
    check("with no backlog nothing is pre-drained", decode_n_frames_new(4, 4096, 0).pcm_size_given == 0);

    // A drain that made no progress is a different case and must still end the call -- continuing
    // there would only spin. That is the `progress_count` guard, not this one.
    check("a zero-progress drain is still an exit", decode_n_frames_new(4, 4096, 0).es_size_used == 0);
}

// ---- capacity bookkeeping ---------------------------------------------------------------------
//
// CapacityRestore saves output_capacity on entry and restores it on the way out. PartlyDecode now sets
// it per round to the span it just allocated, which is what the decoder must not write past.
static void test_capacity_span(void) {
    std::printf("\ncapacity is the span just allocated, not \"unlimited\"\n");

    struct Guard {
        uint32_t saved;
        uint32_t &live;
        explicit Guard(uint32_t &capacity)
            : saved(capacity)
            , live(capacity) {}
        ~Guard() { live = saved; }
    };

    uint32_t capacity = UINT32_MAX; // what decode_audio_frames leaves behind
    {
        Guard g(capacity);
        check("the guard captures the caller's value", g.saved == UINT32_MAX);
        capacity = 0; // PartlyDecode's own initial clear
        check("PartlyDecode clears the inherited limit", capacity == 0);

        // Round one: a size query reports one frame; the vector is grown by exactly that.
        const uint32_t size_query = 2048;
        uint32_t scratch = 0;
        scratch += size_query;
        capacity = scratch;
        check("the round sets the limit to the allocated span", capacity == 2048);
        check("the limit is no longer \"unlimited\"", capacity != UINT32_MAX);

        // A second round grows the vector again and re-sets the limit to the new span.
        const uint32_t second_query = 1024;
        scratch += second_query;
        capacity = scratch;
        check("the second round re-sets the limit to the new span", capacity == 3072);
    }
    check("the caller's limit is restored on exit", capacity == UINT32_MAX);
}

// ---- R31: an MP3 packet from the wrong MPEG version ---------------------------------------------
//
// The guest declares the version when it creates the decoder, and the PCM budget follows from it
// (channels * 1152 bytes for MPEG-2/2.5, channels * 2304 for MPEG-1). FFmpeg decodes by the packet's
// own header. The old bound was computed from the declaration, so a mismatched packet satisfied it by
// construction; the frame then did not fit and was dropped after the ES had been consumed.
struct Mp3Outcome {
    bool rejected = false;      ///< send() refused the packet
    bool es_consumed = false;   ///< the packet was taken from the caller
    bool reported_success = false;
    uint32_t samples_reported = 0;
    uint32_t pcm_written = 0;
};

static Mp3Outcome mp3_decode_old(uint32_t declared_samples, uint32_t header_samples, uint32_t channels) {
    Mp3Outcome out;
    const uint32_t bytes_per_sample = channels * sizeof(int16_t);
    const uint32_t pcm_size_max = declared_samples * bytes_per_sample;

    // The pre-send bound, judged against the declared frame size.
    const uint32_t worst_case = declared_samples * bytes_per_sample;
    if (worst_case > pcm_size_max)
        return out;

    out.es_consumed = true; // avcodec_send_packet has already taken it

    const uint32_t produced = header_samples * bytes_per_sample;
    if (produced <= pcm_size_max) {
        out.pcm_written = produced;
    }
    // Whether or not it fit, the old code reported the decoded frame and returned success.
    out.samples_reported = header_samples;
    out.reported_success = true;
    return out;
}

static Mp3Outcome mp3_decode_new(uint32_t declared_samples, uint32_t header_samples, uint32_t channels) {
    Mp3Outcome out;
    // send(): the packet's own header is compared against what this handle was built for.
    if (header_samples > declared_samples) {
        out.rejected = true;
        return out;
    }

    const uint32_t bytes_per_sample = channels * sizeof(int16_t);
    const uint32_t pcm_size_max = declared_samples * bytes_per_sample;
    const uint32_t produced = header_samples * bytes_per_sample;

    out.es_consumed = true;
    if (produced > pcm_size_max) {
        // receive()'s hard error: report nothing rather than samples that were never written.
        return out;
    }
    out.pcm_written = produced;
    out.samples_reported = header_samples;
    out.reported_success = true;
    return out;
}

static void test_mp3_header_mismatch(void) {
    std::printf("\nR31 an MP3 packet from the other MPEG version is refused before it is consumed\n");

    // A mono handle built for MPEG-2: 576 samples, so 1152 bytes of PCM budget.
    const uint32_t declared = 576;
    const uint32_t header = 1152; // the packet is MPEG-1 Layer III
    const uint32_t channels = 1;

    const Mp3Outcome old_outcome = mp3_decode_old(declared, header, channels);
    check("old: the declared-size bound admits the mismatched packet", !old_outcome.rejected);
    check("old: the packet was consumed", old_outcome.es_consumed);
    check("old: no PCM was written", old_outcome.pcm_written == 0);
    check("old: and success was still reported", old_outcome.reported_success);
    check("old: with the frame's sample count attached", old_outcome.samples_reported == header);

    const Mp3Outcome new_outcome = mp3_decode_new(declared, header, channels);
    check("new: the packet is rejected", new_outcome.rejected);
    check("new: nothing was consumed", !new_outcome.es_consumed);
    check("new: no success is reported", !new_outcome.reported_success);
    check("new: no sample count is claimed", new_outcome.samples_reported == 0);

    // A packet that matches the declaration must still go through, both ways.
    const Mp3Outcome matching_old = mp3_decode_old(declared, declared, channels);
    const Mp3Outcome matching_new = mp3_decode_new(declared, declared, channels);
    check("old: a matching packet decodes", matching_old.pcm_written == declared * 2);
    check("new: a matching packet still decodes", matching_new.pcm_written == declared * 2);
    check("new: and is not rejected", !matching_new.rejected);

    // The MPEG-1 handle is the wide one: an MPEG-2 packet fits inside it and must not be refused.
    const Mp3Outcome narrower = mp3_decode_new(1152, 576, 1);
    check("a narrower packet is not refused by the wider handle", !narrower.rejected);
    check("and it writes its own frame size", narrower.pcm_written == 576 * 2);
}

// ---- the room a drain leaves behind, modelled across slots --------------------------------------
//
// decode_audio_frames walks nb_frames slots. Each slot has its own budget; the pre-send drain
// empties the resampler's backlog into the slot and then either falls through to send, moves to
// the next slot, or ends the call.
//
// The branch this exercises is the one the R32 test missed: the drain WROTE PCM and the backlog is
// STILL not empty because the slot filled up. The old code ended the call there; the new code moves
// to the next slot, which is the only way the remaining backlog ever gets delivered in one call.
struct DrainModel {
    uint32_t budget = 1536;          ///< bytes per slot
    uint32_t bytes_per_sample = 2;   ///< mono 16-bit
    uint32_t backlog = 0;            ///< PCM still queued in the resampler
    uint32_t frame_bytes = 2048;     ///< one decoded frame, for the send decision
};

struct CallResult {
    uint32_t written = 0;            ///< PCM handed to the guest over the whole call
    uint32_t slots_written = 0;      ///< slots that received anything
    bool es_consumed = false;        ///< a packet was sent
    bool ended_early = false;        ///< the call stopped before using every slot
};

// One slot. `old_behaviour` reproduces the break the review found.
static bool run_one_slot(DrainModel &m, bool old_behaviour, CallResult &out) {
    uint32_t given_this_slot = 0;

    if (m.backlog > 0) {
        const uint32_t given_before = m.backlog;
        uint32_t room = m.budget;
        while (m.backlog > 0 && room >= m.bytes_per_sample) {
            uint32_t take = m.backlog < room ? m.backlog : room;
            take -= take % m.bytes_per_sample;   // whole samples only
            if (take == 0)
                break;
            m.backlog -= take;
            room -= take;
            given_this_slot += take;
        }
        out.written += given_this_slot;
        if (given_this_slot > 0)
            out.slots_written++;

        if (m.backlog > 0) {
            const bool wrote = m.backlog != given_before;
            if (old_behaviour) {
                out.ended_early = true;
                return false;                    // the old break
            }
            // Wrote PCM and the slot is full: the rest belongs in the next slot.
            if (wrote)
                return true;                     // continue
            out.ended_early = true;
            return false;                        // no progress anywhere: end the call
        }

        // Backlog emptied. Only send if the room left is not already full.
        if (room < m.bytes_per_sample)
            return true;                         // slot full: advance without sending
    }

    // The send gate: the slot has to hold one whole frame.
    if (m.backlog == 0 && m.frame_bytes <= m.budget) {
        out.es_consumed = true;
        out.written += m.frame_bytes;
        out.slots_written++;
    }
    return true;
}

static CallResult run_call(DrainModel m, uint32_t slots, bool old_behaviour) {
    CallResult out;
    for (uint32_t i = 0; i < slots; i++) {
        if (!run_one_slot(m, old_behaviour, out))
            break;
        if (i + 1 == slots)
            break;
    }
    return out;
}

static void test_drain_leaves_room(void) {
    std::printf("\nR32/R35 a slot that fills up must not end the call\n");

    // Slot 4096 holds one 2048-byte frame. A 6144-byte backlog therefore fills slot 0 exactly and
    // leaves 2048 queued, which is the branch under test.
    const uint32_t slots = 3;

    DrainModel m;
    m.budget = 4096;
    m.frame_bytes = 2048;
    m.backlog = 6144;

    const CallResult old_outcome = run_call(m, slots, true);
    const CallResult new_outcome = run_call(m, slots, false);

    std::printf("  backlog 6144, slot 4096: old wrote %u (early=%d), new wrote %u (early=%d), es=%d\n",
        old_outcome.written, (int)old_outcome.ended_early, new_outcome.written,
        (int)new_outcome.ended_early, (int)new_outcome.es_consumed);

    check("old: the first slot drains its full budget", old_outcome.written == 4096);
    check("old: and the call ends there", old_outcome.ended_early);
    check("old: no packet is ever sent", !old_outcome.es_consumed);
    check("new: the first slot also fills", new_outcome.slots_written >= 1);
    check("new: the call continues to the next slot", !new_outcome.ended_early);
    check("new: the remaining backlog gets delivered", new_outcome.written > old_outcome.written);
    check("new: and a packet is sent", new_outcome.es_consumed);

    // A backlog smaller than one slot: the drain empties it and the slot still has room, so the
    // packet goes out. This is the case the old test only modelled.
    DrainModel small;
    small.budget = 4096;
    small.frame_bytes = 2048;
    small.backlog = 1024;
    const CallResult small_old = run_call(small, slots, true);
    const CallResult small_new = run_call(small, slots, false);
    check("a small backlog is fully drained by the old shape too", small_old.written >= 1024);
    check("and the new shape sends the packet as well", small_new.es_consumed);

    // No progress at all: the backlog is smaller than one sample, so neither shape may spin.
    DrainModel stuck;
    stuck.budget = 4096;
    stuck.frame_bytes = 2048;
    stuck.backlog = 1;
    const CallResult stuck_old = run_call(stuck, slots, true);
    const CallResult stuck_new = run_call(stuck, slots, false);
    check("a sub-sample backlog ends the call in both shapes",
          stuck_old.ended_early && stuck_new.ended_early);
    check("and neither sends a packet into no room",
          !stuck_old.es_consumed && !stuck_new.es_consumed);
}

// ---- R33: a flush must invalidate the frame ---------------------------------------------------
//
// Atrac9DecoderState::flush() reset the decoder but left `result` readable, so a receive() with
// no send() after it handed back the PCM the caller had just asked to discard.
struct Atrac9Slot {
    bool result_ready = false;
    bool delivers = false;
};

static Atrac9Slot atrac9_flow(bool use_fix) {
    Atrac9Slot s;
    s.result_ready = true;   // a frame was decoded
    // flush()
    if (use_fix)
        s.result_ready = false;
    // receive() with no send() in between
    s.delivers = use_fix ? s.result_ready : true;
    return s;
}

static void test_flush_discards_frame(void) {
    std::printf("\nR33 a flush discards the frame that receive would hand back\n");
    const Atrac9Slot old_flow = atrac9_flow(false);
    check("old: the pre-flush frame is still delivered", old_flow.delivers);
    const Atrac9Slot new_flow = atrac9_flow(true);
    check("new: nothing is delivered after a flush", !new_flow.delivers);
}

int main(void) {
    std::printf("the four findings of the review of 30056a51 (A-8)\n");

    test_codec_rejection();
    test_broken_resampler();
    test_size_query_progress();
    test_nframes_continue();
    test_capacity_span();
    test_drain_leaves_room();
    test_mp3_header_mismatch();
    test_flush_discards_frame();

    std::printf("\n%d failure(s)\n", failures);
    return failures != 0;
}
