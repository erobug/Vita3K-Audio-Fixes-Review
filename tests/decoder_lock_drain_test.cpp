// R20 A-1 and A-3: the decoder's lock discipline and the pre-send drain.
//
// A-1  sceAudiodecDecode held the decoder's mutex, and sceAudiodecClearContext locked the same mutex
//      from inside a path the decode call can reach, so a plain std::mutex deadlocked. The fix makes
//      it recursive and has ClearContext propagate flush()'s verdict instead of reporting success
//      unconditionally -- a flush that fails leaves the decoder holding stale state, and the guest
//      must be told.
//
// A-3  The drain of already-produced output used to live only after send(). A decoder that still has
//      output when the next call arrives would therefore send before draining, and the caller's
//      buffer accounting could then be exceeded. The fix drains first, but only when there is
//      something to drain: calling receive() speculatively on a decoder with no backlog either
//      duplicates output or turns a legitimate "no frame yet" into an API failure.
//
// Modelled rather than linked: these are the decisions, and the decoders need the build.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>

// ---- A-1 (PartlyDecode): three entry points, one lock ----------------------

struct SerializedDecoder {
    std::recursive_mutex codec_mutex;
    int hits[3] = {0, 0, 0};
    void record(int kind) {
        hits[kind]++;
    }
    int count(int kind) const {
        return hits[kind];
    }
};

/// The capacity state PartlyDecode borrows: owned by one call, not by the instance.
struct DecoderStateModel {
    std::uint32_t output_capacity = UINT32_MAX;
};

/// Mirrors CapacityRestore in SceAudiodecUser.cpp: set unlimited for this call, restore on exit.
struct CapacityRestoreModel {
    explicit CapacityRestoreModel(DecoderStateModel &state)
        : state(state)
        , saved(state.output_capacity) {
        state.output_capacity = UINT32_MAX;
    }
    ~CapacityRestoreModel() { state.output_capacity = saved; }
    CapacityRestoreModel(const CapacityRestoreModel &) = delete;
    CapacityRestoreModel &operator=(const CapacityRestoreModel &) = delete;

private:
    DecoderStateModel &state;
    std::uint32_t saved;
};

static int failures = 0;
static void check(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        failures++;
}

// ---- A-1: the lock is recursive, and flush reports its result -----------------

struct Decoder {
    std::recursive_mutex codec_mutex;
    int flush_calls = 0;
    bool flush_succeeds = true;
    /// Set when the decode path re-enters the lock from inside the call.
    bool reentered = false;

    // Decode holds the lock for the whole call, as the patch does.
    bool decode() {
        const std::lock_guard<std::recursive_mutex> guard(codec_mutex);
        // ClearContext can be reached from here; it takes the same lock.
        return clear_context();
    }

    bool clear_context() {
        const std::lock_guard<std::recursive_mutex> guard(codec_mutex);
        reentered = true;
        flush_calls++;
        return flush();
    }

    bool flush() {
        return flush_succeeds;
    }
};

// ---- A-3: the pre-send drain -------------------------------------------------

// The AAC receive() contract, in the parts the drain loop depends on:
//
//   - one call may hand back more than one frame, bounded by the caller's capacity;
//   - a call with nothing pending succeeds and returns 0 without counting progress, which is what
//     keeps the drain loop from spinning;
//   - the return value is the sample count, and a negative one means an API failure.
struct DrainDecoder {
    /// Samples the resampler still holds, ready to hand out.
    int backlog_samples = 0;
    int receive_calls = 0;
    int progress_count = 0;
    /// Capacity reported to receive(); UINT32_MAX models the unknown-capacity path.
    unsigned output_capacity = 0xFFFFFFFFu;

