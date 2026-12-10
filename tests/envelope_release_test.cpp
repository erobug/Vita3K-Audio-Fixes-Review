// Envelope release behaviour.
//
// Added because R14 review pointed out that the release wiring had no test, and that two of its
// behaviours were wrong in ways only a test would have caught:
//
//   1. The ramp started from fCurrentHeight, which holds the segment's *start* value until the segment
//      completes. A KeyOff mid-Attack or mid-Decay therefore jumped the gain back to the segment start.
//   2. When the ramp reached zero mid-block the flag was cleared, and the remaining samples fell back
//      into the ordinary interpolation branch and became audible again.
//
// This is a model of the decision logic, like the other tests here -- it does not link ngs.cpp. What it
// fixes in place is the shape the real code now has: capture the interpolated gain at release entry,
// and keep the rest of the block silent once the ramp has finished.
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

// ---- the state the real module keeps -------------------------------------
typedef struct Envelope {
    // guest-visible block
    float fCurrentHeight;
    float fPosition;
    float fReleaseScale;
    int32_t nCurrentPoint;
    int32_t nReleasing;

    // host-side logical state (EnvelopeLogicalState)
    float release_start;
    bool release_silent;

    // Samples the ramp has already been advanced by, and the duration it is
    // being measured against. int64_t because uReleaseMsecs is a uint32_t: the
    // whole accepted range has to survive the trip, including values above
    // INT32_MAX, and -1 marks "nothing recorded yet".
    double release_samples_done;
    int64_t release_last_total_ms;
} Envelope;

typedef struct Point {
    float amplitude;
    uint32_t msecs;   // uMsecsToNextPoint
} Point;

static float interpolate(float from, float to, float t, int curved) {
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    if (curved) {
        const float eased = 0.5f - 0.5f * cosf(t * 3.14159265358979f);
        return from + (to - from) * eased;
    }
    return from + (to - from) * t;
}

// Begin a release, capturing the gain actually in use (fix for problem 3).
static void begin_release(Envelope *e, const Point *points) {
    e->nReleasing = 1;
    e->fReleaseScale = 1.0f;
    const Point *p = &points[e->nCurrentPoint];
    const float segment_len = (float)p->msecs;
    if (segment_len > 0.0f) {
        float t = e->fPosition / segment_len;
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        e->release_start = interpolate(e->fCurrentHeight, p->amplitude, t, 0);
    } else {
        e->release_start = e->fCurrentHeight;
    }
    e->release_silent = false;
    // A fresh ramp has nothing elapsed to carry over, and no denominator
    // recorded yet -- the first released sample stores whatever the guest has
    // written by then.
    e->release_samples_done = 0.0;
    e->release_last_total_ms = -1;
}

// One sample of processing. Returns the gain applied and whether the release finished on this sample.
static float process_sample(Envelope *e, const Point *points, uint32_t release_msecs, float ms_per_sample,
                            bool *done) {
    *done = false;

    float height;
    if (e->nReleasing) {
        if (release_msecs > 0) {
            // The duration is read fresh every sample, so it can change while
            // the ramp is part-way through it. Restating the elapsed *fraction*
            // in samples of the new duration keeps the gain where it was on the
            // changeover sample; restating elapsed samples would not.
            const int64_t total_ms = (int64_t)release_msecs;
            if (e->release_last_total_ms != total_ms) {
                const int64_t previous_ms = e->release_last_total_ms;
                if (previous_ms > 0 && total_ms > 0) {
                    const double previous_total = (double)previous_ms / ms_per_sample;
                    const double covered =
                        previous_total > 0.0 ? e->release_samples_done / previous_total : 1.0;
                    double clamped = covered < 0.0 ? 0.0 : (covered > 1.0 ? 1.0 : covered);
                    e->release_samples_done = clamped * ((double)total_ms / ms_per_sample);
                } else if (total_ms > 0) {
                    e->release_samples_done = 0.0;
                }
                e->release_last_total_ms = total_ms;
            }

            const double total_samples = (double)total_ms / ms_per_sample;
            e->release_samples_done += 1.0;
            const double remaining =
                total_samples > 0.0 ? fmax(0.0, 1.0 - e->release_samples_done / total_samples) : 0.0;
            e->fReleaseScale = (float)remaining;
            height = e->release_start * e->fReleaseScale;
            if (e->fReleaseScale <= 0.0f) {
                e->nReleasing = 0;
                e->release_silent = true;
                *done = true;
            }
        } else {
            e->fReleaseScale = 0.0f;
            height = 0.0f;
            e->nReleasing = 0;
            e->release_silent = true;
            *done = true;
        }
    } else if (e->release_silent) {
        height = 0.0f;
    } else {
        const Point *p = &points[e->nCurrentPoint];
        const float segment_len = (float)p->msecs;
        height = segment_len > 0.0f ? interpolate(e->fCurrentHeight, p->amplitude, e->fPosition / segment_len, 0)
                                    : e->fCurrentHeight;
    }
    return height;
}

