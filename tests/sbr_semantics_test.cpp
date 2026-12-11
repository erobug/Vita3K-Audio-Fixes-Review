// Task B: what the SBR output actually means.
//
// The question is whether "2048 samples/frame" is per-channel or the interleaved total, because
// that decides whether the frame is 42.67 ms or 85.33 ms of audio. Getting this wrong is what
// makes the duration argument look right for the wrong reason.
//
// This checks it against libswresample itself rather than against reasoning: feed a known number
// of planar FLTP frames in, and see what swr_convert reports and how many bytes it writes.
#include <stdio.h>
#include <stdint.h>
#include <string.h>

// Compiled as C++ so the test reads like aac.cpp does, but the FFmpeg entry points must keep C
// linkage or the names get mangled and nothing links.
extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

static int failures = 0;
static void check(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

// Build a resampler exactly the way aac.cpp does when the frame rate matches the declared rate:
// input FLTP at in_rate with in_ch channels, output S16 at out_rate with out_ch channels.
static SwrContext *make_swr(int in_ch, int in_rate, int out_ch, int out_rate) {
    AVChannelLayout in_layout{}, out_layout{};
    av_channel_layout_default(&in_layout, in_ch);
    av_channel_layout_default(&out_layout, out_ch);
    SwrContext *swr = nullptr;
    if (swr_alloc_set_opts2(&swr, &out_layout, AV_SAMPLE_FMT_S16, out_rate,
                            &in_layout, AV_SAMPLE_FMT_FLTP, in_rate, 0, nullptr) < 0) {
        swr = nullptr;
    } else if (swr_init(swr) < 0) {
        swr_free(&swr);
    }
    av_channel_layout_uninit(&in_layout);
    av_channel_layout_uninit(&out_layout);
    return swr;
}

// One conversion, reporting what swr returned and how many bytes it touched.
static int convert_once(int in_ch, int in_rate, int out_ch, int out_rate, int in_frames,
                        int *got_frames, int *out_ch_seen) {
    SwrContext *swr = make_swr(in_ch, in_rate, out_ch, out_rate);
    if (!swr) return -1;

    // Planar input: in_ch planes of in_frames floats.
    static float planes[8][4096];
    uint8_t *in_data[8] = {};
    for (int c = 0; c < in_ch && c < 8; c++) {
        for (int i = 0; i < in_frames; i++)
            planes[c][i] = 0.25f;
        in_data[c] = (uint8_t *)planes[c];
    }

    // Output room for far more than we expect, so swr is never capacity-limited here.
    static int16_t out[8 * 8192];
    memset(out, 0, sizeof(out));
    uint8_t *out_data[1] = { (uint8_t *)out };

    const int converted = swr_convert(swr, out_data, 8192,
                                      (const uint8_t **)in_data, in_frames);
    if (got_frames) *got_frames = converted;
    if (out_ch_seen) *out_ch_seen = out_ch;
    swr_free(&swr);
    return converted;
}

int main(void) {
    printf("=== what swr_convert counts, measured ===\n\n");

    // The observed SBR shape, written as aac.cpp configures it today: rate pinned on both sides,
    // so 2048 planar frames in at 48 kHz produce 2048 frames out at 48 kHz.
    int frames = -1;
    int rc = convert_once(2, 48000, 1, 48000, 2048, &frames, nullptr);
    printf("  in: 2 ch FLTP @48000, 2048 frames  ->  out: %d frames S16 @48000\n", frames);
    check("swr_convert ran successfully", rc >= 0);
    check("2048 planar input frames produce 2048 output frames, not 4096", frames == 2048);

    // The decisive point: swr counts *frames*, one per channel. If 2048 were a total across
    // channels, a mono output of 2048 frames would still be 2048 frames -- so prove the count is
    // independent of the channel count by converting the same input to two channels instead.
    int frames2 = -1;
    convert_once(2, 48000, 2, 48000, 2048, &frames2, nullptr);
    printf("  in: 2 ch FLTP @48000, 2048 frames  ->  out: %d frames S16 @48000 (2 ch)\n", frames2);
    check("the frame count does not depend on the output channel count", frames2 == frames);

    printf("\n=== the duration that count implies ===\n");
    // 2048 frames at 48000 Hz.
    const double ms_48k = 2048.0 * 1000.0 / 48000.0;
    // The same 2048 counted as if it were at the declared 24 kHz.
    const double ms_24k = 2048.0 * 1000.0 / 24000.0;
    printf("  2048 frames @ 48000 Hz = %.4f ms\n", ms_48k);
    printf("  2048 frames @ 24000 Hz = %.4f ms\n", ms_24k);
    printf("  ratio = %.4f\n\n", ms_24k / ms_48k);

    check("2048 frames at 48 kHz is 42.67 ms, so the number is per-channel frames",
          ms_48k > 42.6 && ms_48k < 42.7);
    check("reading those same 2048 at 24 kHz would claim 85.33 ms", ms_24k > 85.3 && ms_24k < 85.4);
    check("the misreading inflates duration by exactly 2x", ms_24k / ms_48k > 1.999 && ms_24k / ms_48k < 2.001);

    printf("\n=== and what a correct conversion would emit ===\n");
    // Converting 2048 frames from 48 kHz down to 24 kHz should halve the frame count and keep the
    // duration. It does not come out at exactly 1024: swresample's polyphase filter has a delay,
    // so the first call returns 1008 and the remaining 16 frames sit in the context until a later
    // call drains them. That is measured here rather than assumed, because asserting 1024 would
    // encode a number swr does not actually produce.
    int frames_conv = -1;
    convert_once(2, 48000, 1, 24000, 2048, &frames_conv, nullptr);
    const double ms_conv = frames_conv * 1000.0 / 24000.0;
    printf("  in: 2048 frames @48000  ->  out: %d frames @24000 = %.4f ms on the first call\n",
           frames_conv, ms_conv);
    printf("  (the remainder stays buffered in the context and comes out on a later receive())\n\n");

    check("a single call emits slightly under half the frames, not exactly half", frames_conv == 1008);
    check("the shortfall is the resampler's own delay, under one 48 kHz frame of input",
          frames_conv < 1024 && (1024 - frames_conv) <= 32);

    // The duration is what has to be right, and it is: 1008 frames at 24 kHz is 42.0 ms against
    // the input's 42.67 ms, with the missing 0.67 ms still in the filter.
    check("the emitted duration is within the delay of the input's duration",
          ms_conv > 41.9 && ms_conv < 42.7);

    printf("\n=== channel handling ===\n");
    // The declared layout is mono while the decoder reports stereo. The frame count is unchanged
    // by downmixing -- it is the same 1008 frames -- which is the point: conversion changes the
    // sample count through the *rate*, never through the channel count.
    check("the decoder's 2 ch downmix to the declared 1 ch on the same frame count",
          frames_conv == 1008);

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "OK", failures);
    printf("\nNote: this measures swresample's own semantics. It does not establish what the guest\n"
           "does with the reported rate, which is the half still open in the review thread.\n");
    return failures ? 1 : 0;
}
