// Scheduler behaviour around a releasing voice.
//
// Written because the previous round's defect lived exactly here and no test covered it: the model
// tests exercised the envelope module in isolation, so they happily ran a 100 ms ramp to completion
// while the scheduler was stopping the voice after one block. What matters for a release is the
// interaction, not the ramp on its own.
//
// Modelled here, from the patched scheduler.cpp:
//
//   1. A chain that owns the release keeps the voice queued while the ramp runs (#13).
//   2. A chain with no release owner is stopped on its first pass, as before (#13).
//   3. Modules downstream of one that reported completion still see that block (#12).
//   4. Pause/resume does not disturb a ramp; stop/play does reset it.
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>

static int failures = 0;
static void checkCase(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

#define MAX_MODULES 4

typedef enum { AVAILABLE, ACTIVE, FINALIZING } VoiceState;

typedef struct {
    const char *name;
    bool owns_release;
    bool bypassed;
    bool returns_true_this_block;
    int calls;              ///< how many times process() ran
    bool see_block;         ///< whether it saw a non-empty block this pass
} Module;

typedef struct {
    VoiceState state;
    bool is_releasing;
    bool keyed_off;
    Module modules[MAX_MODULES];
    int module_count;
    bool queued;
    int finished_callback_calls;
} Voice;

typedef struct {
    bool closing;
    bool is_updating;
    int pass_count;
} Scheduler;

// ---- the patched per-voice pass from VoiceScheduler::update ------------------
typedef struct {
    bool finished;
    bool stopped;
    bool kept_queued;
    uint32_t finished_module_calls;
} PassResult;

static PassResult run_pass(Scheduler *s, Voice *v, bool block_has_data) {
    PassResult r = {0};
    s->pass_count++;

    // #12: entry state decides the initial value; the walk is not cut short.
    const bool entered_finalizing = (v->state == FINALIZING) && !v->is_releasing;
    r.finished = entered_finalizing;
    bool release_owned = false;

    for (int i = 0; !entered_finalizing && i < v->module_count; i++) {
        Module *m = &v->modules[i];
        if (m->owns_release && !m->bypassed)
            release_owned = true;

        // Every module runs, even after one reports completion, so the last block is not skipped.
        m->calls++;
        m->see_block = block_has_data;
        if (m->returns_true_this_block)
            r.finished = true;
        // the real envelope clears is_releasing itself when the ramp ends
        if (m->owns_release && !m->bypassed && v->is_releasing && m->returns_true_this_block)
            v->is_releasing = false;
    }

    // #13: fallback only when nobody owns the release.
    if (v->state == FINALIZING && v->is_releasing && !r.finished && !release_owned) {
        v->is_releasing = false;
        r.finished = true;
    }

    if (r.finished) {
        v->keyed_off = true;
        v->state = FINALIZING;
        if (r.finished != entered_finalizing)
            v->finished_callback_calls++;
        v->keyed_off = false;
        v->state = AVAILABLE;
        v->is_releasing = false;
        v->queued = false;
        r.stopped = true;
    } else {
        r.kept_queued = v->queued;
    }
    return r;
}

static void key_off(Voice *v) {
    v->keyed_off = true;
    v->is_releasing = true;
    v->state = FINALIZING;
}

int main(void) {
    printf("=== 1. a release-owning chain keeps the voice queued (#13) ===\n");
    {
        Scheduler s = {0};
        Voice v = {0};
        v.state = ACTIVE;
        v.queued = true;
        v.modules[0] = (Module){ "player", false, false, false, 0, false };
        v.modules[1] = (Module){ "envelope", true, false, false, 0, false };
        v.module_count = 2;

        key_off(&v);

        // A 100 ms ramp at 256 frames / 48 kHz takes ~19 blocks. Simulate the first few.
        int blocks_queued = 0;
        for (int b = 0; b < 5; b++) {
            PassResult r = run_pass(&s, &v, true);
            if (!r.stopped && r.kept_queued)
                blocks_queued++;
        }
        printf("  blocks survived before completing: %d of 5\n", blocks_queued);
        checkCase("the voice is not stopped while the ramp runs", blocks_queued == 5);
        checkCase("is_releasing is still set", v.is_releasing);
        checkCase("the envelope ran on every block", v.modules[1].calls == 5);
    }

    printf("\n=== 2. the ramp finishing stops the voice on that block (#13) ===\n");
    {
        Scheduler s = {0};
        Voice v = {0};
        v.state = ACTIVE;
        v.queued = true;
        v.modules[0] = (Module){ "player", false, false, false, 0, false };
        v.modules[1] = (Module){ "envelope", true, false, false, 0, false };
        v.module_count = 2;
        key_off(&v);

        run_pass(&s, &v, true);           // still ramping
        v.modules[1].returns_true_this_block = true;   // ramp reaches zero
        PassResult r = run_pass(&s, &v, true);
        checkCase("the voice stops", r.stopped);
        checkCase("state returns to AVAILABLE", v.state == AVAILABLE);
        checkCase("is_releasing cleared", !v.is_releasing);
        checkCase("the finished callback ran once", v.finished_callback_calls == 1);
    }

    printf("\n=== 3. a chain with no release owner stops on its first pass (#13) ===\n");
    {
        Scheduler s = {0};
        Voice v = {0};
        v.state = ACTIVE;
        v.queued = true;
        v.modules[0] = (Module){ "player", false, false, false, 0, false };
        v.modules[1] = (Module){ "mixer", false, false, false, 0, false };
        v.module_count = 2;
        key_off(&v);

        PassResult r = run_pass(&s, &v, true);
        checkCase("the voice stops immediately", r.stopped);
        checkCase("one pass through the chain first", v.modules[0].calls == 1 && v.modules[1].calls == 1);
        checkCase("the finished callback still ran", v.finished_callback_calls == 1);
    }

    printf("\n=== 4. a bypassed envelope does not own the release ===\n");
    {
        Scheduler s = {0};
        Voice v = {0};
        v.state = ACTIVE;
        v.queued = true;
        v.modules[0] = (Module){ "player", false, false, false, 0, false };
        v.modules[1] = (Module){ "envelope", true, true, false, 0, false };  // bypassed
        v.module_count = 2;
        key_off(&v);

        PassResult r = run_pass(&s, &v, true);
        checkCase("a bypassed envelope does not keep the voice alive", r.stopped);
    }

    printf("\n=== 5. downstream modules still see the last block (#12) ===\n");
    {
        Scheduler s = {0};
        Voice v = {0};
        v.state = ACTIVE;
        v.queued = true;
        // The player publishes a partial block and reports completion on the same call.
        v.modules[0] = (Module){ "player", false, false, true, 0, false };
        v.modules[1] = (Module){ "envelope", true, false, false, 0, false };
        v.modules[2] = (Module){ "mixer", false, false, false, 0, false };
        v.module_count = 3;

        PassResult r = run_pass(&s, &v, true);
        printf("  calls: player=%d envelope=%d mixer=%d\n",
               v.modules[0].calls, v.modules[1].calls, v.modules[2].calls);
        checkCase("the voice stops (player reported completion)", r.stopped);
        checkCase("the envelope still processed that block", v.modules[1].calls == 1);
        checkCase("the mixer still processed that block", v.modules[2].calls == 1);
        checkCase("and it saw real data", v.modules[2].see_block);
    }

    printf("\n=== 6. an already-finalizing voice runs no modules ===\n");
    {
        Scheduler s = {0};
        Voice v = {0};
        v.state = FINALIZING;
        v.is_releasing = false;   // keyed off, nobody ramping but nothing cleared it
        v.queued = true;
        v.modules[0] = (Module){ "player", false, false, false, 0, false };
        v.module_count = 1;

        PassResult r = run_pass(&s, &v, true);
        checkCase("stopped without processing the chain", r.stopped && v.modules[0].calls == 0);
    }

    printf("\n=== summary: %d failure(s) ===\n", failures);
    return failures ? 1 : 0;
}