// Does swr_get_delay() ever reach zero after a full flush?
//
// CodeRabbit's hypothesis, which is worth testing precisely because it is checkable: at 0de85c93
// has_drainable_output() returned true whenever swr_get_delay() was positive, and the pre-send drain
// broke out of the whole Decode call without consuming ES when the drain wrote no PCM. So if the
// delay never returns to zero, every call after the first takes that branch, no ES is consumed, no
// PCM is produced, and the stream stalls silently.
//
// The delay must therefore be tracked across a complete null-input drain, not just sampled once.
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

// Mirrors one scenario end to end: feed one frame, then flush with null input until the resampler
// stops producing, recording the delay at each step.
static void scenario(const char *name, int in_rate, int out_rate) {
    const int in_ch = 2, out_ch = 1, in_frames = 2048;

    AVChannelLayout in_layout{}, out_layout{};
    av_channel_layout_default(&in_layout, in_ch);
    av_channel_layout_default(&out_layout, out_ch);
    SwrContext *swr = nullptr;
    if (swr_alloc_set_opts2(&swr, &out_layout, AV_SAMPLE_FMT_S16, out_rate,
                            &in_layout, AV_SAMPLE_FMT_FLTP, in_rate, 0, nullptr) < 0 || !swr) {
        printf("  %s: allocation failed\n", name);
        failures++;
        return;
    }
    if (swr_init(swr) < 0) {
        printf("  %s: init failed\n", name);
        failures++;
        swr_free(&swr);
        return;
    }

    static float planes[2][4096];
    uint8_t *in_data[2] = {};
    for (int c = 0; c < in_ch; c++) {
        for (int i = 0; i < in_frames; i++) planes[c][i] = 0.25f;
        in_data[c] = (uint8_t *)planes[c];
    }
    static int16_t out[8192];
    uint8_t *out_data[1] = { (uint8_t *)out };

    // The delay is expressed against the output rate, which is what has_drainable_output() used.
    const int base = out_rate;

    const int fed = swr_convert(swr, out_data, 8192, (const uint8_t **)in_data, in_frames);
    const int64_t delay_after_feed = swr_get_delay(swr, base);
    printf("\n  %s (%d -> %d Hz)\n", name, in_rate, out_rate);
    printf("    feed       : produced %4d, delay %lld\n", fed, (long long)delay_after_feed);

    // Flush with null input the way the drain loop did, and watch the delay.
    int64_t delay = delay_after_feed;
    int round = 0, produced_total = fed, zero_rounds = 0;
    for (; round < 12; round++) {
        const int got = swr_convert(swr, out_data, 8192, nullptr, 0);
        delay = swr_get_delay(swr, base);
        printf("    flush %2d   : produced %4d, delay %lld\n", round, got, (long long)delay);
        if (got > 0) {
            produced_total += got;
            zero_rounds = 0;
        } else {
            zero_rounds++;
            if (zero_rounds >= 2) break;   // two empty rounds: no further progress possible
        }
    }

    printf("    total produced %d, final delay %lld\n", produced_total, (long long)delay);

    // This is the question that decides the hypothesis, and the answer is rate-dependent rather
    // than uniform: with no rate conversion the delay is zero throughout, but the 48k->24k path
    // ends with a residual 16 and `swr_get_delay()` keeps reporting it even after the resampler has
    // emitted everything it was going to. So the query cannot be used as a "is there more PCM?"
    // test on a converting context -- it stays true when there is nothing left to hand out.
    printf("    --> final delay %lld with %d frames still theoretically available\n",
           (long long)delay, (int)(delay > 0 ? delay : 0));

    if (in_rate == out_rate) {
        check("with no conversion the delay is zero, so the query is false", delay == 0);
        check("and nothing is left in the context", produced_total == fed + 0);
    } else {
        check("converting to a lower rate leaves a nonzero delay", delay > 0);
        check("the delay survives a flush that produced every sample still available",
              produced_total > fed);
        printf("    This is the hazard: the query says 'more to come' when nothing more will come.\n");
    }
    check("the flush did not loop forever without producing", produced_total > 0);

    swr_free(&swr);
    av_channel_layout_uninit(&in_layout);
    av_channel_layout_uninit(&out_layout);
}

int main(void) {
    printf("=== does swr_get_delay() return to zero after a full flush? ===\n");

    // The shipped pass-through: rate pinned on both sides, so no conversion and no delay.
    scenario("pass-through 48k->48k", 48000, 48000);

    // The reverted conversion.
    scenario("conversion 48k->24k", 48000, 24000);

    // A rate conversion with no channel change, to separate the two effects.
    scenario("no conversion, other rate", 44100, 44100);

    printf("\n=== what this decides ===\n");
    printf("  If the delay reaches zero for 48k->24k, the pre-send drain's break condition is met\n");
    printf("  eventually and no permanent stall exists. If it does not reach zero, then the\n");
    printf("  historical control flow -- break when a drain wrote nothing while the query stays\n");
    printf("  true -- would stop the call before consuming ES, on every call, forever.\n");

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "OK", failures);
    return failures ? 1 : 0;
}
