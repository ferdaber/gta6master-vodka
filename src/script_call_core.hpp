#pragma once

#include "fault_guard.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

// The domain / lock / enter / call / exit sequence of one script_call, over injectable engine
// functions so the order and the failure handling can be tested with fakes. Production wiring is in
// script_call.cpp.
//
// This is the engine's own sequence (templates at RVA 0x03DE0990, 0x01C17F00 and, for story
// contexts, 0x008E92A0 and the sites that pass the literal domain 2):
//
//   set_domain(saved, 2)   RVA 0x00644B10: saves the old domain in saved[0] and the released VM lock
//                          count (or -1) in saved[1]; sets TLS+0x1458 = domain and TLS+0x1470 = the
//                          heap of that domain ([0x0ABC3B80 + 0xA0 + domain*8]; domain 4 = none, null).
//                          Enter allocates the thread's stack in the heap at TLS+0x1470 (RVA 0x000709B0
//                          -> 0x03E1FCB0 reads [heap+0x3988]); with no domain that heap is null.
//   lock()                 RVA 0x00644EF0: takes the VM lock of the current heap, ++TLS+0x1270+idx*4 and
//                          ++TLS+0x1460+idx*4 (idx = [heap+0x3988]).
//   enter(ctx, nullptr, save, 1, 0)   RVA 0x00066080: borrows a thread from the pool (ctx vtable +0x60),
//                          sets its state byte to 2, stores the previous active thread in save+0x10, the
//                          context in save+8, the thread in save+0x18 and makes it the active one.
//   call                   the wrapper RVA 0x00051860 sets the state byte to 1 and calls script_call
//                          (RVA 0x03DE1F10), then puts the byte back; done here directly.
//   exit(save)             RVA 0x00065FD0, when save[0x60] == 1: releases the thread, restores the slot.
//   unlock()               RVA 0x00645130: --both counts, releases the lock when the second reaches 0.
//   restore_domain(saved)  RVA 0x00644920: puts the old domain and heap back and takes the old lock
//                          back when saved[1] > 0.
//
// Failure rule: every step that succeeded is undone, in reverse order, on every path. After a fault
// or an unfinished call exit() is NOT called (it would return a damaged thread to the pool).
namespace script_call {

enum class Result {
    Ok,
    Unavailable,          // pattern missing or latched off
    NoContext,            // no usable script context was given
    NoTls,                // the game's TLS block for this thread could not be found or read
    BadTls,               // the block does not look like the game's (nothing was touched)
    SlotBusy,             // a script thread is already active: never nested
    SetDomainFaulted,
    NoHeap,               // the story domain has no heap on this thread (nothing was entered)
    BadHeap,              // the heap's index field is not the domain's index (nothing was entered)
    LockFaulted,
    Refused,              // the argument callback refused (nothing was entered)
    ArgsFaulted,          // the argument callback faulted (nothing was entered)
    EnterFaulted,
    NoThread,             // enter returned without a thread
    BadThreadState,       // the thread's state byte could not be read
    CallFaulted,
    NotFinished,          // the call returned without the thread reaching state 2
    AfterFaulted,         // the after-call callback faulted
    ExitFaulted,
    SlotNotRestored,      // the active slot did not go back to its previous value after exit
    UnlockFaulted,
    RestoreFaulted,
    CleanupNotVerified,   // domain, heap, counts or slot differ from before the call
    BodyFaulted,          // run_scope only: the callback faulted (the scope was still undone)
};

enum class Stage { None, Domain, Lock, Args, Enter, Call, After, Exit, Unlock, Restore, Body };

struct ScriptFnRef {
    std::uint32_t offset;
    std::uint32_t pad;
    std::uint64_t program;
};

// What to call. Filled by Request::fill AFTER the VM lock is taken, so a script heap address
// resolved there cannot be moved by the GC before the call.
struct CallSpec {
    std::uint32_t code_offset{};
    std::uint64_t program{};
    std::uint32_t argc{};
    std::uint64_t args[14]{};
    // Optional return slots. When result_out is set and result_count is 1 to 4, the engine is asked for
    // that many return slots and they are copied to result_out (a caller-owned buffer that outlives the
    // call) right after the call. Slots the function did not return hold kNoResult, so "returned
    // nothing" is never read as 0. Left unset (the default) the call asks for none, as before.
    std::uint64_t* result_out{};
    std::uint32_t result_count{};
    const char* refusal{};   // set by fill when it returns false (a string literal)
};

inline constexpr std::uint64_t kNoResult = 0xBAD0BAD0BAD0BAD0ull;
inline constexpr std::uint32_t kMaxResults = 4;

struct Request {
    // Required. Runs inside the lock under the fault guard. Returns false to refuse: nothing is
    // entered and nothing is latched. Must not allocate or log.
    bool (*fill)(void* user, CallSpec& spec) noexcept{};
    // Optional. Runs inside the lock, still under the fault guard, right after the call (also
    // after a failed one, with finished = false), before exit. For reads and restores of script
    // heap data whose address is only valid while the lock is held.
    void (*after)(void* user, bool finished) noexcept{};
    void* user{};
};

namespace core {

inline constexpr std::size_t kSaveSize = 0x68;
inline constexpr std::size_t kSaveThreadOffset = 0x18;
inline constexpr std::size_t kSaveFlagOffset = 0x60;
inline constexpr std::size_t kThreadStateOffset = 0x10;
inline constexpr std::uint8_t kThreadStateRunning = 1;
inline constexpr std::uint8_t kThreadStateDone = 2;

// The thread's script TLS block (script_tls.hpp: found through the game's own access site).
inline constexpr std::size_t kTlsEnterCountBase = 0x1270;  // i32[idx], ++ by lock
inline constexpr std::size_t kTlsDomainOffset = 0x1458;    // i32, 4 = none
inline constexpr std::size_t kTlsLockCountBase = 0x1460;   // i32[idx], the nesting depth of the VM lock
inline constexpr std::size_t kTlsHeapOffset = 0x1470;      // the current domain's heap (null for none)
inline constexpr std::size_t kTlsSlotOffset = 0x1478;      // the active script thread
inline constexpr std::size_t kHeapIndexOffset = 0x3988;    // i32, equals the domain's table index
inline constexpr std::int32_t kStoryDomain = 2;
inline constexpr int kTrackedHeaps = 3;                    // domains 0..2 are the heaps; +0x146C (idx 3) is unknown
inline constexpr int kMaxUnlocks = 16;                     // bound on VM_UNLOCK calls in one cleanup

using EnterFn = void (*)(void* context, void* thread, void* save, std::uint32_t flag, std::uint32_t extra);
using CallFn = void (*)(void* thread, ScriptFnRef* function, std::uint32_t argc, const std::uint64_t* args,
                        std::uint64_t* result, std::uint32_t result_count);
using ExitFn = void (*)(void* save);
using SetDomainFn = void (*)(std::int32_t* saved, std::int32_t domain);
using LockFn = void (*)();
using UnlockFn = void (*)();
using RestoreDomainFn = void (*)(std::int32_t* saved);

struct Engine {
    EnterFn enter{};
    CallFn call{};
    ExitFn exit{};
    SetDomainFn set_domain{};
    LockFn lock{};
    UnlockFn unlock{};
    RestoreDomainFn restore_domain{};
    volatile std::uint8_t* tls{};  // the game's TLS block of THIS thread (script_tls.hpp), not gs:[0x58][0]
};

struct Outcome {
    Result result{Result::Unavailable};
    Stage stage{Stage::None};
    std::uint32_t fault_code{};
    std::uint8_t state{};              // thread state byte after the call
    std::uintptr_t thread{};           // the borrowed thread, for the log
    std::uintptr_t heap{};             // the domain's heap, for the log
    std::int32_t heap_index{-1};
    std::int32_t domain_before{};
    std::uintptr_t tls{};              // the TLS block used, for the log
    std::int32_t lock_before{}, lock_after{};    // TLS+0x1460+idx*4 around the whole call
    std::int32_t enter_before{}, enter_after{};  // TLS+0x1270+idx*4
    int unlocks{};                     // VM_UNLOCK calls made (1 on a clean call)
    bool cleanup_verified{};           // domain, heap, both counts and the slot are as before
    bool latch{};                      // the caller must latch script_call off for the session
    const char* refusal{};
};

namespace detail {

template <typename T>
inline T load(const volatile std::uint8_t* base, std::size_t offset) noexcept {
    return *reinterpret_cast<const volatile T*>(base + offset);
}
template <typename T>
inline void store(volatile std::uint8_t* base, std::size_t offset, T value) noexcept {
    *reinterpret_cast<volatile T*>(base + offset) = value;
}

struct TlsState {
    std::int32_t domain{};
    std::uint64_t heap{};
    std::uint64_t slot{};
    std::int32_t enter_counts[kTrackedHeaps]{};
    std::int32_t lock_counts[kTrackedHeaps]{};
    bool same(const TlsState& o) const noexcept {
        if (domain != o.domain || heap != o.heap || slot != o.slot) return false;
        for (int i = 0; i < kTrackedHeaps; ++i)
            if (enter_counts[i] != o.enter_counts[i] || lock_counts[i] != o.lock_counts[i]) return false;
        return true;
    }
};

inline bool read_tls(volatile std::uint8_t* tls, TlsState& s) noexcept {
    return fault_guard::guarded([&] {
        s.domain = load<std::int32_t>(tls, kTlsDomainOffset);
        s.heap = load<std::uint64_t>(tls, kTlsHeapOffset);
        s.slot = load<std::uint64_t>(tls, kTlsSlotOffset);
        for (int i = 0; i < kTrackedHeaps; ++i) {
            s.enter_counts[i] = load<std::int32_t>(tls, kTlsEnterCountBase + static_cast<std::size_t>(i) * 4);
            s.lock_counts[i] = load<std::int32_t>(tls, kTlsLockCountBase + static_cast<std::size_t>(i) * 4);
        }
    });
}

// Domain 0..4; the heap is null exactly for domain 4 (none); for domains 0..2 it is that domain's
// heap, whose index field equals the domain; the tracked counts are not negative.
inline bool plausible(const TlsState& s) noexcept {
    if (s.domain < 0 || s.domain > 4) return false;
    if ((s.domain == 4) != (s.heap == 0)) return false;
    for (int i = 0; i < kTrackedHeaps; ++i)
        if (s.enter_counts[i] < 0 || s.lock_counts[i] < 0) return false;
    if (s.domain <= 2) {
        std::int32_t index = -1;
        const auto heap = static_cast<std::uintptr_t>(s.heap);
        if (!fault_guard::guarded([&] {
                index = load<std::int32_t>(reinterpret_cast<const volatile std::uint8_t*>(heap), kHeapIndexOffset);
            }) || index != s.domain)
            return false;
    }
    return true;
}

}  // namespace detail

// The outer part shared by run() and run_scope(): the TLS checks, SET_DOMAIN, the heap check, VM_LOCK,
// and the undo (unlock down to the recorded depth, restore the domain, verify the whole TLS state).
// begin() either leaves the thread in the story domain with the VM lock held, or finishes `out`.
class Frame {
public:
    Frame(const Engine& e, Outcome& out) noexcept : e_(e), out_(out), tls_(e.tls) {}

