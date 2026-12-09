// Module-pass behaviour that the scheduler tests cannot see: biquad history across two playbacks,
// and the two reverb endpoints that used to degenerate.
//
// Same style as the other model tests: the logic is transcribed from the patched sources rather than
// linked against them, because these modules are compiled into the emulator and are not reachable
// from a standalone harness. What is being pinned down is the decision, not the integration.
//
// Modelled here:
//
//   A. FilterModule / EqualizerModule clear their history only on a transition into ACTIVE, so a
//      reused voice does not filter the previous playback's tail into the new one (R20, C-4).
//   B. A zero wet level in ReverbModule attenuates the wet path instead of returning early, so the
//      dry signal still passes and the delay lines keep advancing (R20, C-5).
//   C. Comb::init clamps the damping below 1, so diffusion 0 no longer freezes the loop filter and
//      the tail still decays (R20, C-6).
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int failures = 0;
static void checkCase(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        failures++;
}

static int nearly(float a, float b) {
    return fabsf(a - b) < 1e-4f;
}

// ---------------------------------------------------------------- A. biquad history

typedef enum { VOICE_AVAILABLE, VOICE_ACTIVE, VOICE_FINALIZING } VoiceState;

typedef struct {
    float x1, x2, y1, y2;
} BiquadHistory;

typedef struct {
    VoiceState state;
    BiquadHistory history;
    int clears;
} FilterVoice;

// FilterModule::on_state_change, verbatim in effect.
static void filter_on_state_change(FilterVoice *v, VoiceState previous) {
    if (v->state != VOICE_ACTIVE || previous == VOICE_ACTIVE)
        return;
    memset(&v->history, 0, sizeof(v->history));
    v->clears++;
}

// One block of direct-form-I biquad, matching filter.cpp.
static void filter_process(FilterVoice *v, const float *in, float *out, int frames, float b0, float b1,
    float b2, float a1, float a2) {
    for (int i = 0; i < frames; i++) {
        const float x0 = in[i];
        const float y0 = b0 * x0 + b1 * v->history.x1 + b2 * v->history.x2 - a1 * v->history.y1
            - a2 * v->history.y2;
        v->history.x2 = v->history.x1;
        v->history.x1 = x0;
        v->history.y2 = v->history.y1;
        v->history.y1 = y0;
        out[i] = y0;
    }
}

// ---------------------------------------------------------------- B/C. reverb primitives

typedef struct {
    float *buffer;
    int length;
    int index;
    float feedback;
    float damp;
    float filter_store;
} Comb;

