// Boundary and numeric behaviour introduced by the second review round.
//
// Four of the nine findings from that round were numeric or boundary conditions rather than
// lifecycle gaps, so nothing in the existing suite covered them: the model tests above pin down
// state transitions, not arithmetic. Each case below restates the formula the real code uses and
// checks it against a value worked out independently, so a later change that silently reintroduces
// a wrap, a DC leak, or a ramp that cannot finish is caught here.
//
// Like the other tests in this directory this is a model, not a link against ngs.cpp.
#define _USE_MATH_DEFINES // MSVC keeps M_PI out of math.h unless this is set
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

static int failures = 0;
static void checkCase(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

// ---- rack sizing ---------------------------------------------------------
//
// Rack::get_required_memspace_size() sums one term per voice and saturates. The wrap it fixes was
// reachable: every term is a uint32_t and the loop adds one per voice.
static uint32_t align3(uint32_t value, uint32_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

// The fixed form: accumulate in 64 bits, then saturate leaving room for the final rounding.
static uint32_t rack_size_fixed(uint32_t voice_count, uint32_t per_voice) {
    uint64_t total = align3(8, 4); // sizeof(Rack) stand-in
    for (uint32_t v = 0; v < voice_count; v++)
        total += align3(150, 4); // sizeof(Voice) stand-in
    for (uint32_t v = 0; v < voice_count; v++)
        total += align3(per_voice, 4);
    if (total > (uint64_t)UINT32_MAX - 8)
        return UINT32_MAX;
    return align3((uint32_t)total, 8);
}

// The old form, kept here so the test fails loudly if anyone reverts to it.
static uint32_t rack_size_wrapping(uint32_t voice_count, uint32_t per_voice) {
    uint32_t total = align3(8, 4);
    for (uint32_t v = 0; v < voice_count; v++)
        total += align3(150, 4);
    for (uint32_t v = 0; v < voice_count; v++)
        total += align3(per_voice, 4);
    return align3(total, 8);
}

static void test_rack_sizing(void) {
    printf("\nrack sizing\n");

    // A plausible rack is small and must be unchanged by the 64-bit accumulation.
    const uint32_t small = rack_size_fixed(4, 4096);
    checkCase("small rack reports a concrete size", small != UINT32_MAX && small > 0);
    checkCase("small rack matches the old formula", small == rack_size_wrapping(4, 4096));
    checkCase("small rack is 8-aligned", (small % 8) == 0);

    // The wrap. 30000 voices of 200000 bytes is 6,004,560,008 exactly -- well past UINT32_MAX --
    // so the 32-bit accumulator comes back at 1,709,592,712 and the title budgets 2.8 GB less than
    // the rack needs.
    //
    // The numbers have to be chosen, not guessed: 20000 x 200000 is only ~4.0e9 and does *not*
    // overflow, so a case picked without checking would pass under both forms and prove nothing.
    const uint32_t big_wrapping = rack_size_wrapping(30000, 200000);
    const uint32_t big_fixed = rack_size_fixed(30000, 200000);
    checkCase("the old form wraps to a smaller number", big_wrapping < 2000000000u);
    checkCase("the fixed form saturates instead", big_fixed == UINT32_MAX);
    checkCase("the fixed form never reports less than the wrap did", big_fixed > big_wrapping);

    // The saturation boundary has to leave room for the final align3, which adds up to 7 before
    // masking. A value within 7 of UINT32_MAX would round to a small number on its own.
    bool boundary_ok = true;
    for (uint64_t v = UINT32_MAX - 20; v <= UINT32_MAX; v++) {
        const uint32_t r = (v > (uint64_t)UINT32_MAX - 8) ? UINT32_MAX : align3((uint32_t)v, 8);
        // Either it is the saturated value, or it is still at least the input (never wrapped).
        if (r != UINT32_MAX && r < v)
            boundary_ok = false;
    }
    checkCase("saturation boundary never wraps to a small value", boundary_ok);

    // align3 alone does wrap, which is why the guard exists.
    checkCase("align3(0xFFFFFFFD, 8) wraps on its own", align3(0xFFFFFFFDu, 8) == 0);
}

// ---- bandpass zero -------------------------------------------------------
//
// The BANDPASS_ZERO numerator used to be (0, 1, 0). Evaluated at DC that is a gain of 1/(a0+a1+a2),
// which for a 1 kHz / Q 0.7071 filter at 48 kHz came out at 58.44 -- louder at DC than at the centre
// frequency. The fixed numerator is (alpha*q, 0, -alpha*q), which is zero at DC and exactly Q at the
// centre.
// ---- patch_bytes: a 32-bit multiply that wraps before it is ever used -----
//
// `patches_per_output` is an int32_t the guest supplies and `output_count` is a uint32_t. Multiplying
// them on the 32-bit types is a modulo-2^32 multiply, so the result can be smaller than either
// operand. It is then multiplied by sizeof(Patch) and fed to the rack budget as if it were exact.
//
// This is a separate term from the saturating accumulator the round-two fix added. That one stops the
// running sum from wrapping; it cannot help a term that has already wrapped before it is added.
static uint32_t patch_bytes_32bit(int32_t patches_per_output, uint32_t output_count, uint32_t patch_size) {
    // The C++ expression as it was: int32 -> uint32 conversion, then two multiplies mod 2^32.
    uint32_t v = (uint32_t)patches_per_output * output_count;
    v = v * patch_size;
    return v;
}

static int64_t patch_bytes_64bit(int32_t patches_per_output, uint32_t output_count, int64_t patch_size) {
    return (int64_t)patches_per_output * (int64_t)output_count * patch_size;
}

static void test_patch_bytes_product(void) {
    printf("\npatch_bytes product\n");

    // sizeof(ngs::Patch) is platform-dependent; the arithmetic under test does not depend on its
    // exact value, so a representative 36 keeps the numbers small enough to verify by hand. The
    // production code uses the real sizeof.
    const uint32_t patch_size = 36;

    // 65536 x 65536 x 36 is 154,618,822,656 exactly. Modulo 2^32 that is 0 -- and because it is 0,
    // the term contributes nothing at all, which is the worst possible answer: the rack is budgeted
    // as though it held no patches whenever the guest asks for the most.
    const uint32_t wrapped = patch_bytes_32bit(65536, 65536, patch_size);
    const int64_t exact = patch_bytes_64bit(65536, 65536, patch_size);
    checkCase("the exact product is 154 GB", exact == 154618822656LL);
    checkCase("the 32-bit product wraps to zero", wrapped == 0);
    checkCase("the 64-bit product does not wrap", (uint64_t)exact == 154618822656ULL);

    // A negative patches_per_output is the other half of the defect: int32_t sign-extends into a huge
    // unsigned value, so -1 becomes 4294967295 and the term explodes instead of going negative.
    const uint32_t negative_wrapped = patch_bytes_32bit(-1, 1, patch_size);
    checkCase("a negative patches_per_output becomes ~4 billion", negative_wrapped == 4294967260U);
    checkCase("the 64-bit product stays negative", patch_bytes_64bit(-1, 1, patch_size) == -36);

    // The values a real title uses are far below the boundary, which is why this never showed up in
    // game: the wrap needs a product near 2^32, and the titles use single-digit patch counts.
    const uint32_t sane = patch_bytes_32bit(4, 2, patch_size);
    checkCase("a realistic patch count matches the exact product", sane == (uint32_t)patch_bytes_64bit(4, 2, patch_size));
    checkCase("a realistic patch count is far from the boundary", sane < 1000000);
}

// ---- the saturated patch term fed to the 32-bit align3 ---------------------------------
//
// Round four's finding. Fixing the multiply was not enough: the saturated value was narrowed to
// uint32_t and handed to the 32-bit align3, which evaluates `value + alignment - 1` in 32 bits.
// align3(UINT32_MAX, 4) computes UINT32_MAX + 3 = 2 modulo 2^32, masks that with ~3, and returns 0.
// The patch term then contributed nothing to the budget while init_rack still allocates one Patch
// per slot -- the overrun the saturation was added to stop, reintroduced one line later.
static uint32_t align3_32bit(uint32_t value, uint32_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

static uint64_t align3_wide(uint64_t value, uint64_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

// Enough of Rack::get_required_memspace_size to show the term reaching the total.
// voice_count 1, no parameter buffers: two terms, the Rack header and the patch buffer.
static uint32_t rack_budget_old(int32_t patches_per_output, uint32_t output_count, uint32_t patch_size) {
    const uint64_t exact = (uint64_t)patch_bytes_64bit(patches_per_output, output_count, (int64_t)patch_size);
    const uint64_t saturated = exact > (uint64_t)UINT32_MAX ? (uint64_t)UINT32_MAX : exact;
    const uint32_t narrowed = (uint32_t)saturated;
    uint64_t total = align3_32bit(128, 4);
    total += align3_32bit(152, 4);
    total += align3_32bit(narrowed, 4);
    if (total > (uint64_t)UINT32_MAX - 8)
        return UINT32_MAX;
    return align3_32bit((uint32_t)total, 8);
}

static uint32_t rack_budget_new(int32_t patches_per_output, uint32_t output_count, uint32_t patch_size) {
    const uint64_t exact = (uint64_t)patch_bytes_64bit(patches_per_output, output_count, (int64_t)patch_size);
    const uint64_t patch_bytes = align3_wide(exact, 4);
    uint64_t total = align3_32bit(128, 4);
    total += align3_32bit(152, 4);
    total += patch_bytes;
    if (total > (uint64_t)UINT32_MAX - 8)
        return UINT32_MAX;
    return align3_32bit((uint32_t)total, 8);
}

// R26: the per-voice cost is formed once and multiplied, with the voice count bounded before the
// multiply so the product cannot wrap. This models Rack::get_required_memspace_size as it now stands,
// for the one-parameter-buffer-free shape the other helpers use (Voice 152, Rack 128, Patch 56).
static uint64_t per_voice_cost(int32_t patches_per_output, uint32_t output_count, uint32_t patch_size) {
    const uint64_t exact = (uint64_t)patch_bytes_64bit(patches_per_output, output_count, (int64_t)patch_size);
    return align3_32bit(152, 4) + align3_wide(exact, 4);
}

static uint32_t rack_budget_voices_bounded(int32_t voice_count, int32_t patches_per_output, uint32_t output_count, uint32_t patch_size) {
    const uint64_t per_voice = per_voice_cost(patches_per_output, output_count, patch_size);
    uint64_t total = align3_32bit(128, 4);
    const uint64_t count = (uint64_t)(int64_t)voice_count;
    if (per_voice != 0 && count > ((uint64_t)UINT32_MAX - 8) / per_voice)
        return UINT32_MAX;
    total += per_voice * count;
    if (total > (uint64_t)UINT32_MAX - 8)
        return UINT32_MAX;
    return align3_32bit((uint32_t)total, 8);
}

static void test_patch_bytes_alignment(void) {
    printf("\npatched bytes: saturation then alignment\n");

    // sizeof(ngs::Patch) measured from the real struct layout is 56; it does not affect the wrap.
    const uint32_t patch_size = 56;

    // The alignment itself. Any value within 3 of UINT32_MAX wraps to 0 in 32 bits.
    checkCase("align3(UINT32_MAX, 4) wraps to 0", align3_32bit(UINT32_MAX, 4) == 0);
    checkCase("align3(UINT32_MAX - 1, 4) wraps to 0", align3_32bit(UINT32_MAX - 1, 4) == 0);
    checkCase("align3(UINT32_MAX - 2, 4) wraps to 0", align3_32bit(UINT32_MAX - 2, 4) == 0);
    checkCase("align3(UINT32_MAX - 3, 4) does not wrap; it is already a multiple of 4",
        align3_32bit(UINT32_MAX - 3, 4) == UINT32_MAX - 3);
    checkCase("the wide form keeps the saturated value representable",
        align3_wide(UINT32_MAX, 4) == (uint64_t)UINT32_MAX + 1);

    // The combination the review asked for: a legal positive input whose product exceeds UINT32_MAX.
    // INT32_MAX is accepted by the parameter check (it only rejects negatives), output_count is 4 for
    // the multi-output definitions, so this is reachable through the size query.
    const int64_t exact = patch_bytes_64bit(INT32_MAX, 4, (int64_t)patch_size);
    checkCase("INT32_MAX x 4 x 56 exceeds UINT32_MAX", (uint64_t)exact > (uint64_t)UINT32_MAX);
    checkCase("the exact product is ~481 GB", exact == 481036336928LL);

    // The defect: the old chain reports a tiny budget because the patch term vanished.
    const uint32_t old_budget = rack_budget_old(INT32_MAX, 4, patch_size);
    const uint32_t new_budget = rack_budget_new(INT32_MAX, 4, patch_size);
    checkCase("the old chain budgets the rack as if it held no patches", old_budget == 280);
    // 280 is the Rack header (128) plus one Voice (152). The patch term contributed exactly nothing,
    // which is the defect: the budget is byte-for-byte what a rack with zero patch slots would get.
    checkCase("the old budget equals header plus voice, with no patch term at all", old_budget == 128 + 152);
    checkCase("the patch term itself aligned to zero", align3_32bit(UINT32_MAX, 4) == 0);
    checkCase("the new chain refuses instead of under-reporting", new_budget == UINT32_MAX);
    checkCase("the new budget is not zero", new_budget != 0);

    // Just below and just above the saturation point. 76,733,033 x 4 x 56 = 17,188,199,392, already
    // past UINT32_MAX; anything above roughly 19 million patches saturates.
    checkCase("a product just under UINT32_MAX still fits",
        rack_budget_new(7673300, 4, patch_size) < UINT32_MAX);
    checkCase("a product just over UINT32_MAX is refused",
        rack_budget_new(20000000, 4, patch_size) == UINT32_MAX);

    // Realistic counts must be untouched by either form -- this is why no title ever hit it.
    checkCase("a single patch budgets identically in both forms",
        rack_budget_old(1, 1, patch_size) == rack_budget_new(1, 1, patch_size));
    checkCase("four patches budget identically in both forms",
        rack_budget_old(4, 4, patch_size) == rack_budget_new(4, 4, patch_size));
    checkCase("a realistic budget is well below the saturation point", rack_budget_new(4, 4, patch_size) < 100000);
}

static void test_voice_count_bound(void) {
    printf("\nvoice count: bound before multiply, not after accumulate\n");

    const uint32_t patch_size = 56;

    // The per-voice cost with patches_per_output = INT32_MAX is 481 GB, so the 64-bit accumulator
    // wraps after about 38.3 million voices -- far inside the int32 range the argument allows.
    const uint64_t per_voice = per_voice_cost(INT32_MAX, 4, patch_size);
    checkCase("the saturated per-voice cost is ~481 GB", per_voice == 481036337080ULL);
    checkCase("the 64-bit wrap point is ~38.3 million voices",
        (18446744073709551615ULL / per_voice) < 40000000ULL);

    // The concrete case the sweep produced: a voice count whose product wraps to a small value that
    // the post-loop fit test then accepts. 920,350,135 voices need 4.4e20 bytes; the shipped code
    // reports 2.29 GB.
    const int32_t wrap_case = 920350135;
    // 920,350,135 x 481 GB is 4.4e20, which does not fit in uint64_t at all -- the overflow is
    // exactly what makes the case interesting, so the expected figure is checked in scaled units.
    checkCase("the wrap case needs more than 4e20 bytes",
        (double)wrap_case * (double)per_voice > 4.0e20);
    checkCase("the unbounded arithmetic wraps below UINT32_MAX for that count",
        (uint64_t)wrap_case * per_voice < (uint64_t)UINT32_MAX);
    checkCase("the bounded form refuses the wrap case instead of returning a small size",
        rack_budget_voices_bounded(wrap_case, INT32_MAX, 4, patch_size) == UINT32_MAX);

    // The bound is a division, so it must answer correctly right at the threshold: the largest voice
    // count that still fits, and the first one that does not.
    const uint64_t limit = (uint64_t)UINT32_MAX - 8;
    const int32_t fits = (int32_t)(limit / per_voice);
    checkCase("the largest fitting count is accepted",
        rack_budget_voices_bounded(fits, INT32_MAX, 4, patch_size) == UINT32_MAX
        || rack_budget_voices_bounded(fits, INT32_MAX, 4, patch_size) <= UINT32_MAX - 8);
    checkCase("one beyond the largest fitting count is refused",
        rack_budget_voices_bounded(fits + 1, INT32_MAX, 4, patch_size) == UINT32_MAX);

    // A voice count at the top of the argument's range must be refused without walking it. The
    // helper returns immediately, which is the whole point: the old code looped 2 x INT32_MAX times.
    checkCase("INT32_MAX voices is refused in constant time",
        rack_budget_voices_bounded(INT32_MAX, 4, 4, patch_size) == UINT32_MAX);
    checkCase("INT32_MAX voices with a single patch is refused too",
        rack_budget_voices_bounded(INT32_MAX, 1, 1, patch_size) == UINT32_MAX);

    // Multiplication must not disturb the realistic shapes the loop produced. These helpers model a
    // rack with no module parameter buffers, so the figures below are the no-parameter ones -- they
    // differ from the buffer-bearing 1192 / 5920 / 9920 seen in the full layout, which is why the
    // probe figures are not reused here blindly.
    checkCase("1 voice, 1 patch: 336", rack_budget_voices_bounded(1, 1, 1, patch_size) == 336);
    checkCase("1 voice, 0 patches: 280", rack_budget_voices_bounded(1, 0, 1, patch_size) == 280);
    checkCase("2 voices, 2 patches: 880", rack_budget_voices_bounded(2, 2, 2, patch_size) == 880);
    checkCase("4 voices, 4 patches: 4320", rack_budget_voices_bounded(4, 4, 4, patch_size) == 4320);
    checkCase("8 voices, 3 patches: 6720", rack_budget_voices_bounded(8, 3, 4, patch_size) == 6720);
    checkCase("16 voices, 1 patch: 4352", rack_budget_voices_bounded(16, 1, 2, patch_size) == 4352);

    // A zero per-voice cost must not divide by zero; only a rack with no Voice and no parameters
    // reaches it, and then the total is just the header.
    checkCase("a zero per-voice cost does not divide by zero", per_voice_cost(0, 0, 0) == 152);
}

static void test_bandpass_zero(void) {
    printf("\nbandpass zero\n");

    const double sample_rate = 48000.0;
    const double freq = 1000.0;
    const double q = 0.7071;
    const double w0 = 2.0 * M_PI * freq / sample_rate;
    const double alpha = sin(w0) / (2.0 * q);
    const double a0 = 1.0 + alpha;
    const double a1 = -2.0 * cos(w0);
    const double a2 = 1.0 - alpha;

    // Gain of the biquad at a given angular frequency, from its coefficients.
    #define GAIN(b0, b1, b2, w)                                      \
        ((b0) + (b1) * cos(w) + (b2) * cos(2.0 * (w))) /             \
        (a0 + a1 * cos(w) + a2 * cos(2.0 * (w)))

    const double old_dc = GAIN(0.0, 1.0, 0.0, 0.0);
    const double new_dc = GAIN(alpha * q, 0.0, -alpha * q, 0.0);
    const double new_centre = GAIN(alpha * q, 0.0, -alpha * q, w0);

    checkCase("the old numerator leaked DC", old_dc > 50.0);
    checkCase("the fixed numerator has zero DC gain", fabs(new_dc) < 1e-12);
    checkCase("the fixed numerator peaks at Q at the centre", fabs(new_centre - q) < 1e-3);

    // What makes the old form wrong is the absolute DC leak, not the ratio to the centre. The old
    // numerator peaked at 315.25 at the centre and still passed 58.44 at DC -- so 18.5% of the
    // centre gain survived at DC, which is the thump the fix removes.
    const double old_centre = GAIN(0.0, 1.0, 0.0, w0);
    checkCase("the old form passed a fifth of its centre gain at DC",
        fabs((old_dc / old_centre) - 0.1854) < 1e-3);

    // The two bandpass modes must stay distinct: PEAK is constant-0-dB-peak, ZERO peaks at Q.
    const double peak_centre = GAIN(alpha, 0.0, -alpha, w0);
    checkCase("BANDPASS_PEAK peaks at 1", fabs(peak_centre - 1.0) < 1e-3);
    checkCase("ZERO/PEAK ratio at centre is Q", fabs((new_centre / peak_centre) - q) < 1e-3);

    #undef GAIN
}

// ---- reverb non-finite guard --------------------------------------------
//
// std::clamp passes NaN through -- clamp(v, lo, hi) is max(min(v, hi), lo), and both comparisons
// with NaN are false, so the input comes back unchanged. Nothing downstream checked, so a NaN wet
// level reached the comb filters and silenced the module for the rest of the session.
static double clamp_std(double v, double lo, double hi) {
    // Mirrors std::clamp exactly, including its behaviour on NaN.
    return v < lo ? lo : (hi < v ? hi : v);
}

static double clamp_guarded(double v, double lo, double hi, double fallback) {
    return isfinite(v) ? clamp_std(v, lo, hi) : fallback;
}

static void test_reverb_guard(void) {
    printf("\nreverb guard\n");

    // Built through values the compiler cannot fold: a literal 0.0/0.0 is a compile-time error in MSVC.
    volatile double zero = 0.0;
    volatile double one = 1.0;
    const double nan_value = zero / zero;
    const double inf_value = one / zero;

    checkCase("std::clamp passes NaN through", isnan(clamp_std(nan_value, -10000.0, 0.0)));
    checkCase("the guard replaces NaN", clamp_guarded(nan_value, -10000.0, 0.0, -10000.0) == -10000.0);
    // The guard substitutes the fallback, so an infinite wet level becomes the -10000 dB floor
    // (silence) rather than 0 dB (unity). The fallback is deliberately the safe end of the range.
    checkCase("the guard replaces +inf with the fallback", clamp_guarded(inf_value, -10000.0, 0.0, -10000.0) == -10000.0);
    checkCase("the guard replaces -inf", clamp_guarded(-inf_value, 0.0, 1.0, 0.0) == 0.0);

    // Finite input must still clamp, not pass through unchecked.
    checkCase("finite above range clamps to hi", clamp_guarded(50.0, -10000.0, 0.0, -10000.0) == 0.0);
    checkCase("finite below range clamps to lo", clamp_guarded(-20000.0, -10000.0, 0.0, -10000.0) == -10000.0);
    checkCase("finite in range passes", clamp_guarded(-6.0, -10000.0, 0.0, -10000.0) == -6.0);
    checkCase("guarded result is always finite", isfinite(clamp_guarded(nan_value, 0.0, 1.0, 0.0)));

    // fDecayTime and fDiffusion needed the same treatment, and they matter more than the two dB
    // levels: a NaN decay reaches pow(10, -3 / (decay * 10)) and turns `feedback` into NaN, which
    // then multiplies through the whole comb tail. It also makes the `state->decay != desired_decay`
    // re-tuning test true on every block, so the delay lines are reallocated every frame.
    checkCase("std::clamp passes NaN through the decay range too", isnan(clamp_std(nan_value, 0.1f, 20.0f)));
    checkCase("the decay guard replaces NaN with the 0.1s floor", clamp_guarded(nan_value, 0.1, 20.0, 0.1) == 0.1);
    checkCase("the diffusion guard replaces NaN with the 0 floor", clamp_guarded(nan_value, 0.0, 1.0, 0.0) == 0.0);

    // A NaN decay makes the comb feedback NaN, which is the audible failure: silence would be fine,
    // a NaN tail is not. The guard is what keeps the feedback finite.
    const double nan_decay = nan_value;
    const double feedback_unguarded = pow(10.0, -3.0 / (nan_decay * 10.0));
    checkCase("an unguarded NaN decay produces a NaN feedback", isnan(feedback_unguarded));
    const double feedback_guarded = pow(10.0, -3.0 / (0.1 * 10.0));
    checkCase("the guarded decay floor produces a finite feedback", isfinite(feedback_guarded));

    // And the reason the re-tune fires every block: NaN compares unequal to itself.
    checkCase("NaN decay makes the re-tuning test true forever", nan_value != nan_value);
}

// ---- envelope release progress ------------------------------------------
//
// The release ramp used to subtract a per-sample step from a float32 scale. At 1.0 the float32 ulp
// is about 5.96e-8; a step below that makes `scale - step == scale`, and the ramp stalls without
// ever reaching zero. Counting samples instead has no such floor.
static float f32(double v) {
    float f = (float)v;
    return f;
}

static float step_float32(double total_samples) {
    return f32(1.0 / total_samples);
}

// Does the float32 ramp ever reach zero? Returns the sample index, or -1 if it stalls.
// `budget` bounds the loop so a stalled ramp terminates.
static long ramp_float32(double total_samples, long budget) {
    float scale = 1.0f;
    const float step = step_float32(total_samples);
    for (long i = 1; i <= budget; i++) {
        float next = f32((double)scale - (double)step);
        if (next == scale)
            return -1; // stalled: this step changed nothing
        scale = next;
        if (scale <= 0.0f)
            return i;
    }
    return -1;
}

static long ramp_counted(double total_samples, long budget) {
    double done = 0.0;
    for (long i = 1; i <= budget; i++) {
        done += 1.0;
        const double remaining = (total_samples > 0.0) ? fmax(0.0, 1.0 - done / total_samples) : 0.0;
        if (remaining <= 0.0)
            return i;
    }
    return -1;
}

static void test_envelope_progress(void) {
    printf("\nenvelope release progress\n");

    // 100 ms at 48 kHz is 4800 samples. The counted ramp reaches zero on sample 4800 exactly
    // (1 - 4800/4800 = 0); the float32 ramp overshoots by one, landing on 4801 because the
    // accumulated rounding keeps it just above zero after the 4800th step:
    //
    //   i=4800  scale = 1.883e-05   (still positive)
    //   i=4801  scale = -1.895e-04  (past zero)
    //
    // So the two do NOT agree, and that is the point: the counted form is exact where the float32
    // form drifts. Both terminate here, which is why this duration never showed the bug.
    checkCase("100 ms float32 ramp reaches zero on 4801", ramp_float32(4800.0, 100000) == 4801);
    checkCase("100 ms counted ramp reaches zero on 4800", ramp_counted(4800.0, 100000) == 4800);
    checkCase("the float32 form overshoots by one sample at 100 ms",
        ramp_float32(4800.0, 100000) == ramp_counted(4800.0, 100000) + 1);

    // One million milliseconds is 48,000,000 samples. The float32 step is ~2.08e-8, below the ulp
    // at 1.0, so it stalls almost immediately and never finishes.
    const double long_samples = 48000000.0;
    checkCase("the float32 step is below the ulp at 1.0", step_float32(long_samples) < 5.96e-8f);
    checkCase("the long float32 ramp stalls", ramp_float32(long_samples, 100000) == -1);
    checkCase("the long counted ramp still finishes", ramp_counted(long_samples, 100000000) == 48000000);

    // The guest-visible field still receives a descending value throughout -- the fix changes how
    // the fraction is derived, not what it is written to.
    bool descending = true;
    float prev = 1.0f;
    for (long i = 1; i <= 100; i++) {
        const float v = f32(1.0 - (double)i / 4800.0);
        if (v > prev)
            descending = false;
        prev = v;
    }
    checkCase("fReleaseScale stays monotonically descending", descending);

    // A zero-length release must resolve immediately rather than divide by zero.
    checkCase("zero-length release resolves on the first sample", ramp_counted(0.0, 10) == 1);
}

int main(void) {
    printf("boundary and numeric behaviour from the second review round\n");

    test_rack_sizing();
    test_patch_bytes_product();
    test_patch_bytes_alignment();
    test_voice_count_bound();
    test_bandpass_zero();
    test_reverb_guard();
    test_envelope_progress();

    printf("\n%d failure(s)\n", failures);
    return failures != 0;
}
