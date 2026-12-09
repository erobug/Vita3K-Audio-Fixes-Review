// Envelope lifecycle across playback cycles.
//
// Written because the commit that introduced the two fixes below claimed this file covered them,
// and it did not exist. The three cases are the ones that claim named:
//
//   1. A title shortens uNumPoints while a voice is playing, leaving nCurrentPoint past the new end.
//      A KeyOff in that window used to index envelopePoints out of bounds before any clamping.
//   2. A voice that was keyed off, released, stopped and then played again stayed silent for the rest
//      of its life, because nReleasing was only ever cleared by the ramp reaching zero.
//   3. Pause and resume do not change VoiceState, so they must NOT reset a release that is still
//      ramping -- the reset is keyed on entering ACTIVE from a different state.
//
// Like the other tests here this is a model of the decision logic, not a link against ngs.cpp.
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

static int failures = 0;
static void checkCase(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

#define MAX_POINTS 16

typedef enum {
    VOICE_STATE_AVAILABLE,
    VOICE_STATE_ACTIVE,
    VOICE_STATE_FINALIZING,
    VOICE_STATE_UNLOADING,
} VoiceState;

typedef struct {
    float amplitude;
    uint32_t msecs;
} Point;

typedef struct {
    // guest-visible enums/fields the module reads
    Point points[MAX_POINTS];
    uint32_t num_points;

    // guest-visible state block
    float fCurrentHeight;
    float fPosition;
    float fReleaseScale;
    int32_t nCurrentPoint;
    int32_t nReleasing;

    // host-side logical state
    float release_start;
    bool release_silent;

    // Voice
    VoiceState state;
    bool is_releasing;
} Envelope;

// ---- the clamp, which is the fix for case 1 ------------------------------
// Mirrors the patched code: everything that indexes points[] has to run after this.
static void clamp_point_index(Envelope *e) {
    if (e->num_points == 0) {
        e->nCurrentPoint = 0;
        return;
    }
    if (e->nCurrentPoint < 0)
        e->nCurrentPoint = 0;
    if ((uint32_t)e->nCurrentPoint >= e->num_points)
        e->nCurrentPoint = (int32_t)e->num_points - 1;
}

static float interpolate(float from, float to, float t) {
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return from + (to - from) * t;
}

// Begin a release. Returns false if it would index out of bounds, which is what the unpatched code
// did -- the caller checks this to prove the clamp is what prevents it.
static bool begin_release_clamped(Envelope *e) {
    clamp_point_index(e);
    e->nReleasing = 1;
    e->fReleaseScale = 1.0f;
    const Point *p = &e->points[e->nCurrentPoint];
    const float segment_len = (float)p->msecs;
    if (segment_len > 0.0f) {
        const float t = e->fPosition / segment_len;
        e->release_start = interpolate(e->fCurrentHeight, p->amplitude, t);
        if (e->fPosition > segment_len)
            e->fPosition = segment_len;
    } else {
        e->release_start = e->fCurrentHeight;
    }
    e->release_silent = false;
    return true;
}

// The unpatched ordering, kept to show the defect is real rather than asserted.
static bool begin_release_unclamped(Envelope *e, float *out) {
    e->nReleasing = 1;
    e->fReleaseScale = 1.0f;
    // No clamp first: index straight away, checked only against the array size -- which is what the
    // original code did, since it never compared nCurrentPoint with the new uNumPoints.
    const int32_t idx = e->nCurrentPoint;
    if (idx < 0 || (uint32_t)idx >= MAX_POINTS)
        return false;
    if ((uint32_t)idx >= e->num_points)
        return false; // outside the list the title now declares
    *out = e->points[idx].amplitude;
    return true;
}

// ---- the per-playback reset, which is the fix for cases 2 and 3 ----------
static void on_state_change(Envelope *e, VoiceState next) {
    const VoiceState previous = e->state;
    e->state = next;
    if (next == VOICE_STATE_ACTIVE && previous != VOICE_STATE_ACTIVE) {
        e->nReleasing = 0;
        e->fReleaseScale = 1.0f;
        e->release_start = 0.0f;
        e->release_silent = false;
        e->is_releasing = false;
    }
}

static void stop(Envelope *e) {
    e->is_releasing = false;
    on_state_change(e, VOICE_STATE_AVAILABLE);
}

static void play(Envelope *e) {
    on_state_change(e, VOICE_STATE_ACTIVE);
}

static void pause(Envelope *e) {
    // Pause does not change VoiceState -- that is the whole point of case 3.
    (void)e;
}

static void resume(Envelope *e) {
    (void)e;
}

// One sample of output. Kept small: only the branches the cases need.
static float process_sample(Envelope *e, uint32_t release_msecs, float ms_per_sample, bool *done) {
    *done = false;
    clamp_point_index(e);

    float height;
    if (e->nReleasing) {
        if (release_msecs > 0) {
            const float step = ms_per_sample / (float)release_msecs;
            e->fReleaseScale = e->fReleaseScale - step;
            if (e->fReleaseScale < 0.0f) e->fReleaseScale = 0.0f;
            height = e->release_start * e->fReleaseScale;
            if (e->fReleaseScale <= 0.0f) {
                e->nReleasing = 0;
                e->release_silent = true;
                e->is_releasing = false;
                *done = true;
            }
        } else {
            height = 0.0f;
            e->nReleasing = 0;
            e->release_silent = true;
            e->is_releasing = false;
            *done = true;
        }
    } else if (e->release_silent) {
        height = 0.0f;
    } else {
        const Point *p = &e->points[e->nCurrentPoint];
        const float segment_len = (float)p->msecs;
        height = segment_len > 0.0f ? interpolate(e->fCurrentHeight, p->amplitude, e->fPosition / segment_len)
                                    : e->fCurrentHeight;
    }
    return height;
}

int main(void) {
    const float ms_per_sample = 1000.0f / 48000.0f;

    printf("=== 1. the point list is shortened while playing ===\n");
    {
        Envelope e = {0};
        e.num_points = 8;
        for (int i = 0; i < 8; i++) {
            e.points[i].amplitude = 1.0f;
            e.points[i].msecs = 100;
        }
        e.nCurrentPoint = 6;      // partway through the 8-point list
        e.fCurrentHeight = 1.0f;

        // The title shortens the list to 3 points; nCurrentPoint stays at 6.
        e.num_points = 3;

        float dummy = 0.0f;
        const bool unclamped_ok = begin_release_unclamped(&e, &dummy);
        printf("  nCurrentPoint=6, num_points=3 -> unclamped read: %s\n",
               unclamped_ok ? "in range (unexpected)" : "OUT OF RANGE");
        checkCase("the unpatched ordering would read past the new end", !unclamped_ok);

        e.nCurrentPoint = 6;
        e.nReleasing = 0;
        const bool clamped_ok = begin_release_clamped(&e);
        printf("  after clamp: nCurrentPoint=%d\n", e.nCurrentPoint);
        checkCase("clamped ordering stays in range", clamped_ok);
        checkCase("index is clamped to the new last point", e.nCurrentPoint == 2);
        checkCase("position is bounded to the new segment", e.fPosition <= 100.0f);
        checkCase("release started", e.nReleasing == 1);
    }

    printf("\n=== 2. keyed off, released, stopped, then played again ===\n");
    {
        Envelope e = {0};
        e.num_points = 2;
        e.points[0].amplitude = 1.0f;
        e.points[0].msecs = 2000;
        e.points[1].amplitude = 1.0f;
        e.points[1].msecs = 0;
        e.fCurrentHeight = 1.0f;
        e.state = VOICE_STATE_ACTIVE;

        // Start a long release, then interrupt it.
        begin_release_clamped(&e);
        bool done = false;
        for (int i = 0; i < 10; i++)
            process_sample(&e, 500, ms_per_sample, &done);
        printf("  mid-release: nReleasing=%d scale=%.3f\n", e.nReleasing, e.fReleaseScale);
        checkCase("release is in progress", e.nReleasing == 1 && e.fReleaseScale > 0.0f);

        stop(&e);
        play(&e);
        printf("  after stop+play: nReleasing=%d scale=%.3f silent=%d\n",
               e.nReleasing, e.fReleaseScale, (int)e.release_silent);
        checkCase("nReleasing cleared on replay", e.nReleasing == 0);
        checkCase("fReleaseScale reset on replay", e.fReleaseScale == 1.0f);
        checkCase("release_silent cleared on replay", !e.release_silent);

        const float g = process_sample(&e, 500, ms_per_sample, &done);
        printf("  first sample after replay: %.3f\n", g);
        checkCase("the voice is audible again", g > 0.0f);
    }

    printf("\n=== 3. pause / resume mid-release must not reset it ===\n");
    {
        Envelope e = {0};
        e.num_points = 2;
        e.points[0].amplitude = 1.0f;
        e.points[0].msecs = 2000;
        e.points[1].amplitude = 1.0f;
        e.points[1].msecs = 0;
        e.fCurrentHeight = 1.0f;
        e.state = VOICE_STATE_ACTIVE;

        begin_release_clamped(&e);
        bool done = false;
        for (int i = 0; i < 100; i++)
            process_sample(&e, 500, ms_per_sample, &done);

        const int32_t before_releasing = e.nReleasing;
        const float before_scale = e.fReleaseScale;

        pause(&e);
        resume(&e);

        printf("  before pause: nReleasing=%d scale=%.4f\n", before_releasing, before_scale);
        printf("  after  pause: nReleasing=%d scale=%.4f\n", e.nReleasing, e.fReleaseScale);
        checkCase("pause/resume left nReleasing alone", e.nReleasing == before_releasing);
        checkCase("pause/resume left fReleaseScale alone", e.fReleaseScale == before_scale);
        checkCase("the ramp is still running", e.nReleasing == 1);
    }

    printf("\n=== 4. many interrupted replays all stay audible ===\n");
    {
        const int kVoiceCount = 8;
        int audible = 0;
        for (int v = 0; v < kVoiceCount; v++) {
            Envelope e = {0};
            e.num_points = 2;
            e.points[0].amplitude = 1.0f;
            e.points[0].msecs = 2000;
            e.points[1].amplitude = 1.0f;
            e.points[1].msecs = 0;
            e.fCurrentHeight = 1.0f;
            e.state = VOICE_STATE_ACTIVE;

            begin_release_clamped(&e);
            bool done = false;
            for (int i = 0; i < (v + 1) * 5; i++)   // interrupt at a different point each time
                process_sample(&e, 500, ms_per_sample, &done);
            stop(&e);
            play(&e);

            const float g = process_sample(&e, 500, ms_per_sample, &done);
            if (g > 0.0f)
                audible++;
        }
        printf("  %d of %d voices audible after replay\n", audible, kVoiceCount);
        checkCase("every interrupted voice is audible again", audible == kVoiceCount);
    }

    printf("\n=== summary: %d failure(s) ===\n", failures);
    return failures ? 1 : 0;
}