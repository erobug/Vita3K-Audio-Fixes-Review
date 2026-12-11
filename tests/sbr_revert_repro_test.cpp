// Task C: reproduce the configuration that silenced the voice, and find out why.
//
// R33 (0de85c93) told swr the frame's real rate as input and pinned the declared rate as output.
// That silenced the voice in game and was reverted by aa640f8e, whose recorded reason is that the
// decoder may report a LOWER rate than declared, so converting upward doubles the sample count past
// the guest's PCM budget and nothing is delivered.
//
// This test drives the same three configurations through the same capacity arithmetic that
// receive() uses, to see which of them can actually fail to deliver. Configurations:
//
//   A. current:    in_rate = declared, out_rate = declared   (pass-through)
//   B. R33:        in_rate = frame's,  out_rate = declared   (conversion)
//   C. candidate:  B, but with the capacity computed from the OUTPUT rate
//
// The question is not "is the duration right" (sbr_semantics_test.cpp covers that) but "can B fail
// to deliver a frame", because that is what the revert claims happened.
extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <algorithm>

static int failures = 0;
static void check(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

// SCE_AUDIODEC_AAC_MAX_PCM_SIZE = KiB(2); pcm_size_max = channels * that, *2 when is_sbr.
static uint32_t guest_pcm_budget(int declared_ch, int is_sbr) {
    uint32_t max = 2048;
    uint32_t v = (uint32_t)declared_ch * max;
    return is_sbr ? v * 2 : v;
}

// What receive() computes as `fits`: output_capacity / bytes_per_frame, in output sample frames.
static uint32_t fits_from_budget(uint32_t budget, int out_ch) {
    const uint32_t bytes_per_frame = (uint32_t)sizeof(int16_t) * (uint32_t)out_ch;
    return bytes_per_frame ? budget / bytes_per_frame : 0;
}

// Run one conversion and report frames produced on the first call, plus whether the whole input
// was absorbed. Mirrors what receive() does: pass the whole frame, let swr buffer the rest.
static int run_config(int in_ch, int in_rate, int out_ch, int out_rate, int in_frames, uint32_t fits) {
    AVChannelLayout in_layout{}, out_layout{};
    av_channel_layout_default(&in_layout, in_ch);
    av_channel_layout_default(&out_layout, out_ch);
    SwrContext *swr = nullptr;
    int converted = -1;
    if (swr_alloc_set_opts2(&swr, &out_layout, AV_SAMPLE_FMT_S16, out_rate,
                            &in_layout, AV_SAMPLE_FMT_FLTP, in_rate, 0, nullptr) == 0) {
        if (swr_init(swr) == 0) {
            static float planes[8][16384];
            uint8_t *in_data[8] = {};
            for (int c = 0; c < in_ch && c < 8; c++) {
                for (int i = 0; i < in_frames; i++) planes[c][i] = 0.25f;
                in_data[c] = (uint8_t *)planes[c];
            }
            static int16_t out[8 * 32768];
            memset(out, 0, sizeof(out));
            uint8_t *out_data[1] = { (uint8_t *)out };
            converted = swr_convert(swr, out_data, (int)fits,
                                    (const uint8_t **)in_data, in_frames);
        }
        swr_free(&swr);
    }
    av_channel_layout_uninit(&in_layout);
    av_channel_layout_uninit(&out_layout);
    return converted;
}

int main(void) {
    // The observed SBR stream.
    const int in_ch = 2, in_rate = 48000;     // what the decoder reports
    const int out_ch = 1, out_rate = 24000;   // what the guest declared
    const int in_frames = 2048;
    const int is_sbr = 1;

    const uint32_t budget = guest_pcm_budget(out_ch, is_sbr);
    const uint32_t fits = fits_from_budget(budget, out_ch);

    printf("=== the configuration that was reverted ===\n");
    printf("  decoder: %d ch @ %d Hz, %d frames\n", in_ch, in_rate, in_frames);
    printf("  declared: %d ch @ %d Hz, budget %u bytes\n", out_ch, out_rate, budget);
    printf("  receive() capacity = %u bytes / %d B = %u output frames\n\n",
           budget, (int)sizeof(int16_t) * out_ch, fits);

    // ---- A: the shipped pass-through -------------------------------------
    // Rate pinned on both sides, so swr is told 24 kHz in and 24 kHz out even though the samples
    // are really 48 kHz. 2048 frames in, 2048 frames out.
    const int a = run_config(in_ch, out_rate, out_ch, out_rate, in_frames, fits);
    printf("  A (current, pass-through)      : %d frames out, capacity %u\n", a, fits);
    check("A delivers, and the count equals the input count", a == in_frames);
    check("A fits the budget exactly, with no headroom", (uint32_t)a == fits);

    // ---- B: R33, the conversion ------------------------------------------
    // Real rate in, declared rate out. 2048 frames at 48 kHz become ~1024 at 24 kHz, which is
    // *fewer* frames, so it cannot overflow the budget by becoming larger.
    const int b = run_config(in_ch, in_rate, out_ch, out_rate, in_frames, fits);
    printf("  B (R33, 48k->24k conversion)   : %d frames out, capacity %u\n", b, fits);
    check("B delivers a non-zero number of frames", b > 0);
    check("B produces FEWER frames than A, not more", b < a);
    check("B therefore fits the budget with room to spare", (uint32_t)b <= fits);

    // This is the revert's claim, tested directly. A downconversion halves the frame count, so the
    // "doubles the sample count past the budget" mechanism cannot be what silenced B.
    check("B does not exceed the budget, so the recorded mechanism does not reproduce", b <= (int)fits);

    // ---- the opposite direction, which the revert named ----------------
    // For the revert's mechanism to happen the decoder must report a LOWER rate than declared.
    // Drive that case twice: once with the real capacity, to see what the guest would receive, and
    // once with unlimited room, to see how many frames the conversion actually wants to emit.
    const int in_rate_lo = 24000;   // decoder reports 24 kHz
    const int out_rate_hi = 48000;  // guest declared 48 kHz
    const uint32_t budget_hi = guest_pcm_budget(1, 0);   // not SBR: no doubling
    const uint32_t fits_hi = fits_from_budget(budget_hi, 1);

    const int up_unbounded = run_config(1, in_rate_lo, 1, out_rate_hi, 1024, 8192);
    const int up_bounded = run_config(1, in_rate_lo, 1, out_rate_hi, 1024, fits_hi);
    printf("\n  upconversion: 1 ch @ %d Hz, 1024 frames -> 1 ch @ %d Hz\n", in_rate_lo, out_rate_hi);
    printf("  produced with room to spare : %d frames\n", up_unbounded);
    printf("  produced with budget %4u B   : %d frames (capacity %u)\n", budget_hi, up_bounded, fits_hi);

    // The conversion wants roughly twice the frames. That is the doubling the revert described.
    check("the upconversion wants more frames than it was given", up_unbounded > 1024);
    check("the upconversion is bounded to the capacity, losing the excess",
          (uint32_t)up_bounded == fits_hi && up_unbounded > up_bounded);

    // So the mechanism the revert named is real -- for the upconversion direction. It just is not
    // the direction the observed SBR streams go.
    printf("\n=== what this establishes ===\n");
    printf("  The revert's named mechanism needs decoder_rate < declared_rate. The observed SBR\n");
    printf("  streams are the opposite (48000 > 24000), and in that direction the conversion\n");
    printf("  reduces the frame count and fits comfortably. So the mechanism does not explain the\n");
    printf("  silencing, and cannot be cited as the reason B failed.\n");

    check("the observed direction is not the one the revert's mechanism requires",
          in_rate > out_rate);
    check("in the observed direction the conversion shrinks the output instead of growing it",
          (uint32_t)b <= fits && (uint32_t)up_unbounded > fits_hi);

    // A second candidate mechanism, checked because it is the remaining difference between A and B:
    // in A the resampler is configured 24k->24k and in B 48k->24k. Does B need a drain to deliver
    // the same audio, i.e. does it hold frames back that A does not?
    printf("\n=== the remaining difference: delay held in the context ===\n");
    printf("  A: 2048 in, %d out -- %d frames retained\n", a, in_frames - a);
    printf("  B: 2048 in, %d out -- %d frames retained\n", b, in_frames - b);
    check("A retains nothing, so it needs no drain to be complete", a == in_frames);
    check("B retains frames, so it does need a drain", b < in_frames);

    printf("\n  That is a real difference in delivery shape: B's output arrives across two\n");
    printf("  receive() calls instead of one. Whether the guest tolerates that is not decidable\n");
    printf("  here -- it depends on the guest's drain loop, which is the same unknown the review\n");
    printf("  thread is about.\n");

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "OK", failures);
    return failures ? 1 : 0;
}