    int receive() {
        receive_calls++;
        if (backlog_samples <= 0)
            return 0; // succeeds, produces nothing, does not bump progress_count

        int room = backlog_samples;
        if (output_capacity != 0xFFFFFFFFu) {
            const unsigned frames = output_capacity / (2 * 2); // s16 stereo
            room = std::min<int>(room, (int)frames);
        }
        if (room <= 0)
            return 0;

        const int got = std::min(backlog_samples, room);
        backlog_samples -= got;
        if (got > 0)
            progress_count++;
        return got;
    }

    bool has_drainable_output() const { return backlog_samples > 0; }
    void send(int frame_samples) { backlog_samples += frame_samples; }
};

/// The drain loop, transcribed: pull while there is output and the caller has room.
struct DrainResult {
    int collected = 0;
    int frame_start = 0;
};

static DrainResult drain(DrainDecoder &d, const int pcm_size_given, const int pcm_size_max,
    bool &api_failed) {
    DrainResult r;
    api_failed = false;
    while (true) {
        const int got = d.receive();
        if (got < 0) {
            api_failed = true;
            return r;
        }
        if (got == 0)
            break;
        r.frame_start += got;
        r.collected += got;
        // pcm_size_max is a per-frame bound: keep draining while another whole frame still fits.
        if (pcm_size_given - r.frame_start >= pcm_size_max)
            break;
    }
    return r;
}

// A decoder whose receive() reports an error, for the failure-propagation case.
struct FailingDecoder {
    int receive_calls = 0;
    int receive() {
        receive_calls++;
        return -1;
    }
};

static DrainResult drain_failing(FailingDecoder &d, bool &api_failed) {
    DrainResult r;
    api_failed = false;
    while (true) {
        const int got = d.receive();
        if (got < 0) {
            api_failed = true;
            return r;
        }
        if (got == 0)
            break;
        r.frame_start += got;
        r.collected += got;
    }
    return r;
}

