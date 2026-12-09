// R20 C-1: sceNgsRackRelease's synchronous wait.
//
// The defect was a bare condvar.wait(lock). Two things are wrong with it:
//
//   1. It wakes on any notification, including a spurious one, without re-checking anything.
//   2. Worse, "an update finished" is not "no update is running". Between the notifying update
//      clearing is_updating and the waiter reacquiring the mutex, a second update can take the mutex
//      and start. That pass holds the rack's voices through its queue copy, and it releases the mutex
//      again around a guest callback -- which is exactly the moment the waiter gets in. The old
//      closing/generation check passed there, and release_rack() destroyed the rack under it.
//
// The fix is a predicated wait on "scheduler idle OR closing", the same condition sceNgsSystemRelease
// uses.
//
// The interleaving is simulated step by step rather than raced between threads: the ordering is the
// whole point of the fix, and a sleep-based version would only be a probabilistic assertion. One real
// thread test follows the simulation, checking the property that must hold regardless of timing.
//
// Modelled, not linked: the emulator types need the build. The shape matches the patched
// sceNgsRackRelease and VoiceScheduler::update.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>
#include <unordered_map>

static int failures = 0;
static void check(const char *what, int ok) {
    printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        failures++;
}

// ---- model of the patched protocol ---------------------------------------

struct Scheduler {
    std::recursive_mutex mutex;
    std::condition_variable_any condvar;
    bool is_updating = false;
    bool closing = false;
};

struct Registry {
    std::mutex mutex;
    std::unordered_map<void *, unsigned> generation;
};

static Registry g_registry;

static void register_live(void *rack, unsigned gen) {
    const std::lock_guard<std::mutex> guard(g_registry.mutex);
    g_registry.generation[rack] = gen;
}

static void unregister_live(void *rack) {
    const std::lock_guard<std::mutex> guard(g_registry.mutex);
    g_registry.generation.erase(rack);
}

static bool still_live(void *rack, unsigned gen) {
    const std::lock_guard<std::mutex> guard(g_registry.mutex);
    auto it = g_registry.generation.find(rack);
    return it != g_registry.generation.end() && it->second == gen;
}

/// The predicate the fix adds. Both forms are evaluated here so the test can compare them.
static bool idle_or_closing(const Scheduler &s) {
    return !s.is_updating || s.closing;
}

enum class Outcome { Refused, ReleasedWhileBusy, ReleasedWhenIdle };

// Simulate one release against a fixed interleaving, with or without the predicate.
//
// The scripted interleaving is the one the review described:
//
//   t0  update A is running (is_updating = true)
//   t1  the waiter takes the mutex, sees is_updating, and waits
//   t2  A clears is_updating and notifies
//   t3  update B takes the mutex and sets is_updating = true again
//   t4  the waiter reacquires the mutex and wakes
//   t5  B finishes, clears is_updating, notifies   (only reached if the waiter kept waiting)
static Outcome simulate_release(void *rack, unsigned gen, bool use_predicate) {
    Scheduler s;
    register_live(rack, gen);

    // t0/t1: an update is running, so the release has to wait.
    s.is_updating = true;
    if (s.closing || !still_live(rack, gen))
        return Outcome::Refused;

    // t2: the first update finishes and notifies.
    s.is_updating = false;
    s.condvar.notify_all();

    // t3: a second update takes the mutex before the waiter can reacquire it.
    s.is_updating = true;

    // t4: the waiter wakes. Without the predicate it only re-checks liveness, so it proceeds --
    // straight into the window where B owns the rack's voices.
    if (!use_predicate) {
        if (s.closing || !still_live(rack, gen))
            return Outcome::Refused;
        unregister_live(rack);
        return s.is_updating ? Outcome::ReleasedWhileBusy : Outcome::ReleasedWhenIdle;
    }

    // With the predicate a spurious notification changes nothing: the loop re-tests and keeps
    // waiting. The wait only returns once the predicate holds, i.e. once B finishes at t5.
    s.is_updating = false;
    s.condvar.notify_all();

    if (s.closing || !still_live(rack, gen))
        return Outcome::Refused;
    unregister_live(rack);
    return s.is_updating ? Outcome::ReleasedWhileBusy : Outcome::ReleasedWhenIdle;
}

