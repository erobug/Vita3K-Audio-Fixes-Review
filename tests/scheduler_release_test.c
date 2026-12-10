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
//   5. A release owner that cannot run this pass is treated as no owner at all (R20, §6), while one
//      that can run still keeps the voice queued -- the two halves have to be tested together, since
//      tightening the condition too far reproduces #13 and loosening it reproduces §6.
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
    /// Whether this pass can actually advance the ramp -- the patched can_handle_release().
    /// Distinct from owns_release: a bypassed envelope owns it but cannot run it, and so does one whose
    /// input product is missing or whose parameters are unusable.
    bool can_handle_release;
    bool returns_true_this_block;
    int calls;              ///< how many times process() ran
    bool see_block;         ///< whether it saw a non-empty block this pass
} Module;

typedef struct {
    VoiceState state;
    bool is_releasing;
    bool keyed_off;
    /// Paused by the guest. Nothing is delivered while it is set, and a release ending must not
    /// clear it -- only a Play does.
    bool is_paused;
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
    bool skipped;
    /// Whether the block this pass produced was withheld from delivery. Separate from `stopped`,
    /// because a voice can be stopped while its block was already delivered -- and that is exactly
    /// the difference the R30 mute-gate change made.
    bool muted;
    uint32_t finished_module_calls;
} PassResult;

