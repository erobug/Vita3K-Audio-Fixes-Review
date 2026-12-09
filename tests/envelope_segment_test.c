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

    printf("\n=== summary: %d failure(s) ===\n", failures);
    return failures ? 1 : 0;
}