int main(void) {
    const float kSampleRate = 48000.0f;
    const float ms_per_sample = 1000.0f / kSampleRate;

    printf("=== 1. uReleaseMsecs == 0 silences immediately ===\n");
    {
        Point points[2] = { { 1.0f, 1000 }, { 1.0f, 0 } };
        Envelope e = {0};
        e.fCurrentHeight = 1.0f;
        begin_release(&e, points);
        bool done = false;
        const float g = process_sample(&e, points, 0, ms_per_sample, &done);
        checkCase("first sample is silent", g == 0.0f);
        checkCase("release reports done at once", done);
        checkCase("stays silent afterwards", process_sample(&e, points, 0, ms_per_sample, &done) == 0.0f);
    }

    printf("\n=== 2. uReleaseMsecs > 0 ramps down over roughly that time ===\n");
    {
        Point points[2] = { { 1.0f, 2000 }, { 1.0f, 0 } };
        Envelope e = {0};
        e.fCurrentHeight = 1.0f;
        begin_release(&e, points);

        const uint32_t release_ms = 100;
        const int expected = (int)(release_ms / ms_per_sample);
        int samples = 0;
        bool done = false;
        float prev = 1.0f;
        int monotonic = 1;
        while (!done && samples < expected * 3) {
            const float g = process_sample(&e, points, release_ms, ms_per_sample, &done);
            if (g > prev + 1e-6f) monotonic = 0;
            prev = g;
            samples++;
        }
        printf("  ramp took %d samples (expected ~%d)\n", samples, expected);
        checkCase("ramp is monotonically non-increasing", monotonic);
        checkCase("ramp completes within a few samples of the requested time",
                  abs(samples - expected) <= 2);
    }

    printf("\n=== 3. KeyOff mid-segment starts from the live gain, not the segment start ===\n");
    {
        // Attack from 0 to 1 over 1000 ms; key off halfway through.
        Point points[2] = { { 1.0f, 1000 }, { 1.0f, 0 } };
        Envelope e = {0};
        e.fCurrentHeight = 0.0f;      // segment start value
        e.fPosition = 500.0f;         // halfway through

        const float live = interpolate(0.0f, points[0].amplitude, 0.5f, 0);
        begin_release(&e, points);

        checkCase("release start equals the interpolated gain, not the segment start",
                  fabsf(e.release_start - live) < 1e-5f);
        checkCase("and it is not the segment start value", fabsf(e.release_start - e.fCurrentHeight) > 0.1f);
        printf("  segment start=%.3f  live gain=%.3f  release start=%.3f\n",
               e.fCurrentHeight, live, e.release_start);
    }

    printf("\n=== 4. release finishing mid-block keeps the rest of the block silent ===\n");
    {
        Point points[2] = { { 1.0f, 2000 }, { 1.0f, 0 } };
        Envelope e = {0};
        e.fCurrentHeight = 1.0f;
        begin_release(&e, points);

        // Short release so it finishes inside one 512-sample block.
        const uint32_t release_ms = 2;
        const int block = 512;
        bool done = false;
        int finished_at = -1;
        float after_max = 0.0f;
        for (int i = 0; i < block; i++) {
            const float g = process_sample(&e, points, release_ms, ms_per_sample, &done);
            if (done && finished_at < 0) finished_at = i;
            if (finished_at >= 0 && i > finished_at) {
                if (g > after_max) after_max = g;
            }
        }
        printf("  ramp finished at sample %d of %d\n", finished_at, block);
        checkCase("the release did finish inside the block", finished_at >= 0);
        checkCase("every sample after it is silent", after_max == 0.0f);
    }

    printf("\n=== 5. a fresh release does not inherit the previous one's silent state ===\n");
    {
        Point points[2] = { { 1.0f, 2000 }, { 1.0f, 0 } };
        Envelope e = {0};
        e.fCurrentHeight = 1.0f;

        begin_release(&e, points);
        bool done = false;
        process_sample(&e, points, 0, ms_per_sample, &done);
        checkCase("first release went silent", e.release_silent);

        e.fCurrentHeight = 1.0f;
        begin_release(&e, points);
        checkCase("second release clears the silent flag", !e.release_silent);
        const float g = process_sample(&e, points, 100, ms_per_sample, &done);
        checkCase("and it produces non-zero output again", g > 0.0f);
    }

    printf("\n=== 6. the whole uint32 duration range survives the trip ===\n");
    {
        // uReleaseMsecs is a SceUInt32. Anything above INT32_MAX used to narrow to a negative
        // denominator, so the ramp reported completion on its very first released sample.
        // 0x80000000 and 0xFFFFFFFF are the two ends of the range that broke.
        const uint32_t durations[] = { 0x7FFFFFFFu, 0x80000000u, 0x80000001u, 0xFFFFFFFFu };
        const int n = (int)(sizeof(durations) / sizeof(durations[0]));
        for (int i = 0; i < n; i++) {
            Point points[2] = { { 1.0f, 2000 }, { 1.0f, 0 } };
            Envelope e = {0};
            e.fCurrentHeight = 1.0f;
            begin_release(&e, points);

            bool done = false;
            const float first = process_sample(&e, points, durations[i], ms_per_sample, &done);
            char what[160];

            snprintf(what, sizeof(what), "duration 0x%08X keeps a positive denominator", durations[i]);
            checkCase(what, e.release_last_total_ms > 0);

            snprintf(what, sizeof(what), "duration 0x%08X does not finish on its first sample", durations[i]);
            checkCase(what, !done);

            snprintf(what, sizeof(what), "duration 0x%08X still starts near unity gain", durations[i]);
            checkCase(what, first > 0.99f);

            // And it has to still progress to silence rather than sit at 1.0 for ever, which is the
            // other way this can fail -- a denominator rounded to infinity never advances. These
            // durations run for billions of samples, so the counter is placed just short of the end
            // rather than iterated there. That the per-sample advance keeps moving at these
            // magnitudes is also what the old float-decrement implementation could not do: its step
            // fell below one ulp of fReleaseScale and rounded straight back to 1.0f.
            const double total_samples = (double)durations[i] / ms_per_sample;
            e.release_samples_done = total_samples - 2.0;
            done = false;
            int steps = 0;
            while (!done && steps < 4) {
                process_sample(&e, points, durations[i], ms_per_sample, &done);
                steps++;
            }
            snprintf(what, sizeof(what), "duration 0x%08X advances near its end", durations[i]);
            checkCase(what, e.release_samples_done >= total_samples - 2.0);

            snprintf(what, sizeof(what), "duration 0x%08X still reaches silence", durations[i]);
            checkCase(what, done);
        }
    }

    printf("\n=== 7. changing the duration mid-release preserves the fraction covered ===\n");
    {
        // 100 ms at 48 kHz is 4800 samples, so 2400 samples in the gain is 0.5. Rewriting the
        // duration to 200 ms used to recompute the fraction against the new denominator, making the
        // very next sample 0.7499 -- the voice got louder while it was being released.
        Point points[2] = { { 1.0f, 2000 }, { 1.0f, 0 } };
        Envelope e = {0};
        e.fCurrentHeight = 1.0f;
        begin_release(&e, points);

        bool done = false;
        const uint32_t first_ms = 100;
        int samples = 0;
        while (samples < 2400 && !done) {
            process_sample(&e, points, first_ms, ms_per_sample, &done);
            samples++;
        }
        const float before = e.fReleaseScale;
        printf("  after %d samples of %u ms: scale=%.6f\n", samples, first_ms, before);

        const uint32_t second_ms = 200;
        float prev = before;
        int increased = 0;
        int monotonic = 1;
        for (int i = 0; i < 4800 && !done; i++) {
            const float g = process_sample(&e, points, second_ms, ms_per_sample, &done);
            if (g > prev + 1e-6f) increased = 1;
            if (g > prev + 1e-6f) monotonic = 0;
            prev = g;
        }
        checkCase("the gain does not jump up on the changeover", !increased);
        checkCase("the ramp stays non-increasing across the changeover", monotonic);

        // Restating the fraction means the gain continues from roughly where it was rather than
        // restarting. Doubling the duration at the halfway point should still finish, and it should
        // take longer than it would have at the original rate.
        checkCase("the release still completes", done);
    }

    printf("\n=== 8. a duration that changes does not restart the ramp ===\n");
    {
        // Same shape, but check the specific number: at half covered, the scale after the
        // changeover should be just under the 0.5 it was already at, not back near 1.0.
        Point points[2] = { { 1.0f, 2000 }, { 1.0f, 0 } };
        Envelope e = {0};
        e.fCurrentHeight = 1.0f;
        begin_release(&e, points);

        bool done = false;
        for (int i = 0; i < 2400 && !done; i++)
            process_sample(&e, points, 100, ms_per_sample, &done);

        const float before = e.fReleaseScale;
        const float after = process_sample(&e, points, 200, ms_per_sample, &done);
        printf("  scale before=%.6f  first sample after=%.6f\n", before, after / e.release_start);

        checkCase("the changeover sample is not louder than the one before it", after <= before * e.release_start + 1e-6f);
        checkCase("and it did not jump back toward unity", after / e.release_start < 0.51f);
        checkCase("the changeover did not end the ramp early", !done);
    }

    printf("\n=== 9. -1 still marks an unrecorded duration ===\n");
    {
        // The sentinel has to stay distinguishable from every real duration, otherwise the first
        // released sample takes the rebase branch and mis-sets the counter.
        Point points[2] = { { 1.0f, 2000 }, { 1.0f, 0 } };
        Envelope e = {0};
        e.fCurrentHeight = 1.0f;
        begin_release(&e, points);
        checkCase("a fresh release records no duration", e.release_last_total_ms == -1);

        bool done = false;
        process_sample(&e, points, 100, ms_per_sample, &done);
        checkCase("the first released sample records the guest's duration",
                  e.release_last_total_ms == 100);
        checkCase("a real duration is never mistaken for the sentinel", e.release_last_total_ms != -1);
    }

    printf("\n=== summary: %d failure(s) ===\n", failures);
    return failures ? 1 : 0;
}