    // True: domain set, heap checked, VM lock held (undone by finish()). False: nothing is held and
    // `out` is final.
    bool begin() noexcept {
        using detail::load;
        using detail::store;
        using detail::TlsState;
        if (!tls_) { out_.result = Result::NoTls; return false; }
        out_.tls = reinterpret_cast<std::uintptr_t>(tls_);
        if (!detail::read_tls(tls_, before_)) { out_.result = Result::NoTls; return false; }
        out_.domain_before = before_.domain;
        // Before anything is changed: is this the game's block? (An all-zero block, what slot 0 held
        // under the runner, has domain 0 and no heap: rejected.)
        if (!detail::plausible(before_)) { out_.result = Result::BadTls; return false; }
        if (before_.slot != 0) { out_.result = Result::SlotBusy; return false; }

        // 1. set_domain
        {
            std::uint32_t code = 0;
            if (!fault_guard::guarded([&] { e_.set_domain(saved_domain_, kStoryDomain); }, &code)) {
                // What it can leave: saved[0] stored, the old heap's depth zeroed and its lock released
                // (only when the old domain was neither 4 nor 2), the two fields half written. The fields
                // are put back; the verification reports a changed depth.
                fault_guard::guarded([&] {
                    store<std::int32_t>(tls_, kTlsDomainOffset, before_.domain);
                    store<std::uint64_t>(tls_, kTlsHeapOffset, before_.heap);
                });
                finish(Result::SetDomainFaulted, Stage::Domain, code, true, false);
                return false;
            }
            domain_set_ = true;
        }

        // 2. the heap of the domain must exist, and be the domain's own
        TlsState now;
        if (!detail::read_tls(tls_, now)) { finish(Result::NoTls, Stage::Domain, 0, false, false); return false; }
        out_.heap = static_cast<std::uintptr_t>(now.heap);
        if (now.domain != kStoryDomain || now.heap < 0x10000) {
            finish(Result::NoHeap, Stage::Domain, 0, false, false);
            return false;
        }
        std::int32_t heap_index = -1;
        if (!fault_guard::guarded([&] { heap_index = load<std::int32_t>(reinterpret_cast<const volatile std::uint8_t*>(
                                            static_cast<std::uintptr_t>(now.heap)), kHeapIndexOffset); })) {
            finish(Result::BadHeap, Stage::Domain, 0, false, false);
            return false;
        }
        out_.heap_index = heap_index;
        if (heap_index != kStoryDomain) { finish(Result::BadHeap, Stage::Domain, 0, false, false); return false; }
        idx_ = heap_index;
        lock_target_ = now.lock_counts[idx_];
        enter_target_ = now.enter_counts[idx_];
        out_.lock_before = lock_target_;
        out_.enter_before = enter_target_;

        // 3. VM lock
        {
            std::uint32_t code = 0;
            if (!fault_guard::guarded([&] { e_.lock(); }, &code)) {
                TlsState partial;
                if (detail::read_tls(tls_, partial)) {
                    if (partial.lock_counts[idx_] == lock_target_ + 1) {
                        locked_ = true;  // taken before the fault: the cleanup releases it
                    } else if (partial.enter_counts[idx_] != enter_target_) {
                        // The lock's own counter was bumped but the depth was not: whether the lock word
                        // was taken is unknown. Only the counter is put back.
                        fault_guard::guarded([&] {
                            store<std::int32_t>(tls_, kTlsEnterCountBase + static_cast<std::size_t>(idx_) * 4,
                                                enter_target_);
                        });
                        problem(Result::LockFaulted, Stage::Lock, code);
                    }
                }
                finish(Result::LockFaulted, Stage::Lock, code, true, false);
                return false;
            }
            locked_ = true;
        }
        return true;
    }

