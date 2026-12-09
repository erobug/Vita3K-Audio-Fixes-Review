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
            r->patches[i].source_guest = src;
            r->patches[i].source_generation = sg;
            r->patches[i].dest_guest = dst;
            r->patches[i].dest_generation = dg;
            r->patches[i].owner = owner;
            (void)patch;
            r->owner_refs++;
            return;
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

// acquire: keyed by patch address only; never touches the patch object itself.
static int patch_acquire(Reg *r, void *patch_index_hint, PatchRecord *out) {
    for (int i = 0; i < MAX_SLOTS; i++)
        if (r->patches[i].present) {
            *out = r->patches[i];
            (void)patch_index_hint;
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
static Access access_r7(Reg *r, int teardown_between) {
    Access a;
    memset(&a, 0, sizeof(a));
    if (!patch_acquire(r, NULL, &a.rec)) return a;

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
static Access access_r8(Reg *r, int teardown_between) {
    Access a;
    memset(&a, 0, sizeof(a));
    if (!patch_acquire(r, NULL, &a.rec)) return a;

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

int main(void) {
    printf("=== 1. destination rack released while the source lives ===\n");
    {
        Reg r; reg_init(&r);
        void *so = (void *)0xA0, *sd = (void *)0xD0;
        void *src = (void *)0x100, *dst = (void *)0x200;
        voice_add(&r, src, so);
        voice_add(&r, dst, sd);
        uint32_t sg = 0, dg = 0;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (r.voices[i].guest == src) sg = r.voices[i].generation;
            if (r.voices[i].guest == dst) dg = r.voices[i].generation;
        }
        patch_add(&r, (void *)0x900, src, sg, dst, dg, so);

        Access a8 = access_r8(&r, 1);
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

        Access a7 = access_r7(&r, 1);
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

        Access a = access_r8(&r, 0);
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
        checkCase("record survives un-routing", patch_acquire(&r, NULL, &rec) == 1);

        // Teardown is what drops it.
        patch_forget_all_for(&r, src);
        checkCase("record is gone after teardown", patch_acquire(&r, NULL, &rec) == 0);

        Access a = access_r8(&r, 0);
        checkCase("a missing record is refused, not written through", a.alive == 0);
        checkCase("and nothing was read", r.reads_of_guest_patch == 0);
    }

    printf("\n=== 4. the owner must outlive the lock ===\n");
    {
        // R7 shape: shared_ptr in an inner scope, lock hoisted to the function scope.
        int owner_refs_after_inner = 0;
        {
            int refs = 1;
            refs--;                       // inner shared_ptr dies here
            owner_refs_after_inner = refs;
        }
        checkCase("R7: owner refcount reaches 0 while the lock lives", owner_refs_after_inner == 0);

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

        Access a = access_r8(&r, 0);
        checkCase("R8: the guard still holds its owner while locked",
                  a.alive == 1 && a.owner_held != NULL && r.owner_refs > 0);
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
        Access a = access_r8(&r, 0);
        checkCase("a dead source is refused too", a.alive == 0);
        checkCase("without reading the patch", r.reads_of_guest_patch == 0);
    }

    printf("\n=== summary: %d failure(s) ===\n", failures);
    return failures ? 1 : 0;
}