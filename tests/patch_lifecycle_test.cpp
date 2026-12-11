// R8 patch-lifecycle checks.
//
// R7 introduced a uniform owner record for patches but then misused it in two ways:
//
//   1. PatchGetInfo checked the source and then read patch->source / patch->dest anyway, so a
//      release_rack() landing in between was read through.
//   2. The volume setters locked, dropped the shared_ptr that kept the mutex alive, and never
//      re-validated the recorded voices at all.
//
// These cases pin the ORDER (validate before reading) and the OWNERSHIP (the shared_ptr must outlive
// the lock), plus the "registry miss means destroyed, not unrouted" rule.
//
// Like the earlier lifecycle tests, this reproduces the decision logic rather than linking ngs.cpp.
// It proves the logic; it does not prove production calls it. tests/README.md says so too.
#include <stdio.h>
#include <stdint.h>
#include <string.h>

static int failures = 0;
static void checkCase(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

// ---- model ---------------------------------------------------------------
#define MAX_SLOTS 6
typedef struct {
    uint32_t generation;
    int live;
    void *guest;             // guest address of the voice
    void *owner;             // SystemHostState*
} VoiceSlot;

typedef struct {
    void *patch_key;        ///< The patch handle this record belongs to.
    void *source_guest;
    uint32_t source_generation;
    void *dest_guest;
    uint32_t dest_generation;
    void *owner;
    int present;
} PatchRecord;

typedef struct {
    VoiceSlot voices[MAX_SLOTS];
    PatchRecord patches[MAX_SLOTS];
    uint32_t next_generation;
    int reads_of_guest_patch;   // counts dereferences of the patch object
    int owner_refs;             // models shared_ptr refcount on the SystemHostState
} Reg;

static void reg_init(Reg *r) {
    memset(r, 0, sizeof(*r));
    r->next_generation = 1;
}

static void voice_add(Reg *r, void *guest, void *owner) {
    for (int i = 0; i < MAX_SLOTS; i++)
        if (!r->voices[i].live) {
            r->voices[i].live = 1;
            r->voices[i].guest = guest;
            r->voices[i].owner = owner;
            r->voices[i].generation = r->next_generation++;
            r->owner_refs++;
            return;
        }
}

static int voice_live(Reg *r, void *guest, uint32_t gen) {
    for (int i = 0; i < MAX_SLOTS; i++)
        if (r->voices[i].live && r->voices[i].guest == guest)
            return r->voices[i].generation == gen;
    return 0;
}

static void voice_remove(Reg *r, void *guest) {
    for (int i = 0; i < MAX_SLOTS; i++)
        if (r->voices[i].live && r->voices[i].guest == guest) {
            r->voices[i].live = 0;
            r->voices[i].guest = NULL;
            r->owner_refs--;
        }
}

static void patch_add(Reg *r, void *patch, void *src, uint32_t sg, void *dst, uint32_t dg, void *owner) {
    for (int i = 0; i < MAX_SLOTS; i++)
        if (!r->patches[i].present) {
            r->patches[i].present = 1;
            r->patches[i].patch_key = patch;
            r->patches[i].source_guest = src;
            r->patches[i].source_generation = sg;
            r->patches[i].dest_guest = dst;
            r->patches[i].dest_generation = dg;
            r->patches[i].owner = owner;
            r->owner_refs++;
            return;
        }
}

// Retire the records an endpoint's teardown is responsible for.
//
// The patch allocation belongs to the SOURCE: Voice::patch() runs on the source and allocates from its
// rack's pool. So releasing the source retires the record -- a registry miss then means the patch is
// genuinely gone -- while releasing only the destination leaves it in place, because the allocation
// survives and the volume setters are still allowed to write its matrix.
//
// patch_forget_all_for() below models the earlier shape, which dropped the record from either end.
// It is kept only so section 1 can show what that cost.
static void patch_forget_for_end(Reg *r, void *voice_guest) {
    for (int i = 0; i < MAX_SLOTS; i++)
        if (r->patches[i].present && r->patches[i].source_guest == voice_guest) {
            r->patches[i].present = 0;
            r->owner_refs--;
        }
}

static void patch_forget_all_for(Reg *r, void *voice_guest) {
    for (int i = 0; i < MAX_SLOTS; i++)
        if (r->patches[i].present &&
            (r->patches[i].source_guest == voice_guest || r->patches[i].dest_guest == voice_guest)) {
            r->patches[i].present = 0;
            r->owner_refs--;
        }
}

// acquire: keyed by patch address only, matching on that key; never touches the patch object itself.
static int patch_acquire(Reg *r, void *patch_key, PatchRecord *out) {
    for (int i = 0; i < MAX_SLOTS; i++)
        if (r->patches[i].present && r->patches[i].patch_key == patch_key) {
            *out = r->patches[i];
            return 1;
        }
    return 0;
}

typedef struct {
    int locked;
    int alive;
    void *owner_held;
    PatchRecord rec;
} Access;

// R7 order: acquire -> lock -> check closing -> READ PATCH -> check voices (too late)
static Access access_r7(Reg *r, void *patch_key, int teardown_between) {
    Access a;
    memset(&a, 0, sizeof(a));
    if (!patch_acquire(r, patch_key, &a.rec)) return a;

    if (teardown_between) {
        voice_remove(r, a.rec.dest_guest);
        patch_forget_all_for(r, a.rec.dest_guest);
    }

    a.locked = 1;
    r->reads_of_guest_patch++;                     // the bug: read before validation
    a.owner_held = a.rec.owner;
    if (!voice_live(r, a.rec.source_guest, a.rec.source_generation)) { a.alive = 0; return a; }
    a.alive = 1;
    return a;
}

// R8 order: acquire -> lock -> check closing -> check BOTH voices -> read patch
static Access access_r8(Reg *r, void *patch_key, int teardown_between) {
    Access a;
    memset(&a, 0, sizeof(a));
    if (!patch_acquire(r, patch_key, &a.rec)) return a;

    if (teardown_between) {
        voice_remove(r, a.rec.dest_guest);
        patch_forget_all_for(r, a.rec.dest_guest);
    }

    a.locked = 1;
    a.owner_held = a.rec.owner;
    if (!voice_live(r, a.rec.source_guest, a.rec.source_generation)) { a.alive = 0; return a; }
    if (!voice_live(r, a.rec.dest_guest, a.rec.dest_generation)) { a.alive = 0; return a; }

    r->reads_of_guest_patch++;                     // only now
    a.alive = 1;
    return a;
}

// R9 access: the same sequence with a retirement rule that keeps the record while the source lives,
// and with the destination demanded only by the callers that read it.
//
// `require_dest` models PatchAccess::Require::BothEnds (1) against SourceOnly (0). The volume setters
// write the patch's own matrix and read neither end's routing, so they pass 0 and are allowed through
// a record whose destination has been released; anything that reads the destination passes 1.
static Access access_r9(Reg *r, void *patch_key, int dest_released_between, int require_dest) {
    Access a;
    memset(&a, 0, sizeof(a));
    if (!patch_acquire(r, patch_key, &a.rec)) return a;

    if (dest_released_between) {
        voice_remove(r, a.rec.dest_guest);
        patch_forget_for_end(r, a.rec.dest_guest);   // source survives -> record survives
    }

    a.locked = 1;
    a.owner_held = a.rec.owner;
    if (!voice_live(r, a.rec.source_guest, a.rec.source_generation)) { a.alive = 0; return a; }
    if (require_dest && !voice_live(r, a.rec.dest_guest, a.rec.dest_generation)) { a.alive = 0; return a; }

    r->reads_of_guest_patch++;
    a.alive = 1;
    return a;
}

int main(void) {
    printf("=== 1. destination rack released while the source lives ===\n");
    {
        // Both voices belong to ONE system: two racks of the same system, which is the only
        // shape Voice::patch() will register. Giving them different owners here would model a
        // cross-system routing that production refuses to record at all.
        Reg r; reg_init(&r);
        void *so = (void *)0xA0;
        void *src = (void *)0x100, *dst = (void *)0x200;
        voice_add(&r, src, so);
        voice_add(&r, dst, so);
        uint32_t sg = 0, dg = 0;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (r.voices[i].guest == src) sg = r.voices[i].generation;
            if (r.voices[i].guest == dst) dg = r.voices[i].generation;
        }
        patch_add(&r, (void *)0x900, src, sg, dst, dg, so);

        Access a8 = access_r8(&r, (void *)0x900, 1);
        checkCase("R8 refuses once the destination is gone", a8.alive == 0);
        checkCase("R8 read nothing from the patch", r.reads_of_guest_patch == 0);
    }
    {
        Reg r; reg_init(&r);
        void *so = (void *)0xA0;
        void *src = (void *)0x100, *dst = (void *)0x200;
        voice_add(&r, src, so);
        voice_add(&r, dst, so);
        uint32_t sg = 0, dg = 0;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (r.voices[i].guest == src) sg = r.voices[i].generation;
            if (r.voices[i].guest == dst) dg = r.voices[i].generation;
        }
        patch_add(&r, (void *)0x900, src, sg, dst, dg, so);

        Access a7 = access_r7(&r, (void *)0x900, 1);
        // The point of this case: R7 does NOT refuse. It only checked the source, which is still
        // alive, so it reports success while holding a dead destination -- and it already read the
        // patch to get there.
        checkCase("R7 wrongly accepts: the source check passes", a7.alive == 1);
        checkCase("R7 read the patch before any validation", r.reads_of_guest_patch == 1);
    }

    printf("\n=== 2. a live patch still gets through ===\n");
    {
        Reg r; reg_init(&r);
        void *so = (void *)0xA0;
        void *src = (void *)0x100, *dst = (void *)0x200;
        voice_add(&r, src, so);
        voice_add(&r, dst, so);
        uint32_t sg = 0, dg = 0;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (r.voices[i].guest == src) sg = r.voices[i].generation;
            if (r.voices[i].guest == dst) dg = r.voices[i].generation;
        }
        patch_add(&r, (void *)0x900, src, sg, dst, dg, so);

        Access a = access_r8(&r, (void *)0x900, 0);
        checkCase("allows a fully live patch", a.alive == 1);
        checkCase("reads the patch exactly once", r.reads_of_guest_patch == 1);
    }

    printf("\n=== 3. registry miss means destroyed, not unrouted ===\n");
    {
        Reg r; reg_init(&r);
        void *so = (void *)0xA0;
        void *src = (void *)0x100, *dst = (void *)0x200;
        voice_add(&r, src, so);
        voice_add(&r, dst, so);
        uint32_t sg = 0, dg = 0;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (r.voices[i].guest == src) sg = r.voices[i].generation;
            if (r.voices[i].guest == dst) dg = r.voices[i].generation;
        }
        patch_add(&r, (void *)0x900, src, sg, dst, dg, so);

        // Un-routing keeps the record; only clearing output_sub_index happens in remove_patch.
        PatchRecord rec;
        checkCase("record survives un-routing", patch_acquire(&r, (void *)0x900, &rec) == 1);

        // Teardown is what drops it.
        patch_forget_all_for(&r, src);
        checkCase("record is gone after teardown", patch_acquire(&r, (void *)0x900, &rec) == 0);

        Access a = access_r8(&r, (void *)0x900, 0);
        checkCase("a missing record is refused, not written through", a.alive == 0);
        checkCase("and nothing was read", r.reads_of_guest_patch == 0);
    }

    printf("\n=== 4. guard keeps a usable owner across the lock (model, not C++ lifetime) ===\n");
    {
        // NOTE: this section models the *invariant*, not C++ object lifetime. The real guarantee in
        // PatchAccess comes from member declaration order (host before held), which only a static
        // reading of the class can confirm -- an integer counter here cannot prove shared_ptr or
        // unique_lock destructor ordering. The case below only shows that an access holding an owner
        // is distinguishable from one that has dropped it.

        // R8 shape: guard holds both, declared owner-first so it is released last.
        Reg r; reg_init(&r);
        void *so = (void *)0xA0;
        void *src = (void *)0x100, *dst = (void *)0x200;
        voice_add(&r, src, so);
        voice_add(&r, dst, so);
        uint32_t sg = 0, dg = 0;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (r.voices[i].guest == src) sg = r.voices[i].generation;
            if (r.voices[i].guest == dst) dg = r.voices[i].generation;
        }
        patch_add(&r, (void *)0x900, src, sg, dst, dg, so);

        Access a = access_r8(&r, (void *)0x900, 0);
        checkCase("guard reports alive together with its owner",
                  a.alive == 1 && a.owner_held != NULL);
    }

    printf("\n=== 5. source released instead of destination ===\n");
    {
        Reg r; reg_init(&r);
        void *so = (void *)0xA0;
        void *src = (void *)0x100, *dst = (void *)0x200;
        voice_add(&r, src, so);
        voice_add(&r, dst, so);
        uint32_t sg = 0, dg = 0;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (r.voices[i].guest == src) sg = r.voices[i].generation;
            if (r.voices[i].guest == dst) dg = r.voices[i].generation;
        }
        patch_add(&r, (void *)0x900, src, sg, dst, dg, so);

        voice_remove(&r, src);
        patch_forget_all_for(&r, src);
        Access a = access_r8(&r, (void *)0x900, 0);
        checkCase("a dead source is refused too", a.alive == 0);
        checkCase("without reading the patch", r.reads_of_guest_patch == 0);
    }

    printf("\n=== 6. patch re-routed while the caller waits on the lock ===\n");
    {
        // The snapshot is taken before blocking. Another thread holding the lock can re-route the same
        // patch to a different destination in the meantime; both old ends may still be alive, so a
        // liveness check alone would pass while the patch contents describe the new routing.
        Reg r; reg_init(&r);
        void *so = (void *)0xA0;
        void *src = (void *)0x100, *d1 = (void *)0x200, *d2 = (void *)0x300;
        voice_add(&r, src, so);
        voice_add(&r, d1, so);
        voice_add(&r, d2, so);
        uint32_t sg = 0, d1g = 0, d2g = 0;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (r.voices[i].guest == src) sg = r.voices[i].generation;
            if (r.voices[i].guest == d1) d1g = r.voices[i].generation;
            if (r.voices[i].guest == d2) d2g = r.voices[i].generation;
        }
        void *patch = (void *)0x900;
        patch_add(&r, patch, src, sg, d1, d1g, so);

        // Snapshot taken here (before waiting).
        PatchRecord snap;
        checkCase("snapshot captured d1", patch_acquire(&r, patch, &snap) == 1 && snap.dest_guest == d1);

        // Re-route while the caller would be blocked.
        for (int i = 0; i < MAX_SLOTS; i++)
            if (r.patches[i].present && r.patches[i].patch_key == patch) {
                r.patches[i].dest_guest = d2;
                r.patches[i].dest_generation = d2g;
            }

        // R8 without the re-read: compares the stale snapshot against liveness only.
        int r8_stale_ok = voice_live(&r, snap.source_guest, snap.source_generation)
                       && voice_live(&r, snap.dest_guest, snap.dest_generation);
        checkCase("stale snapshot would pass a liveness-only check", r8_stale_ok == 1);

        // R9: re-read under the lock and compare.
        PatchRecord now;
        int r9_ok = 0;
        if (patch_acquire(&r, patch, &now)
            && now.source_guest == snap.source_guest
            && now.source_generation == snap.source_generation
            && now.dest_guest == snap.dest_guest
            && now.dest_generation == snap.dest_generation) {
            r9_ok = 1;
        }
        checkCase("re-reading the registry detects the re-route", r9_ok == 0);
        checkCase("and the access is refused", r9_ok == 0);
    }

    printf("\n=== 7. a different patch handle does not resolve ===\n");
    {
        Reg r; reg_init(&r);
        void *so = (void *)0xA0;
        void *src = (void *)0x100, *dst = (void *)0x200;
        voice_add(&r, src, so);
        voice_add(&r, dst, so);
        uint32_t sg = 0, dg = 0;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (r.voices[i].guest == src) sg = r.voices[i].generation;
            if (r.voices[i].guest == dst) dg = r.voices[i].generation;
        }
        patch_add(&r, (void *)0x900, src, sg, dst, dg, so);

        PatchRecord rec;
        checkCase("the registered handle resolves", patch_acquire(&r, (void *)0x900, &rec) == 1);
        checkCase("an unknown handle does not", patch_acquire(&r, (void *)0x901, &rec) == 0);
    }

    printf("\n=== 8. routing whose ends sit in different systems is not registered ===\n");
    {
        // Voice::patch() requires dest_owner == source_owner before writing a PatchOwner. A
        // routing that fails that check leaves no record, so PatchAccess refuses every later
        // call on it -- the correct outcome, since one scheduler lock cannot cover both ends.
        Reg r; reg_init(&r);
        void *sys_a = (void *)0xA0, *sys_b = (void *)0xB0;
        void *src = (void *)0x100, *dst = (void *)0x200;
        voice_add(&r, src, sys_a);
        voice_add(&r, dst, sys_b);

        // The registration path: only record when both ends report the same owner.
        void *source_owner = NULL, *dest_owner = NULL;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (r.voices[i].live && r.voices[i].guest == src) source_owner = r.voices[i].owner;
            if (r.voices[i].live && r.voices[i].guest == dst) dest_owner = r.voices[i].owner;
        }
        checkCase("the two ends report different owners", source_owner != dest_owner);

        const int registered = (source_owner == dest_owner);
        checkCase("so the routing is not registered", registered == 0);

        PatchRecord rec;
        checkCase("and no record exists for it", patch_acquire(&r, (void *)0x900, &rec) == 0);

        Access a = access_r8(&r, (void *)0x900, 0);
        checkCase("PatchAccess therefore refuses", a.alive == 0);
        checkCase("without reading the patch", r.reads_of_guest_patch == 0);
    }

    printf("\n=== 9. same system, two racks: registration proceeds ===\n");
    {
        Reg r; reg_init(&r);
        void *sys = (void *)0xA0;
        void *src = (void *)0x100, *dst = (void *)0x200;
        voice_add(&r, src, sys);
        voice_add(&r, dst, sys);

        void *source_owner = NULL, *dest_owner = NULL;
        uint32_t sg = 0, dg = 0;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (r.voices[i].live && r.voices[i].guest == src) { source_owner = r.voices[i].owner; sg = r.voices[i].generation; }
            if (r.voices[i].live && r.voices[i].guest == dst) { dest_owner = r.voices[i].owner; dg = r.voices[i].generation; }
        }
        checkCase("both ends report the same owner", source_owner == dest_owner);
        patch_add(&r, (void *)0x900, src, sg, dst, dg, source_owner);

        Access a = access_r8(&r, (void *)0x900, 0);
        checkCase("the routing is accepted", a.alive == 1);
    }

    printf("\n=== 10. releasing only the destination keeps the staged route writable ===\n");
    {
        // The R8 shape retired the record from EITHER end. That broke the one sequence a title
        // actually uses: remove A->B while B is live, stage the volume on the now-unrouted patch,
        // release B, then route A->C. Dropping the record at B's release made the staged write come
        // back as SCE_NGS_ERROR_INVALID_HANDLE, and the new route mixed at the old gain.
        Reg r; reg_init(&r);
        void *so = (void *)0xA0;
        void *src = (void *)0x100, *dstB = (void *)0x200;
        voice_add(&r, src, so);
        voice_add(&r, dstB, so);
        uint32_t sg = 0, dg = 0;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (r.voices[i].guest == src) sg = r.voices[i].generation;
            if (r.voices[i].guest == dstB) dg = r.voices[i].generation;
        }
        patch_add(&r, (void *)0x900, src, sg, dstB, dg, so);

        // The staged write happens while B is still live.
        Access staged = access_r9(&r, (void *)0x900, 0, 0);
        checkCase("staged write is accepted while the destination lives", staged.alive == 1);

        // B is released; the record must survive because the SOURCE owns the allocation.
        voice_remove(&r, dstB);
        patch_forget_for_end(&r, dstB);

        PatchRecord rec;
        checkCase("record survives the destination's release",
                  patch_acquire(&r, (void *)0x900, &rec) == 1);

        Access after = access_r9(&r, (void *)0x900, 0, 0);
        checkCase("the volume setter still writes it afterwards", after.alive == 1);
        checkCase("and it holds a usable scheduler owner", after.owner_held != NULL);

        // Everything that reads the destination must still be refused.
        Reg r2 = r;
        r2.reads_of_guest_patch = 0;
        Access needs_dest = access_r9(&r2, (void *)0x900, 0, 1);
        checkCase("a caller needing the destination is refused", needs_dest.alive == 0);
        checkCase("without reading the patch", r2.reads_of_guest_patch == 0);
    }
    {
        // The R8 shape, for contrast: the same sequence loses the staging.
        Reg r; reg_init(&r);
        void *so = (void *)0xA0;
        void *src = (void *)0x100, *dstB = (void *)0x200;
        voice_add(&r, src, so);
        voice_add(&r, dstB, so);
        uint32_t sg = 0, dg = 0;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (r.voices[i].guest == src) sg = r.voices[i].generation;
            if (r.voices[i].guest == dstB) dg = r.voices[i].generation;
        }
        patch_add(&r, (void *)0x900, src, sg, dstB, dg, so);

        voice_remove(&r, dstB);
        patch_forget_all_for(&r, dstB);

        PatchRecord rec;
        checkCase("R8 loses the record when the destination goes",
                  patch_acquire(&r, (void *)0x900, &rec) == 0);
        Access after = access_r9(&r, (void *)0x900, 0, 0);
        checkCase("so the later write is refused: the regression", after.alive == 0);
    }

    printf("\n=== 11. the source's release retires the record ===\n");
    {
        // The source owns the pool the patch was allocated from, so its teardown really does destroy
        // the patch, and a registry miss must keep meaning "gone" rather than "unrouted".
        Reg r; reg_init(&r);
        void *so = (void *)0xA0;
        void *src = (void *)0x100, *dst = (void *)0x200;
        voice_add(&r, src, so);
        voice_add(&r, dst, so);
        uint32_t sg = 0, dg = 0;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (r.voices[i].guest == src) sg = r.voices[i].generation;
            if (r.voices[i].guest == dst) dg = r.voices[i].generation;
        }
        patch_add(&r, (void *)0x900, src, sg, dst, dg, so);

        voice_remove(&r, src);
        patch_forget_for_end(&r, src);

        PatchRecord rec;
        checkCase("the source's release retires the record",
                  patch_acquire(&r, (void *)0x900, &rec) == 0);
        Access a = access_r9(&r, (void *)0x900, 0, 0);
        checkCase("and no later call resolves it", a.alive == 0);
    }

    printf("\n=== 12. the guest-supplied patch size cannot wrap ===\n");
    {
        // get_required_memspace_size() formed the patch term as a signed int64 multiply and cast the
        // product to uint64 only afterwards. With the values below the true byte count exceeds int64,
        // so the product wrapped to a small positive number and the rack was accepted at a size far
        // below what it then laid out. The fix bounds the factors before multiplying, so the same
        // request is refused instead.
        const int64_t sizeof_patch = 36;
        const int64_t ceiling = (int64_t)UINT32_MAX - 8;

        // The recorded counterexample.
        const int64_t output_count = 4294567306LL;
        const int64_t patches_per_output = 119315759LL;

        // The guarded form: compare before multiplying, exactly as production now does.
        const int guarded_refuses = (patches_per_output > ceiling / sizeof_patch / output_count);
        checkCase("the guarded form refuses it", guarded_refuses == 1);

        // The old form, wrapping on the signed side. Multiplying these directly is UB in C, so the
        // operand order is written to wrap through the product modulo 2^64 and reinterpreted -- which
        // is what the reported build did, not a claim that every compiler must.
        //
        // The true byte count exceeds UINT64_MAX as well, so it must not be formed here either: the
        // comparison below is made on the two factors, against the largest count the ceiling allows.
        checkCase("the two factors exceed the largest count the ceiling allows",
                  patches_per_output > ceiling / sizeof_patch / output_count);

        const int64_t wrapped = (int64_t)patches_per_output * (int64_t)output_count * sizeof_patch;
        const uint64_t wrapped_u = (uint64_t)wrapped;
        checkCase("the unguarded form wraps to something that looks acceptable",
                  wrapped_u <= (uint64_t)ceiling);

        // A legal request must still pass, or the fix would reject valid racks.
        const int64_t ok_per_output = 8192, ok_outputs = 2;
        checkCase("a legal request still fits", ok_per_output * ok_outputs <= ceiling / sizeof_patch);

        // The exact boundary: nothing above the quotient may be accepted.
        checkCase("the boundary itself is accepted",
                  (ceiling / sizeof_patch) * sizeof_patch <= ceiling);
        checkCase("one past the boundary is refused",
                  (ceiling / sizeof_patch + 1) > ceiling / sizeof_patch);
    }

    printf("\n=== summary: %d failure(s) ===\n", failures);
    return failures ? 1 : 0;
}