// Re-measures the resampler's delay against the library THIS PROJECT LINKS.
//
// The previous round measured against the system's swresample-6.dll. Vita3K links swresample-5
// (LIBSWRESAMPLE_VERSION_MAJOR 5, 5.3.100) out of external/ffmpeg, so anything concluded from the
// system library is not evidence about the emulator. This file is built with the project's headers
// and links the project's import library, and it prints the runtime version so the result cannot be
// attributed to the wrong build.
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

int main(void) {
    printf("=== resampler delay, measured against the project's own libswresample ===\n");

    // Print the versions so the attribution is unambiguous. swresample_version is a runtime call;
    // the header macros are the compile-time ones. They must agree, or the test is linking a
    // different library than it compiled against.
    const unsigned rt_swr = swresample_version();
    const unsigned ct_swr = LIBSWRESAMPLE_VERSION_INT;
    const unsigned rt_avutil = avutil_version();
    printf("  compile-time libswresample %d.%d.%d (0x%06x)\n",
           LIBSWRESAMPLE_VERSION_MAJOR, LIBSWRESAMPLE_VERSION_MINOR,
           LIBSWRESAMPLE_VERSION_MICRO, ct_swr);
    printf("  runtime    libswresample %d.%d.%d (0x%06x)\n",
           AV_VERSION_MAJOR(rt_swr), AV_VERSION_MINOR(rt_swr), AV_VERSION_MICRO(rt_swr), rt_swr);
    printf("  runtime    libavutil     %d.%d.%d\n",
           AV_VERSION_MAJOR(rt_avutil), AV_VERSION_MINOR(rt_avutil), AV_VERSION_MICRO(rt_avutil));
    printf("\n");

    check("compile-time and runtime libswresample agree",
          AV_VERSION_MAJOR(rt_swr) == LIBSWRESAMPLE_VERSION_MAJOR &&
          AV_VERSION_MINOR(rt_swr) == LIBSWRESAMPLE_VERSION_MINOR);
    check("this is the major version the project links (5)", LIBSWRESAMPLE_VERSION_MAJOR == 5);

    // ---- the measurement the previous round made against the wrong library ----
    const int in_ch = 2, out_ch = 1, in_frames = 2048;
    const int in_rate = 48000, out_rate = 24000;

    AVChannelLayout il{}, ol{};
    av_channel_layout_default(&il, in_ch);
    av_channel_layout_default(&ol, out_ch);
    SwrContext *swr = nullptr;
    const int alloc_ret = swr_alloc_set_opts2(&swr, &ol, AV_SAMPLE_FMT_S16, out_rate,
                                              &il, AV_SAMPLE_FMT_FLTP, in_rate, 0, nullptr);
    check("swr_alloc_set_opts2 succeeds", alloc_ret >= 0 && swr != nullptr);
    if (!swr) {
        av_channel_layout_uninit(&il);
        av_channel_layout_uninit(&ol);
        printf("\nFAILED (%d failures)\n", failures);
        return 1;
    }
    check("swr_init succeeds", swr_init(swr) >= 0);

    static float planes[2][4096];
    uint8_t *in_data[2] = {};
    for (int c = 0; c < in_ch; c++) {
        for (int i = 0; i < in_frames; i++) planes[c][i] = 0.25f;
        in_data[c] = (uint8_t *)planes[c];
    }
    static int16_t out[16384];
    uint8_t *out_data[1] = { (uint8_t *)out };

    const int base = out_rate;
    const int fed = swr_convert(swr, out_data, 8192, (const uint8_t **)in_data, in_frames);
    const int64_t delay_feed = swr_get_delay(swr, base);
    printf("  feed 2048 frames @48k -> 24k : produced %d, delay %lld\n",
           fed, (long long)delay_feed);

    check("the feed produces a positive number of frames", fed > 0);
    check("the feed does not produce all 2048 frames (this is a downconversion)", fed < in_frames);

    // Now flush with null input and watch the delay. This is the claim under test.
    int64_t delay = delay_feed;
    int produced_total = fed;
    int nonzero_rounds_after_empty = 0;
    for (int round = 0; round < 10; round++) {
        const int got = swr_convert(swr, out_data, 8192, nullptr, 0);
        delay = swr_get_delay(swr, base);
        printf("  flush %2d                     : produced %4d, delay %lld\n",
               round, got, (long long)delay);
        if (got > 0) {
            produced_total += got;
        } else {
            if (delay > 0) nonzero_rounds_after_empty++;
        }
        if (got == 0 && round > 1) break;
    }

    printf("\n  total produced %d, final delay %lld\n", produced_total, (long long)delay);

    // The two things the design depends on, stated as separate claims so a failure is localisable:
    //  1. the tail IS delivered by a null-input flush;
    //  2. after that flush the delay does NOT return to zero.
    check("a null-input flush delivers the tail the feed held back", produced_total > fed);
    check("the delay does not return to zero after the tail is delivered", delay > 0);
    check("and it stays nonzero across repeated empty flushes",
          nonzero_rounds_after_empty >= 1);

    printf("\n  Reading: delay %lld persists after %d samples were delivered. So on this library,\n"
           "  swr_get_delay() > 0 does NOT mean 'receive() would return PCM'.\n",
           (long long)delay, produced_total);

    swr_free(&swr);
    av_channel_layout_uninit(&il);
    av_channel_layout_uninit(&ol);

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "OK", failures);
    return failures ? 1 : 0;
}
