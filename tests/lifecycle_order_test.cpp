// R6 lifecycle checks.
//
// The R5 review's point was that a registry which validates a guest pointer and then dereferences it
// protects nothing. These cases exercise the ORDER rather than the outcome: the window that matters
// is between "look up the owner" and "take the lock", and a teardown landing there must not be read
// through.
//
// Like the R5 tests, this reproduces the decision logic. It proves the logic; it does not prove the
// production code calls it. Said plainly in tests/README.md too.
#include <stdio.h>
#include <stdint.h>
#include <string.h>

static int failures = 0;
static void check(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

// ---- modelled registry ---------------------------------------------------
#define MAX_SLOTS 8
typedef struct {
    uint32_t generation;
    void *owner;          // stands in for shared_ptr<SystemHostState>
    int live;
    void *guest_object;   // stands in for the guest Voice/Rack; NULL once freed
} SlotEntry;

typedef struct {
    SlotEntry slots[MAX_SLOTS];
    uint32_t next_generation;
    int reads_of_guest_memory; // incremented if anything dereferences guest_object
} Registry;

static void registry_init(Registry *r) { memset(r, 0, sizeof(*r)); r->next_generation = 1; }

static int registry_add(Registry *r, void *guest, void *owner) {
    for (int i = 0; i < MAX_SLOTS; i++) {
        if (!r->slots[i].live) {
            r->slots[i].live = 1;
            r->slots[i].guest_object = guest;
            r->slots[i].owner = owner;
            r->slots[i].generation = r->next_generation++;
            return i;
        }
    }
    return -1;
}

// Mirrors acquire_owner: keyed by address only, never dereferences the guest object.
static int registry_acquire(Registry *r, void *guest, uint32_t *gen, void **owner) {
    for (int i = 0; i < MAX_SLOTS; i++) {
        if (r->slots[i].live && r->slots[i].guest_object == guest) {
            *gen = r->slots[i].generation;
            *owner = r->slots[i].owner;
            return 1;
        }
    }
    return 0;
}

static void registry_remove(Registry *r, void *guest) {
    for (int i = 0; i < MAX_SLOTS; i++)
        if (r->slots[i].live && r->slots[i].guest_object == guest) {
            r->slots[i].live = 0;
            r->slots[i].guest_object = NULL; // freed
        }
}

static int registry_still_live(Registry *r, void *guest, uint32_t gen) {
    for (int i = 0; i < MAX_SLOTS; i++)
        if (r->slots[i].live && r->slots[i].guest_object == guest)
            return r->slots[i].generation == gen;
    return 0;
}

// ---- the access sequence the review asked to be closed -------------------
// R5 order:  acquire stamp -> READ guest to find owner -> lock -> gate
// R6 order:  acquire stamp AND owner -> lock -> gate  (guest untouched until gate passes)
typedef struct { int locked; int alive; void *owner; } Access;

static Access access_r5(Registry *r, void *guest, int teardown_between) {
    Access a = {0, 0, NULL};
    uint32_t gen = 0; void *owner = NULL;
    if (!registry_acquire(r, guest, &gen, &owner)) return a;

    if (teardown_between) { registry_remove(r, guest); }

    // R5's bug, made explicit: the owner lookup dereferences the guest object.
    r->reads_of_guest_memory++;
    a.owner = owner;

    a.locked = 1;
    if (!registry_still_live(r, guest, gen)) return a;
    a.alive = 1;
    return a;
}

static Access access_r6(Registry *r, void *guest, int teardown_between) {
    Access a = {0, 0, NULL};
    uint32_t gen = 0; void *owner = NULL;
    // Stamp and owner in one registry hit; no guest access.
    if (!registry_acquire(r, guest, &gen, &owner)) return a;

    if (teardown_between) { registry_remove(r, guest); }

    a.locked = 1;
    if (!registry_still_live(r, guest, gen)) return a;  // gate: no guest access either
    a.owner = owner;
    a.alive = 1;
    return a;
}

int main(void) {
    printf("=== 1. teardown lands between lookup and lock ===\n");
    {
        Registry r; registry_init(&r);
        void *guest = (void *)0x1000; void *owner = (void *)0xAA00;
        registry_add(&r, guest, owner);

        Access a6 = access_r6(&r, guest, 1);
        check("R6 refuses the call", a6.alive == 0);
        check("R6 took no guest access before the gate", r.reads_of_guest_memory == 0);
    }
    {
        Registry r; registry_init(&r);
        void *guest = (void *)0x1000; void *owner = (void *)0xAA00;
        registry_add(&r, guest, owner);

        Access a5 = access_r5(&r, guest, 1);
        check("R5 would still refuse after the lock", a5.alive == 0);
        check("...but R5 already touched the freed object", r.reads_of_guest_memory == 1);
    }

    printf("\n=== 2. normal path still works ===\n");
    {
        Registry r; registry_init(&r);
        void *guest = (void *)0x2000; void *owner = (void *)0xBB00;
        registry_add(&r, guest, owner);
        Access a = access_r6(&r, guest, 0);
        check("allows a live voice", a.alive == 1);
        check("hands back the owner", a.owner == owner);
        check("no guest access needed", r.reads_of_guest_memory == 0);
    }

    printf("\n=== 3. address reuse is rejected by the stamp ===\n");
    {
        Registry r; registry_init(&r);
        void *guest = (void *)0x3000;
        registry_add(&r, guest, (void *)0xCC00);
        uint32_t old_gen = 0; void *old_owner = NULL;
        registry_acquire(&r, guest, &old_gen, &old_owner);

        registry_remove(&r, guest);
        registry_add(&r, guest, (void *)0xDD00);   // new object, same address

        check("old stamp no longer valid", registry_still_live(&r, guest, old_gen) == 0);
        uint32_t new_gen = 0; void *new_owner = NULL;
        registry_acquire(&r, guest, &new_gen, &new_owner);
        check("new stamp differs", new_gen != old_gen);
        check("new owner differs", new_owner != old_owner);
    }

    printf("\n=== 4. same rejection for rack and patch keys ===\n");
    {
        Registry racks; registry_init(&racks);
        void *rack = (void *)0x4000;
        registry_add(&racks, rack, (void *)0xEE00);
        uint32_t g = 0; void *o = NULL;
        registry_acquire(&racks, rack, &g, &o);
        registry_remove(&racks, rack);
        registry_add(&racks, rack, (void *)0xFF00);
        check("stale rack ticket rejected", registry_still_live(&racks, rack, g) == 0);

        Registry patches; registry_init(&patches);
        void *patch = (void *)0x5000;
        registry_add(&patches, patch, (void *)0xAB00);
        uint32_t pg = 0; void *po = NULL;
        registry_acquire(&patches, patch, &pg, &po);
        registry_remove(&patches, patch);
        check("a dropped patch resolves to no owner", registry_acquire(&patches, patch, &pg, &po) == 0);
        uint32_t p2g = 0; void *p2o = NULL;
        check("lookup returns nothing rather than a stale owner",
              registry_acquire(&patches, patch, &p2g, &p2o) == 0);
    }

    printf("\n=== 5. owner ticket outlives the registry entry ===\n");
    {
        // shared_ptr behaviour: the registry dropping its reference must not invalidate a ticket the
        // caller already holds. Modelled by keeping the owner pointer alive across the remove.
        Registry r; registry_init(&r);
        void *guest = (void *)0x6000; void *owner = (void *)0xAC00;
        registry_add(&r, guest, owner);
        uint32_t gen = 0; void *held = NULL;
        registry_acquire(&r, guest, &gen, &held);
        registry_remove(&r, guest);
        check("caller still holds a usable owner", held == owner);
        check("but the gate no longer lets it in", registry_still_live(&r, guest, gen) == 0);
    }

    printf("\n=== 6. unknown handle is refused without a guest access ===\n");
    {
        Registry r; registry_init(&r);
        Access a = access_r6(&r, (void *)0xDEAD, 0);
        check("unknown handle refused", a.alive == 0);
        check("no guest access attempted", r.reads_of_guest_memory == 0);
    }

    printf("\n=== summary: %d failure(s) ===\n", failures);
    return failures ? 1 : 0;
}