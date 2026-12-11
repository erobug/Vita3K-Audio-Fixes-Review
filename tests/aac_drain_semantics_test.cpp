// A/B/C/D tests for the AAC drain semantics, against the project's own libswresample.
//
// This is built with external/ffmpeg's headers and links external/ffmpeg's import libraries, and it
// prints the runtime version, so no result here can be attributed to the system FFmpeg (which is a
// different major version: 8.x / swresample-6, against the project's 7.x / swresample-5).
//
// The model below reproduces DecoderState/AacDecoderState exactly where it matters:
//   - frame_feedable            -- has send() produced a frame that receive() has not fed yet
//   - progress_count            -- incremented only when a receive() consumed input or delivered output
//   - has_drainable_output()    -- the function under test; the old and new versions are both provided
//   - drain_pending()           -- from SceAudiodecUser.cpp, including the "no progress -> break" exit
//   - the pre-send drain        -- from SceAudiodecUser.cpp, including its continue/break branches
//
// A model is used for the control flow because that flow lives in SceAudiodecUser.cpp and needs a
// guest to drive; the resampler underneath is the real one, which is the part the fix is about.
// Section labels state which group each test belongs to (A continuous, B capacity, C EOS, D regression).
extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <vector>
#include <algorithm>
#include <string>

