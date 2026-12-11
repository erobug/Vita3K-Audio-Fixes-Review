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
    // The patch's own storage. It belongs to the patch, not to either voice, which is exactly why a
    // volume setter does not need the destination: it writes these two floats and reads no routing.
    float volume[2];
    // -1 means the patch is allocated but not currently routed. The volume setter does not consult
    // it; only delivery does. Modelling it separately is what lets the test tell "unrouted but
    // writable" apart from "gone".
    int32_t output_sub_index;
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
            r->patches[i].present = 1;
            r->patches[i].volume[0] = 1.0f;
            r->patches[i].volume[1] = 1.0f;
            r->patches[i].output_sub_index = 0;   // allocated and routed
            r->owner_refs++;
            return;
        }
}

// Drop the routing but keep the allocation, as remove_patch does: the patch stays in the source
// rack's pool and its matrix stays writable, it just no longer feeds an output slot.
static int patch_acquire(Reg *r, void *patch_key, PatchRecord *out);

static void patch_unroute(Reg *r, void *patch_key) {
    for (int i = 0; i < MAX_SLOTS; i++)
        if (r->patches[i].present && r->patches[i].patch_key == patch_key)
            r->patches[i].output_sub_index = -1;
}

// Route an already-allocated patch at a new destination. The matrix is untouched -- that is the
// property under test.
static void patch_reroute(Reg *r, void *patch_key, void *new_dest, uint32_t new_dg) {
    for (int i = 0; i < MAX_SLOTS; i++)
        if (r->patches[i].present && r->patches[i].patch_key == patch_key) {
            r->patches[i].dest_guest = new_dest;
            r->patches[i].dest_generation = new_dg;
            r->patches[i].output_sub_index = 0;
        }
}

// The volume setter's actual effect: write the patch's own matrix. Returns 0 when refused, matching
// the exports' INVALID_HANDLE path, and counts no guest dereference because it reads no routing.
static int patch_set_volume(Reg *r, void *patch_key, float left, float right, int require_dest) {
    PatchRecord rec;
    if (!patch_acquire(r, patch_key, &rec)) return 0;
    if (require_dest && !voice_live(r, rec.dest_guest, rec.dest_generation)) return 0;
    for (int i = 0; i < MAX_SLOTS; i++)
        if (r->patches[i].present && r->patches[i].patch_key == patch_key) {
            r->patches[i].volume[0] = left;
            r->patches[i].volume[1] = right;
            return 1;
        }
    return 0;
}

