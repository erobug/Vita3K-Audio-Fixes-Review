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
}

// One sample of processing. Returns the gain applied and whether the release finished on this sample.
static float process_sample(Envelope *e, const Point *points, uint32_t release_msecs, float ms_per_sample,
                            bool *done) {
    *done = false;

    float height;
    if (e->nReleasing) {
        if (release_msecs > 0) {
            const float step = ms_per_sample / (float)release_msecs;
            e->fReleaseScale = fmaxf(0.0f, e->fReleaseScale - step);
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

    printf("\n=== summary: %d failure(s) ===\n", failures);
    return failures ? 1 : 0;
}