    // Undoes everything begin() did (and, when slot_dirty, puts the active slot back), verifies, and
    // fills the result into `out`.
    Outcome& finish(Result r, Stage s, std::uint32_t code, bool latch, bool slot_dirty) noexcept {
        unwind(slot_dirty);
        out_.result = r; out_.stage = s; out_.fault_code = code; out_.latch = latch;
        out_.cleanup_verified = !cleanup_problem_;
        if (cleanup_problem_) {
            out_.latch = true;
            if (r == Result::Ok) { out_.result = cleanup_result_; out_.stage = cleanup_stage_; out_.fault_code = cleanup_code_; }
        }
        return out_;
    }

    volatile std::uint8_t* tls() const noexcept { return tls_; }
    const detail::TlsState& before() const noexcept { return before_; }

private:
    // The first problem met while undoing steps (the call's own failure is reported separately).
    void problem(Result r, Stage s, std::uint32_t code) noexcept {
        if (cleanup_problem_) return;
        cleanup_problem_ = true; cleanup_result_ = r; cleanup_stage_ = s; cleanup_code_ = code;
    }

    // Undo, in reverse order: active slot, VM lock (down to the recorded depth, never below), domain.
    // Then compare the whole TLS state with the snapshot taken before the first step.
    void unwind(bool slot_dirty) noexcept {
        using detail::load;
        using detail::store;
        if (slot_dirty)
            fault_guard::guarded([&] { store<std::uint64_t>(tls_, kTlsSlotOffset, before_.slot); });
        if (locked_) {
            int n = 0;
            while (n < kMaxUnlocks) {
                std::int32_t depth = 0;
                if (!fault_guard::guarded([&] {
                        depth = load<std::int32_t>(tls_, kTlsLockCountBase + static_cast<std::size_t>(idx_) * 4);
                    })) { problem(Result::UnlockFaulted, Stage::Unlock, 0); break; }
                if (depth <= lock_target_) break;
                std::uint32_t code = 0;
                if (!fault_guard::guarded([&] { e_.unlock(); }, &code)) {
                    problem(Result::UnlockFaulted, Stage::Unlock, code);
                    ++n;
                    break;
                }
                ++n;
            }
            out_.unlocks = n;
            locked_ = false;
        }
        if (domain_set_) {
            std::uint32_t code = 0;
            if (!fault_guard::guarded([&] { e_.restore_domain(saved_domain_); }, &code)) {
                problem(Result::RestoreFaulted, Stage::Restore, code);
                // saved[1] == -1: no lock to take back, so putting the two fields back is the whole job.
                if (saved_domain_[1] == -1)
                    fault_guard::guarded([&] {
                        store<std::int32_t>(tls_, kTlsDomainOffset, before_.domain);
                        store<std::uint64_t>(tls_, kTlsHeapOffset, before_.heap);
                    });
            }
            domain_set_ = false;
        }
        detail::TlsState after;
        if (!detail::read_tls(tls_, after)) {
            problem(Result::CleanupNotVerified, Stage::Restore, 0);
        } else {
            out_.lock_after = after.lock_counts[idx_];
            out_.enter_after = after.enter_counts[idx_];
            if (!after.same(before_)) problem(Result::CleanupNotVerified, Stage::Restore, 0);
        }
    }

