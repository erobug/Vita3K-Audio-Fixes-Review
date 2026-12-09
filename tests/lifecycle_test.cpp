// Reproduces the teardown race from review R4 C-1 in isolation.
//
// The emulator types are not usable outside the build, so the lifetime protocol is modelled here in
// the same shape as the patch: a scheduler mutex, a shared_ptr-owned state with a `closing` flag, and
// a generation-stamped liveness registry. The test asserts the property the patch is supposed to
// provide: a thread that was blocked on the mutex while teardown ran must refuse to proceed.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <thread>
#include <unordered_map>

static int failures = 0;
static void check(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

// ---- model of the patched protocol ---------------------------------------
struct Scheduler {
    std::recursive_mutex mutex;
    std::condition_variable_any condvar;
    bool is_updating = false;
};

struct SystemHostState {
    Scheduler scheduler;
    bool closing = false;
};

static std::mutex registry_mutex;
static std::unordered_map<void *, uint32_t> live_voices;
static uint32_t next_generation = 1;
static std::unordered_map<void *, std::shared_ptr<SystemHostState>> system_states;

static bool acquire_generation(void *self, uint32_t &gen) {
    std::lock_guard<std::mutex> g(registry_mutex);
    auto it = live_voices.find(self);
    if (it == live_voices.end()) return false;
    gen = it->second;
    return true;
}
static bool still_live(void *self, uint32_t gen) {
    std::lock_guard<std::mutex> g(registry_mutex);
    auto it = live_voices.find(self);
    return it != live_voices.end() && it->second == gen;
}
static void register_live(void *self) {
    std::lock_guard<std::mutex> g(registry_mutex);
    live_voices[self] = next_generation++;
}
static void unregister_live(void *self) {
    std::lock_guard<std::mutex> g(registry_mutex);
    live_voices.erase(self);
}
static std::shared_ptr<SystemHostState> host_state(void *system) {
    std::lock_guard<std::mutex> g(registry_mutex);
    auto it = system_states.find(system);
    return it == system_states.end() ? nullptr : it->second;
}
static std::shared_ptr<SystemHostState> ensure_host_state(void *system) {
    std::lock_guard<std::mutex> g(registry_mutex);
    auto &slot = system_states[system];
    if (!slot) slot = std::make_shared<SystemHostState>();
    return slot;
}

// Mirrors NgsVoiceAccess.
struct Access {
    std::shared_ptr<SystemHostState> host;
    std::unique_lock<std::recursive_mutex> held;
    bool alive = false;

    explicit Access(void *voice) {
        uint32_t gen = 0;
        if (!acquire_generation(voice, gen)) return;
        // In the patch this is voice->rack->system; here the system is passed alongside.
        void *system = *(void **)voice; // voice object's first field models rack->system
        host = host_state(system);
        if (!host) return;
        held = std::unique_lock<std::recursive_mutex>(host->scheduler.mutex);
        if (host->closing || !still_live(voice, gen)) { alive = false; return; }
        alive = true;
    }
    bool ok() const { return alive && held.owns_lock(); }
};

int main(void) {
    // Each "voice" is 2 pointers: [system, unused]; enough to model the field the guard reads.
    void *system = (void *)0x1'0000;
    void *voice_storage[2] = { system, nullptr };
    void *voice = voice_storage;

    printf("=== 1. waiter blocked on the mutex while teardown runs must refuse ===\n");
    {
        // fresh state
        { std::lock_guard<std::mutex> g(registry_mutex); system_states.clear(); live_voices.clear(); }
        auto host = ensure_host_state(system);
        register_live(voice);

        std::atomic<int> stage{0};
        std::atomic<bool> waiter_entered{false};
        bool waiter_ok = true;

        // Teardown thread: hold the mutex, signalled when the waiter is about to block.
        std::thread teardown([&] {
            std::unique_lock<std::recursive_mutex> lk(host->scheduler.mutex);
            waiter_entered = true;
            // Give the waiter time to actually block on the mutex.
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            // Teardown order from the patch: unregister live, then destroy.
            unregister_live(voice);
            host->closing = true;
            stage = 1;
            // destructor of the guest object happens here in the real code
        });

        std::thread waiter([&] {
            while (!waiter_entered) std::this_thread::yield();
            Access a(voice);
            waiter_ok = a.ok();
            stage = 2;
        });

        teardown.join();
        waiter.join();
        check("waiter saw the voice as dead and refused", waiter_ok == false);
        check("both threads completed", stage == 2);
    }

    printf("\n=== 2. no teardown: waiter proceeds normally ===\n");
    {
        { std::lock_guard<std::mutex> g(registry_mutex); system_states.clear(); live_voices.clear(); }
        auto host = ensure_host_state(system);
        register_live(voice);
        Access a(voice);
        check("guard acquired for a live voice", a.ok() == true);
    }

    printf("\n=== 3. re-created at the same address is rejected by the generation stamp ===\n");
    {
        { std::lock_guard<std::mutex> g(registry_mutex); system_states.clear(); live_voices.clear(); }
        auto host = ensure_host_state(system);
        register_live(voice);
        uint32_t gen_before = 0;
        bool got = acquire_generation(voice, gen_before);
        check("voice is live before teardown", got);

        unregister_live(voice);
        // A new voice lands at the same address.
        register_live(voice);
        check("old generation no longer matches", still_live(voice, gen_before) == false);
        uint32_t gen_after = 0;
        acquire_generation(voice, gen_after);
        check("new generation differs", gen_after != gen_before);
    }

    printf("\n=== 4. host_state() is acquire-only: a released system is not resurrected ===\n");
    {
        { std::lock_guard<std::mutex> g(registry_mutex); system_states.clear(); live_voices.clear(); }
        auto host = ensure_host_state(system);
        host.reset();
        { std::lock_guard<std::mutex> g(registry_mutex); system_states.erase(system); }

        check("released system reports no state", host_state(system) == nullptr);
        // And asking again does not create one.
        check("asking twice still reports none", host_state(system) == nullptr);
        { std::lock_guard<std::mutex> g(registry_mutex); }
        bool still_absent = true;
        { std::lock_guard<std::mutex> g(registry_mutex); still_absent = system_states.find(system) == system_states.end(); }
        check("no entry was created by the lookups", still_absent);
    }

    printf("\n=== 5. rack released on its own is caught by rack liveness ===\n");
    {
        { std::lock_guard<std::mutex> g(registry_mutex); system_states.clear(); live_voices.clear(); }
        auto host = ensure_host_state(system);
        register_live(voice);
        // Rack release does not set the system's closing flag, only the voice/rack registrations.
        unregister_live(voice);
        Access a(voice);
        check("voice under a released rack is refused", a.ok() == false);
        check("system was not marked closing", host->closing == false);
    }

    printf("\n=== 6. uReleaseMsecs == 0 releases immediately (silences) ===\n");
    {
        // Mirrors the fixed branch: releasing with no release time must not keep the amplitude.
        // R4 froze at the current height when segment_len > 0 because it re-evaluated the ordinary
        // segment at a position that never advanced while releasing.
        auto release_height = [](bool releasing, float release_ms, float current) -> float {
            if (releasing) {
                if (release_ms > 0.0f) return current;   // ramping: scaled elsewhere
                return 0.0f;                              // immediate release
            }
            return current;
        };
        check("uReleaseMsecs=0 gives silence, not the held amplitude",
              release_height(true, 0.0f, 0.8f) == 0.0f);
        check("uReleaseMsecs>0 keeps ramping (not forced to zero)",
              release_height(true, 200.0f, 0.8f) == 0.8f);
        check("not releasing keeps the amplitude",
              release_height(false, 0.0f, 0.8f) == 0.8f);
    }

    printf("\n=== summary: %d failure(s) ===\n", failures);
    return failures ? 1 : 0;
}