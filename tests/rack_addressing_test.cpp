// R20 C-2 and C-3: two hazards in how a Rack is addressed.
//
// C-2  init_rack() placement-newed a Rack at whatever address the guest handed it. A Rack holds
//      pointers and doubles, so on any host that requires natural alignment an unaligned base is
//      undefined behaviour -- and the guest chooses that address, so it cannot be assumed aligned.
//      The fix checks the address before constructing and refuses rather than constructing anyway.
//
// C-3  Three lookups took a Ptr<Voice> plus the MemState, while the same code also held a raw
//      Voice*. Ptr::get() branches on use_page_table, and Ptr(T*, const MemState&) computes the
//      offset arithmetically without that branch, so the two spellings of "the same" voice can
//      disagree. The fix makes the raw pointer the only key, so every caller addresses the same
//      object by construction.
//
// Both are modelled as the decisions they are: an alignment predicate, and a key type that cannot
// be built two ways.
#include <cstdint>
#include <cstdio>
#include <unordered_map>
#include <vector>

static int failures = 0;
static void check(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        failures++;
}

// ---- C-2: the alignment predicate from init_rack ---------------------------

struct alignas(8) RackLike {
    void *queue;
    double gain;
};

static bool can_construct_at(uintptr_t address) {
    return address % alignof(RackLike) == 0;
}

// ---- C-3: keying the patch table -------------------------------------------

struct Voice {
    int id;
};

// The two ways the old code produced a key. Both are shown so the test can prove they diverge.
struct MemStateLike {
    bool use_page_table = false;
    uintptr_t base = 0x1000;
};

/// The page-table path does not place guest memory contiguously at `base`; it hands out chunks
/// elsewhere. Modelled as a single page far from `base`, which is the case that matters: memory that
/// the flat offset cannot reach.
static constexpr uintptr_t k_page_base = 0x900000;

/// Ptr(T *, const MemState &) -- the constructor. Computes an offset from &memory[0] and does NOT
/// consult use_page_table, so for page-table-backed memory the offset describes the wrong object.
static uintptr_t to_address(const Voice *p, const MemStateLike &mem) {
    return reinterpret_cast<uintptr_t>(p) - mem.base;
}

/// Ptr::get(mem) -- branches on use_page_table.
static Voice *from_address(uintptr_t address, const MemStateLike &mem) {
    if (mem.use_page_table)
        return reinterpret_cast<Voice *>(k_page_base + address);
    return reinterpret_cast<Voice *>(mem.base + address);
}

int main(void) {
    printf("=== 1. an unaligned base is refused before placement-new (C-2) ===\n");
    {
        alignas(8) unsigned char storage[sizeof(RackLike) * 2 + 8];
        const uintptr_t aligned = reinterpret_cast<uintptr_t>(storage);
        const uintptr_t misaligned = aligned + 4; // 4 mod 8

        printf("  aligned base: %llu mod %zu = %llu\n", (unsigned long long)aligned,
            alignof(RackLike), (unsigned long long)(aligned % alignof(RackLike)));
        printf("  misaligned base: %llu mod %zu = %llu\n", (unsigned long long)misaligned,
            alignof(RackLike), (unsigned long long)(misaligned % alignof(RackLike)));

        check("the aligned base is accepted", can_construct_at(aligned));
        check("the misaligned base is refused", !can_construct_at(misaligned));
        check("the check is exactly alignof, not a guess",
            alignof(RackLike) == 8 && can_construct_at(misaligned + 4));
    }

    printf("\n=== 2. every 8-aligned base is accepted, every other one refused ===\n");
    {
        // Sweep a whole alignment period so the predicate cannot be right only at one offset.
        int accepted = 0;
        bool correct = true;
        for (uintptr_t off = 0; off < 64; off++) {
            const uintptr_t addr = 0x1000 + off;
            const bool want = (off % 8) == 0;
            const bool got = can_construct_at(addr);
            if (got != want)
                correct = false;
            if (got)
                accepted++;
        }
        printf("  accepted %d of 64 offsets\n", accepted);
        check("the predicate matches the alignment rule at every offset", correct);
        check("exactly one in eight is accepted", accepted == 8);
    }

    printf("\n=== 3. the two Ptr spellings disagree on the page-table path (C-3) ===\n");
    {
        Voice v { 42 };
        MemStateLike mem;
        mem.use_page_table = true;

        // Going through the arithmetic constructor and back is not the identity here.
        const uintptr_t address = to_address(&v, mem);
        Voice *round_tripped = from_address(address, mem);
        printf("  round trip -> %p  real -> %p\n", (void *)round_tripped, (void *)&v);
        check("the round trip does not return the same voice", round_tripped != &v);

        // The same round trip on the flat path IS the identity, which is why the bug only showed up
        // once the mapping method changed.
        MemStateLike flat;
        flat.use_page_table = false;
        check("on the flat path the round trip is the identity",
            from_address(to_address(&v, flat), flat) == &v);
    }

    printf("\n=== 4. keying on the raw pointer is unaffected by the mapping method ===\n");
    {
        // With the fix the table is keyed by Voice*, so the mapping method cannot change the answer.
        Voice a { 1 }, b { 2 };
        std::unordered_map<const Voice *, int> table;
        table[&a] = 100;
        table[&b] = 200;

        MemStateLike mem;
        for (int mode = 0; mode < 2; mode++) {
            mem.use_page_table = (mode == 1);
            const int found = table.count(&a) ? table[&a] : -1;
            printf("  use_page_table=%d -> %d\n", (int)mem.use_page_table, found);
            check("the same voice is found regardless of the mapping method", found == 100);
        }

        // The old form, for contrast: keying through the two-step conversion changes the answer.
        std::unordered_map<const Voice *, int> old_style;
        old_style[&a] = 100;
        mem.use_page_table = true;
        const Voice *old_key = from_address(to_address(&a, mem), mem);
        const int old_found = old_style.count(old_key) ? old_style[old_key] : -1;
        printf("  old-style lookup on the page-table path -> %d\n", old_found);
        check("the old keying misses the entry it just stored", old_found == -1);
    }

    printf("\n=== 5. registration and lookup use the same key ===\n");
    {
        // The round trip that matters: the scheduler registers a voice, the voice later asks for its
        // own table, and route.cpp asks for a source's. All three must land on the same entry.
        Voice voices[3] = { { 0 }, { 1 }, { 2 } };
        std::unordered_map<const Voice *, int> table;
        for (int i = 0; i < 3; i++)
            table[&voices[i]] = i * 10;

        MemStateLike mem;
        mem.use_page_table = true;

        int hits = 0;
        for (int i = 0; i < 3; i++) {
            // Every call site passes `this` / the raw pointer it already holds.
            const Voice *key = &voices[i];
            if (table.count(key) && table[key] == i * 10)
                hits++;
        }
        printf("  %d of 3 round trips matched\n", hits);
        check("all three round trips match", hits == 3);
    }

    printf("\n=== summary: %d failure(s) ===\n", failures);
    return failures ? 1 : 0;
}