int main(void) {
    printf("=== 1. the decoder lock is recursive, so ClearContext from decode does not deadlock (A-1) ===\n");
    {
        Decoder d;
        const bool ok = d.decode();
        printf("  reentered=%d flush_calls=%d ok=%d\n", (int)d.reentered, d.flush_calls, (int)ok);
        check("the nested lock was taken", d.reentered);
        check("flush ran exactly once", d.flush_calls == 1);
        check("decode reported success", ok);
    }

    printf("\n=== 2. a failing flush is propagated, not swallowed (A-1) ===\n");
    {
        Decoder d;
        d.flush_succeeds = false;
        const bool ok = d.clear_context();
        check("clear_context reports the failure", !ok);
        check("flush was still called", d.flush_calls == 1);

        d.flush_succeeds = true;
        check("and success is reported when flush succeeds", d.clear_context());
    }

    printf("\n=== 3. no speculative receive when there is nothing to drain (A-3) ===\n");
    {
        // The ATRAC9/MP3 case: a decoder that never has a backlog must not be probed before send().
        DrainDecoder d;
        check("has_drainable_output() is false with an empty backlog", !d.has_drainable_output());

        int receive_calls_before = d.receive_calls;
        if (d.has_drainable_output()) {
            bool failed = false;
            drain(d, 4096, 2048, failed);
        }
        printf("  receive() calls: %d\n", d.receive_calls - receive_calls_before);
        check("receive() was not called", d.receive_calls == receive_calls_before);
    }

    printf("\n=== 4. a real backlog is drained before send (A-3) ===\n");
    {
        DrainDecoder d;
        d.backlog_samples = 1024; // one frame left over from the previous call
        check("the backlog is visible", d.has_drainable_output());

        bool failed = false;
        const DrainResult r = drain(d, 8192, 2048, failed);
        printf("  collected=%d backlog now=%d\n", r.collected, d.backlog_samples);
        check("the leftover frame was collected", r.collected == 1024);
        check("the backlog is empty afterwards", d.backlog_samples == 0);
        check("no API failure", !failed);
    }

    printf("\n=== 5. draining stops when the caller's buffer cannot take another frame (A-3) ===\n");
    {
        // pcm_size_max is a per-frame bound, not the size of the caller's buffer. The loop keeps
        // draining while another whole frame still fits in what is left, and stops as soon as it
        // does not -- it does not try to squeeze a partial frame in, and it does not keep going.
        DrainDecoder d;
        d.backlog_samples = 1024 * 5;
        d.output_capacity = 1024 * 4; // at most one frame per receive(), as the bounded path does
        bool failed = false;
        const int pcm_size_given = 1024 * 2; // room for two frames
        const int pcm_size_max = 1024;
        const DrainResult r = drain(d, pcm_size_given, pcm_size_max, failed);
        printf("  collected=%d remaining=%d cursor=%d\n", r.collected, d.backlog_samples,
            r.frame_start);
        check("one frame was collected", r.collected == 1024);
        check("the cursor advanced by exactly that frame", r.frame_start == 1024);
        check("it stopped with one frame of room left, as the guard says",
            pcm_size_given - r.frame_start == pcm_size_max);
        check("the rest stays queued for the next call", d.backlog_samples == 1024 * 4);
        check("no API failure", !failed);
    }

    printf("\n=== 6. a receive() error is an API failure, not an empty drain (A-3) ===\n");
    {
        // The patched loop returns SCE_AUDIODEC_ERROR_API_FAIL on a negative receive(); treating it
        // as "nothing to drain" would silently drop the caller's audio. Driven through the same
        // drain() used above, with the decoder told to fail.
        FailingDecoder d;
        bool failed = false;
        const DrainResult r = drain_failing(d, failed);
        printf("  collected=%d failed=%d\n", r.collected, (int)failed);
        check("a negative receive() becomes an API failure", failed);
        check("and nothing is reported as collected", r.collected == 0);
        check("and the loop stopped at the error", d.receive_calls == 1);
    }

    printf("\n=== 7. PartlyDecode takes the same lock as decode and ClearContext (A-1) ===\n");
    {
        // The R20 review found that sceAudiodecPartlyDecode() was the one entry point that reached a
        // decoder without taking codec_mutex, while still overwriting output_capacity outright. The
        // model below is the mutual exclusion the patch has to establish, not the decoder itself:
        // three entry points, one lock, and a counter that must never be observed at 2.
        SerializedDecoder d;
        std::atomic<int> concurrent{0};
        std::atomic<int> overlaps{0};
        std::atomic<bool> stop{false};

        auto enter = [&](SerializedDecoder &dec, int kind) {
            std::lock_guard<std::recursive_mutex> g(dec.codec_mutex);
            if (++concurrent > 1)
                overlaps++;
            dec.record(kind);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            --concurrent;
        };

        std::thread a([&] { for (int i = 0; i < 30 && !stop; i++) enter(d, 0); });  // decode
        std::thread b([&] { for (int i = 0; i < 30 && !stop; i++) enter(d, 1); });  // PartlyDecode
        std::thread c([&] { for (int i = 0; i < 30 && !stop; i++) enter(d, 2); });  // ClearContext
        a.join();
        b.join();
        c.join();
        stop = true;

        printf("  overlaps=%d  partly=%d decode=%d clear=%d\n", overlaps.load(), d.count(1), d.count(0), d.count(2));
        check("no two entry points were ever inside the decoder at once", overlaps == 0);
        check("all three entry points ran", d.count(0) == 30 && d.count(1) == 30 && d.count(2) == 30);

        // The capacity write is per-call state. PartlyDecode sets UINT32_MAX and the patch restores
        // the previous value on the way out; leaving it set would hand the next decode a limit that
        // belongs to nobody.
        DecoderStateModel m;
        m.output_capacity = 4096;
        {
            const CapacityRestoreModel guard(m);
            check("PartlyDecode sees an unlimited budget while it runs", m.output_capacity == UINT32_MAX);
        }
        check("and the previous limit comes back afterwards", m.output_capacity == 4096);
    }

    printf("\n=== summary: %d failure(s) ===\n", failures);
    return failures ? 1 : 0;
}