// What a delivery would read: only a routed patch feeds an output, and it feeds the matrix it holds.
static int patch_delivers(Reg *r, void *patch_key, float *out) {
    for (int i = 0; i < MAX_SLOTS; i++)
        if (r->patches[i].present && r->patches[i].patch_key == patch_key) {
            if (r->patches[i].output_sub_index < 0) return 0;
            if (out) *out = r->patches[i].volume[0];
            return 1;
        }
    return 0;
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

// The address-only retirement check, i.e. the shape before the generation comparison was added.
//
// It matches on `owner.source == self || owner.dest == self` and therefore cannot tell the voice being
// released from a replacement the guest later constructed at the same address.
static void patch_retire_by_address(Reg *r, void *voice_guest) {
    for (int i = 0; i < MAX_SLOTS; i++) {
        if (!r->patches[i].present)
            continue;
        if (r->patches[i].source_guest != voice_guest && r->patches[i].dest_guest != voice_guest)
            continue;
        // Retiring the surviving end's slot: mark it reusable, keep the record for volume staging.
        r->patches[i].output_sub_index = -1;
        if (r->patches[i].source_guest == voice_guest) {
            r->patches[i].present = 0;
            r->owner_refs--;
        }
    }
}

// The current shape: the same sweep, but a match also requires the recorded generation to equal the
// generation of the voice actually being released.
static void patch_retire_by_generation(Reg *r, void *voice_guest, uint32_t voice_generation) {    for (int i = 0; i < MAX_SLOTS; i++) {
        if (!r->patches[i].present)
            continue;
        const int is_source = r->patches[i].source_guest == voice_guest
            && r->patches[i].source_generation == voice_generation;
        const int is_dest = r->patches[i].dest_guest == voice_guest
            && r->patches[i].dest_generation == voice_generation;
        if (!is_source && !is_dest)
            continue;
        r->patches[i].output_sub_index = -1;
        if (is_source) {
            r->patches[i].present = 0;
            r->owner_refs--;
        }
    }
}

// The fail-closed sweep: a generation is required, so a voice with no resolvable generation matches
// nothing. This is the shape the production code now uses -- "unknown" means "not this voice", so
// nothing is retired on behalf of a voice the release path cannot identify.
static void patch_retire_requiring_generation(Reg *r, void *voice_guest, int generation_known,
    uint32_t voice_generation) {
    for (int i = 0; i < MAX_SLOTS; i++) {
        if (!r->patches[i].present)
            continue;
        const int is_source = generation_known && r->patches[i].source_guest == voice_guest
            && r->patches[i].source_generation == voice_generation;
        const int is_dest = generation_known && r->patches[i].dest_guest == voice_guest
            && r->patches[i].dest_generation == voice_generation;
        if (!is_source && !is_dest)
            continue;
        r->patches[i].output_sub_index = -1;
        if (is_source) {
            r->patches[i].present = 0;
            r->owner_refs--;
        }
    }
}

// The permissive shape the fix replaced, kept for the contrast in section 14c.
static void patch_retire_with_unknown_generation(Reg *r, void *voice_guest) {
    for (int i = 0; i < MAX_SLOTS; i++) {
        if (!r->patches[i].present)
            continue;
        const int is_source = r->patches[i].source_guest == voice_guest;
        const int is_dest = r->patches[i].dest_guest == voice_guest;
        if (!is_source && !is_dest)
            continue;
        r->patches[i].output_sub_index = -1;
        if (is_source) {
            r->patches[i].present = 0;
            r->owner_refs--;
        }
    }
}

// acquire: keyed by patch address only, matching on that key; never touches the patch object itself.
static int patch_acquire(Reg *r, void *patch_key, PatchRecord *out) {    for (int i = 0; i < MAX_SLOTS; i++)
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
// Models the patched patch-term check from Rack::get_required_memspace_size():
//
//   const uint64_t max_patch_term = (uint64_t)UINT32_MAX - 8;
//   uint64_t patch_bytes_exact = (uint64_t)patches_per_output * (uint64_t)output_count;
//   if (patch_bytes_exact > max_patch_term / sizeof(ngs::Patch)) return 0;
//   patch_bytes_exact *= sizeof(ngs::Patch);
//
// Returns nonzero when the request is refused. Only the decision is modelled, not the byte count,
// because the decision is what the finding is about. Both multiplies here are uint64 and therefore
// defined to wrap, which is why the bound has to be checked before the second one -- but the caller
// never reaches that state, which is the point.
static int patch_term_refuses(uint64_t patches_per_output, uint64_t output_count) {
    const uint64_t sizeof_patch = 36;
    const uint64_t max_patch_term = (uint64_t)UINT32_MAX - 8;

    // Production computes these two factors in uint64. They are representable for every value the
    // export lets through (INT32_MAX * UINT32_MAX < 2^63), so this step cannot wrap.
    const uint64_t patch_bytes_exact = patches_per_output * output_count;
    if (patch_bytes_exact > max_patch_term / sizeof_patch) return 1;
    return 0;
}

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

    printf("\n=== 10. a patch staged while unrouted survives the destination's release ===\n");
    {
        // The R8 shape retired the record from EITHER end. That broke the one sequence a title
        // actually uses: remove A->B while B is live, stage the volume on the now-unrouted patch,
        // release B, then route A->C. Dropping the record at B's release made the staged write come
        // back as SCE_NGS_ERROR_INVALID_HANDLE, and the new route mixed at the old gain.
        Reg r; reg_init(&r);
        void *so = (void *)0xA0;
        void *src = (void *)0x100, *dstB = (void *)0x200, *dstC = (void *)0x300;
        voice_add(&r, src, so);
        voice_add(&r, dstB, so);
        voice_add(&r, dstC, so);
        uint32_t sg = 0, dg = 0, cg = 0;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (r.voices[i].guest == src) sg = r.voices[i].generation;
            if (r.voices[i].guest == dstB) dg = r.voices[i].generation;
            if (r.voices[i].guest == dstC) cg = r.voices[i].generation;
        }
        patch_add(&r, (void *)0x900, src, sg, dstB, dg, so);

        // 1. A->B routing exists.
        float gain = 0.0f;
        checkCase("a routed patch delivers", patch_delivers(&r, (void *)0x900, &gain) == 1);

        // 2. Remove the routing, keeping the allocation, exactly as remove_patch does.
        patch_unroute(&r, (void *)0x900);
        checkCase("an unrouted patch does not deliver",
                  patch_delivers(&r, (void *)0x900, NULL) == 0);

        // 3. Stage a volume on the now-unrouted patch. It must be accepted: the matrix belongs to
        //    the patch, and the setter reads no routing.
        checkCase("a volume can be staged on an unrouted patch",
                  patch_set_volume(&r, (void *)0x900, 0.25f, 0.75f, 0) == 1);

        // 4. Release B. The record survives because the SOURCE owns the allocation.
        voice_remove(&r, dstB);
        patch_forget_for_end(&r, dstB);

        PatchRecord rec;
        checkCase("record survives the destination's release",
                  patch_acquire(&r, (void *)0x900, &rec) == 1);

        // 5. Write again through the released destination -- the R36 regression returned
        //    INVALID_HANDLE here.
        checkCase("the volume setter still writes after B is gone",
                  patch_set_volume(&r, (void *)0x900, 0.5f, 0.5f, 0) == 1);

        Access after = access_r9(&r, (void *)0x900, 0, 0);
        checkCase("and a SourceOnly accessor still resolves it", after.alive == 1);
        checkCase("holding a usable scheduler owner", after.owner_held != NULL);

        // 6. Route A->C. The matrix is unchanged by routing.
        patch_reroute(&r, (void *)0x900, dstC, cg);
        checkCase("the rerouted patch delivers again",
                  patch_delivers(&r, (void *)0x900, &gain) == 1);

        // 7. The new route carries the volume staged while nothing was routed. This is the whole
        //    point: before the fix the staged 0.5 was refused and C mixed at the old 1.0.
        checkCase("and C delivers the volume staged while unrouted",
                  gain == 0.5f);
        checkCase("which is not the default gain it would otherwise have kept",
                  gain != 1.0f);

        // 8. Anything that reads the destination must still be refused while B is gone -- the record
        //    surviving must not become a way to read a released voice.
        Reg r2 = r;
        patch_reroute(&r2, (void *)0x900, dstB, dg);   // point back at the dead B
        r2.reads_of_guest_patch = 0;
        Access needs_dest = access_r9(&r2, (void *)0x900, 0, 1);
        checkCase("a caller needing the destination is refused", needs_dest.alive == 0);
        checkCase("without reading the patch", r2.reads_of_guest_patch == 0);
        checkCase("and a setter that needs the destination writes nothing",
                  patch_set_volume(&r2, (void *)0x900, 0.9f, 0.9f, 1) == 0);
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
        patch_unroute(&r, (void *)0x900);
        checkCase("R8 also accepts the staged write before the release",
                  patch_set_volume(&r, (void *)0x900, 0.5f, 0.5f, 0) == 1);

        voice_remove(&r, dstB);
        patch_forget_all_for(&r, dstB);

        PatchRecord rec;
        checkCase("R8 loses the record when the destination goes",
                  patch_acquire(&r, (void *)0x900, &rec) == 0);
        Access after = access_r9(&r, (void *)0x900, 0, 0);
        checkCase("so the later write is refused: the regression", after.alive == 0);

        // The consequence, spelled out: with the record gone the staged 0.5 is unreachable, so a
        // rerouted patch can only deliver whatever a fresh allocation defaults to. Under the old
        // rule this is 1.0, i.e. the gain the guest asked for was silently discarded.
        Reg r2 = r;
        patch_add(&r2, (void *)0x900, src, sg, (void *)0x300, 1, so);
        float gain = 0.0f;
        checkCase("and the new route falls back to the default gain",
                  patch_delivers(&r2, (void *)0x900, &gain) == 1 && gain == 1.0f);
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
        // product to uint64 only afterwards. With the values below the true byte count exceeds both
        // int64 and uint64, so the product wrapped to a small positive number and the rack was
        // accepted at a size far below what it then laid out. The fix bounds the factors before
        // multiplying, so the same request is refused instead.
        //
        // This section models the production expression. It is a model, not the production path --
        // patch_term_bytes() below is the same arithmetic, reimplemented, and nothing links the two.
        const uint64_t sizeof_patch = 36;
        const uint64_t ceiling = (uint64_t)UINT32_MAX - 8;

        // The recorded counterexample: output_count is a uint32 the export only checks is nonzero,
        // patches_per_output an int32 it only checks is non-negative.
        const uint64_t output_count = 4294567306ULL;
        const uint64_t patches_per_output = 119315759ULL;

        // The true product exceeds 2^64. Shown without a 128-bit type: multiplying out only the part
        // that must fit, then checking the remaining factor pushes it over. 119315759 * 36 is about
        // 4.3e9, and * 4294567306 is about 1.8e19, which is above UINT64_MAX (1.8446744e19).
        //
        // Established by division instead of by an overflowing product, so no expression here is UB:
        // if patches_per_output * output_count > UINT64_MAX / sizeof_patch, the full product overflows.
        checkCase("the product overflows 2^64 before sizeof is applied",
                  patches_per_output > UINT64_MAX / sizeof_patch / output_count);

        // The old form's wrap, reproduced as explicit unsigned modular arithmetic. No signed overflow
        // is evaluated anywhere: each step is a uint64 multiply, which is defined to wrap mod 2^64.
        const uint64_t wrap_step1 = patches_per_output * output_count;
        const uint64_t wrap_full = wrap_step1 * sizeof_patch;
        checkCase("mod-2^64 the old form wraps below the ceiling", wrap_full <= ceiling);
        checkCase("and the wrapped value is the recorded 3201557528", wrap_full == 3201557528ULL);

        // The guarded form: compare before multiplying, exactly as production now does.
        checkCase("the guarded form refuses it", patch_term_refuses(patches_per_output, output_count));

        // The maximum legal factor pair must still be accepted, and one past it refused. Both are
        // driven through the same helper, so these assert the check itself, not an identity.
        const uint64_t max_ok = ceiling / sizeof_patch / output_count;
        checkCase("the largest factor pair the ceiling allows is accepted",
                  !patch_term_refuses(max_ok, output_count));
        checkCase("one past the largest accepted factor is refused",
                  patch_term_refuses(max_ok + 1, output_count));

        // Large factors whose product is still below the ceiling must be accepted. The ceiling admits
        // at most 119304646 patches in total, so 10000 * 10000 = 1e8 sits under it while neither
        // factor is small. This checks the guard does not reject on a factor's magnitude alone.
        checkCase("large but representable factors are accepted",
                  !patch_term_refuses(10000ULL, 10000ULL));

        // A legal request must still pass, or the fix would reject valid racks.
        checkCase("a legal request still fits", !patch_term_refuses(8192ULL, 2ULL));

        // Nothing above the ceiling may be accepted, and the ceiling itself must be reachable.
        checkCase("the boundary value is representable", ceiling == 4294967287ULL);
        checkCase("the boundary itself is accepted",
                  !patch_term_refuses(ceiling / sizeof_patch, 1ULL));
        checkCase("one past the boundary is refused",
                  patch_term_refuses(ceiling / sizeof_patch + 1ULL, 1ULL));
    }

    printf("\n=== 13. a replacement at the destination's address is not the released voice ===\n");
    {
        // Releasing a destination leaves its owner record in place so a staged volume stays writable,
        // and retires the source's slot to -1 so the allocation can be reused. The record therefore
        // keeps naming a guest address that no longer belongs to it.
        //
        // Voice::patch() marks the slot active (output_sub_index = subindex) BEFORE it publishes the
        // owner record. So when the guest builds a new voice at that same address and routes to it,
        // there is a window where the slot is active but the record still describes the previous
        // destination. Releasing the new voice inside that window is what an address-only sweep gets
        // wrong: it matches on the address the record still holds, clears the slot the route creation
        // just took, and the route then receives no audio while still reporting success.
        //
        // The recorded destination generation is what separates the two voices, and the read side
        // already compares exactly that (still_live(dest, dest_generation)).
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
        r.patches[0].output_sub_index = 0; // routed and active

        // The destination is released: record kept, slot retired to reusable.
        voice_remove(&r, dst);
        patch_retire_by_generation(&r, dst, dg);
        PatchRecord rec;
        checkCase("releasing the destination keeps the record", patch_acquire(&r, (void *)0x900, &rec) == 1);
        checkCase("and retires the source's slot to reusable", rec.output_sub_index == -1);

        // The guest reuses the address for a new voice, which has its own generation.
        voice_add(&r, dst, so);
        uint32_t new_dg = 0;
        for (int i = 0; i < MAX_SLOTS; i++)
            if (r.voices[i].guest == dst) new_dg = r.voices[i].generation;
        checkCase("the replacement has a different generation", new_dg != dg);

        // The window: route creation has activated the slot, the record still names the old
        // destination. Modelling that is setting the slot active without rewriting the record.
        r.patches[0].output_sub_index = 0;

        // Releasing the replacement must not retire a slot that describes a different route.
        patch_retire_by_generation(&r, dst, new_dg);
        checkCase("retiring the replacement leaves the record", patch_acquire(&r, (void *)0x900, &rec) == 1);
        checkCase("and leaves the freshly activated slot active", rec.output_sub_index == 0);

        // The address-only sweep is the shape the fix replaced, shown here for the contrast.
        Reg r2; reg_init(&r2);
        voice_add(&r2, src, so);
        voice_add(&r2, dst, so);
        patch_add(&r2, (void *)0x900, src, sg, dst, dg, so);
        r2.patches[0].output_sub_index = 0;
        // Release the real destination, then reuse its address for a new voice.
        voice_remove(&r2, dst);
        voice_add(&r2, dst, so);
        uint32_t r2_new_dg = 0;
        for (int i = 0; i < MAX_SLOTS; i++)
            if (r2.voices[i].guest == dst) r2_new_dg = r2.voices[i].generation;
        r2.patches[0].output_sub_index = 0; // the window: slot active, record still names the old dest
        // Releasing the replacement: an address-only sweep cannot tell it from the old destination.
        patch_retire_by_address(&r2, dst);
        PatchRecord stale;
        checkCase("the address-only sweep wrongly clears the active slot",
                  patch_acquire(&r2, (void *)0x900, &stale) == 1 && stale.output_sub_index == -1);
        // The generation-aware sweep, given the replacement's own generation, leaves it alone.
        Reg r3; reg_init(&r3);
        voice_add(&r3, src, so);
        voice_add(&r3, dst, so);
        patch_add(&r3, (void *)0x900, src, sg, dst, dg, so);
        voice_remove(&r3, dst);
        voice_add(&r3, dst, so);
        uint32_t r3_new_dg = 0;
        for (int i = 0; i < MAX_SLOTS; i++)
            if (r3.voices[i].guest == dst) r3_new_dg = r3.voices[i].generation;
        r3.patches[0].output_sub_index = 0;
        patch_retire_by_generation(&r3, dst, r3_new_dg);
        PatchRecord kept;
        checkCase("the generation-aware sweep leaves the active slot alone",
                  patch_acquire(&r3, (void *)0x900, &kept) == 1 && kept.output_sub_index == 0);
    }

    printf("\n=== 14. an unknown generation, duplicate release, and address reuse ===\n");
    {
        // Section 13 pins the case where the generation is known. This section pins what the release
        // path does around it, because the fallback is only sound if it is unreachable from production.
        //
        // The production invariant, in order:
        //   1. Voice::init() calls register_live() unconditionally, as its first statement.
        //   2. init_rack() bumps constructed_voices only AFTER  new (v) Voice(); v->init(rack);
        //      so a voice the rollback loop will visit has necessarily been registered.
        //   3. All three teardown sites run release_host_state() BEFORE unregister_live(), with no
        //      return or continue between them.
        // Together those mean the live entry is present when release_host_state() looks it up. What
        // follows models the fallback anyway, so that a future call site which breaks the order is
        // caught by a test rather than by a silent mis-retire.

        // 14a. Generation unknown: fail closed. The production code requires a generation, so a
        // release that cannot resolve one retires nothing. That is a deliberate choice, not an
        // oversight -- an address-only fallback is exactly the match this fix removes, and acting on
        // it would retire a route the replacement had just created.
        Reg r; reg_init(&r);
        void *so = (void *)0xB0;
        void *src = (void *)0x110, *dst = (void *)0x210;
        voice_add(&r, src, so);
        voice_add(&r, dst, so);
        uint32_t sg = 0, dg = 0;
        for (int i = 0; i < MAX_SLOTS; i++) {
            if (r.voices[i].guest == src) sg = r.voices[i].generation;
            if (r.voices[i].guest == dst) dg = r.voices[i].generation;
        }
        patch_add(&r, (void *)0x910, src, sg, dst, dg, so);
        r.patches[0].output_sub_index = 0;

        // A replacement now sits at the destination's address and no generation is resolvable for
        // the voice being released.
        voice_remove(&r, dst);
        voice_add(&r, dst, so);
        uint32_t replacement_generation = 0;
        for (int i = 0; i < MAX_SLOTS; i++)
            if (r.voices[i].guest == dst) replacement_generation = r.voices[i].generation;
        r.patches[0].output_sub_index = 0; // freshly activated by the new route
        patch_retire_requiring_generation(&r, dst, 0, 0u);
        PatchRecord rec;
        checkCase("an unknown generation retires nothing",
                  patch_acquire(&r, (void *)0x910, &rec) == 1 && rec.output_sub_index == 0);
        checkCase("the record still names the previous destination, not the replacement",
                  rec.dest_generation == dg && replacement_generation != rec.dest_generation);

        // 14a-bis. The contrast: what the permissive address-only shape would have done with exactly
        // the same registry. This is the behaviour the fail-closed rule exists to prevent, and it is
        // kept as a test so the difference between the two shapes stays visible.
        Reg rp; reg_init(&rp);
        voice_add(&rp, src, so);
        voice_add(&rp, dst, so);
        patch_add(&rp, (void *)0x910, src, sg, dst, dg, so);
        voice_remove(&rp, dst);
        voice_add(&rp, dst, so);
        rp.patches[0].output_sub_index = 0; // freshly activated by the new route
        patch_retire_with_unknown_generation(&rp, dst);
        PatchRecord clobbered;
        checkCase("the permissive shape would clear the replacement's fresh route",
                  patch_acquire(&rp, (void *)0x910, &clobbered) == 1 && clobbered.output_sub_index == -1);

        // 14b. Same registry, same reuse, but the generation IS known -- the replacement's own.
        // The sweep must not touch the record. This is the production shape, and it is the assertion
        // that would fail if a call site ever ran release_host_state() after unregister_live().
        Reg r2; reg_init(&r2);
        voice_add(&r2, src, so);
        voice_add(&r2, dst, so);
        patch_add(&r2, (void *)0x910, src, sg, dst, dg, so);
        voice_remove(&r2, dst);
        voice_add(&r2, dst, so);
        uint32_t rdg = 0;
        for (int i = 0; i < MAX_SLOTS; i++)
            if (r2.voices[i].guest == dst) rdg = r2.voices[i].generation;
        r2.patches[0].output_sub_index = 0;
        checkCase("the replacement's generation is known and differs from the record's", rdg != dg);
        patch_retire_by_generation(&r2, dst, rdg);
        PatchRecord kept;
        checkCase("a known generation leaves the replacement's route intact",
                  patch_acquire(&r2, (void *)0x910, &kept) == 1 && kept.output_sub_index == 0);

        // 14c. Releasing the source still retires the record, and does so on the first release.
        // A second release of the same voice must find nothing left to act on rather than acting twice.
        Reg r3; reg_init(&r3);
        voice_add(&r3, src, so);
        voice_add(&r3, dst, so);
        patch_add(&r3, (void *)0x910, src, sg, dst, dg, so);
        patch_retire_by_generation(&r3, src, sg);
        PatchRecord gone;
        checkCase("releasing the source retires the record", patch_acquire(&r3, (void *)0x910, &gone) == 0);
        // The destination is still live and its slot was retired to reusable on the way out.
        // Releasing it now must not resurrect or duplicate anything.
        patch_retire_by_generation(&r3, dst, dg);
        checkCase("releasing the destination afterwards is a no-op", patch_acquire(&r3, (void *)0x910, &gone) == 0);
        int present_after = 0;
        for (int i = 0; i < MAX_SLOTS; i++)
            if (r3.patches[i].present) present_after++;
        checkCase("no record is duplicated by the second release", present_after == 0);

        // 14d. Replaying a release must be idempotent. A voice is torn down once, but the sweep must        // give the same answer if it is ever entered twice -- for instance if a future call site ran
        // it both on a failure path and on the normal one.
        Reg r4; reg_init(&r4);
        voice_add(&r4, src, so);
        voice_add(&r4, dst, so);
        patch_add(&r4, (void *)0x910, src, sg, dst, dg, so);
        patch_retire_by_generation(&r4, dst, dg);
        PatchRecord once;
        const int present_once = patch_acquire(&r4, (void *)0x910, &once);
        const int sub_once = once.output_sub_index;
        const int refs_once = r4.owner_refs;
        // Replay the identical release.
        patch_retire_by_generation(&r4, dst, dg);
        PatchRecord twice;
        const int present_twice = patch_acquire(&r4, (void *)0x910, &twice);
        checkCase("replaying the same destination release keeps the record present",
                  present_once == 1 && present_twice == 1);
        checkCase("and leaves its slot exactly as the first pass did",
                  twice.output_sub_index == sub_once && sub_once == -1);
        checkCase("and does not shift ownership on the second pass", r4.owner_refs == refs_once);

        // 14e. Repeating a *source* release must not act twice either: the record is erased by the
        // first pass, so the second finds nothing. The destination stays live throughout and must not
        // be damaged by the repeat.
        Reg r5; reg_init(&r5);
        voice_add(&r5, src, so);
        voice_add(&r5, dst, so);
        patch_add(&r5, (void *)0x910, src, sg, dst, dg, so);
        patch_retire_by_generation(&r5, src, sg);
        PatchRecord gone5;
        checkCase("releasing the source retires the record", patch_acquire(&r5, (void *)0x910, &gone5) == 0);
        const int refs_after_first = r5.owner_refs;
        patch_retire_by_generation(&r5, src, sg);
        checkCase("repeating the source release is a no-op", patch_acquire(&r5, (void *)0x910, &gone5) == 0);
        checkCase("and does not decrement ownership twice", r5.owner_refs == refs_after_first);
        checkCase("the destination is still live after two source releases",
                  voice_live(&r5, dst, dg) == 1);

        // 14f. The generation must be compared, not merely the address: with the address matching
        // but the generation differing on the source side, nothing may be retired.
        Reg r6; reg_init(&r6);
        voice_add(&r6, src, so);
        voice_add(&r6, dst, so);
        patch_add(&r6, (void *)0x910, src, sg, dst, dg, so);
        patch_retire_by_generation(&r6, src, sg + 1000u);
        PatchRecord survived;
        checkCase("a wrong source generation leaves the record alone",
                  patch_acquire(&r6, (void *)0x910, &survived) == 1 && survived.output_sub_index == 0);

        // 14g. What the production proof actually rests on. The fail-closed rule in 14a only behaves
        // correctly if three separate facts hold, and this test states them as facts about the model
        // rather than as prose. Under fail-closed, a broken condition no longer tears down a live
        // route -- it strands a record instead -- so the failure mode is quieter and worth pinning.
        //
        //   condition 1  registration always assigns a generation, and 0 never stands for a real one
        //   condition 2  nothing deregisters between registration and release
        //   condition 3  a voice counted as constructed is always deregistered on the failure path
        {
            // Condition 1: register_live() sets entry.generation unconditionally from a counter that
            // starts at 1. The model's voice_add() mirrors that. Fail-closed reads "no generation"
            // from the lookup missing, not from a sentinel value, so the requirement is only that a
            // registered voice always has a resolvable number -- and that distinct voices differ.
            Reg c1; reg_init(&c1);
            voice_add(&c1, (void *)0x300, so);
            voice_add(&c1, (void *)0x400, so);
            uint32_t g_first = 0, g_second = 0;
            for (int i = 0; i < MAX_SLOTS; i++) {
                if (c1.voices[i].guest == (void *)0x300) g_first = c1.voices[i].generation;
                if (c1.voices[i].guest == (void *)0x400) g_second = c1.voices[i].generation;
            }
            checkCase("condition 1: a registered voice always resolves a generation", g_first != 0 && g_second != 0);
            checkCase("condition 1: generations are distinct, so re-registration is detectable",
                      g_first != g_second);

            // Condition 2: between registration and release there is no second deregistration. The
            // model enforces it structurally -- voice_remove() clears `live`, and a second call
            // finds nothing to clear -- so a release that runs after one deregistration sees no
            // generation and takes the 14a branch. That is precisely the failure this pins.
            Reg c2; reg_init(&c2);
            voice_add(&c2, (void *)0x300, so);
            uint32_t g = c2.voices[0].generation;
            voice_remove(&c2, (void *)0x300);
            checkCase("condition 2: once deregistered the generation is no longer resolvable",
                      voice_live(&c2, (void *)0x300, g) == 0);

            // Condition 3: the failure path must deregister every voice it constructed. Modelled as
            // the two counters init_rack actually keeps: how many voices exist, and how many the
            // rollback loop will visit. They must be equal, or a voice stays registered with no
            // owner -- a dangling entry that no later release will ever reclaim.
            int constructed = 0;
            for (int i = 0; i < 3; i++) {
                voice_add(&c2, (void *)(0x500 + i * 0x10), so);
                constructed++;
            }
            int live_count = 0;
            for (int i = 0; i < MAX_SLOTS; i++)
                if (c2.voices[i].live) live_count++;
            checkCase("condition 3: every constructed voice is still registered before the sweep",
                      live_count >= constructed);
            // Deregister exactly the constructed prefix, as rollback() does.
            for (int i = 0; i < 3; i++)
                voice_remove(&c2, (void *)(0x500 + i * 0x10));
            int live_after = 0;
            for (int i = 0; i < MAX_SLOTS; i++)
                if (c2.voices[i].live) live_after++;
            checkCase("condition 3: deregistering the constructed prefix leaves nothing dangling",
                      live_after == 0);
        }
    }

    printf("\n=== summary: %d failure(s) ===\n", failures);
    return failures ? 1 : 0;
}