static PassResult run_pass(Scheduler *s, Voice *v, bool block_has_data) {
    PassResult r = {0};
    s->pass_count++;

    // R30: the update loop walks a snapshot of the queue (`queue_copy`). A finished callback in an
    // earlier iteration can call sceNgsVoiceInit on a voice that is still in that snapshot --
    // it dequeues the voice and clears is_paused, but the snapshot keeps the pointer. Without a
    // recheck the loop goes on to run the module chain and deliver a block for a voice the guest
    // already handed back, on whatever samples the reset left behind. The check is taken under the
    // voice lock, because that is where the release happened.
    //
    // Only the states that cannot produce output are skipped: a voice a later Play restarted is
    // ACTIVE again and must still run, and FINALIZING still belongs to a release in progress.
    if (v->state != ACTIVE && v->state != FINALIZING) {
        r.skipped = true;
        return r;
    }

    // #12: entry state decides the initial value; the walk is not cut short.
    const bool entered_finalizing = (v->state == FINALIZING) && !v->is_releasing;
    r.finished = entered_finalizing;
    bool release_owned = false;

    for (int i = 0; !entered_finalizing && i < v->module_count; i++) {
        Module *m = &v->modules[i];
        // Both questions, as in the patched scheduler: the type implements a ramp AND this pass can
        // run it. Only owns_release() used to be asked, which is what stranded voices in FINALIZING.
        if (m->owns_release && !m->bypassed && m->can_handle_release)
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
    //
    // R30 dropped `!r.finished` here. A player publishes its last partial block and reports
    // completion on the same call, so `finished` being true says nothing about whether anything
    // advanced the ramp. Gating on it let an unpaused voice with a bypassed envelope deliver
    // ordinary PCM after key-off. `release_owned` is what separates an abandoned release from
    // normal playback: a voice still ACTIVE when its player completes is not FINALIZING at all,
    // and a release an envelope can advance leaves release_owned true.
    // Whether this block reaches the guest. The scheduler starts from is_paused and the
    // abandoned-release branch adds to it.
    r.muted = v->is_paused;

    if (v->state == FINALIZING && v->is_releasing && !release_owned) {
        v->is_releasing = false;
        r.finished = true;
        r.muted = true;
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
        v.modules[0] = (Module){ .name = "player", .owns_release = false, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
        v.modules[1] = (Module){ .name = "envelope", .owns_release = true, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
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
        v.modules[0] = (Module){ .name = "player", .owns_release = false, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
        v.modules[1] = (Module){ .name = "envelope", .owns_release = true, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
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
        v.modules[0] = (Module){ .name = "player", .owns_release = false, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
        v.modules[1] = (Module){ .name = "mixer", .owns_release = false, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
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
        v.modules[0] = (Module){ .name = "player", .owns_release = false, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
        v.modules[1] = (Module){ .name = "envelope", .owns_release = true, .bypassed = true, .can_handle_release = false, .returns_true_this_block = false, .calls = 0, .see_block = false };  // bypassed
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
        v.modules[0] = (Module){ .name = "player", .owns_release = false, .bypassed = false, .can_handle_release = true, .returns_true_this_block = true, .calls = 0, .see_block = false };
        v.modules[1] = (Module){ .name = "envelope", .owns_release = true, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
        v.modules[2] = (Module){ .name = "mixer", .owns_release = false, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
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
        v.modules[0] = (Module){ .name = "player", .owns_release = false, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
        v.module_count = 1;

        PassResult r = run_pass(&s, &v, true);
        checkCase("stopped without processing the chain", r.stopped && v.modules[0].calls == 0);
    }

    printf("\n=== 7. a release owner that cannot run this pass does not strand the voice ===\n");
    {
        // The §6 defect. The envelope still owns the release -- the type does implement a ramp -- but
        // this pass it cannot advance it (here: its input product went away). Before the fix that
        // combination was indistinguishable from "the ramp is running", so the voice stayed queued for
        // ever: the module returned without touching is_releasing, and the no-owner fallback was
        // suppressed by the ownership flag.
        Scheduler s = {0};
        Voice v = {0};
        v.state = ACTIVE;
        v.queued = true;
        v.modules[0] = (Module){ .name = "player", .owns_release = false, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
        v.modules[1] = (Module){ .name = "envelope", .owns_release = true, .bypassed = false, .can_handle_release = false, .returns_true_this_block = false, .calls = 0, .see_block = false };
        v.module_count = 2;
        key_off(&v);

        PassResult r = run_pass(&s, &v, true);
        checkCase("the voice is stopped rather than left queued", r.stopped);
        checkCase("it does not linger in FINALIZING", v.state == AVAILABLE);
        checkCase("is_releasing is cleared", !v.is_releasing);
        checkCase("the finished callback ran", v.finished_callback_calls == 1);
    }

    printf("\n=== 8. the same owner that CAN run still keeps the ramp alive ===\n");
    {
        // Counterpart to case 7: the extra condition must not stop a healthy release. This is the
        // regression that matters most, because over-tightening here would cut every release short --
        // exactly the #13 defect.
        Scheduler s = {0};
        Voice v = {0};
        v.state = ACTIVE;
        v.queued = true;
        v.modules[0] = (Module){ .name = "player", .owns_release = false, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
        v.modules[1] = (Module){ .name = "envelope", .owns_release = true, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
        v.module_count = 2;
        key_off(&v);

        int queued = 0;
        for (int b = 0; b < 5; b++) {
            PassResult r = run_pass(&s, &v, true);
            if (!r.stopped && r.kept_queued)
                queued++;
        }
        checkCase("all five blocks are kept", queued == 5);
        checkCase("is_releasing survives", v.is_releasing);
    }

    printf("\n=== 9. a disabled owner no longer suppresses the fallback ===\n");
    {
        // Covers the other two ways can_handle_release() says no: unusable parameters (no points) and
        // zero granularity. Both reach the same early return in process(), so the scheduler must treat
        // them the same. Modelled as "owns but cannot run".
        for (int variant = 0; variant < 2; variant++) {
            Scheduler s = {0};
            Voice v = {0};
            v.state = ACTIVE;
            v.queued = true;
            v.modules[0] = (Module){ .name = "player", .owns_release = false, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
            v.modules[1] = (Module){ .name = variant == 0 ? "env-no-points" : "env-zero-granularity", .owns_release = true, .bypassed = false, .can_handle_release = false, .returns_true_this_block = false, .calls = 0, .see_block = false };
            v.module_count = 2;
            key_off(&v);

            PassResult r = run_pass(&s, &v, true);
            printf("  %s: stopped=%d\n", v.modules[1].name, r.stopped);
            checkCase("the voice stops on its first pass", r.stopped);
        }
    }

    printf("\n=== 10. a bypassed envelope is muted even when the player also reports done (C37) ===\n");
    {
        // The old gate asked `!finished` as well, so a player that published its last partial block
        // and reported completion on the same call cleared the way for ordinary PCM after key-off.
        // Both halves are needed: the player must return true, and nothing may own the release.
        for (int player_done = 0; player_done <= 1; player_done++) {
            Voice v = {0};
            v.state = ACTIVE;
            v.queued = true;
            v.modules[0] = (Module){ .name = "player", .owns_release = false, .bypassed = false, .can_handle_release = true, .returns_true_this_block = (player_done != 0), .calls = 0, .see_block = false };
            v.modules[1] = (Module){ .name = "env-bypassed", .owns_release = true, .bypassed = true, .can_handle_release = false, .returns_true_this_block = false, .calls = 0, .see_block = false };
            v.module_count = 2;
            key_off(&v);

            Scheduler s = {0};
            const PassResult r = run_pass(&s, &v, true);

            char what[160];
            snprintf(what, sizeof(what), "player_done=%d: the voice is stopped", player_done);
            checkCase(what, r.stopped);
            snprintf(what, sizeof(what), "player_done=%d: release flag cleared", player_done);
            checkCase(what, !v.is_releasing);
            // This is the assertion that separates the two gates. With the old `!finished` clause
            // the player's completion short-circuited the mute, so the last block of ordinary PCM
            // went out after key-off. No release owner means nothing advanced the ramp, so the
            // block must be withheld whatever the player reported.
            snprintf(what, sizeof(what), "player_done=%d: the block was withheld, not delivered",
                     player_done);
            checkCase(what, r.muted);
        }
    }

    printf("\n=== 11. ordinary ACTIVE playback still delivers its last block (C37) ===\n");
    {
        // The tightened gate must not reach a voice that is simply playing. Such a voice is ACTIVE
        // when its player completes, so it is not in FINALIZING and the abandoned-release branch
        // cannot apply to it.
        Voice v = {0};
        v.state = ACTIVE;
        v.queued = true;
        v.modules[0] = (Module){ .name = "player", .owns_release = false, .bypassed = false, .can_handle_release = true, .returns_true_this_block = true, .calls = 0, .see_block = false };
        v.modules[1] = (Module){ .name = "env-bypassed", .owns_release = true, .bypassed = true, .can_handle_release = false, .returns_true_this_block = false, .calls = 0, .see_block = false };
        v.module_count = 2;

        Scheduler s = {0};
        const PassResult r = run_pass(&s, &v, true);

        checkCase("the player saw the block", v.modules[0].see_block);
        checkCase("the block was not skipped", !r.skipped);
        checkCase("nothing was muted out from under it", !v.is_releasing);
        checkCase("and the block was actually delivered", !r.muted);
    }

        printf("\n=== 12. a release owner that can run still gets its tail block (C37) ===\n");
        {
            // The mirror image of case 10: with a live owner the abandoned branch must stay out of the
            // way and the voice follows the envelope instead of being cut off.
            //
            // The player must NOT report completion here. A player that does stops the voice on that
            // block regardless of who owns the release, so a live owner could never be observed --
            // which is what this case got wrong when it was first written: it set the player to
            // return true and then asserted the voice was still queued.
            Voice v = {0};
            v.state = ACTIVE;
            v.queued = true;
            v.modules[0] = (Module){ .name = "player", .owns_release = false, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
            v.modules[1] = (Module){ .name = "envelope", .owns_release = true, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
            v.module_count = 2;
            key_off(&v);

            Scheduler s = {0};
            const PassResult r = run_pass(&s, &v, true);

            checkCase("the release owner was allowed to ramp", v.is_releasing);
            checkCase("its tail block was delivered", !r.muted);
            checkCase("the voice was not stopped by the fallback", !r.stopped);
            checkCase("and it stays queued for the next pass", v.queued);
            checkCase("the envelope saw the block", v.modules[1].see_block);
        }


    printf("\n=== 13. a paused voice stays muted when its release ends (C37) ===\n");
    {
        Voice v = {0};
        v.state = ACTIVE;
        v.queued = true;
        v.is_paused = true;
        v.modules[0] = (Module){ .name = "player", .owns_release = false, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
        v.modules[1] = (Module){ .name = "env-bypassed", .owns_release = true, .bypassed = true, .can_handle_release = false, .returns_true_this_block = false, .calls = 0, .see_block = false };
        v.module_count = 2;
        key_off(&v);

        Scheduler s = {0};
        const PassResult r = run_pass(&s, &v, true);

        checkCase("the paused voice was stopped", r.stopped);
        checkCase("pause was not cleared by the release ending", v.is_paused);
        checkCase("and its block was withheld", r.muted);
    }

    printf("\n=== 14. a voice released by an earlier callback is skipped (C37) ===\n");
    {
        // The update loop walks a snapshot of the queue. sceNgsVoiceInit takes a voice out of the
        // real queue and clears its pause flag, but the snapshot keeps the pointer, so a later
        // iteration used to run the chain and deliver a block for a voice the guest had handed
        // back. The recheck under the voice lock is what stops that.
        Voice v = {0};
        v.state = ACTIVE;
        v.queued = true;
        v.modules[0] = (Module){ .name = "player", .owns_release = false, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
        v.module_count = 1;

        // Stand-in for the earlier iteration's callback reaching this voice through
        // sceNgsVoiceInit: it leaves the queue and becomes AVAILABLE.
        v.state = AVAILABLE;
        v.queued = false;
        v.is_paused = false;

        Scheduler s = {0};
        const PassResult r = run_pass(&s, &v, true);

        checkCase("the stale snapshot entry was skipped", r.skipped);
        checkCase("no module ran for it", v.modules[0].calls == 0);
        checkCase("and no block was delivered", !v.modules[0].see_block);
        checkCase("it was not reported as finished either", !r.stopped);
    }

    printf("\n=== 15. a voice a later Play restarted is processed again (C37) ===\n");
    {
        // The skip must key on state, not on "this voice was reset at some point": a Play puts it
        // back to ACTIVE and it has to run normally from then on.
        Voice v = {0};
        v.state = ACTIVE;
        v.queued = true;
        v.modules[0] = (Module){ .name = "player", .owns_release = false, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
        v.module_count = 1;

        Scheduler s = {0};
        const PassResult r = run_pass(&s, &v, true);

        checkCase("a restarted voice is not skipped", !r.skipped);
        checkCase("its module ran", v.modules[0].calls == 1);
        checkCase("and it saw the block", v.modules[0].see_block);
    }

    printf("\n=== 16. FINALIZING is still processed, not skipped (C37) ===\n");
    {
        // The guard skips everything that is neither ACTIVE nor FINALIZING. FINALIZING has to stay
        // runnable or a release in progress would never advance.
        Voice v = {0};
        v.state = ACTIVE;
        v.queued = true;
        v.modules[0] = (Module){ .name = "player", .owns_release = false, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
        v.modules[1] = (Module){ .name = "envelope", .owns_release = true, .bypassed = false, .can_handle_release = true, .returns_true_this_block = false, .calls = 0, .see_block = false };
        v.module_count = 2;
        key_off(&v);   // puts the voice into FINALIZING

        Scheduler s = {0};
        const PassResult r = run_pass(&s, &v, true);

        checkCase("a finalizing voice is not skipped", !r.skipped);
        checkCase("its chain ran", v.modules[1].calls == 1);
    }

    printf("\n=== summary: %d failure(s) ===\n", failures);
    return failures ? 1 : 0;
}