int main(void) {
    printf("=== 1. without the predicate the rack is freed while an update still owns it ===\n");
    {
        int rack_obj = 0;
        void *rack = &rack_obj;
        const Outcome o = simulate_release(rack, 7, /*use_predicate=*/false);
        printf("  outcome: %s\n",
            o == Outcome::ReleasedWhileBusy ? "released while busy"
                : o == Outcome::ReleasedWhenIdle ? "released when idle"
                                                  : "refused");
        check("the old bare wait frees the rack during a running update",
            o == Outcome::ReleasedWhileBusy);
    }

    printf("\n=== 2. with the predicate the release waits for the scheduler to go idle ===\n");
    {
        int rack_obj = 0;
        void *rack = &rack_obj;
        const Outcome o = simulate_release(rack, 11, /*use_predicate=*/true);
        printf("  outcome: %s\n",
            o == Outcome::ReleasedWhileBusy ? "released while busy"
                : o == Outcome::ReleasedWhenIdle ? "released when idle"
                                                  : "refused");
        check("the release still happens", o == Outcome::ReleasedWhenIdle);
        check("and the rack is gone", !still_live(rack, 11));
    }

    printf("\n=== 3. the predicate is false exactly while an update runs ===\n");
    {
        Scheduler s;
        s.is_updating = false;
        s.closing = false;
        check("idle scheduler satisfies it", idle_or_closing(s));

        s.is_updating = true;
        check("a running update does not", !idle_or_closing(s));

        s.closing = true;
        check("closing satisfies it even mid-update (teardown must not block)", idle_or_closing(s));

        s.closing = false;
        s.is_updating = false;
        check("back to idle", idle_or_closing(s));
    }

    printf("\n=== 4. teardown still wins over the wait ===\n");
    {
        // A waiter parked on the predicate must be released by closing, not left hanging, and must
        // then refuse rather than touch the rack.
        Scheduler s;
        int rack_obj = 0;
        void *rack = &rack_obj;
        register_live(rack, 17);
        s.is_updating = true;

        std::atomic<int> result { -1 };
        std::thread waiter([&] {
            std::unique_lock<std::recursive_mutex> lock(s.mutex);
            s.condvar.wait(lock, [&s] { return idle_or_closing(s); });
            if (s.closing || !still_live(rack, 17)) {
                result = 0; // refused, as intended
                return;
            }
            unregister_live(rack);
            result = 1;
        });

        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        {
            std::unique_lock<std::recursive_mutex> lock(s.mutex);
            s.closing = true;
            s.is_updating = false;
        }
        s.condvar.notify_all();
        waiter.join();

        check("the waiter was woken by the teardown", result.load() != -1);
        check("and refused instead of releasing", result.load() == 0);
        check("the rack is left for the teardown to reclaim", still_live(rack, 17));
    }

    printf("\n=== 5. real threads: never released while an update is running ===\n");
    {
        // The ordering here is not scripted, so the assertion is the invariant rather than a specific
        // interleaving: whenever the release is observed to have happened, is_updating must be false.
        Scheduler s;
        std::atomic<int> released_while_busy { 0 };
        std::atomic<int> releases { 0 };
        std::atomic<bool> stop { false };

        std::thread updater([&] {
            while (!stop.load()) {
                {
                    std::unique_lock<std::recursive_mutex> lock(s.mutex);
                    if (s.is_updating) {
                        lock.unlock();
                        std::this_thread::yield();
                        continue;
                    }
                    s.is_updating = true;
                }
                std::this_thread::sleep_for(std::chrono::microseconds(300));
                {
                    std::unique_lock<std::recursive_mutex> lock(s.mutex);
                    s.is_updating = false;
                }
                s.condvar.notify_all();
            }
        });

        for (int round = 0; round < 40; round++) {
            int rack_obj = 0;
            void *rack = &rack_obj;
            register_live(rack, 100u + (unsigned)round);
            std::thread waiter([&, rack, round] {
                std::unique_lock<std::recursive_mutex> lock(s.mutex);
                s.condvar.wait(lock, [&s] { return idle_or_closing(s); });
                if (s.closing || !still_live(rack, 100u + (unsigned)round))
                    return;
                if (s.is_updating)
                    released_while_busy++;
                unregister_live(rack);
                releases++;
            });
            waiter.join();
        }

        stop = true;
        updater.join();

        printf("  releases=%d  released-while-busy=%d\n", releases.load(), released_while_busy.load());
        check("some releases were exercised", releases.load() > 0);
        check("none happened while an update was running", released_while_busy.load() == 0);
    }

    printf("\n=== summary: %d failure(s) ===\n", failures);
    return failures ? 1 : 0;
}
