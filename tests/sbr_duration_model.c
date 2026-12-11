// SBR/HE-AAC duration model -- arithmetic, not a decode.
//
// Why this file exists and why it is a model:
//
// The remaining Major on PR #4577 concerns HE-AAC/SBR, where FFmpeg can emit frames at
// twice the declared rate (2048 samples at 48 kHz for a stream the guest declared as
// 24 kHz). No encoder on this machine can produce a genuine SBR stream -- the native aac
// encoder rejects -profile:a aac_he ("Profile not supported"), the MediaFoundation wrapper
// exposes no profile options, and libfdk_aac is not built in. So the SBR case cannot be
// decoded here, and a test that pretended to would be dishonest.
//
// What CAN be done is state the arithmetic exactly, exhaustively over the rates involved,
// and check that the two candidate configurations really do differ in the way the review
// claims -- or do not. That is what turns "the sample count doubles" from an assertion into
// something checkable, and it is what the review thread was missing.
//
// The claim under test, from the review:
//
//     A guest that plays at the reported rate takes about 85 ms to play audio that lasts
//     43 ms.
//
// 43 ms is 2048 samples at 48 kHz (2048/48000 = 42.67 ms). 85 ms is 2048 samples at
// 24 kHz (2048/24000 = 85.33 ms). So the claim is: 2048 samples of 48 kHz audio, given to a
// guest that believes the rate is 24 kHz, plays back at half speed. That arithmetic is
// correct, and this file reproduces it.
//
// What the arithmetic does NOT establish is that the guest plays at the reported rate. That
// is the premise CodeRabbit retracted its finding down to, and no computation can settle it.
#include <stdio.h>
#include <stdint.h>

static int failures = 0;
static void check(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

// CPU-side double comparison, tolerant enough for the ratios here.
static int near(double a, double b, double eps) {
    double d = a - b;
    if (d < 0) d = -d;
    return d <= eps;
}

int main(void) {
    printf("=== SBR frame arithmetic (model, not a decode) ===\n\n");

    // The two rates involved. `declared` is what the guest asked for and what
    // get(DecoderQuery::SAMPLE_RATE) answers today; `emitted` is what an SBR stream can
    // make FFmpeg produce.
    const int declared = 24000;
    const int emitted = 48000;
    const int nb_samples = 2048;   // one SBR frame at the doubled rate

    printf("  one SBR frame: %d samples\n", nb_samples);
    printf("  declared rate: %d Hz, emitted rate: %d Hz\n\n", declared, emitted);

    // Duration of the frame at each rate.
    const double at_emitted = (double)nb_samples / emitted;
    const double at_declared = (double)nb_samples / declared;

    printf("  at %d Hz -> %.2f ms  (true duration of the audio)\n", emitted, at_emitted * 1000);
    printf("  at %d Hz -> %.2f ms  (what a guest using the reported rate computes)\n\n",
           declared, at_declared * 1000);

    printf("=== assertions ===\n");

    // 1. Reproduce the review's numbers. This is the point: the review's arithmetic is
    //    right, and it should be recorded as right rather than argued about.
    check("2048 samples at 48 kHz is about 43 ms", near(at_emitted * 1000, 42.67, 0.1));
    check("2048 samples at 24 kHz is about 85 ms", near(at_declared * 1000, 85.33, 0.1));

    // 2. The ratio is exactly the rate ratio -- this is a halving, not an approximation.
    check("the discrepancy is a factor of exactly 2", near(at_declared / at_emitted, 2.0, 1e-9));

    // 3. Pass-through keeps 2048 samples at the reported rate: the guest sees 85 ms of
    //    audio for 43 ms of sound. This is the failure mode the review describes, and
    //    under its premise it is real.
    const double passthrough_reported = at_declared;   // samples kept, reported rate unchanged
    check("pass-through under the review's premise plays at half speed",
          near(passthrough_reported, at_emitted * 2, 1e-9));

    // 4. Converting the decoder's 2048 samples at 48 kHz down to 24 kHz halves the count to
    //    1024. At the reported 24 kHz that is 1024/24000 = 42.67 ms -- the true duration.
    //    So conversion does fix the duration, *given* that the reported rate is what the
    //    guest plays at.
    const int converted = nb_samples * declared / emitted;
    const double convert_reported = (double)converted / declared;
    printf("\n  convert: %d samples at %d Hz -> %.2f ms\n",
           converted, declared, convert_reported * 1000);
    check("conversion restores the true duration", near(convert_reported, at_emitted, 1e-9));
    check("conversion halves the sample count to 1024", converted == 1024);

    // 5. The two candidate fixes are NOT equivalent under the premise: one preserves the
    //    duration and one doubles it. That is why this finding could not be dismissed as
    //    cosmetic -- and also why it cannot be applied without knowing the premise.
    check("the two configurations differ by a factor of 2 under the premise",
          near(passthrough_reported / convert_reported, 2.0, 1e-9));

    printf("\n=== what this does not decide ===\n");
    printf("  Everything above assumes the guest plays at the rate returned by\n");
    printf("  get(DecoderQuery::SAMPLE_RATE). If instead the guest uses\n");
    printf("  frame->sample_rate, or paces its PlayBuf by a clock, or feeds\n");
    printf("  sceAudioOutOutput on its own schedule, the premise fails and pass-through is\n");
    printf("  correct. Deciding that needs the hardware or the guest's own code, not this.\n");

    // 6. And the counter-case, so the model is not one-sided: if the guest does NOT use the
    //    reported rate, pass-through preserves duration natively and conversion would
    //    halve it. This is the reason aac.cpp's comment described the opposite failure --
    //    and it was recorded as wrong for a different reason (the earlier commit's
    //    downsampling halved delivered samples, which is a budget problem, not a clock one).
    const double guest_uses_frame_rate = (double)nb_samples / emitted;
    check("if the guest paces by the decoder's rate, pass-through is already correct",
          near(guest_uses_frame_rate, at_emitted, 1e-9));
    check("and conversion would then halve the duration instead",
          near((double)converted / emitted, at_emitted / 2, 1e-9));

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "OK", failures);
    return failures ? 1 : 0;
}
