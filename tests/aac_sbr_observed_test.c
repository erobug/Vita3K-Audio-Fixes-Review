// The observed production case, as data.
//
// Everything here is taken from a real log, not invented: vita3k.log from the diagnostic build
// 4610-2972dfd9 (branch diag-aac-port), which carries the per-stream line added in aa640f8e.
// That build's aac.cpp has `input_rate = out_sample_rate`, i.e. the same configuration PR #4577
// ships, so the numbers describe the shipped behaviour and not a modified one.
//
//   AacDecoderState::send -> "AAC stream: declared A Hz / B ch, decoder reports C Hz / D ch, E samples/frame."
//
// Deduplicated over four titles:
//
//   67 x  declared 24000 Hz / 1 ch, decoder 48000 Hz / 2 ch, 2048 samples/frame   (is_sbr: 1)
//   17 x  declared 48000 Hz / 1 ch, decoder 48000 Hz / 1 ch, 1024 samples/frame
//    3 x  declared 48000 Hz / 2 ch, decoder 48000 Hz / 2 ch, 1024 samples/frame
//
// Per title:
//
//   PCSG01124 (Kiniro no Corda 2ff)  37 of 38 streams SBR     <- the title this PR is for
//   PCSH00275                        30 of 30 streams SBR
//   PCSG00992 (Harukanaru 3 Ult)      0 of 18 streams SBR
//   PCSG00786                        0 of 1  streams SBR
//
// Two things follow, and they are why this file exists:
//
//  1. The SBR case the review describes is not hypothetical. It is what most of the AAC in
//     PCSG01124 actually decodes to, and 67 `is_sbr: 1` log lines agree with it independently.
//  2. The packet budget the guest is given (`pcm_size_max`) does not cover that output. It is
//     declared_channels * 2 KiB, doubled when is_sbr is set; for these streams that is 4096
//     bytes, while one decoded frame is 2 channels * 2048 samples * 2 bytes = 8192 bytes.
//
// This file asserts the arithmetic of both, so the next round does not have to re-derive it from
// a log. It does NOT assert what the guest does with the rate -- see sbr_duration_model.c for
// that half and its caveats.
#include <stdio.h>
#include <stdint.h>