    const Engine& e_;
    Outcome& out_;
    volatile std::uint8_t* tls_;
    detail::TlsState before_;
    std::int32_t saved_domain_[2] = {0, 0};
    bool domain_set_ = false;
    bool locked_ = false;
    int idx_ = 0;
    std::int32_t lock_target_ = 0;   // the lock depth before our lock: cleanup never unlocks below it
    std::int32_t enter_target_ = 0;
    bool cleanup_problem_ = false;
    Result cleanup_result_ = Result::Ok;
    Stage cleanup_stage_ = Stage::None;
    std::uint32_t cleanup_code_ = 0;
};

// Runs one request in `context`. Script thread only. Never nests: refuses while the active slot is set.
inline Outcome run(const Engine& e, std::uintptr_t context, const Request& req) noexcept {
    using detail::load;
    using detail::store;
    using detail::TlsState;
    Outcome out;
    if (!e.enter || !e.call || !e.exit || !e.set_domain || !e.lock || !e.unlock || !e.restore_domain)
        return out;
    if (!context || !req.fill) { out.result = Result::NoContext; return out; }
    if (!e.tls) { out.result = Result::NoTls; return out; }

    Frame frame(e, out);
    if (!frame.begin()) return out;
    volatile std::uint8_t* const tls = frame.tls();
    const TlsState& before = frame.before();
    alignas(16) std::uint8_t save[kSaveSize] = {};
    save[kSaveFlagOffset] = 1;
    auto finish = [&](Result r, Stage s, std::uint32_t code, bool latch, bool slot_dirty) -> Outcome {
        return frame.finish(r, s, code, latch, slot_dirty);
    };

    // 4. arguments, resolved inside the lock
    CallSpec spec;
    {
        bool filled = false;
        std::uint32_t code = 0;
        if (!fault_guard::guarded([&] { filled = req.fill(req.user, spec); }, &code)) {
            return finish(Result::ArgsFaulted, Stage::Args, code, false, false);
        }
        if (!filled || spec.argc > sizeof(spec.args) / sizeof(spec.args[0])) {
            out.refusal = filled ? "too many script arguments" : spec.refusal;
            return finish(Result::Refused, Stage::Args, 0, false, false);
        }
    }

    // 5. enter
    {
        std::uint32_t code = 0;
        if (!fault_guard::guarded([&] { e.enter(reinterpret_cast<void*>(context), nullptr, save, 1, 0); }, &code))
            return finish(Result::EnterFaulted, Stage::Enter, code, true, true);
    }
    std::uintptr_t thread = 0;
    std::memcpy(&thread, save + kSaveThreadOffset, sizeof(thread));
    if (!thread) return finish(Result::NoThread, Stage::Enter, 0, false, true);
    out.thread = thread;

    // 6. call: the state byte is 2 after enter; it is set to 1 for the call and put back afterwards.
    std::uint8_t saved_state = 0;
    if (!fault_guard::guarded([&] { saved_state = *reinterpret_cast<volatile std::uint8_t*>(thread + kThreadStateOffset); }))
        return finish(Result::BadThreadState, Stage::Call, 0, true, true);
    std::uint64_t return_buffer[kMaxResults] = {};
    const std::uint32_t result_slots =
        spec.result_out ? (spec.result_count < kMaxResults ? spec.result_count : kMaxResults) : 0;
    for (std::uint32_t i = 0; i < result_slots; ++i) return_buffer[i] = kNoResult;
    ScriptFnRef function{spec.code_offset, 0, spec.program};
    std::uint8_t after_state = 0;
    std::uint32_t call_code = 0;
    const bool call_ok = fault_guard::guarded_with_cleanup([&] {
        *reinterpret_cast<volatile std::uint8_t*>(thread + kThreadStateOffset) = kThreadStateRunning;
        e.call(reinterpret_cast<void*>(thread), &function, spec.argc, spec.args, return_buffer, result_slots);
        for (std::uint32_t i = 0; i < result_slots; ++i) spec.result_out[i] = return_buffer[i];
        after_state = *reinterpret_cast<volatile std::uint8_t*>(thread + kThreadStateOffset);
    }, [&] {
        *reinterpret_cast<volatile std::uint8_t*>(thread + kThreadStateOffset) = saved_state;
    }, &call_code);
    out.state = after_state;
    const bool finished = call_ok && after_state == kThreadStateDone;

    // 7. after hook (script heap reads and restores that need the lock)
    bool after_faulted = false;
    std::uint32_t after_code = 0;
    if (req.after && !fault_guard::guarded([&] { req.after(req.user, finished); }, &after_code)) after_faulted = true;

    if (!finished) {
        // No exit: it would return a damaged thread to the pool.
        const auto r = call_ok ? Result::NotFinished : Result::CallFaulted;
        return finish(r, Stage::Call, call_code, true, true);
    }

    // 8. exit
    {
        std::uint32_t code = 0;
        if (!fault_guard::guarded([&] { e.exit(save); }, &code))
            return finish(Result::ExitFaulted, Stage::Exit, code, true, true);
    }
    TlsState after_exit;
    if (!detail::read_tls(tls, after_exit) || after_exit.slot != before.slot)
        return finish(Result::SlotNotRestored, Stage::Exit, 0, true, true);
    if (after_faulted) return finish(Result::AfterFaulted, Stage::After, after_code, true, false);

    // 9. unlock and 10. restore the domain, then verify
    return finish(Result::Ok, Stage::None, 0, false, false);
}

// A scope for a callback that needs the story domain and the VM lock, and optionally a borrowed script
// thread. Natives that allocate script objects (0xABF64623D443A26C and others reach the heap at
// TLS+0x1470 through RVA 0x0068F130, which is null in our UpdateAll hook) need only the domain;
// Natives that register with the running script (DELETE_ENTITY reads the active thread's
// script id through RVA 0x04F61F00, PAUSE_CLOCK an object of that thread) also need `context`: a script thread is borrowed from that
// context with enter and given back with exit around the body, nothing is called through it.
//
// Order: TLS check, set_domain, heap check, VM lock, [enter], body, [exit], unlock, restore_domain,
// verification. `body` runs under the fault guard inside the lock, so script heap addresses it sees
// cannot be moved by the GC: it must copy what it needs out and must not allocate, log, load models
// or wait. It returns false when it hit a fault it handled itself (the Native invoker guards each
// Native and only reports a fault through last_call_fault): that is BodyFaulted too. A fault in the
// body gives BodyFaulted with latch = true; with a borrowed thread exit is then NOT called (it would
// return a damaged thread to the pool), so that one thread stays borrowed. The scope itself is
// undone either way. Script thread only, never nested.
struct ScopeRequest {
    bool (*body)(void* user) noexcept{};
    void* user{};
    std::uintptr_t context{};   // 0: no thread; else borrow a thread of this script context
};

inline Outcome run_scope(const Engine& e, const ScopeRequest& req) noexcept {
    using detail::load;
    using detail::store;
    Outcome out;
    if (!e.set_domain || !e.lock || !e.unlock || !e.restore_domain) return out;
    if (req.context && (!e.enter || !e.exit)) return out;
    if (!req.body) { out.result = Result::NoContext; return out; }
    if (!e.tls) { out.result = Result::NoTls; return out; }

    Frame frame(e, out);
    if (!frame.begin()) return out;
    std::uint32_t code = 0;

    if (!req.context) {
        bool ok = false;
        if (!fault_guard::guarded([&] { ok = req.body(req.user); }, &code))
            return frame.finish(Result::BodyFaulted, Stage::Body, code, true, false);
        if (!ok) return frame.finish(Result::BodyFaulted, Stage::Body, 0, true, false);
        return frame.finish(Result::Ok, Stage::None, 0, false, false);
    }

    volatile std::uint8_t* const tls = frame.tls();
    const detail::TlsState& before = frame.before();
    alignas(16) std::uint8_t save[kSaveSize] = {};
    save[kSaveFlagOffset] = 1;
    if (!fault_guard::guarded([&] { e.enter(reinterpret_cast<void*>(req.context), nullptr, save, 1, 0); }, &code))
        return frame.finish(Result::EnterFaulted, Stage::Enter, code, true, true);
    std::uintptr_t thread = 0;
    std::memcpy(&thread, save + kSaveThreadOffset, sizeof(thread));
    if (!thread) return frame.finish(Result::NoThread, Stage::Enter, 0, false, true);
    out.thread = thread;

    // The state byte is 2 after enter; a running script's thread has 1 while a Native runs.
    std::uint8_t saved_state = 0;
    if (!fault_guard::guarded([&] { saved_state = *reinterpret_cast<volatile std::uint8_t*>(thread + kThreadStateOffset); }))
        return frame.finish(Result::BadThreadState, Stage::Body, 0, true, true);
    bool ok = false;
    const bool body_ran = fault_guard::guarded_with_cleanup([&] {
        *reinterpret_cast<volatile std::uint8_t*>(thread + kThreadStateOffset) = kThreadStateRunning;
        ok = req.body(req.user);
        *reinterpret_cast<volatile std::uint8_t*>(thread + kThreadStateOffset) = saved_state;
    }, [&] {
        *reinterpret_cast<volatile std::uint8_t*>(thread + kThreadStateOffset) = saved_state;
    }, &code);
    out.state = saved_state;
    if (!body_ran || !ok) {
        // No exit: it would return a damaged thread to the pool.
        return frame.finish(Result::BodyFaulted, Stage::Body, body_ran ? 0 : code, true, true);
    }
    if (!fault_guard::guarded([&] { e.exit(save); }, &code))
        return frame.finish(Result::ExitFaulted, Stage::Exit, code, true, true);
    detail::TlsState after_exit;
    if (!detail::read_tls(tls, after_exit) || after_exit.slot != before.slot)
        return frame.finish(Result::SlotNotRestored, Stage::Exit, 0, true, true);
    return frame.finish(Result::Ok, Stage::None, 0, false, false);
}

}  // namespace core
}  // namespace script_call
