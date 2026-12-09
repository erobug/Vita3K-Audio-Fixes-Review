// Release state must not leak into the next playback.
//
// This is the defect behind "some sound effects stopped working after a while": a voice keyed off and
// then stopped or killed before its release ramp finished left nReleasing at 1 in the guest-visible
// state block. The scheduler clears the host-side Voice::is_releasing in stop(), but nothing cleared
// the guest-side value, so the next playback entered the release branch on its first sample and
// emitted silence for the whole voice.
//
// The three pieces have to be reset together:
//   nReleasing      guest-visible, set by process(), cleared only when the ramp reaches zero
//   fReleaseScale   guest-visible, 0 after a completed ramp
//   release_silent  host-side, end-of-block suppression
//
// Model of the decision logic, like the other tests here -- it does not link ngs.cpp.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

static int failures = 0;
static void checkCase(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

typedef struct {
    // guest-visible block (SceNgsEnvelopeStates)
    float fCurrentHeight;
    float fPosition;
    float fReleaseScale;
    int32_t nCurrentPoint;
    int32_t nReleasing;
    // host-side logical state (EnvelopeLogicalState)
    float release_start;
    bool release_silent;
    // host-side Voice flag (Voice::is_releasing)
    bool is_releasing;
    bool is_active;
} Env;

static void playback_start(Env *e) {
    // VoiceScheduler::play -> transition(ACTIVE) -> on_state_change on every module
    e->is_active = true;
    e->is_releasing = false;

    // what the fixed on_state_change does
    e->nReleasing = 0;
    e->fReleaseScale = 1.0f;
    e->release_silent = false;
    e->release_start = 0.0f;
}

static void key_off(Env *e) {
    e->is_releasing = true;
}

static void stop(Env *e) {
    // VoiceScheduler::stop clears the host-side flags, and cannot touch the guest block
    e->is_releasing = false;
    e->is_active = false;
}

// One sample. Returns the gain.
static float process_sample(Env *e, uint32_t release_msecs, float ms_per_sample) {
    if (e->is_releasing && !e->nReleasing) {
        e->nReleasing = 1;
        e->fReleaseScale = 1.0f;
        e->release_start = e->fCurrentHeight;
        e->release_silent = false;
    }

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
                // the real code also clears Voice::is_releasing here
                e->is_releasing = false;
            }
        } else {
            e->fReleaseScale = 0.0f;
            height = 0.0f;
            e->nReleasing = 0;
            e->release_silent = true;
            e->is_releasing = false;
        }
    } else if (e->release_silent) {
        height = 0.0f;
    } else {
        height = e->fCurrentHeight;
    }
    return height;
}

int main(void) {
    const float ms_per_sample = 1000.0f / 48000.0f;

    printf("=== 1. keyoff-stopped mid-release, then replayed (the reported bug) ===\n");
    {
        Env e = {0};
        e.fCurrentHeight = 0.8f;
        playback_start(&e);

        key_off(&e);
        // A few samples of the ramp, not enough to finish.
        for (int i = 0; i < 5; i++)
            process_sample(&e, 500, ms_per_sample);
        printf("  mid-release: nReleasing=%d fReleaseScale=%.3f\n", e.nReleasing, e.fReleaseScale);
        checkCase("release is in progress", e.nReleasing == 1);

        stop(&e);
        checkCase("host flag cleared by stop", !e.is_releasing);

        // Next playback of the same voice.
        playback_start(&e);
        checkCase("nReleasing cleared on replay", e.nReleasing == 0);
        checkCase("fReleaseScale reset on replay", e.fReleaseScale == 1.0f);
        checkCase("release_silent cleared on replay", !e.release_silent);

        const float g = process_sample(&e, 500, ms_per_sample);
        printf("  first sample after replay: %.3f\n", g);
        checkCase("first sample after replay is audible", g > 0.0f);
    }

    printf("\n=== 2. keyoff completed, then replayed ===\n");
    {
        Env e = {0};
        e.fCurrentHeight = 0.8f;
        playback_start(&e);

        key_off(&e);
        // Run the whole short ramp out.
        int finished_at = -1;
        for (int i = 0; i < 100; i++) {
            process_sample(&e, 1, ms_per_sample);
            if (finished_at < 0 && e.release_silent) finished_at = i;
        }
        printf("  ramp finished at sample %d, nReleasing=%d silent=%d\n",
               finished_at, e.nReleasing, (int)e.release_silent);
        checkCase("ramp finished and left the segment silent", e.release_silent);

        stop(&e);
        playback_start(&e);
        const float g = process_sample(&e, 500, ms_per_sample);
        checkCase("replay after a completed release is audible", g > 0.0f);
    }

    printf("\n=== 3. many voices replayed in turn stay audible ===\n");
    {
        // The reported symptom was cumulative: a parameter is set some number of times before it
        // goes silent. Simulate a handful of voices each going through keyoff -> stop -> replay.
        const int voices = 8;
        int audible = 0;
        for (int v = 0; v < voices; v++) {
            Env e = {0};
            e.fCurrentHeight = 0.7f;
            playback_start(&e);
            key_off(&e);
            for (int i = 0; i < 3; i++)
                process_sample(&e, 500, ms_per_sample);
            stop(&e);
            playback_start(&e);
            if (process_sample(&e, 500, ms_per_sample) > 0.0f)
                audible++;
        }
        printf("  %d of %d voices audible after replay\n", audible, voices);
        checkCase("every voice is audible after its replay", audible == voices);
    }

    printf("\n=== summary: %d failure(s) ===\n", failures);
    return failures ? 1 : 0;
}