static int failures = 0;
static void check(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

// One observed stream, as logged.
typedef struct {
    const char *title;
    int declared_rate;
    int declared_ch;
    int decoder_rate;
    int decoder_ch;
    int samples_per_frame;
} Observed;

// Deduplicated observations from the log.
static const Observed kObserved[] = {
    { "PCSG01124 / PCSH00275", 24000, 1, 48000, 2, 2048 },   // 67 occurrences
    { "PCSG00992 / PCSG00786", 48000, 1, 48000, 1, 1024 },   // 17 occurrences
    { "PCSG00992 / PCSH00275", 48000, 2, 48000, 2, 1024 },   //  3 occurrences
};

int main(void) {
    printf("=== the stream shapes actually observed in production ===\n\n");

    for (unsigned i = 0; i < sizeof(kObserved) / sizeof(kObserved[0]); i++) {
        const Observed o = kObserved[i];
        const int sbr = (o.decoder_rate == o.declared_rate * 2);
        const int ch_doubled = (o.decoder_ch == o.declared_ch * 2);
        printf("  %-24s declared %d/%dch, decoder %d/%dch, %d smp%s%s\n",
               o.title, o.declared_rate, o.declared_ch, o.decoder_rate, o.decoder_ch,
               o.samples_per_frame,
               sbr ? "  [rate x2]" : "",
               ch_doubled ? "  [channels x2]" : "");
    }
    printf("\n");

    // ---- the SBR case is real, and it doubles BOTH dimensions ---------------
    const Observed sbr = kObserved[0];

    check("the observed SBR stream doubles the rate (24000 -> 48000)",
          sbr.decoder_rate == sbr.declared_rate * 2);

    // Both doubled was the part neither the review nor my reply had noticed. It matters because
    // it makes the delivery arithmetic double too, not just the duration arithmetic.
    check("the observed SBR stream ALSO doubles the channel count (1 -> 2)",
          sbr.decoder_ch == sbr.declared_ch * 2);

    check("its frame carries 2048 samples, matching one SBR frame",
          sbr.samples_per_frame == 2048);

    // A non-SBR stream does neither, which is why the AAC-LC test sees no difference at all.
    check("the AAC-LC stream doubles neither rate nor channels",
          kObserved[1].decoder_rate == kObserved[1].declared_rate &&
          kObserved[1].decoder_ch == kObserved[1].declared_ch);

    // ---- the packet budget does not cover one decoded frame -----------------
    // SceAudiodecUser.cpp:  ctrl->pcm_size_max = info.channels * SCE_AUDIODEC_AAC_MAX_PCM_SIZE;
    //                       if (info.is_sbr) ctrl->pcm_size_max *= 2;
    // with SCE_AUDIODEC_AAC_MAX_PCM_SIZE = KiB(2) = 2048 bytes.
    const uint32_t kPcmSizeMax = 2048;
    const uint32_t budget = (uint32_t)sbr.declared_ch * kPcmSizeMax * 2;   // is_sbr == 1
    const uint32_t frame_bytes = (uint32_t)sbr.decoder_ch * (uint32_t)sbr.samples_per_frame
                               * (uint32_t)sizeof(int16_t);

    printf("  guest PCM budget (is_sbr=1): %d ch * 2048 * 2 = %u bytes\n", sbr.declared_ch, budget);
    printf("  one decoded frame          : %d ch * %d samples * 2 = %u bytes\n",
           sbr.decoder_ch, sbr.samples_per_frame, frame_bytes);
    printf("\n");

    check("the guest's budget is 4096 bytes for these streams", budget == 4096);
    check("one decoded SBR frame is 8192 bytes", frame_bytes == 8192);
    check("so one frame is twice the packet the guest sized", frame_bytes == budget * 2);

    // The consequence, stated as arithmetic rather than as a symptom. The caller passes capacity
    // in *sample frames at the declared layout*, not in decoder-layout frames, so the byte budget
    // and the frame length coincide: 4096 bytes / 2 bytes / 1 channel = 2048 frames, and the
    // resampler emits 2048 frames for this input. One receive is therefore enough, and the
    // doubled byte budget does NOT by itself starve the guest.
    const uint32_t frames_per_call = budget / (uint32_t)sizeof(int16_t) / (uint32_t)sbr.declared_ch;
    const uint32_t calls_needed = (uint32_t)sbr.samples_per_frame / frames_per_call;
    printf("  fits per receive() = %u bytes / 2 / %d ch = %u frames\n",
           budget, sbr.declared_ch, frames_per_call);
    printf("  resampler emits %d output frames per %d input frames (1:%d on the pinned layout)\n",
           sbr.samples_per_frame, sbr.samples_per_frame, sbr.declared_ch);
    printf("  calls needed for one frame = %u\n\n", calls_needed);

    check("a receive() carries 2048 sample frames at the declared layout", frames_per_call == 2048);
    check("so one receive delivers the whole frame despite the byte shortfall", calls_needed == 1);

    // This is the part that was tempting to get wrong, so it is asserted explicitly: the byte
    // budget looks 2x short, but the two quantities are measured in different units and the
    // shortfall does not translate into a delivery failure.
    check("the byte budget is not the failure mechanism",
          budget < frame_bytes && frames_per_call == (uint32_t)sbr.samples_per_frame);

    printf("=== what this log does NOT say ===\n");
    printf("  It is not a defect report. There is no 'AAC resample failed' line in that log, and\n");
    printf("  no line where the guest refuses delivery. What the log establishes is the shape of\n");
    printf("  the streams and that the SBR case occurs 67 times, not that any sample was dropped.\n");
    printf("\n");
    printf("  In particular it does not confirm the mechanism aa640f8e recorded when it reverted\n");
    printf("  the conversion -- that a lower decoder rate converted upward doubles the sample\n");
    printf("  count past the PCM budget. The observed case goes the OTHER way (decoder higher\n");
    printf("  than declared), and the budget arithmetic above shows it still fits. So the\n");
    printf("  silencing that forced the revert is still unexplained, and the revert's stated\n");
    printf("  reason is contradicted by this data rather than supported by it.\n");

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "OK", failures);
    return failures ? 1 : 0;
}