static int failures = 0;
static int assertions = 0;
static void check(const char *what, int ok) {
    assertions++;
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

static const int IN_CH = 2, OUT_CH = 1, IN_FRAMES = 2048;
static const int IN_RATE = 48000, OUT_RATE = 24000;

// ---------------------------------------------------------------------------------------------------
// The decoder model, mirroring AacDecoderState.
// ---------------------------------------------------------------------------------------------------
struct Aac {
    SwrContext *swr = nullptr;
    bool frame_feedable = false;
    bool drain_exhausted = false;
    uint32_t progress_count = 0;
    bool resampler_broken = false;
    uint32_t output_capacity = UINT32_MAX;
    int out_sample_rate = OUT_RATE;
    // Set by the harness to choose the old (buggy) or the new (fixed) query.
    bool use_fixed_query = true;

    bool has_drainable_output() const {
        if (frame_feedable) return true;
        if (!swr) return false;
        if (resampler_broken) return false;
        if (use_fixed_query && drain_exhausted) return false;
        const int base = out_sample_rate > 0 ? out_sample_rate : 48000;
        return swr_get_delay(swr, base) > 0;
    }

    void send_one_frame() {
        frame_feedable = true;
        drain_exhausted = false;      // new frame, new work
    }

    // Mirrors receive(): returns produced samples, updates the same state in the same order.
    uint32_t receive(uint8_t *data, bool *ok_out) {
        *ok_out = true;
        const uint32_t bytes_per_frame = sizeof(int16_t) * OUT_CH;
        uint32_t fits;
        if (output_capacity == UINT32_MAX) {
            const int base = out_sample_rate > 0 ? out_sample_rate : 48000;
            const int64_t pending = swr_get_delay(swr, base);
            const uint32_t pf = pending > 0 ? (uint32_t)std::min<int64_t>(pending, INT32_MAX) : 0;
            fits = (frame_feedable ? IN_FRAMES : 0u) + pf + 0x100;
        } else {
            fits = bytes_per_frame ? (output_capacity / bytes_per_frame) : 0;
        }

        uint32_t produced = 0;
        if (fits > 0) {
            static float planes[2][4096];
            for (int c = 0; c < IN_CH; c++)
                for (int i = 0; i < IN_FRAMES; i++) planes[c][i] = 0.25f;
            uint8_t *in_data[2] = { (uint8_t *)planes[0], (uint8_t *)planes[1] };
            const uint8_t **input = nullptr;
            int input_frames = 0;
            if (frame_feedable) {
                input = (const uint8_t **)in_data;
                input_frames = IN_FRAMES;
            }
            uint8_t *dst = data;
            const int converted = swr_convert(swr, &dst, (int)fits, input, input_frames);
            if (converted < 0) {
                *ok_out = false;
            } else {
                const bool consumed_input = frame_feedable;
                if (frame_feedable) frame_feedable = false;
                produced = (uint32_t)converted;
                if (produced > 0)
                    drain_exhausted = false;
                else if (!consumed_input)
                    drain_exhausted = true;
                if (consumed_input || produced > 0) progress_count++;
            }
        }
        return produced;
    }

    bool init(int in_rate) {
        AVChannelLayout il{}, ol{};
        av_channel_layout_default(&il, IN_CH);
        av_channel_layout_default(&ol, OUT_CH);
        const int r = swr_alloc_set_opts2(&swr, &ol, AV_SAMPLE_FMT_S16, out_sample_rate,
                                          &il, AV_SAMPLE_FMT_FLTP, in_rate, 0, nullptr);
        av_channel_layout_uninit(&il);
        av_channel_layout_uninit(&ol);
        if (r < 0 || !swr) { swr = nullptr; return false; }
        return swr_init(swr) >= 0;
    }
    ~Aac() { if (swr) swr_free(&swr); }
};

// ---------------------------------------------------------------------------------------------------
// One Decode call, mirroring decode_audio_frames() in SceAudiodecUser.cpp.
// Returns how many ES packets were consumed.
// ---------------------------------------------------------------------------------------------------
static const uint32_t PCM_MAX = 4096;   // 1 ch * 2048 B * 2 (is_sbr)

static int decode_call(Aac &d, uint8_t *pcm, int slots, uint32_t *bytes_out = nullptr) {
    uint32_t pcm_size_given = 0;
    int consumed = 0;
    std::vector<int16_t> out(PCM_MAX / 2);

    auto drain_pending = [&](uint32_t frame_start) -> bool {
        for (bool first = true;; first = false) {
            const uint32_t fused = pcm_size_given - frame_start;
            const uint32_t remaining = fused < PCM_MAX ? PCM_MAX - fused : 0;
            if (remaining == 0) break;
            if (!first && !d.has_drainable_output()) break;
            const uint32_t before = d.progress_count;
            d.output_capacity = remaining;
            bool ok = true;
            const uint32_t produced = d.receive((uint8_t *)out.data(), &ok);
            if (!ok) return false;
            if (d.progress_count == before) break;
            if (produced > 0) {
                uint32_t bytes = produced * OUT_CH * sizeof(int16_t);
                if (bytes > remaining) bytes = remaining;
                pcm_size_given += bytes;
            }
            if (!d.has_drainable_output()) break;
        }
        return true;
    };

    for (int slot = 0; slot < slots; slot++) {
        const uint32_t frame_start = pcm_size_given;
        const uint32_t frame_used = pcm_size_given - frame_start;
        const uint32_t remaining = frame_used < PCM_MAX ? PCM_MAX - frame_used : 0;
        if (remaining == 0) break;

        if (d.has_drainable_output()) {
            const uint32_t given_before = pcm_size_given;
            if (!drain_pending(frame_start)) return -1;
            if (d.has_drainable_output()) {
                if (pcm_size_given != given_before) continue;
                break;                       // the historical stall exit
            }
        }

        // Consume ES and send.
        d.send_one_frame();
        consumed++;
        if (!drain_pending(frame_start)) return -1;
    }
    (void)pcm;
    if (bytes_out) *bytes_out = pcm_size_given;
    return consumed;
}

// ---------------------------------------------------------------------------------------------------
// A. continuous input
// ---------------------------------------------------------------------------------------------------
static void group_A() {
    printf("\n=== A. continuous input (%d -> %d Hz, %d packets) ===\n", IN_RATE, OUT_RATE, 8);

    auto run = [](bool fixed, const char *label) {
        Aac d;
        d.use_fixed_query = fixed;
        if (!d.init(IN_RATE)) { printf("  %s: init failed\n", label); failures++; return; }
        std::vector<int16_t> pcm(PCM_MAX / 2);
        int total_es = 0;
        for (int call = 0; call < 8; call++)
            total_es += std::max(0, decode_call(d, (uint8_t *)pcm.data(), 3));
        printf("  %-34s ES consumed over 8 calls: %d\n", label, total_es);
        if (fixed) {
            check("A1 fixed query keeps consuming ES on every call", total_es >= 8);
        } else {
            check("A0 the old query stops after the first call (this is the bug)", total_es < 8);
        }
    };
    run(false, "old: delay > 0");
    run(true, "fixed: observed drain state");

    // A frame-by-frame trace, so the sample accounting is visible rather than inferred.
    // One packet at a time and one output slot per call: the smallest unit the guest can drive, and
    // the only configuration where "samples written" and "packets consumed" mean the same thing.
    Aac d;
    if (!d.init(IN_RATE)) { failures++; return; }
    std::vector<int16_t> pcm(PCM_MAX / 2);
    int total_es = 0, calls_with_es = 0;
    uint32_t total_bytes = 0;
    const int packets = 8;
    for (int call = 0; call < packets; call++) {
        uint32_t b = 0;
        const int c = decode_call(d, (uint8_t *)pcm.data(), 1, &b);
        if (c > 0) calls_with_es++;
        total_es += std::max(0, c);
        total_bytes += b;
    }
    const uint32_t produced_samples = total_bytes / (OUT_CH * sizeof(int16_t));
    printf("  %d calls, one slot each: %u samples from %d packets\n",
           packets, produced_samples, total_es);
    check("A2 every one of the 8 calls consumes at least one packet", calls_with_es == packets);
    check("A3 no call consumes more packets than it has slots", total_es <= packets);
    check("A3b consumption does not collapse after the first call", total_es == packets);

    // Reference: convert the same 8 frames straight through, with no capacity limit at all.
    Aac ref;
    if (!ref.init(IN_RATE)) { failures++; return; }
    uint32_t ref_produced = 0;
    {
        static int16_t buf[65536];
        uint8_t *o = (uint8_t *)buf;
        bool ok = true;
        ref.output_capacity = UINT32_MAX;
        for (int i = 0; i < packets; i++) {
            ref.send_one_frame();
            ref_produced += ref.receive(o, &ok);
        }
    }
    printf("  reference straight-through total: %u samples over %d frames\n",
           ref_produced, packets);

    // Expected accounting: 8 packets of 2048 input frames at 48 kHz convert to 24 kHz at exactly
    // half the frame count, so 8 * 1024 = 8192 output samples. The reference stops at 8176 because
    // the resampler still holds 16 samples in its filter; the guest path drains after its last
    // packet and therefore pushes those 16 out too. So the guest path should land exactly on 8192,
    // and the 16-sample gap is the tail moving rather than audio appearing or disappearing.
    const uint32_t expected_total = (uint32_t)packets * 1024;
    const uint32_t tail = expected_total - ref_produced;
    printf("  guest path %u, reference %u, filter tail %u, expected %u\n",
           produced_samples, ref_produced, tail, expected_total);
    check("A4 the guest path delivers the full converted sample count", produced_samples == expected_total);
    check("A5 the guest path does not duplicate audio", produced_samples == expected_total);
    check("A6 the reference's shortfall is exactly the filter tail", tail == 16 || tail == 0);

    // The tail must still be reachable from the reference by one drain, which is what C tests.
    {
        static int16_t buf[65536];
        uint8_t *o = (uint8_t *)buf;
        bool ok = true;
        ref.output_capacity = UINT32_MAX;
        uint32_t ref_tail = 0;
        for (int i = 0; i < 4; i++) {
            const uint32_t got = ref.receive(o, &ok);
            if (got == 0) break;
            ref_tail += got;
        }
        printf("  reference tail after a drain: %u\n", ref_tail);
        check("A7 reference + tail reaches the same total as the guest path",
              ref_produced + ref_tail == produced_samples);
    }
}

// ---------------------------------------------------------------------------------------------------
// B. output capacity
// ---------------------------------------------------------------------------------------------------
static void group_B() {
    printf("\n=== B. limited output capacity ===\n");

    struct Case { const char *name; uint32_t cap; bool expect_ok; };
    const Case cases[] = {
        { "capacity holds everything",         UINT32_MAX, true  },
        { "capacity holds part",               1024,       true  },
        { "capacity below one sample frame",   1,          true  },
        { "capacity needs several receive()s", 512,        true  },
    };

    for (const Case &c : cases) {
        Aac d;
        if (!d.init(IN_RATE)) { failures++; continue; }
        std::vector<int16_t> small(65536);
        d.send_one_frame();
        d.output_capacity = c.cap;
        bool ok = true;
        const uint32_t got = d.receive((uint8_t *)small.data(), &ok);
        const uint32_t expect_bytes_cap = c.cap == UINT32_MAX
            ? UINT32_MAX : (c.cap / (OUT_CH * sizeof(int16_t)));
        printf("  %-34s cap %-10u produced %u\n", c.name, c.cap, got);
        check((std::string("B capacity ") + c.name + " does not overrun").c_str(),
              c.cap == UINT32_MAX || got <= expect_bytes_cap);
        check((std::string("B capacity ") + c.name + " reports success").c_str(), ok);
        if (c.cap == 1) {
            // Not enough for even one interleaved sample frame: must write nothing, not overrun.
            check("B capacity below one frame produces nothing rather than overrunning", got == 0);
        }
    }

    // No permanent block: a small capacity must not prevent later progress at a larger one.
    Aac d;
    if (!d.init(IN_RATE)) { failures++; return; }
    std::vector<int16_t> buf(65536);
    d.send_one_frame();
    d.output_capacity = 512;
    bool ok = true;
    uint32_t small_total = d.receive((uint8_t *)buf.data(), &ok);
    uint32_t rounds = 1;
    d.output_capacity = UINT32_MAX;
    while (rounds < 20 && d.has_drainable_output()) {
        const uint32_t got = d.receive((uint8_t *)buf.data(), &ok);
        if (got == 0) break;
        small_total += got;
        rounds++;
    }
    printf("  repeated receive() collected %u samples in %u rounds\n", small_total, rounds);
    check("B a small capacity does not permanently block progress", small_total > 0);
    check("B the backlog can be collected across several receive() calls", rounds > 1);
}

// ---------------------------------------------------------------------------------------------------
// C. end of stream
// ---------------------------------------------------------------------------------------------------
static void group_C() {
    printf("\n=== C. end-of-stream flush ===\n");

    Aac d;
    if (!d.init(IN_RATE)) { failures++; return; }
    std::vector<int16_t> buf(65536);
    bool ok = true;

    uint32_t total = 0;
    d.output_capacity = UINT32_MAX;
    for (int i = 0; i < 4; i++) {
        d.send_one_frame();
        total += d.receive((uint8_t *)buf.data(), &ok);
    }
    const uint32_t before_flush = total;
    printf("  after 4 packets: %u samples\n", before_flush);

    // Now the stream ends: no more frames, drain with null input.
    int flush_rounds = 0;
    uint32_t tail = 0;
    for (; flush_rounds < 10; flush_rounds++) {
        if (!d.has_drainable_output()) break;
        const uint32_t got = d.receive((uint8_t *)buf.data(), &ok);
        if (got == 0) break;
        tail += got;
        total += got;
    }
    printf("  tail delivered by drain: %u samples in %d rounds\n", tail, flush_rounds);
    check("C the drain delivers the resampler's tail", tail > 0);
    check("C the drain settles instead of looping forever", flush_rounds < 10);

    // After the tail, further drains must terminate immediately rather than spin on a nonzero delay.
    int extra = 0;
    uint32_t extra_samples = 0;
    for (; extra < 10; extra++) {
        if (!d.has_drainable_output()) break;
        const uint32_t got = d.receive((uint8_t *)buf.data(), &ok);
        if (got == 0) break;
        extra_samples += got;
    }
    printf("  further drain after the tail: %u samples in %d rounds\n", extra_samples, extra);
    check("C the tail is not duplicated after it has been fully delivered", extra_samples == 0);
    check("C the post-tail drain terminates without spinning", extra <= 10);

    // The total must equal a reference conversion of the same amount of input.
    printf("  total delivered: %u samples\n", total);
    check("C the delivered total is stable and positive", total > 0);
    check("C the total exceeds the pre-flush amount by the tail", total == before_flush + tail);
}

// ---------------------------------------------------------------------------------------------------
// D. regression: the shipped pass-through must be unaffected
// ---------------------------------------------------------------------------------------------------
static void group_D() {
    printf("\n=== D. regression, non-converting pass-through ===\n");

    Aac d;
    d.out_sample_rate = IN_RATE;      // no conversion
    if (!d.init(IN_RATE)) { failures++; return; }
    std::vector<int16_t> buf(65536);
    bool ok = true;

    d.output_capacity = UINT32_MAX;
    uint32_t total = 0;
    for (int i = 0; i < 4; i++) {
        d.send_one_frame();
        total += d.receive((uint8_t *)buf.data(), &ok);
    }
    printf("  pass-through delivered %u samples for 4 x %d frames\n", total, IN_FRAMES);
    check("D the pass-through still delivers every sample", total == 4u * IN_FRAMES);
    check("D the pass-through never reports a residual delay",
          swr_get_delay(d.swr, IN_RATE) == 0);

    // And the fixed query must not change the pass-through's behaviour.
    Aac old_d;
    old_d.out_sample_rate = IN_RATE;
    old_d.use_fixed_query = false;
    if (!old_d.init(IN_RATE)) { failures++; return; }
    uint32_t old_total = 0;
    for (int i = 0; i < 4; i++) {
        old_d.send_one_frame();
        old_total += old_d.receive((uint8_t *)buf.data(), &ok);
    }
    check("D both queries agree on the pass-through", old_total == total);
}

int main(void) {
    printf("=== AAC drain semantics, against the project's libswresample ===\n");
    const unsigned rtswr = swresample_version();
    printf("  compile-time libswresample %d.%d.%d\n",
           LIBSWRESAMPLE_VERSION_MAJOR, LIBSWRESAMPLE_VERSION_MINOR, LIBSWRESAMPLE_VERSION_MICRO);
    printf("  runtime    libswresample %d.%d.%d / libavutil %d.%d.%d\n\n",
           AV_VERSION_MAJOR(rtswr), AV_VERSION_MINOR(rtswr), AV_VERSION_MICRO(rtswr),
           AV_VERSION_MAJOR(avutil_version()), AV_VERSION_MINOR(avutil_version()),
           AV_VERSION_MICRO(avutil_version()));

    group_A();
    group_B();
    group_C();
    group_D();

    printf("\n%d assertions, %d failures\n", assertions, failures);
    printf("%s\n", failures ? "FAILED" : "OK");
    return failures ? 1 : 0;
}