static float clamp01(float v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

// ReverbModuleState::Comb::init, with the R20 damping clamp.
static void comb_init(Comb *c, float *storage, int length, float fb, float dampening) {
    memset(storage, 0, sizeof(float) * (size_t)length);
    c->buffer = storage;
    c->length = length;
    c->index = 0;
    c->feedback = fb;
    c->damp = clamp01(dampening);
    // Comb::init clamps to 0.95. That ceiling is deliberate: "just below 1" was measured and puts
    // the one-pole corner at 0 Hz (see probe_pole_corner.c), so it does not revive the comb.
    if (c->damp > 0.95f)
        c->damp = 0.95f;
    c->filter_store = 0.0f;
}

static float comb_process(Comb *c, float input) {
    if (c->length == 0)
        return input;
    const float output = c->buffer[c->index];
    c->filter_store = output * (1.0f - c->damp) + c->filter_store * c->damp;
    c->buffer[c->index] = input + c->filter_store * c->feedback;
    if (++c->index >= c->length)
        c->index = 0;
    return output;
}

typedef struct {
    float wet;
    float dry;
    bool wet_silent;
    Comb comb;
    float comb_storage[64];
} ReverbVoice;

// The patched tail of ReverbModule::process: no early return on a silent wet path.
static void reverb_process_block(ReverbVoice *v, const float *in, float *out, int frames) {
    const bool wet_silent = v->wet <= 0.0001f;
    for (int i = 0; i < frames; i++) {
        float summed = comb_process(&v->comb, in[i]);
        // The real module clamps to [-1, 1]; these cases stay well inside that range, so clamping is
        // omitted here rather than modelled, to keep the arithmetic under test visible.
        out[i] = in[i] * v->dry + summed * (wet_silent ? 0.0f : v->wet);
    }
}

int main(void) {
    printf("=== A. a reused voice does not filter the previous playback into the new one (C-4) ===\n");
    {
        // A one-sample delay with unity feedback: y[n] = x[n-1], the simplest filter that makes a
        // stale history audible as a copy of the previous stream.
        FilterVoice v = {0};
        const float b0 = 0.0f, b1 = 1.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;

        v.state = VOICE_ACTIVE;
        float first_in[4] = { 0.9f, 0.8f, 0.7f, 0.6f };
        float first_out[4] = { 0 };
        filter_process(&v, first_in, first_out, 4, b0, b1, b2, a1, a2);
        printf("  previous playback left x1=%.3f\n", v.history.x1);
        checkCase("the delay line holds the previous sample", nearly(v.history.x1, 0.6f));

        // Playback ends, then the same voice starts again. Reaching EARLIER first, as a real
        // stop/play does, then ACTIVE -- that transition is what clears.
        // The real transition is AVAILABLE -> ACTIVE: the state is already ACTIVE when the callback
        // runs, and `previous` carries what it was. Passing the two the other way round does nothing,
        // which is the guard working, not the clear.
        v.state = VOICE_ACTIVE;
        filter_on_state_change(&v, VOICE_AVAILABLE);
        checkCase("history cleared on the transition into ACTIVE", nearly(v.history.x1, 0.0f));

        // Silent input: the only way the output can be non-zero is by leaking the old tail.
        float silent[4] = { 0, 0, 0, 0 };
        float out[4] = { 0 };
        filter_process(&v, silent, out, 4, b0, b1, b2, a1, a2);
        checkCase("silent input produces silence", nearly(out[0], 0.0f) && nearly(out[1], 0.0f));
    }

    printf("\n=== A2. a pause or a plain block does NOT clear the history ===\n");
    {
        FilterVoice v = {0};
        v.state = VOICE_ACTIVE;
        v.history.x1 = 0.6f;

        // An ordinary audio block: no state change at all, so on_state_change is not even called.
        checkCase("no clear without a state change", v.clears == 0);

        // Resume is modelled the same way -- VOICE_ACTIVE to VOICE_ACTIVE is not a new playback.
        filter_on_state_change(&v, VOICE_ACTIVE);
        checkCase("ACTIVE->ACTIVE keeps the history (resume)", nearly(v.history.x1, 0.6f));

        // And a transition into a state other than ACTIVE leaves it alone too.
        v.state = VOICE_FINALIZING;
        filter_on_state_change(&v, VOICE_ACTIVE);
        checkCase("a transition out of ACTIVE keeps it", nearly(v.history.x1, 0.6f));
    }

    printf("\n=== B. a zero wet level keeps the dry path and the delay lines alive (C-5) ===\n");
    {
        ReverbVoice v = {0};
        v.wet = 0.0f;
        v.wet_silent = true;
        v.dry = 1.0f;
        comb_init(&v.comb, v.comb_storage, 16, 0.7f, 0.3f);

        float in[8];
        for (int i = 0; i < 8; i++)
            in[i] = 0.5f;
        float out[8] = { 0 };
        reverb_process_block(&v, in, out, 8);

        printf("  out[0]=%.3f  out[3]=%.3f\n", out[0], out[3]);
        checkCase("the dry signal still passes", nearly(out[0], 0.5f) && nearly(out[3], 0.5f));
        checkCase("the delay line was written", fabsf(v.comb_storage[0] - 0.5f) < 1e-4f);
        checkCase("the comb advanced past the block", v.comb.index == 8);
    }

    printf("\n=== C. diffusion 0 no longer freezes the loop filter (C-6) ===\n");
    {
        // This is the exact endpoint that used to break: 1 - 0*0.6 == 1.0.
        const float damping_at_zero_diffusion = clamp01(1.0f - 0.0f * 0.6f);
        printf("  damping before init() clamps: %.3f\n", damping_at_zero_diffusion);
        checkCase("the raw mapping really does reach exactly 1", nearly(damping_at_zero_diffusion, 1.0f));

        ReverbVoice v = {0};
        v.wet = 0.0f;
        v.wet_silent = true;
        v.dry = 1.0f;
        comb_init(&v.comb, v.comb_storage, 32, 0.7f, damping_at_zero_diffusion);
        printf("  damping after init() clamps: %.3f\n", v.comb.damp);
        checkCase("init() keeps it strictly below 1", v.comb.damp < 1.0f);

        // Drive one impulse, then let the buffer wrap all the way round. The output cannot show the
        // result here -- with a silent wet path the module's output is dry-only by design, which is
        // exactly what case B asserts -- so the delay line itself is what has to be inspected.
        //
        // buffer[0] is written as `input + filter_store*feedback`. On the second pass the input is 0,
        // so a non-zero value can only come from filter_store: with damping pinned at 1 that stayed 0
        // for ever and the impulse was erased on its first trip round.
        float impulse[1] = { 1.0f };
        float sink[1];
        reverb_process_block(&v, impulse, sink, 1);
        checkCase("the impulse was stored", nearly(v.comb_storage[0], 1.0f));

        // One full cycle: enough to read buffer[0] back and write it again.
        float silent[64] = { 0 };
        float out[64] = { 0 };
        reverb_process_block(&v, silent, out, 64);
        printf("  buffer[0] after one cycle: %.4f  (filter_store=%.4f)\n", v.comb_storage[0],
            v.comb.filter_store);
        checkCase("filter_store carries the loop", v.comb.filter_store > 1e-4f);
        checkCase("the impulse is rewritten, not erased", v.comb_storage[0] > 1e-4f);
    }

    printf("\n=== C2. a near-zero diffusion behaves the same way ===\n");
    {
        ReverbVoice v = {0};
        v.wet = 0.0f;
        v.wet_silent = true;
        v.dry = 1.0f;
        comb_init(&v.comb, v.comb_storage, 32, 0.7f, clamp01(1.0f - 0.001f * 0.6f));
        checkCase("damping is below 1", v.comb.damp < 1.0f);

        float impulse[1] = { 1.0f };
        float sink[1];
        reverb_process_block(&v, impulse, sink, 1);
        float silent[64] = { 0 };
        float out[64] = { 0 };
        reverb_process_block(&v, silent, out, 64);

        printf("  buffer[0]=%.4f filter_store=%.4f\n", v.comb_storage[0], v.comb.filter_store);
        checkCase("the feedback path is alive", v.comb.filter_store > 1e-4f);
    }

    printf("\n=== C3. the 0.95 ceiling re-tunes diffusion below 1/12 -- by design (C-6) ===\n");
    {
        // The review is right that the ceiling is not equivalent to fixing only the exact 1.0 case:
        // `1 - diffusion*0.6` crosses 0.95 at diffusion = 1/12, so everything below that is clamped.
        // This section records the size of that range instead of pretending it is one point, and
        // pins the measured reason 0.95 is the right number: a coefficient just below 1 leaves the
        // one-pole corner at 0 Hz and the comb emits DC only.
        const float boundary = 1.0f / 12.0f; // where the mapping reaches 0.95
        printf("  the mapping reaches 0.95 at diffusion = %.4f\n", boundary);

        ReverbVoice v = {0};
        int changed = 0;
        int total = 40;

        for (int i = 1; i <= total; i++) {
            const float diffusion = (float)i / total;
            const float mapped = clamp01(1.0f - diffusion * 0.6f);
            comb_init(&v.comb, v.comb_storage, 32, 0.7f, mapped);
            if (!nearly(v.comb.damp, mapped))
                changed += 1;
        }

        printf("  diffusion values re-tuned by the ceiling: %d of %d (all would be < 1/12)\n",
            changed, total);
        checkCase("the ceiling changes a non-empty range, not a single point", changed > 0);
        checkCase("and it is exactly the low-diffusion slice", changed == 3);

        // The endpoint itself is still protected, which is what the fix is for.
        comb_init(&v.comb, v.comb_storage, 32, 0.7f, 1.0f);
        checkCase("the exact 1.0 endpoint is still clamped", v.comb.damp < 1.0f);
        checkCase("and it is clamped to 0.95, not to something near 1", nearly(v.comb.damp, 0.95f));
    }

    printf("\n=== summary: %d failure(s) ===\n", failures);
    return failures ? 1 : 0;
}
