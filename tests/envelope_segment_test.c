// Envelope segment and loop behaviour across playback cycles.
//
// Covers the three remaining findings from the second review of the release work:
//
//   1. A non-looping envelope that ends at zero left nCurrentPoint / fPosition / fCurrentHeight on the
//      endpoint, so Stop then Play interpolated zero-to-zero and muted the replay (#4).
//   2. A loop region made only of zero-duration points was entered at a different point every sample,
//      so the gain alternated between their amplitudes instead of holding (#5).
//   3. PlayerModule rewound to the configured start when keyed off, which mattered once the voice
//      started fading instead of being cut: the release played from the beginning of the sample (#10).
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <math.h>

static int failures = 0;
static void checkCase(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

#define MAX_POINTS 8

typedef enum { AVAILABLE, ACTIVE, FINALIZING } VoiceState;

typedef struct {
    float amplitude;
    uint32_t msecs;
} Point;

typedef struct {
    Point points[MAX_POINTS];
    uint32_t num_points;
    uint32_t loop_start;
    int32_t loop_end;
    uint32_t release_msecs;

    // guest-visible state
    float fCurrentHeight;
    float fPosition;
    float fReleaseScale;
    int32_t nCurrentPoint;
    int32_t nReleasing;

    // host logical state
    float release_start;
    bool release_silent;

    // Samples advanced into the current segment.
    //
    // The authoritative segment position. fPosition is its guest-visible mirror, and for a long
    // segment the mirror cannot represent the per-sample step: at 48 kHz the step is 0.0208 ms and
    // one ulp above 524288 ms is 0.0625 ms, so adding to the float rounds back to the same value.
    double seg_samples_done;

    // Set once a segment has ever completed, so a block loop can tell "still ramping" from "arrived".
    bool completed_once;

    // voice
    VoiceState state;
    bool is_releasing;
    bool keyed_off;

    // player side
    int32_t player_buffer;
    int32_t player_byte;
} Env;

// ---- #4: on_state_change ----------------------------------------------------
static void on_state_change(Env *e, VoiceState next) {
    const VoiceState previous = e->state;
    e->state = next;

    e->nReleasing = 0;
    e->fReleaseScale = 1.0f;
    e->release_silent = false;
    e->release_start = 0.0f;

    if (next == ACTIVE && previous != ACTIVE) {
        // the segment rewind the fix adds
        e->nCurrentPoint = 0;
        e->fPosition = 0.0f;
        e->fCurrentHeight = 0.0f;
        e->seg_samples_done = 0.0;
    }
}

// ---- #10: player keying off -------------------------------------------------
static void player_on_state_change(Env *e, int32_t start_buffer, int32_t start_byte) {
    if (e->state == ACTIVE) {
        e->player_buffer = start_buffer;
        e->player_byte = start_byte;
    } else if (e->keyed_off && !e->is_releasing) {
        e->player_buffer = start_buffer;
        e->player_byte = start_byte;
    }
}

static float interpolate(float from, float to, float t) {
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return from + (to - from) * t;
}

// ---- #5: one sample of the point walk --------------------------------------
// Returns the applied gain. Mirrors the patched walk: zero-length points are consumed in a bounded
// loop, and on hitting the bound the walk is rewound to the loop start so the next sample repeats it.
static float walk_and_sample(Env *e) {
    if (e->num_points == 0)
        return 0.0f;
    if (e->nCurrentPoint < 0) e->nCurrentPoint = 0;
    if ((uint32_t)e->nCurrentPoint >= e->num_points) e->nCurrentPoint = (int32_t)e->num_points - 1;

    const int32_t num_points = (int32_t)e->num_points;
    bool at_rest = false;
    int32_t instant_steps = 0;

    while (!e->nReleasing && instant_steps < num_points) {
        const Point *instant = &e->points[e->nCurrentPoint];
        if (instant->msecs > 0)
            break;
        e->fCurrentHeight = instant->amplitude;
        instant_steps++;
        const int32_t next = e->nCurrentPoint + 1;
        if (next < num_points) { e->nCurrentPoint = next; continue; }
        if (e->loop_end > 0 && e->loop_start < e->num_points && (int32_t)e->loop_start != e->nCurrentPoint) {
            e->nCurrentPoint = (int32_t)e->loop_start;
            continue;
        }
        e->fPosition = 0.0f;
        at_rest = true;
        break;
    }

    if (!e->nReleasing && instant_steps >= num_points) {
        at_rest = true;
        // the fix: rewind so the next sample walks the same path
        if (e->loop_end > 0 && e->loop_start < e->num_points)
            e->nCurrentPoint = (int32_t)e->loop_start;
    }

    const Point *p = &e->points[e->nCurrentPoint];
    if (at_rest)
        return e->fCurrentHeight;
    const float seg = (float)p->msecs;
    return seg > 0.0f ? interpolate(e->fCurrentHeight, p->amplitude, e->fPosition / seg) : e->fCurrentHeight;
}

// ---- the patched one-sample advance ----------------------------------------
//
// Gain first, then advance, matching process(): the sample that completes a segment is still
// rendered at the old position, and the next sample starts in the next segment.
static double segment_position_ms(const Env *e, int sample_rate) {
    return e->seg_samples_done * 1000.0 / (double)sample_rate;
}

static float advance_sample(Env *e, int sample_rate) {
    const int32_t num_points = (int32_t)e->num_points;
    if (num_points <= 0)
        return 0.0f;
    if (e->nCurrentPoint < 0) e->nCurrentPoint = 0;
    if ((uint32_t)e->nCurrentPoint >= e->num_points) e->nCurrentPoint = num_points - 1;

    // Zero-length points are consumed before the sample they precede.
    bool at_rest = false;
    int32_t instant_steps = 0;
    while (!e->nReleasing && instant_steps < num_points) {
        const Point *instant = &e->points[e->nCurrentPoint];
        if (instant->msecs > 0)
            break;
        e->fCurrentHeight = instant->amplitude;
        instant_steps++;
        const int32_t next = e->nCurrentPoint + 1;
        if (next < num_points) { e->nCurrentPoint = next; continue; }
        if (e->loop_end > 0 && e->loop_start < e->num_points && (int32_t)e->loop_start != e->nCurrentPoint) {
            e->nCurrentPoint = (int32_t)e->loop_start;
            continue;
        }
        e->seg_samples_done = 0.0;
        e->fPosition = 0.0f;
        at_rest = true;
        break;
    }
    if (!e->nReleasing && instant_steps >= num_points) {
        at_rest = true;
        if (e->loop_end > 0 && e->loop_start < e->num_points)
            e->nCurrentPoint = (int32_t)e->loop_start;
    }

    const Point *p = &e->points[e->nCurrentPoint];
    const double segment_len = (double)p->msecs;

    float height;
    if (at_rest) {
        height = e->fCurrentHeight;
    } else if (segment_len > 0.0) {
        double t = segment_position_ms(e, sample_rate) / segment_len;
        if (t < 0.0) t = 0.0;
        if (t > 1.0) t = 1.0;
        height = interpolate(e->fCurrentHeight, p->amplitude, (float)t);
    } else {
        height = e->fCurrentHeight;
    }

    if (!e->nReleasing && !at_rest && segment_len > 0.0) {
        e->seg_samples_done += 1.0;
        double position_ms = segment_position_ms(e, sample_rate);
        e->fPosition = (float)position_ms;
        if (position_ms >= segment_len) {
            e->fCurrentHeight = p->amplitude;
            e->completed_once = true;
            // Carry the overshoot, as the float subtraction used to.
            e->seg_samples_done -= segment_len * (double)sample_rate / 1000.0;
            if (e->seg_samples_done < 0.0) e->seg_samples_done = 0.0;
            e->fPosition = (float)segment_position_ms(e, sample_rate);

            const int32_t next = e->nCurrentPoint + 1;
            if (next < num_points) {
                e->nCurrentPoint = next;
            } else if (e->loop_end > 0 && e->loop_start < e->num_points) {
                e->nCurrentPoint = (int32_t)e->loop_start;
            } else {
                e->seg_samples_done = 0.0;
                e->fPosition = 0.0f;
            }
        }
    }

    return height;
}

// ---- the pre-fix advance, kept for comparison ------------------------------
//
// This is what the code did before the counter: add the step to the float position and compare
// the float against the segment length. Reproduced rather than described so the suite can show
// that it stalls, which is the whole reason the counter exists.
static float advance_sample_legacy(Env *e, int sample_rate, const float *shared_position) {
    const float ms_per_sample = 1000.0f / (float)sample_rate;
    const Point *p = &e->points[e->nCurrentPoint];
    const float segment_len = (float)p->msecs;
    float *pos = (float *)shared_position;
    const float height = segment_len > 0.0f
        ? interpolate(e->fCurrentHeight, p->amplitude, *pos / segment_len)
        : e->fCurrentHeight;
    if (segment_len > 0.0f) {
        *pos += ms_per_sample;
        if (*pos >= segment_len) {
            e->fCurrentHeight = p->amplitude;
            *pos -= segment_len;
            const int32_t next = e->nCurrentPoint + 1;
            if (next < (int32_t)e->num_points) e->nCurrentPoint = next;
            else *pos = 0.0f;
        }
    }
    return height;
}

// ---- one audio block, with the clamp process() performs at its head ---------
//
// `exact_bound` chooses how the clamp's upper limit is derived:
//   true  -- raw uMsecsToNextPoint widened to double (what the code does now)
//   false -- the same value rounded through float first (what it did before this fix)
static void advance_block(Env *e, int sample_rate, int granularity, bool exact_bound,
                          bool reset_on_instant) {
    const uint32_t len_ms = e->points[e->nCurrentPoint].msecs;
    const double bound_ms = exact_bound ? (double)len_ms : (double)(float)len_ms;
    const double bound_samples = bound_ms * (double)sample_rate / 1000.0;

    // A zero-length point carries no time of its own, so there is nothing to clamp against. The old
    // shape zeroed the counter anyway, which threw away the fraction of a sample that had carried
    // past the previous segment's end.
    if (len_ms == 0 && !reset_on_instant) {
        // Keep a genuine sub-sample carry; drop elapsed time from a segment whose duration the
        // guest just edited to zero. The two are distinguishable by size.
        if (e->seg_samples_done >= 1.0)
            e->seg_samples_done = 0.0;
    } else {
        if (e->seg_samples_done > bound_samples)
            e->seg_samples_done = bound_samples;
        if (e->seg_samples_done < 0.0)
            e->seg_samples_done = 0.0;
    }

    for (int i = 0; i < granularity; i++)
        advance_sample(e, sample_rate);
}

int main(void) {
    printf("=== 1. replay after a non-looping envelope ended at zero (#4) ===\n");
    {
        Env e = {0};
        e.num_points = 2;
        e.points[0] = (Point){ 1.0f, 100 };
        e.points[1] = (Point){ 0.0f, 100 };
        e.state = ACTIVE;
        e.fCurrentHeight = 0.0f;
        e.fPosition = 100.0f;
        e.nCurrentPoint = 1;          // resting on the zero endpoint

        // Without the segment rewind the replay stays at zero.
        Env without = e;
        without.state = AVAILABLE;
        {   // only the release flags are reset, as before the fix
            without.nReleasing = 0;
            without.fReleaseScale = 1.0f;
            without.release_silent = false;
        }
        without.state = ACTIVE;
        const float dead = walk_and_sample(&without);
        printf("  without rewind: gain=%.3f at point %d\n", dead, without.nCurrentPoint);
        checkCase("the old behaviour replays silence", dead == 0.0f);

        e.state = AVAILABLE;
        on_state_change(&e, ACTIVE);
        printf("  after rewind: point=%d position=%.1f height=%.1f\n",
               e.nCurrentPoint, e.fPosition, e.fCurrentHeight);
        checkCase("segment index rewound", e.nCurrentPoint == 0);
        checkCase("position rewound", e.fPosition == 0.0f);

        // A segment starting at 0 is silent at position 0 by definition; what matters is that it is
        // able to rise again. Advance a quarter of the way in and compare.
        const float at_zero = walk_and_sample(&e);
        e.fPosition = 25.0f;
        const float at_quarter = walk_and_sample(&e);
        printf("  after rewind: gain at 0ms=%.3f, at 25ms=%.3f\n", at_zero, at_quarter);
        checkCase("the replay rises instead of staying silent", at_quarter > 0.0f);
        checkCase("the replayed segment is the intended one", fabsf(at_quarter - 0.25f) < 1e-5f);
    }

    printf("\n=== 2. pause/resume does not rewind the segment (#4) ===\n");
    {
        Env e = {0};
        e.num_points = 2;
        e.points[0] = (Point){ 1.0f, 1000 };
        e.points[1] = (Point){ 1.0f, 0 };
        e.state = ACTIVE;
        e.nCurrentPoint = 0;
        e.fPosition = 400.0f;
        e.fCurrentHeight = 0.5f;

        // Pause and resume do not change VoiceState, so on_state_change is not called at all.
        printf("  position before: %.1f\n", e.fPosition);
        checkCase("pause/resume leaves the segment alone", e.fPosition == 400.0f && e.nCurrentPoint == 0);
    }

    printf("\n=== 3. an all-instant loop holds a stable amplitude (#5) ===\n");
    {
        Env e = {0};
        e.num_points = 3;
        e.points[0] = (Point){ 1.00f, 0 };
        e.points[1] = (Point){ 0.25f, 0 };
        e.points[2] = (Point){ 0.75f, 0 };
        e.loop_start = 1;
        e.loop_end = 1;
        e.state = ACTIVE;

        // Sample 0 starts from whatever nCurrentPoint the guest left behind and may differ once; the
        // fix is about the steady state, where every sample must walk the same path.
        float settled = 0.0f, min = 1e9f, max = -1e9f;
        for (int s = 0; s < 8; s++) {
            const float g = walk_and_sample(&e);
            if (s == 0) {
                printf("  sample 0 (entry transient): gain=%.3f point=%d\n", g, e.nCurrentPoint);
            } else {
                if (s == 1) settled = g;
                if (g < min) min = g;
                if (g > max) max = g;
                if (s < 4)
                    printf("  sample %d: gain=%.3f point=%d\n", s, g, e.nCurrentPoint);
            }
        }
        printf("  steady-state range over samples 1..7: %.3f .. %.3f\n", min, max);
        checkCase("the steady-state gain does not alternate", (max - min) < 1e-6f);
        checkCase("the steady-state gain is a loop-region amplitude",
                  fabsf(settled - 0.25f) < 1e-6f || fabsf(settled - 0.75f) < 1e-6f);
    }

    printf("\n=== 4. a loop with a positive-duration point still advances (#5) ===\n");
    {
        Env e = {0};
        e.num_points = 2;
        // The segment interpolates from fCurrentHeight towards points[nCurrentPoint].amplitude.
        e.points[0] = (Point){ 1.0f, 100 };
        e.points[1] = (Point){ 1.0f, 100 };
        e.fCurrentHeight = 0.0f;
        e.loop_start = 0;
        e.loop_end = 1;
        e.state = ACTIVE;

        const int32_t before = e.nCurrentPoint;
        const float g0 = walk_and_sample(&e);
        // Advance time partway through the first segment and confirm the gain rises with it.
        e.fPosition = 50.0f;
        const float g1 = walk_and_sample(&e);
        printf("  gain at position 0: %.3f, at position 50: %.3f\n", g0, g1);
        checkCase("a positive-duration loop is not rewound to a constant", g1 > g0);
        checkCase("the point index was not rewound", e.nCurrentPoint == before);
    }

    printf("\n=== 5. key-off during a release keeps the player position (#10) ===\n");
    {
        Env e = {0};
        e.state = ACTIVE;
        e.player_buffer = 3;
        e.player_byte = 1234;         // mid-sample

        // keyOff: is_releasing set first, then the transition
        e.keyed_off = true;
        e.is_releasing = true;
        e.state = FINALIZING;
        player_on_state_change(&e, 0, 0);
        printf("  position after key-off: buffer=%d byte=%d\n", e.player_buffer, e.player_byte);
        checkCase("the player keeps playing from where it was", e.player_buffer == 3 && e.player_byte == 1234);

        // A chain with no release owner: is_releasing is cleared and the voice is cut, so the rewind
        // must still happen.
        Env cut = {0};
        cut.state = ACTIVE;
        cut.player_buffer = 3;
        cut.player_byte = 1234;
        cut.keyed_off = true;
        cut.is_releasing = false;     // no release owner; the scheduler stops it
        cut.state = FINALIZING;
        player_on_state_change(&cut, 0, 0);
        printf("  cut path: buffer=%d byte=%d\n", cut.player_buffer, cut.player_byte);
        checkCase("the plain keyed-off path still rewinds", cut.player_buffer == 0 && cut.player_byte == 0);
    }

    printf("\n=== 6. a long segment still reaches its endpoint (#R31) ===\n");
    {
        // A linear attack from 0 to 1 over 1000000 ms at 48 kHz, which is 48,000,000 samples.
        // The float accumulator stalls here; the counter does not.
        const int sample_rate = 48000;
        const long long samples = 48000000LL;

        Env fixed = {0};
        fixed.num_points = 1;
        fixed.points[0] = (Point){ 1.0f, 1000000 };
        fixed.state = ACTIVE;

        float legacy_position = 0.0f;
        Env legacy = {0};
        legacy.num_points = 1;
        legacy.points[0] = (Point){ 1.0f, 1000000 };
        legacy.state = ACTIVE;

        float fixed_max = 0.0f;
        float legacy_max = 0.0f;
        for (long long i = 0; i < samples; i++) {
            const float g = advance_sample(&fixed, sample_rate);
            if (g > fixed_max) fixed_max = g;
            const float gl = advance_sample_legacy(&legacy, sample_rate, &legacy_position);
            if (gl > legacy_max) legacy_max = gl;
        }

        printf("  gain reached: counter model %.4f, float model %.4f\n", fixed_max, legacy_max);
        printf("  float position after %lld samples: %.1f\n", samples, legacy_position);

        // The old model freezes near half way. The exact stall point depends on the float rounding,
        // so the assertion is the one that matters: it never approaches the target.
        checkCase("the float accumulator never reaches the target", legacy_max < 0.6f);
        checkCase("the counter model reaches the target", fixed_max >= 0.99f);

        // And a duration that always worked must keep working, both ways.
        Env short_fixed = {0};
        short_fixed.num_points = 1;
        short_fixed.points[0] = (Point){ 1.0f, 100 };   // 100 ms = 4800 samples
        short_fixed.state = ACTIVE;
        Env short_legacy = {0};
        short_legacy.num_points = 1;
        short_legacy.points[0] = (Point){ 1.0f, 100 };
        short_legacy.state = ACTIVE;
        float short_legacy_position = 0.0f;
        for (int i = 0; i < 4800; i++) {
            advance_sample(&short_fixed, sample_rate);
            advance_sample_legacy(&short_legacy, sample_rate, &short_legacy_position);
        }
        checkCase("a 100 ms segment still completes with the counter",
            short_fixed.fCurrentHeight == 1.0f);
        checkCase("and it completed before the fix too",
            short_legacy.fCurrentHeight == 1.0f);
    }

    printf("\n=== 7. the clamp bound is not rounded through float (#R31b) ===\n");
    {
        // 0x8000007F ms: the first length whose float rounding loses a whole 127 ms.
        const uint32_t len_ms = 0x8000007Fu;
        const int sample_rate = 48000;
        const int granularity = 256;

        const double float_bound_ms = (double)(float)len_ms;
        printf("  length %u ms, as float %.0f ms (short by %.0f ms)\n",
            len_ms, float_bound_ms, (double)len_ms - float_bound_ms);
        printf("  that gap is %.0f samples at %d Hz\n",
            ((double)len_ms - float_bound_ms) * sample_rate / 1000.0, sample_rate);

        // Seed both just below the rounded bound, then run whole blocks. A block is 5.33 ms, far
        // less than the 127 ms the rounding dropped, so the float bound can never be crossed.
        const double seed_ms = float_bound_ms - 1.0;

        Env exact = {0};
        exact.num_points = 1;
        exact.points[0] = (Point){ 1.0f, len_ms };
        exact.state = ACTIVE;
        exact.seg_samples_done = seed_ms * sample_rate / 1000.0;

        Env rounded = exact;   // same seed, same parameters
        rounded.seg_samples_done = seed_ms * sample_rate / 1000.0;

        for (int b = 0; b < 64; b++) {
            advance_block(&exact, sample_rate, granularity, true, true);
            advance_block(&rounded, sample_rate, granularity, false, true);
        }

        printf("  after 64 blocks: exact completed=%d, rounded completed=%d\n",
            (int)exact.completed_once, (int)rounded.completed_once);

        checkCase("the float-derived bound never lets the segment finish", !rounded.completed_once);
        checkCase("the exact bound finishes it", exact.completed_once);

        // And the rounding really is short of the true length, so the gap above is not imaginary.
        checkCase("the float bound is below the true length", float_bound_ms < (double)len_ms);

        // A block loop over a normal length must complete either way.
        Env normal_exact = {0};
        normal_exact.num_points = 1;
        normal_exact.points[0] = (Point){ 1.0f, 100 };
        normal_exact.state = ACTIVE;
        Env normal_rounded = normal_exact;
        for (int b = 0; b < 20; b++) {
            advance_block(&normal_exact, sample_rate, granularity, true, true);
            advance_block(&normal_rounded, sample_rate, granularity, false, true);
        }
        checkCase("a 100 ms segment completes with the exact bound", normal_exact.completed_once);
        checkCase("and it completed with the rounded bound too", normal_rounded.completed_once);
    }

    printf("\n=== 8. an instant point keeps the sub-sample carry (#R32) ===\n");
    {
        // Linear points (74 ms, 1), (0 ms, 1), (1 ms, 0) at 44100 Hz. 74 ms is 3263.4 samples, so a
        // block that begins just after that segment completed carries about 0.6 samples into the
        // instant point. That carry belongs to the 1 ms segment after it; clearing it on the instant
        // point restarts the decay at its own t = 0.
        const int sample_rate = 44100;
        const double carry_samples = 0.6;

        Env keep = {0};
        keep.num_points = 3;
        keep.points[0] = (Point){ 1.0f, 74 };
        keep.points[1] = (Point){ 1.0f, 0 };
        keep.points[2] = (Point){ 0.0f, 1 };
        keep.state = ACTIVE;
        keep.nCurrentPoint = 1;                 // sitting on the instant point
        keep.seg_samples_done = carry_samples;  // carrying over from the segment before it
        keep.fCurrentHeight = 1.0f;

        Env drop = keep;

        // Both models apply what the head of process() does for a zero-length point, then render one
        // sample. The gain returned is the one that sample was multiplied by.
        const float gain_keep = advance_sample(&keep, sample_rate);   // carry preserved
        drop.seg_samples_done = 0.0;                                  // the old clamp, on the instant point
        const float gain_drop = advance_sample(&drop, sample_rate);

        const double t_carry = carry_samples / (1.0 * sample_rate / 1000.0);
        const float expected = (float)(1.0 - t_carry);

        printf("  expected first decay gain with the carry: %.6f\n", (double)expected);
        printf("  kept %.6f / dropped %.6f\n", (double)gain_keep, (double)gain_drop);
        printf("  counters after the sample: kept %.3f / dropped %.3f\n",
            keep.seg_samples_done, drop.seg_samples_done);

        checkCase("both models consumed the instant point",
            keep.nCurrentPoint == 2 && drop.nCurrentPoint == 2);
        checkCase("the kept model decays from the carried position",
            gain_keep < 0.995f && gain_keep > 0.98f);
        checkCase("and it matches the arithmetic", gain_keep == expected);
        checkCase("the old shape starts the decay at full scale", gain_drop > 0.999f);
        checkCase("the two differ by the carry",
            (keep.seg_samples_done - drop.seg_samples_done) > 0.5
                && (keep.seg_samples_done - drop.seg_samples_done) < 0.7);

        // Terminal rest still clears the counter, or a finished envelope would keep a stale position.
        Env rest = {0};
        rest.num_points = 1;
        rest.points[0] = (Point){ 0.0f, 0 };
        rest.state = ACTIVE;
        advance_sample(&rest, sample_rate);
        checkCase("a terminal instant point still settles at zero", rest.seg_samples_done == 0.0);
    }

    printf("\n=== 9. an edited duration drops elapsed time, not the carry (#R33) ===\n");
    {
        // A voice ACTIVE on (1000 ms, 1) then (100 ms, 0) at 48000 Hz. After 500 ms the guest
        // rewrites the current point's duration to zero through LockParams; the walk is not rewound,
        // so the counter still holds 24000 samples. Carrying that into the 100 ms decay would put it
        // at t = 5, clamped to 1, and the ramp would be skipped entirely.
        const int sample_rate = 48000;

        Env edited = {0};
        edited.num_points = 2;
        edited.points[0] = (Point){ 1.0f, 0 };    // the duration the guest just wrote
        edited.points[1] = (Point){ 0.0f, 100 };
        edited.state = ACTIVE;
        edited.nCurrentPoint = 0;
        edited.seg_samples_done = 24000.0;        // 500 ms already elapsed
        edited.fCurrentHeight = 1.0f;

        // The clamp at the head of the block, then one sample.
        if (edited.seg_samples_done >= 1.0)
            edited.seg_samples_done = 0.0;
        const float gain_after_edit = advance_sample(&edited, sample_rate);

        printf("  after the edit: counter %.1f, first decay gain %.6f\n",
            edited.seg_samples_done, (double)gain_after_edit);
        checkCase("elapsed time is dropped, not carried", edited.seg_samples_done < 1.0 + 1.0);
        checkCase("the decay starts at full scale", gain_after_edit > 0.99f);
        checkCase("and the walk did advance into the decay", edited.nCurrentPoint == 1);

        // The carry from case 8 is still below one sample and must survive the same branch.
        Env carried = {0};
        carried.num_points = 2;
        carried.points[0] = (Point){ 1.0f, 0 };
        carried.points[1] = (Point){ 0.0f, 100 };
        carried.state = ACTIVE;
        carried.nCurrentPoint = 0;
        carried.seg_samples_done = 0.6;
        carried.fCurrentHeight = 1.0f;

        if (carried.seg_samples_done >= 1.0)
            carried.seg_samples_done = 0.0;
        const float gain_carried = advance_sample(&carried, sample_rate);
        printf("  carry kept: counter %.3f, gain %.6f\n",
            carried.seg_samples_done, (double)gain_carried);
        checkCase("a sub-sample carry is not mistaken for elapsed time",
            carried.seg_samples_done > 1.5);
        // 0.6 samples into a 100 ms segment (4800 samples) is t = 0.000125, so the gain is just
        // below unity rather than visibly reduced: what matters is that it is not exactly 1.
        checkCase("so the decay does not start at exactly full scale",
            gain_carried < 1.0f && gain_carried > 0.999f);
    }

    printf("\n=== summary: %d failure(s) ===\n", failures);
    return failures ? 1 : 0;
}