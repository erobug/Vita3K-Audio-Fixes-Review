// Simulates the historical drain control flow to prove the stall, using the real resampler.
//
// The pieces that matter, taken from 0de85c93:
//
//   has_drainable_output()  ->  swr_get_delay(swr, out_rate) > 0        (when no frame is feedable)
//
//   per Decode call, before consuming any ES:
//     if (has_drainable_output()) {
//         drain_pending();                       // receive() in a loop until no progress
//         if (has_drainable_output()) {
//             if (pcm_size_given != given_before_drain) continue;   // next slot
//             break;                                                 // END THE CALL
//         }
//     }
//     ... consume ES, send, receive ...
//
// If the delay never returns to zero, the `break` fires on every call and ES is never consumed
// again. That is a permanent stall, and it is what this test measures.
extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}
#include <stdio.h>
#include <stdint.h>
#include <string.h>

static int failures = 0;
static void check(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

static const int IN_CH = 2, OUT_CH = 1, IN_FRAMES = 2048;
static const uint32_t PCM_MAX = 4096;   // 1 ch * 2048 B * 2 (is_sbr)

struct Sim {
    SwrContext *swr = nullptr;
    int out_rate = 24000;
    uint32_t pcm_size_given = 0;
    int es_consumed = 0;
    int stall_calls = 0;

    bool drainable() const {
        if (!swr) return false;
        const int base = out_rate > 0 ? out_rate : 48000;
        return swr_get_delay(swr, base) > 0;
    }

    // receive(): hand out whatever the resampler holds, into `capacity` bytes.
    int receive(uint32_t capacity) {
        const uint32_t bytes_per_frame = sizeof(int16_t) * OUT_CH;
        const uint32_t fits = bytes_per_frame ? capacity / bytes_per_frame : 0;
        if (fits == 0) return 0;
        static int16_t out[16384];
        uint8_t *out_data[1] = { (uint8_t *)out };
        const int got = swr_convert(swr, out_data, (int)fits, nullptr, 0);
        return got > 0 ? got : 0;
    }
};

// One Decode call over `slots` output slots, following the historical order.
static void decode_call(Sim &s, int slots, const char *label) {
    uint32_t frame_start = 0;
    int consumed_this_call = 0;

    for (int slot = 0; slot < slots; slot++) {
        const uint32_t frame_used = s.pcm_size_given - frame_start;
        const uint32_t remaining = frame_used < PCM_MAX ? PCM_MAX - frame_used : 0;
        if (remaining == 0) break;

        if (s.drainable()) {
            const uint32_t before = s.pcm_size_given;

            // drain_pending(): first receive always, then only while progress continues.
            for (bool first = true;; first = false) {
                const uint32_t fused = s.pcm_size_given - frame_start;
                const uint32_t r = fused < PCM_MAX ? PCM_MAX - fused : 0;
                if (r == 0) break;
                if (!first && !s.drainable()) break;

                const uint32_t progress_before = s.pcm_size_given;
                const int got = s.receive(r);
                if (got == 0 && s.pcm_size_given == progress_before) break;
                if (got > 0) s.pcm_size_given += (uint32_t)got * OUT_CH * sizeof(int16_t);
                if (!s.drainable()) break;
            }

            if (s.drainable()) {
                if (s.pcm_size_given != before) continue;   // wrote PCM -> next slot
                s.stall_calls++;
                break;                                       // wrote nothing -> END THE CALL
            }
        }

        // Consume ES and send. Only reached when the backlog is clear.
        s.es_consumed++;
        consumed_this_call++;
        // send(): feed one frame; receive() turns it into PCM in the same slot.
        static float planes[2][4096];
        uint8_t *in_data[2] = {};
        for (int c = 0; c < IN_CH; c++) {
            for (int i = 0; i < IN_FRAMES; i++) planes[c][i] = 0.25f;
            in_data[c] = (uint8_t *)planes[c];
        }
        static int16_t out[16384];
        uint8_t *out_data[1] = { (uint8_t *)out };
        const uint32_t fused = s.pcm_size_given - frame_start;
        const uint32_t r = fused < PCM_MAX ? PCM_MAX - fused : 0;
        const uint32_t fits = r / (OUT_CH * sizeof(int16_t));
        if (fits == 0) break;
        const int got = swr_convert(s.swr, out_data, (int)fits, (const uint8_t **)in_data, IN_FRAMES);
        if (got > 0) s.pcm_size_given += (uint32_t)got * OUT_CH * sizeof(int16_t);
        if (!s.drainable()) break;
    }
    printf("    %-22s es=%d stall=%d given=%u\n", label, consumed_this_call, s.stall_calls,
           s.pcm_size_given);
}

static void run(int in_rate, const char *name) {
    printf("\n  === %s (%d -> 24000 Hz) ===\n", name, in_rate);

    AVChannelLayout il{}, ol{};
    av_channel_layout_default(&il, IN_CH);
    av_channel_layout_default(&ol, OUT_CH);
    Sim s;
    s.out_rate = 24000;
    if (swr_alloc_set_opts2(&s.swr, &ol, AV_SAMPLE_FMT_S16, 24000,
                            &il, AV_SAMPLE_FMT_FLTP, in_rate, 0, nullptr) < 0 || !s.swr) {
        printf("    allocation failed\n");
        failures++;
        av_channel_layout_uninit(&il);
        av_channel_layout_uninit(&ol);
        return;
    }
    if (swr_init(s.swr) < 0) {
        printf("    init failed\n");
        failures++;
        swr_free(&s.swr);
        av_channel_layout_uninit(&il);
        av_channel_layout_uninit(&ol);
        return;
    }

    for (int call = 0; call < 4; call++) {
        char label[32];
        snprintf(label, sizeof(label), "call %d", call);
        // pcm_size_given is per Decode call, not per decoder: the guest is told how much this call
        // wrote, and the next call starts from zero. Leaving it accumulated made the budget look
        // permanently full and hid the difference between the two configurations.
        const uint32_t before_call = s.pcm_size_given;
        decode_call(s, 3, label);
        s.pcm_size_given = 0;
        (void)before_call;
    }

    printf("    total ES consumed over 4 calls: %d\n", s.es_consumed);

    if (in_rate == 24000) {
        // No conversion, no delay: every call keeps consuming ES.
        check("pass-through keeps consuming ES across all calls", s.es_consumed >= 4);
        check("pass-through never hits the stall break", s.stall_calls == 0);
    } else {
        // Downsampling: the first call works, then the delay pins the query true forever.
        check("conversion consumes ES on the first call", s.es_consumed >= 1);
        check("conversion stops consuming ES after that", s.es_consumed < 4);
        check("conversion hits the stall break", s.stall_calls > 0);
    }

    swr_free(&s.swr);
    av_channel_layout_uninit(&il);
    av_channel_layout_uninit(&ol);
}

int main(void) {
    printf("=== replaying the historical drain control flow ===\n");
    run(24000, "shipped pass-through");
    run(48000, "reverted conversion");

    printf("\n=== conclusion ===\n");
    printf("  The pass-through advertises no backlog, so the pre-send drain is skipped and ES is\n");
    printf("  always consumed. The conversion leaves a residual delay that swr_get_delay() keeps\n");
    printf("  reporting, so has_drainable_output() stays true after a drain that produced nothing,\n");
    printf("  and the call breaks before consuming ES. Every later call repeats that, so no further\n");
    printf("  packets are ever sent. That is a permanent stall, and it silences the stream.\n");

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "OK", failures);
    return failures ? 1 : 0;
}
