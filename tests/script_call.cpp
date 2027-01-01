// Context selection on fake memory, and the domain / lock / enter / call / exit sequence with fake engine functions.
#include "script_call_core.hpp"
#include "group_members.hpp"
#include "script_context.hpp"
#include "script_tls.hpp"

#include <Windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {
int g_failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++g_failures; } } while (0)

using namespace script_context;

// Fake address space: byte blocks at chosen addresses. Anything outside a block is unreadable.
class FakeMemory final : public MemoryReader {
public:
    std::vector<std::uint8_t>& block(std::uintptr_t base, std::size_t size) {
        auto& b = blocks_[base]; b.assign(size, 0); return b;
    }
    template <typename T> void put(std::uintptr_t address, T value) {
        for (auto& [base, data] : blocks_)
            if (address >= base && address + sizeof(T) <= base + data.size()) {
                std::memcpy(data.data() + (address - base), &value, sizeof(T)); return;
            }
        std::printf("test bug: no block for %llx\n", static_cast<unsigned long long>(address)); ++g_failures;
    }
    void unmap(std::uintptr_t base) { blocks_.erase(base); }
    bool read(std::uintptr_t address, void* out, std::size_t size) const noexcept override {
        for (const auto& [base, data] : blocks_)
            if (address >= base && address + size <= base + data.size()) {
                std::memcpy(out, data.data() + (address - base), size); return true;
            }
        return false;
    }
private:
    std::map<std::uintptr_t, std::vector<std::uint8_t>> blocks_;
};

constexpr std::uintptr_t kImageBase = 0x140000000;
constexpr std::size_t kImageSize = 0x0B06D000;
constexpr std::uintptr_t kVtableStory = kImageBase + 0x06308290;
constexpr std::uintptr_t kTable = 0x200000;
constexpr std::uint32_t kCheats = 0xC3607FD5u, kGamemodes = 0x17CA1D94u, kOther = 0x0E8E47D1u;
const ImageRange kImage{kImageBase, kImageSize};

// A program with a hash and imports (program pointer at entry+0 and the hash again at entry+8).
std::uintptr_t g_next_block = 0x1000000;
std::uintptr_t make_program(FakeMemory& mem, std::uint32_t hash, const std::vector<std::uintptr_t>& imports,
                            bool null_first_entry = true) {
    const auto program = g_next_block; g_next_block += 0x1000;
    const auto table = g_next_block; g_next_block += 0x1000;
    mem.block(program, 0x200); mem.block(table, 24 * 16);
    mem.put<std::uint32_t>(program + kProgramHashOffset, hash);
    std::vector<std::uintptr_t> all;
    if (null_first_entry) all.push_back(0);
    all.insert(all.end(), imports.begin(), imports.end());
    mem.put<std::uint32_t>(program + kImportCountOffset, static_cast<std::uint32_t>(all.size()));
    mem.put<std::uint64_t>(program + kImportTableOffset, table);
    for (std::size_t i = 0; i < all.size(); ++i) {
        mem.put<std::uint64_t>(table + i * 24, all[i]);
        std::uint32_t h = 0;
        if (all[i]) mem.read(all[i] + kProgramHashOffset, &h, 4);
        mem.put<std::uint32_t>(table + i * 24 + 8, h);
    }
    return program;
}

std::uintptr_t make_context(FakeMemory& mem, std::uint32_t id, std::uint8_t status, std::uintptr_t program,
                            std::uint32_t root_hash, std::uintptr_t vtable = kVtableStory) {
    const auto ctx = g_next_block; g_next_block += 0x1000;
    mem.block(ctx, 0x400);
    mem.put<std::uint64_t>(ctx, vtable);
    mem.put<std::uint64_t>(ctx + kRootProgramOffset, program);
    mem.put<std::uint32_t>(ctx + kRootHashOffset, root_hash);
    mem.put<std::uint8_t>(ctx + kStatusOffset, status);
    mem.put<std::uint32_t>(ctx + kIdOffset, id);
    return ctx;
}

void set_entry(FakeMemory& mem, std::size_t slot, std::uint32_t id, std::uintptr_t ctx) {
    mem.put<std::uint32_t>(kTable + slot * 16, id);
    mem.put<std::uint64_t>(kTable + slot * 16 + 8, ctx);
}

struct World {
    FakeMemory mem;
    std::uintptr_t cheats, gamemodes, other;
    World() {
        mem.block(kTable, 16 * 64);
        cheats = make_program(mem, kCheats, {});
        gamemodes = make_program(mem, kGamemodes, {});
        other = make_program(mem, kOther, {});
    }
};

Selection pick(World& w, std::initializer_list<std::uint32_t> targets, Stats& stats, std::uint32_t capacity = 64) {
    return select_context(w.mem, kTable, capacity, kImage, targets.begin(), targets.size(), stats);
}

void test_selection() {
    // Shaped like the live list: several scripts import the cheat script, only the main story
    // context (id 6) also imports gamemodes.
    World w;
    const auto main_prog = make_program(w.mem, 0x5B5EEFFE, {w.cheats, w.gamemodes, w.other});
    const auto only_cheats_a = make_program(w.mem, 0x11111111, {w.cheats});
    const auto only_cheats_b = make_program(w.mem, 0x22222222, {w.other, w.cheats});
    const auto ctx6 = make_context(w.mem, 6, 2, main_prog, 0x5B5EEFFE);
    set_entry(w.mem, 0, 26, make_context(w.mem, 26, 2, only_cheats_a, 0x11111111));
    set_entry(w.mem, 1, 6, ctx6);
    set_entry(w.mem, 2, 27, make_context(w.mem, 27, 2, only_cheats_b, 0x22222222));
    set_entry(w.mem, 3, 40, make_context(w.mem, 40, 2, w.other, kOther));
    Stats stats;
    auto s = pick(w, {kCheats, kGamemodes}, stats);
    CHECK(s.context == ctx6 && s.id == 6 && s.status == 2 && s.root_hash == 0x5B5EEFFE);
    CHECK(s.kind == MatchKind::Import && s.import_by_program);
    CHECK(stats.entries == 4 && stats.no_match == 3);
    // Only the cheat script: the lowest id among the importers (6).
    s = pick(w, {kCheats}, stats);
    CHECK(s.id == 6);
    // A context that only imports the cheat script is never chosen for both.
    World w2;
    const auto p = make_program(w2.mem, 0x33333333, {w2.cheats});
    set_entry(w2.mem, 0, 26, make_context(w2.mem, 26, 2, p, 0x33333333));
    s = pick(w2, {kCheats, kGamemodes}, stats);
    CHECK(s.context == 0 && stats.entries == 1 && stats.no_match == 1);
    char line[256];
    const std::uint32_t t[]{kCheats, kGamemodes};
    format_failure(stats, t, 2, line, sizeof(line));
    CHECK(std::strstr(line, "c3607fd5+17ca1d94") && std::strstr(line, "1 table entries") &&
          std::strstr(line, "1 do not run all"));
    // The legacy hash form (entry+8) alone is also evidence; a zero hash never matches.
    World w3;
    const auto q = make_program(w3.mem, 0x44444444, {});
    const auto table = [&] { std::uint64_t v; w3.mem.read(q + kImportTableOffset, &v, 8); return static_cast<std::uintptr_t>(v); }();
    w3.mem.put<std::uint32_t>(q + kImportCountOffset, 2);
    w3.mem.put<std::uint32_t>(table + 24 + 8, kCheats);
    set_entry(w3.mem, 0, 9, make_context(w3.mem, 9, 3, q, 0x44444444));
    s = pick(w3, {kCheats}, stats);
    CHECK(s.id == 9 && s.status == 3 && s.kind == MatchKind::Import && !s.import_by_program);
    s = pick(w3, {0}, stats);  // the null entry 0 has hash 0: must not match a zero target
    CHECK(s.context == 0);
}

void test_root_and_rejections() {
    World w;
    const auto root_prog = make_program(w.mem, kCheats, {});
    const auto ctx = make_context(w.mem, 30, 2, root_prog, kCheats);
    set_entry(w.mem, 0, 30, ctx);
    Stats st;
    auto s = pick(w, {kCheats}, st);
    CHECK(s.context == ctx && s.kind == MatchKind::Root);

    // Wrong id: ctx+0x348 differs from the table id.
    World a; set_entry(a.mem, 0, 31, make_context(a.mem, 99, 2, make_program(a.mem, kCheats, {}), kCheats));
    s = pick(a, {kCheats}, st);
    CHECK(!s.context && st.id_mismatch == 1 && st.entries == 1);
    // Shutting-down statuses and a context that has not run its init.
    for (std::uint8_t status : {1, 4, 5, 6, 7}) {
        World b; set_entry(b.mem, 0, 5, make_context(b.mem, 5, status, make_program(b.mem, kCheats, {}), kCheats));
        s = pick(b, {kCheats}, st);
        CHECK(!s.context && st.bad_status == 1);
    }
    // Vtable outside the image.
    World c; set_entry(c.mem, 0, 5, make_context(c.mem, 5, 2, make_program(c.mem, kCheats, {}), kCheats, 0x1000));
    s = pick(c, {kCheats}, st);
    CHECK(!s.context && st.bad_vtable == 1);
    // Unreadable context: the entry points at memory that is not mapped; the next entry is still found.
    World d;
    const auto good = make_context(d.mem, 8, 2, make_program(d.mem, kCheats, {}), kCheats);
    set_entry(d.mem, 0, 7, 0x7000000);
    set_entry(d.mem, 1, 8, good);
    s = pick(d, {kCheats}, st);
    CHECK(s.context == good && st.unreadable == 1);
    // Unreadable program (context fine, program block missing): no match, no guess.
    World e;
    const auto prog = make_program(e.mem, kCheats, {});
    set_entry(e.mem, 0, 3, make_context(e.mem, 3, 2, prog, 0xABCDEF01));
    e.mem.unmap(prog);
    s = pick(e, {kCheats}, st);
    CHECK(!s.context && st.no_match == 1);
    // Empty table and bad capacity.
    World f;
    s = pick(f, {kCheats}, st);
    CHECK(!s.context && st.entries == 0);
    s = pick(f, {kCheats}, st, 100000);
    CHECK(!s.context);
    // Lowest id wins regardless of table order.
    World g;
    const auto p1 = make_program(g.mem, kCheats, {});
    const auto c_hi = make_context(g.mem, 40, 2, p1, kCheats);
    const auto c_lo = make_context(g.mem, 12, 2, p1, kCheats);
    set_entry(g.mem, 0, 40, c_hi);
    set_entry(g.mem, 5, 12, c_lo);
    s = pick(g, {kCheats}, st);
    CHECK(s.id == 12 && s.context == c_lo);
}

// ---- domain / lock / enter / call / exit --------------------------------------------------------
using namespace script_call;

// Fake script TLS block, three fake heaps (domains 0..2, [heap+0x3988] = index) and fake engine
// functions that keep the same bookkeeping as the real ones: set_domain saves the old domain and
// sets TLS+0x1458 / +0x1470, lock and unlock move both counts, restore_domain puts the fields back.
alignas(16) volatile std::uint8_t g_tls[0x1500];
alignas(16) volatile std::uint8_t g_tls2[0x1500];   // a second thread's block
volatile std::uint8_t* g_cur = g_tls;                 // the block the fakes work on
alignas(16) std::uint8_t g_heaps[3][0x4000];
alignas(16) std::uint8_t g_thread_block[0x40];

template <typename T> T ld(std::size_t off) { return *reinterpret_cast<volatile T*>(g_cur + off); }
template <typename T> void st(std::size_t off, T v) { *reinterpret_cast<volatile T*>(g_cur + off) = v; }

std::vector<char> g_order;
enum Fault { None = 0, SetDomain, Lock, Args, Enter, Call, After, Exit, Unlock, Restore };
int g_fault = 0;
int g_lock_fault_mode = 0;       // 0 before any change, 1 after the counter only, 2 after both counters
int g_set_domain_partial = 0;    // 1: the fake writes the fields and then faults
bool g_null_heap = false;        // the story domain has no heap
int g_heap_index = 2;            // value of [heap+0x3988] of the story heap
bool g_null_thread = false;
bool g_leave_state = false;      // the call returns without reaching state 2
bool g_exit_leaves_slot = false;
bool g_refuse = false;
bool g_restore_noop = false;     // restore_domain does nothing: the cleanup cannot verify
bool g_unlock_noop = false;      // unlock does nothing (faults without effect when g_fault == Unlock)
int g_call_extra_locks = 0;      // the script leaves this many extra nested locks
std::int32_t g_depth_at_call = -1, g_domain_at_enter = -1, g_domain_at_call = -1;
std::uint64_t g_seen_program = 0, g_seen_arg0 = 0;
// Return slots: what the fake engine call was asked for, and what it returns (-1 = nothing).
std::uint32_t g_seen_result_count = 99;
int g_fake_return = -1;
std::uint64_t g_fake_return_value = 0;
std::uint32_t g_seen_offset = 0;
std::uintptr_t g_arg_context = 0, g_slot_at_call = 0;
bool g_after_finished = false;

void crash() { *static_cast<volatile int*>(nullptr) = 1; }

std::uint64_t heap_of(std::int32_t domain) {
    if (domain < 0 || domain > 2) return 0;
    if (domain == 2 && g_null_heap) return 0;
    return reinterpret_cast<std::uint64_t>(g_heaps[domain]);
}
std::int32_t idx_of_current() {
    const auto heap = ld<std::uint64_t>(core::kTlsHeapOffset);
    return heap ? *reinterpret_cast<std::int32_t*>(heap + core::kHeapIndexOffset) : -1;
}
void bump(std::int32_t delta) {
    const auto idx = idx_of_current();
    st<std::int32_t>(core::kTlsEnterCountBase + idx * 4, ld<std::int32_t>(core::kTlsEnterCountBase + idx * 4) + delta);
    st<std::int32_t>(core::kTlsLockCountBase + idx * 4, ld<std::int32_t>(core::kTlsLockCountBase + idx * 4) + delta);
}

void fake_set_domain(std::int32_t* saved, std::int32_t domain) {
    g_order.push_back('D');
    saved[0] = ld<std::int32_t>(core::kTlsDomainOffset);
    saved[1] = -1;
    if (g_fault == SetDomain) {
        if (g_set_domain_partial) {
            st<std::int32_t>(core::kTlsDomainOffset, domain);
            st<std::uint64_t>(core::kTlsHeapOffset, heap_of(domain));
        }
        crash();
    }
    st<std::int32_t>(core::kTlsDomainOffset, domain);
    st<std::uint64_t>(core::kTlsHeapOffset, heap_of(domain));
}
void fake_lock() {
    g_order.push_back('L');
    if (g_fault == Lock && g_lock_fault_mode == 0) crash();
    const auto idx = idx_of_current();
    st<std::int32_t>(core::kTlsEnterCountBase + idx * 4, ld<std::int32_t>(core::kTlsEnterCountBase + idx * 4) + 1);
    if (g_fault == Lock && g_lock_fault_mode == 1) crash();
    st<std::int32_t>(core::kTlsLockCountBase + idx * 4, ld<std::int32_t>(core::kTlsLockCountBase + idx * 4) + 1);
    if (g_fault == Lock && g_lock_fault_mode == 2) crash();
}
void fake_unlock() {
    g_order.push_back('U');
    if (g_fault == Unlock) crash();
    if (!g_unlock_noop) bump(-1);
}
void fake_restore(std::int32_t* saved) {
    g_order.push_back('R');
    if (g_fault == Restore) crash();
    if (g_restore_noop) return;
    st<std::int32_t>(core::kTlsDomainOffset, saved[0]);
    st<std::uint64_t>(core::kTlsHeapOffset, saved[0] == 4 ? 0 : heap_of(saved[0]));
}
void fake_enter(void* context, void* thread, void* save, std::uint32_t flag, std::uint32_t) {
    g_order.push_back('E');
    g_arg_context = reinterpret_cast<std::uintptr_t>(context);
    g_domain_at_enter = ld<std::int32_t>(core::kTlsDomainOffset);
    if (g_fault == Enter) { st<std::uint64_t>(core::kTlsSlotOffset, 0x5555); crash(); }  // dirty slot, then fault
    CHECK(thread == nullptr && flag == 1);
    auto* bytes = static_cast<std::uint8_t*>(save);
    CHECK(bytes[core::kSaveFlagOffset] == 1);
    CHECK(reinterpret_cast<std::uintptr_t>(save) % 16 == 0);
    const auto t = g_null_thread ? std::uintptr_t{0} : reinterpret_cast<std::uintptr_t>(g_thread_block);
    std::memcpy(bytes + core::kSaveThreadOffset, &t, sizeof(t));
    g_thread_block[core::kThreadStateOffset] = 2;   // enter sets the state byte to 2
    st<std::uint64_t>(core::kTlsSlotOffset, t);     // and makes the thread the active one
}
void fake_call(void* thread, ScriptFnRef* fn, std::uint32_t, const std::uint64_t* args, std::uint64_t* ret, std::uint32_t nret) {
    g_order.push_back('C');
    g_seen_result_count = nret;
    CHECK(thread == g_thread_block);
    g_slot_at_call = ld<std::uint64_t>(core::kTlsSlotOffset);
    g_depth_at_call = ld<std::int32_t>(core::kTlsLockCountBase + 2 * 4);
    g_domain_at_call = ld<std::int32_t>(core::kTlsDomainOffset);
    g_seen_program = fn->program; g_seen_offset = fn->offset; g_seen_arg0 = args[0];
    CHECK(g_thread_block[core::kThreadStateOffset] == 1);  // set to running for the call
    for (int i = 0; i < g_call_extra_locks; ++i) bump(1);
    for (int i = 0; i > g_call_extra_locks; --i) bump(-1);
    if (g_fault == Call) crash();
    if (g_fake_return >= 0 && nret > 0) ret[0] = g_fake_return_value;
    if (!g_leave_state) g_thread_block[core::kThreadStateOffset] = 2;
}
void fake_exit(void*) {
    g_order.push_back('X');
    if (g_fault == Exit) crash();
    if (!g_exit_leaves_slot) st<std::uint64_t>(core::kTlsSlotOffset, 0);
}

bool fake_fill(void*, CallSpec& spec) noexcept {
    g_order.push_back('F');
    if (g_fault == Args) *static_cast<volatile int*>(nullptr) = 1;
    if (g_refuse) { spec.refusal = "no manager"; return false; }
    spec.code_offset = 0x0975A2; spec.program = 0xAABB; spec.argc = 2; spec.args[0] = 0xCAFE; spec.args[1] = 1;
    return true;
}
void fake_after(void*, bool finished) noexcept {
    g_order.push_back('A');
    g_after_finished = finished;
    if (g_fault == After) *static_cast<volatile int*>(nullptr) = 1;
}

core::Engine make_engine() {
    core::Engine engine;
    engine.enter = fake_enter; engine.call = fake_call; engine.exit = fake_exit;
    engine.set_domain = fake_set_domain; engine.lock = fake_lock; engine.unlock = fake_unlock;
    engine.restore_domain = fake_restore;
    engine.tls = g_cur;
    return engine;
}

void reset(std::int32_t domain = 4) {
    g_cur = g_tls;
    for (std::size_t i = 0; i < sizeof(g_tls); ++i) { g_tls[i] = 0; g_tls2[i] = 0; }
    for (int i = 0; i < 3; ++i) {
        std::memset(g_heaps[i], 0, sizeof(g_heaps[i]));
        *reinterpret_cast<std::int32_t*>(g_heaps[i] + core::kHeapIndexOffset) = i;
    }
    st<std::int32_t>(core::kTlsDomainOffset, domain);
    st<std::uint64_t>(core::kTlsHeapOffset, domain == 4 ? 0 : heap_of(domain));
    g_fault = None; g_lock_fault_mode = 0; g_set_domain_partial = 0; g_null_heap = false; g_heap_index = 2;
    g_null_thread = false; g_leave_state = false; g_exit_leaves_slot = false; g_refuse = false;
    g_restore_noop = false; g_unlock_noop = false; g_call_extra_locks = 0;
    g_depth_at_call = -1; g_domain_at_enter = -1; g_domain_at_call = -1; g_after_finished = false;
    g_order.clear();
}

// The thread's domain, heap, slot and every tracked count are as they were.
bool tls_is(std::int32_t domain) {
    if (ld<std::int32_t>(core::kTlsDomainOffset) != domain) return false;
    if (ld<std::uint64_t>(core::kTlsHeapOffset) != (domain == 4 ? 0 : heap_of(domain))) return false;
    if (ld<std::uint64_t>(core::kTlsSlotOffset) != 0) return false;
    for (int i = 0; i < core::kTrackedHeaps; ++i)
        if (ld<std::int32_t>(core::kTlsEnterCountBase + i * 4) != 0 || ld<std::int32_t>(core::kTlsLockCountBase + i * 4) != 0)
            return false;
    return true;
}

core::Outcome run_fake(std::uintptr_t context = 0x1234500, bool with_after = true) {
    g_order.clear();
    g_thread_block[core::kThreadStateOffset] = 0;
    Request req;
    req.fill = fake_fill;
    if (with_after) req.after = fake_after;
    return core::run(make_engine(), context, req);
}
std::string order() { return std::string(g_order.begin(), g_order.end()); }

void test_sequence() {
    // Success: the full order, the domain and the lock held around enter/call/exit.
    reset();
    auto o = run_fake();
    CHECK(o.result == Result::Ok && !o.latch && o.cleanup_verified && o.unlocks == 1);
    CHECK(order() == "DLFECAXUR");
    CHECK(g_arg_context == 0x1234500 && g_slot_at_call == reinterpret_cast<std::uintptr_t>(g_thread_block));
    CHECK(g_seen_program == 0xAABB && g_seen_offset == 0x0975A2 && g_seen_arg0 == 0xCAFE);
    CHECK(g_domain_at_enter == 2 && g_domain_at_call == 2 && g_depth_at_call == 1);
    CHECK(o.heap == reinterpret_cast<std::uintptr_t>(g_heaps[2]) && o.heap_index == 2 && o.domain_before == 4);
    CHECK(o.lock_before == 0 && o.lock_after == 0 && o.enter_before == 0 && o.enter_after == 0);
    CHECK(g_after_finished);
    CHECK(tls_is(4));
    CHECK(g_thread_block[core::kThreadStateOffset] == 2);  // restored to the value after enter

    // Without an after callback.
    reset();
    o = run_fake(0x1234500, false);
    CHECK(o.result == Result::Ok && order() == "DLFECXUR" && tls_is(4));

    // The thread was in another domain: it is back there afterwards, with its own counts.
    reset(1);
    o = run_fake();
    CHECK(o.result == Result::Ok && o.domain_before == 1 && order() == "DLFECAXUR");
    CHECK(tls_is(1));

    // Two rounds in a row (activation, then the handler).
    reset();
    CHECK(run_fake().result == Result::Ok);
    CHECK(run_fake().result == Result::Ok);
    CHECK(tls_is(4));

    // Occupied slot: nothing is called and the slot is untouched.
    reset(); st<std::uint64_t>(core::kTlsSlotOffset, 0x777000);
    o = run_fake();
    CHECK(o.result == Result::SlotBusy && g_order.empty() && !o.latch && ld<std::uint64_t>(core::kTlsSlotOffset) == 0x777000);

    // No context, an engine without functions, and no TLS block.
    reset();
    CHECK(run_fake(0).result == Result::NoContext && g_order.empty());
    core::Engine none{};
    Request req; req.fill = fake_fill;
    CHECK(core::run(none, 1, req).result == Result::Unavailable);
    auto no_tls = make_engine(); no_tls.tls = nullptr;
    CHECK(core::run(no_tls, 1, req).result == Result::NoTls && g_order.empty());
    auto no_lock = make_engine(); no_lock.lock = nullptr;
    CHECK(core::run(no_lock, 1, req).result == Result::Unavailable && g_order.empty());

    // The story domain has no heap on this thread: only the domain is undone. No latch.
    reset(); g_null_heap = true;
    o = run_fake();
    CHECK(o.result == Result::NoHeap && !o.latch && o.cleanup_verified && order() == "DR" && tls_is(4));
    // The heap is not the domain's own.
    reset(); *reinterpret_cast<std::int32_t*>(g_heaps[2] + core::kHeapIndexOffset) = 1;
    o = run_fake();
    CHECK(o.result == Result::BadHeap && !o.latch && o.cleanup_verified && order() == "DR" && tls_is(4));

    // The argument callback refuses: lock released, domain restored, nothing entered, no latch.
    reset(); g_refuse = true;
    o = run_fake();
    CHECK(o.result == Result::Refused && o.stage == Stage::Args && !o.latch && o.cleanup_verified);
    CHECK(o.refusal && std::strcmp(o.refusal, "no manager") == 0);
    CHECK(order() == "DLFUR" && tls_is(4));
    // ... and faults.
    reset(); g_fault = Args;
    o = run_fake();
    CHECK(o.result == Result::ArgsFaulted && o.stage == Stage::Args && !o.latch && o.cleanup_verified && o.fault_code != 0);
    CHECK(order() == "DLFUR" && tls_is(4));
    // Too many arguments (the limit is 14: the garage manager's register call).
    reset();
    {
        Request many;
        many.fill = [](void*, CallSpec& spec) noexcept { spec.argc = 15; return true; };
        o = core::run(make_engine(), 0x1234500, many);
        CHECK(o.result == Result::Refused && !o.latch && order() == "DLUR" && tls_is(4));
    }

    // A fault at each of the eight steps. Each case: result, stage, order, and the thread's state
    // afterwards (domain, heap, slot and counts as before) with the cleanup verified.
    struct Case { int fault; Result result; Stage stage; const char* order; bool latch; };
    const Case cases[] = {
        {Enter,   Result::EnterFaulted, Stage::Enter, "DLFEUR",     true},   // slot was dirtied by the fake
        {Call,    Result::CallFaulted,  Stage::Call,  "DLFECAUR",   true},   // no exit
        {After,   Result::AfterFaulted, Stage::After, "DLFECAXUR",  true},
        {Exit,    Result::ExitFaulted,  Stage::Exit,  "DLFECAXUR",  true},
    };
    for (const auto& c : cases) {
        reset(); g_fault = c.fault;
        o = run_fake();
        CHECK(o.result == c.result && o.stage == c.stage && o.latch == c.latch);
        CHECK(order() == c.order);
        CHECK(o.cleanup_verified && tls_is(4));
        CHECK(c.fault == Enter || c.fault == After || c.fault == Exit || o.fault_code != 0);
    }
    // A faulted call: the thread's state byte is put back, exit is not called.
    reset(); g_fault = Call;
    o = run_fake();
    CHECK(g_thread_block[core::kThreadStateOffset] == 2 && order().find('X') == std::string::npos);
    CHECK(!g_after_finished);   // the after callback is told the call did not finish

    // Set domain faults after writing the fields: they are put back by the core.
    reset(); g_fault = SetDomain; g_set_domain_partial = 1;
    o = run_fake();
    CHECK(o.result == Result::SetDomainFaulted && o.stage == Stage::Domain && o.latch && o.cleanup_verified);
    CHECK(order() == "D" && tls_is(4));
    reset(); g_fault = SetDomain;
    o = run_fake();
    CHECK(o.result == Result::SetDomainFaulted && o.latch && order() == "D" && tls_is(4));

    // Lock faults: before any change, after the counter, after both counters (lock taken).
    reset(); g_fault = Lock; g_lock_fault_mode = 0;
    o = run_fake();
    CHECK(o.result == Result::LockFaulted && o.stage == Stage::Lock && o.latch && o.cleanup_verified);
    CHECK(order() == "DLR" && tls_is(4));
    reset(); g_fault = Lock; g_lock_fault_mode = 2;
    o = run_fake();
    CHECK(o.result == Result::LockFaulted && o.latch && o.cleanup_verified && order() == "DLUR" && tls_is(4));
    // The counter moved but the depth did not: the counter is put back, but the lock word's state
    // is unknown, so the cleanup is reported as not verified and the latch is set.
    reset(); g_fault = Lock; g_lock_fault_mode = 1;
    o = run_fake();
    CHECK(o.result == Result::LockFaulted && o.latch && !o.cleanup_verified && order() == "DLR" && tls_is(4));

    // Unlock faults (the fake does nothing): the depth stays, which the verification reports.
    reset(); g_fault = Unlock;
    o = run_fake();
    CHECK(o.result == Result::UnlockFaulted && o.stage == Stage::Unlock && o.latch && !o.cleanup_verified);
    CHECK(order() == "DLFECAXUR");
    CHECK(ld<std::int32_t>(core::kTlsDomainOffset) == 4);   // the domain was still restored

    // Restore faults without effect: the saved[1] == -1 fallback writes the fields back.
    reset(); g_fault = Restore;
    o = run_fake();
    CHECK(o.result == Result::RestoreFaulted && o.stage == Stage::Restore && o.latch && !o.cleanup_verified);
    CHECK(tls_is(4));
    // Restore does nothing: the check finds the domain still set.
    reset(); g_restore_noop = true;
    o = run_fake();
    CHECK(o.result == Result::CleanupNotVerified && o.latch && !o.cleanup_verified && !tls_is(4));

    // The call returns without finishing: no exit, cleanup done, latch.
    reset(); g_leave_state = true;
    o = run_fake();
    CHECK(o.result == Result::NotFinished && o.latch && o.state == 1 && o.cleanup_verified);
    CHECK(order() == "DLFECAUR" && tls_is(4));

    // Enter returns a null thread: slot put back, no exit, no latch.
    reset(); g_null_thread = true;
    o = run_fake();
    CHECK(o.result == Result::NoThread && !o.latch && o.cleanup_verified && order() == "DLFEUR" && tls_is(4));

    // Exit leaves the slot set: restored and reported.
    reset(); g_exit_leaves_slot = true;
    o = run_fake();
    CHECK(o.result == Result::SlotNotRestored && o.latch && o.cleanup_verified && tls_is(4));

    // A faulted call that left extra nested locks: unlocked down to the earlier depth, never below.
    reset(); g_fault = Call; g_call_extra_locks = 2;
    o = run_fake();
    CHECK(o.result == Result::CallFaulted && o.latch && o.unlocks == 3 && o.cleanup_verified);
    CHECK(order() == "DLFECAUUUR" && tls_is(4));
    // A finished call that left extra locks: also cleaned, and reported through unlocks.
    reset(); g_call_extra_locks = 1;
    o = run_fake();
    CHECK(o.result == Result::Ok && o.unlocks == 2 && o.cleanup_verified && tls_is(4));
    // More than the bound: stops at the bound, the check fails, latch.
    reset(); g_fault = Call; g_call_extra_locks = 40;
    o = run_fake();
    CHECK(o.result == Result::CallFaulted && o.unlocks == core::kMaxUnlocks && !o.cleanup_verified && o.latch);
    // Never below the recorded depth: the thread already held this heap's lock (depth 1) before.
    reset();
    st<std::int32_t>(core::kTlsEnterCountBase + 2 * 4, 1);
    st<std::int32_t>(core::kTlsLockCountBase + 2 * 4, 1);
    o = run_fake();
    CHECK(o.result == Result::Ok && o.unlocks == 1 && o.lock_before == 1 && o.lock_after == 1 && o.cleanup_verified);
    CHECK(ld<std::int32_t>(core::kTlsLockCountBase + 2 * 4) == 1 && ld<std::int32_t>(core::kTlsEnterCountBase + 2 * 4) == 1);
    // ... and a script that unlocked more than it locked is caught by the verification.
    reset();
    st<std::int32_t>(core::kTlsEnterCountBase + 2 * 4, 1);
    st<std::int32_t>(core::kTlsLockCountBase + 2 * 4, 1);
    g_call_extra_locks = -2;   // two surplus unlocks inside the call
    o = run_fake();
    CHECK(o.result == Result::CleanupNotVerified && o.latch && !o.cleanup_verified && o.unlocks == 0);

    // The block is not the game's: an all-zero block (what slot 0 held under the runner) has domain
    // 0 and no heap. Nothing is called or written, and nothing is latched.
    reset();
    o = run_fake();   // domain 4, null heap: plausible (the normal hook state)
    CHECK(o.result == Result::Ok);
    for (std::size_t i = 0; i < sizeof(g_tls); ++i) g_tls[i] = 0;
    g_order.clear();
    o = run_fake();
    CHECK(o.result == Result::BadTls && !o.latch && g_order.empty() && o.tls == reinterpret_cast<std::uintptr_t>(g_tls));
    {
        bool all_zero = true;
        for (std::size_t i = 0; i < sizeof(g_tls); ++i) all_zero = all_zero && g_tls[i] == 0;
        CHECK(all_zero);
    }
    // Other implausible states: domain out of range, domain 4 with a heap, a domain with no heap,
    // a heap whose index is not the domain's, negative counts.
    reset(); st<std::int32_t>(core::kTlsDomainOffset, 5);
    CHECK(run_fake().result == Result::BadTls && g_order.empty());
    reset(); st<std::uint64_t>(core::kTlsHeapOffset, heap_of(2));   // domain 4 with a heap
    CHECK(run_fake().result == Result::BadTls && g_order.empty());
    reset(1); st<std::uint64_t>(core::kTlsHeapOffset, 0);           // domain 1 without a heap
    CHECK(run_fake().result == Result::BadTls && g_order.empty());
    reset(1); st<std::uint64_t>(core::kTlsHeapOffset, heap_of(0));  // domain 1 with heap 0
    CHECK(run_fake().result == Result::BadTls && g_order.empty());
    reset(); st<std::int32_t>(core::kTlsLockCountBase, -1);
    CHECK(run_fake().result == Result::BadTls && g_order.empty());
    reset(); st<std::int32_t>(core::kTlsEnterCountBase + 8, -3);
    CHECK(run_fake().result == Result::BadTls && g_order.empty());
    // Index 3 (+0x146C) has no known meaning and is not looked at.
    reset(); st<std::int32_t>(core::kTlsLockCountBase + 12, -7);
    CHECK(run_fake().result == Result::Ok);
    // Domain 3 (table entry is other data) with a non-null "heap" passes the shape check.
    {
        core::detail::TlsState shape;
        shape.domain = 3; shape.heap = 0x12340000;
        CHECK(core::detail::plausible(shape));
        shape.domain = 4;   // domain 4 must not have a heap
        CHECK(!core::detail::plausible(shape));
    }

    // A different block on the next call (per thread): each is handled on its own.
    reset();
    CHECK(run_fake().result == Result::Ok);
    g_cur = g_tls2;
    st<std::int32_t>(core::kTlsDomainOffset, 1); st<std::uint64_t>(core::kTlsHeapOffset, heap_of(1));
    o = run_fake();
    CHECK(o.result == Result::Ok && o.tls == reinterpret_cast<std::uintptr_t>(g_tls2) && o.domain_before == 1);
    CHECK(tls_is(1));
    g_cur = g_tls;
    CHECK(tls_is(4));
}

// ---- how the game's TLS block is reached ------------------------------------------------------
std::uintptr_t g_fake_gs58 = 0;
std::uintptr_t fake_gs58() { return g_fake_gs58; }
std::uintptr_t g_stub_cell = 0;
int g_stub_calls = 0;
std::uintptr_t fake_stub() { ++g_stub_calls; return g_stub_cell; }
std::uintptr_t crashing_stub() { *static_cast<volatile int*>(nullptr) = 1; return 1; }

void test_tls_site() {
    using script_tls::Form;
    // classify: the unpatched load.
    const std::uint8_t direct[9] = {0x65, 0x48, 0x8B, 0x04, 0x25, 0x58, 0x00, 0x00, 0x00};
    auto site = script_tls::classify(direct, 0x140004F00);
    CHECK(site.form == Form::Direct && site.stub == 0);
    // The runner's call + 4-byte nop: target = address + 5 + rel32, below the image.
    std::uint8_t patched[9] = {0xE8, 0, 0, 0, 0, 0x0F, 0x1F, 0x40, 0x00};
    const std::uintptr_t address = 0x140000000 + 0x4F61F00, stub = 0x140000000 - 0x10000 + 0x20;
    const std::int32_t rel = static_cast<std::int32_t>(static_cast<std::intptr_t>(stub) - static_cast<std::intptr_t>(address + 5));
    std::memcpy(patched + 1, &rel, 4);
    site = script_tls::classify(patched, address);
    CHECK(site.form == Form::Stub && site.stub == stub && std::memcmp(site.bytes, patched, 9) == 0);
    // Anything else, including a near miss of each form.
    const std::uint8_t other[9] = {0x65, 0x48, 0x8B, 0x0C, 0x25, 0x58, 0x00, 0x00, 0x00};  // load into rcx
    CHECK(script_tls::classify(other, address).form == Form::Unknown);
    std::uint8_t near_miss[9]; std::memcpy(near_miss, patched, 9); near_miss[7] = 0x41;
    CHECK(script_tls::classify(near_miss, address).form == Form::Unknown);
    const std::uint8_t zeros[9] = {};
    CHECK(script_tls::classify(zeros, address).form == Form::Unknown);

    // block(), direct: gs:[0x58] is the TLS array; the game's block is its slot 0.
    std::uintptr_t array[4] = {0x1111000, 0, 0, 0};
    g_fake_gs58 = reinterpret_cast<std::uintptr_t>(array);
    script_tls::Site d; d.form = Form::Direct;
    CHECK(script_tls::block(d, fake_gs58) == 0x1111000);
    g_fake_gs58 = 0;
    CHECK(script_tls::block(d, fake_gs58) == 0);          // no TLS array
    CHECK(script_tls::block(d, nullptr) == 0);
    // block(), stub: the stub returns what the code reads [rax] from; no gs reader is used.
    std::uintptr_t cell = 0x2222000;
    g_stub_cell = reinterpret_cast<std::uintptr_t>(&cell);
    script_tls::Site st_site; st_site.form = Form::Stub; st_site.stub = reinterpret_cast<std::uintptr_t>(&fake_stub);
    g_stub_calls = 0;
    CHECK(script_tls::block(st_site, nullptr) == 0x2222000 && g_stub_calls == 1);
    // The block is looked up on every call (it is per thread): another cell, another block.
    std::uintptr_t other_cell = 0x3333000;
    g_stub_cell = reinterpret_cast<std::uintptr_t>(&other_cell);
    CHECK(script_tls::block(st_site, nullptr) == 0x3333000 && g_stub_calls == 2);
    // A stub that faults, an unreadable cell, and an unknown form all give 0.
    script_tls::Site bad; bad.form = Form::Stub; bad.stub = reinterpret_cast<std::uintptr_t>(&crashing_stub);
    CHECK(script_tls::block(bad, nullptr) == 0);
    g_stub_cell = 0x10;
    CHECK(script_tls::block(st_site, nullptr) == 0);
    script_tls::Site unknown;
    CHECK(script_tls::block(unknown, fake_gs58) == 0);
}

// ---- run_scope: domain + VM lock around a callback, no thread ----------------------------------
int g_body_mode = 0;   // 0 fine, 1 faults, 2 leaves two extra nested locks
std::int32_t g_body_domain = -1, g_body_depth = -1;
std::uint64_t g_body_slot = 1;
int g_body_runs = 0;
bool fake_body(void*) noexcept {
    g_order.push_back('B');
    ++g_body_runs;
    g_body_domain = ld<std::int32_t>(core::kTlsDomainOffset);
    g_body_depth = ld<std::int32_t>(core::kTlsLockCountBase + 2 * 4);
    g_body_slot = ld<std::uint64_t>(core::kTlsSlotOffset);
    if (g_body_mode == 2) { bump(1); bump(1); }
    if (g_body_mode == 1) *static_cast<volatile int*>(nullptr) = 1;
    return g_body_mode != 3;   // mode 3: a fault the body handled itself
}
core::Outcome run_scope_fake(std::uintptr_t context = 0) {
    g_order.clear();
    g_body_domain = -1; g_body_depth = -1; g_body_slot = 1; g_body_runs = 0;
    core::ScopeRequest request;
    request.body = fake_body;
    request.context = context;
    return core::run_scope(make_engine(), request);
}

// Return slots: none asked for by default; when asked, the value comes back and "nothing returned" is marked.
void test_results() {
    reset();
    g_fake_return = -1;
    auto o = run_fake();
    CHECK(o.result == Result::Ok && g_seen_result_count == 0);

    static std::uint64_t out[2];
    static std::uint32_t want = 1;
    static bool use_out = true;
    auto fill = [](void*, CallSpec& spec) noexcept {
        spec.code_offset = 0x19DDD9; spec.program = 0xAABB; spec.argc = 2; spec.args[0] = 0xCAFE; spec.args[1] = 1;
        if (use_out) spec.result_out = out;
        spec.result_count = want;
        return true;
    };
    auto run_asking = [&]() {
        g_order.clear();
        g_thread_block[core::kThreadStateOffset] = 0;
        Request req;
        req.fill = fill;
        return core::run(make_engine(), 0x1234500, req);
    };
    // The function returns 1: it arrives in out[0].
    reset(); out[0] = out[1] = 7; g_fake_return = 1; g_fake_return_value = 1;
    o = run_asking();
    CHECK(o.result == Result::Ok && g_seen_result_count == 1 && out[0] == 1 && out[1] == 7 && tls_is(4));
    // It returns false (0): that is a result, not "nothing".
    reset(); g_fake_return = 1; g_fake_return_value = 0;
    o = run_asking();
    CHECK(o.result == Result::Ok && out[0] == 0);
    // It returns nothing: the marker stays.
    reset(); g_fake_return = -1;
    o = run_asking();
    CHECK(o.result == Result::Ok && out[0] == kNoResult);
    // More slots than the engine call can hold are clamped; no buffer means none are asked for.
    reset(); want = 100; g_fake_return = 1; g_fake_return_value = 5;
    o = run_asking();
    CHECK(o.result == Result::Ok && g_seen_result_count == kMaxResults && out[0] == 5);
    reset(); want = 1; use_out = false;
    o = run_asking();
    CHECK(o.result == Result::Ok && g_seen_result_count == 0);
    // A fault in the call copies nothing and latches as before.
    reset(); use_out = true; out[0] = 7; g_fault = Call;
    o = run_asking();
    CHECK(o.result == Result::CallFaulted && o.latch && out[0] == 7);
    g_fault = None; g_fake_return = -1; want = 1; use_out = true;
}

void test_scope() {
    // Success: domain 2 and the lock held around the body, no thread entered, everything back after.
    reset();
    auto o = run_scope_fake();
    CHECK(o.result == Result::Ok && !o.latch && o.cleanup_verified && o.unlocks == 1);
    CHECK(order() == "DLBUR");
    CHECK(g_body_domain == 2 && g_body_depth == 1 && g_body_slot == 0);   // the slot is never written
    CHECK(o.heap == reinterpret_cast<std::uintptr_t>(g_heaps[2]) && o.heap_index == 2 && o.domain_before == 4);
    CHECK(tls_is(4));
    // From another domain, twice in a row, next to a normal call.
    reset(1);
    CHECK(run_scope_fake().result == Result::Ok && tls_is(1));
    reset();
    CHECK(run_scope_fake().result == Result::Ok && run_scope_fake().result == Result::Ok && tls_is(4));
    CHECK(run_fake().result == Result::Ok && order() == "DLFECAXUR" && tls_is(4));

    // A fault in the body: the scope is still undone, the caller gets BodyFaulted and a latch flag.
    reset(); g_body_mode = 1;
    o = run_scope_fake();
    CHECK(o.result == Result::BodyFaulted && o.stage == Stage::Body && o.latch && o.cleanup_verified);
    CHECK(o.fault_code == 0xC0000005u && order() == "DLBUR" && tls_is(4));
    g_body_mode = 0;
    // Locks the body leaves behind are released down to the depth before the scope, never below.
    reset(); g_body_mode = 2;
    o = run_scope_fake();
    CHECK(o.result == Result::Ok && o.unlocks == 3 && tls_is(4));
    g_body_mode = 0;

    // Refusals: the body never runs and nothing is changed.
    reset(); st<std::uint64_t>(core::kTlsSlotOffset, 0x777000);
    o = run_scope_fake();
    CHECK(o.result == Result::SlotBusy && g_body_runs == 0 && g_order.empty() && ld<std::uint64_t>(core::kTlsSlotOffset) == 0x777000);
    reset();
    for (std::size_t i = 0; i < sizeof(g_tls); ++i) g_tls[i] = 0;   // the block of the wrong TLS slot
    o = run_scope_fake();
    CHECK(o.result == Result::BadTls && !o.latch && g_body_runs == 0 && g_order.empty());
    reset(); g_null_heap = true;
    o = run_scope_fake();
    CHECK(o.result == Result::NoHeap && !o.latch && g_body_runs == 0 && order() == "DR" && tls_is(4));
    reset(); g_heap_index = 2; *reinterpret_cast<std::int32_t*>(g_heaps[2] + core::kHeapIndexOffset) = 1;
    o = run_scope_fake();
    CHECK(o.result == Result::BadHeap && g_body_runs == 0 && order() == "DR");
    reset(); g_fault = SetDomain;
    o = run_scope_fake();
    CHECK(o.result == Result::SetDomainFaulted && o.latch && g_body_runs == 0);
    reset(); g_fault = Lock;
    o = run_scope_fake();
    CHECK(o.result == Result::LockFaulted && o.latch && g_body_runs == 0);
    // Cleanup failures after the body ran.
    reset(); g_fault = Unlock;
    o = run_scope_fake();
    CHECK(o.result == Result::UnlockFaulted && o.latch && g_body_runs == 1);
    reset(); g_restore_noop = true;
    o = run_scope_fake();
    CHECK(o.result == Result::CleanupNotVerified && o.latch && !o.cleanup_verified && g_body_runs == 1);
    reset(); g_fault = Restore;
    o = run_scope_fake();
    CHECK(o.result == Result::RestoreFaulted && o.latch && g_body_runs == 1);
    // Missing pieces.
    reset();
    auto missing = make_engine(); missing.lock = nullptr;
    core::ScopeRequest request; request.body = fake_body;
    CHECK(core::run_scope(missing, request).result == Result::Unavailable && g_order.empty());
    auto no_tls = make_engine(); no_tls.tls = nullptr;
    CHECK(core::run_scope(no_tls, request).result == Result::NoTls && g_order.empty());
    core::ScopeRequest empty;
    CHECK(core::run_scope(make_engine(), empty).result == Result::NoContext && g_order.empty());
    // The scope does not need the enter/call/exit functions.
    auto bare = make_engine(); bare.enter = nullptr; bare.call = nullptr; bare.exit = nullptr;
    CHECK(core::run_scope(bare, request).result == Result::Ok);
}

// ---- a scope with a borrowed thread (CREATE_PED, DELETE_ENTITY) ---------------------------------
void test_scope_thread() {
    const std::uintptr_t ctx = 0x1234500;
    const auto thread = reinterpret_cast<std::uintptr_t>(g_thread_block);
    // Success: domain, lock, enter, body (slot set, thread running), exit, unlock, restore.
    reset();
    auto o = run_scope_fake(ctx);
    CHECK(o.result == Result::Ok && !o.latch && o.cleanup_verified && o.thread == thread);
    CHECK(order() == "DLEBXUR" || order() == "DLEBXUR");
    CHECK(g_arg_context == ctx && g_body_slot == thread && g_body_domain == 2 && g_body_depth == 1);
    CHECK(g_thread_block[core::kThreadStateOffset] == 2);   // put back to the state enter left
    CHECK(tls_is(4));
    // Twice in a row, and next to a plain scope.
    reset();
    CHECK(run_scope_fake(ctx).result == Result::Ok && run_scope_fake().result == Result::Ok &&
          run_scope_fake(ctx).result == Result::Ok && tls_is(4));
    // A fault in the body: no exit (the thread stays borrowed), the scope is undone, latch, state restored.
    reset(); g_body_mode = 1;
    o = run_scope_fake(ctx);
    CHECK(o.result == Result::BodyFaulted && o.stage == Stage::Body && o.latch && o.fault_code == 0xC0000005u);
    CHECK(order() == "DLEBUR" && order().find('X') == std::string::npos && o.cleanup_verified);
    CHECK(g_thread_block[core::kThreadStateOffset] == 2);
    // The slot enter wrote is cleared by the frame because exit did not run.
    CHECK(tls_is(4));
    // A fault the body handled itself (the invoker reports it by last_call_fault) is the same.
    reset(); g_body_mode = 3;
    o = run_scope_fake(ctx);
    CHECK(o.result == Result::BodyFaulted && o.fault_code == 0 && order().find('X') == std::string::npos && tls_is(4));
    g_body_mode = 0;
    // Refusals before enter: the body never runs.
    reset(); st<std::uint64_t>(core::kTlsSlotOffset, 0x777000);
    o = run_scope_fake(ctx);
    CHECK(o.result == Result::SlotBusy && g_body_runs == 0 && g_order.empty());
    reset(); g_null_heap = true;
    o = run_scope_fake(ctx);
    CHECK(o.result == Result::NoHeap && g_body_runs == 0 && order() == "DR");
    // Enter faults: the body never runs and the dirty slot is cleaned.
    reset(); g_fault = Enter;
    o = run_scope_fake(ctx);
    CHECK(o.result == Result::EnterFaulted && g_body_runs == 0 && o.latch && tls_is(4));
    g_fault = None;
    // Enter gives no thread.
    reset(); g_null_thread = true;
    o = run_scope_fake(ctx);
    CHECK(o.result == Result::NoThread && g_body_runs == 0 && tls_is(4));
    g_null_thread = false;
    // Exit faults.
    reset(); g_fault = Exit;
    o = run_scope_fake(ctx);
    CHECK(o.result == Result::ExitFaulted && o.latch && g_body_runs == 1 && tls_is(4));
    g_fault = None;
    // Exit leaves the slot set: not restored.
    reset(); g_exit_leaves_slot = true;
    o = run_scope_fake(ctx);
    CHECK(o.result == Result::SlotNotRestored && o.latch);
    g_exit_leaves_slot = false;
    // Missing enter/exit with a context: unavailable, nothing ran.
    reset();
    auto no_enter = make_engine(); no_enter.enter = nullptr;
    core::ScopeRequest request; request.body = fake_body; request.context = ctx;
    CHECK(core::run_scope(no_enter, request).result == Result::Unavailable && g_order.empty());
}

// ---- the companion list: copying out of the array, and when the Native is called -----------------
struct Handle { std::uint64_t a, b; bool operator==(const Handle& o) const { return a == o.a && b == o.b; } };
static_assert(sizeof(Handle) == 16);

void test_group_members() {
    using namespace group_members;
    // A fake array: count +8, element size +0x10, flags +0x14, elements +0x28.
    std::vector<std::uint8_t> mem(0x28 + 16 * 5, 0);
    const std::uintptr_t base = reinterpret_cast<std::uintptr_t>(mem.data());
    auto put32 = [&](std::size_t off, std::uint32_t v) { std::memcpy(mem.data() + off, &v, 4); };
    put32(0x08, 3); put32(0x10, 16); mem[0x14] = 0;
    for (std::uint64_t i = 0; i < 3; ++i) { Handle h{0x100 + i, 0x200 + i}; std::memcpy(mem.data() + 0x28 + i * 16, &h, 16); }
    auto reader = [&](std::uintptr_t a, void* out, std::size_t n) {
        if (a < base || a + n > base + mem.size()) return false;
        std::memcpy(out, reinterpret_cast<void*>(a), n); return true;
    };
    Handle out[8]{};
    CHECK(copy_members<Handle>(reader, base, 3, out, 8) == 3 && out[0].a == 0x100 && out[2].b == 0x202);
    CHECK(copy_members<Handle>(reader, base, 2, out, 8) == 2);                 // the Native's own count wins when smaller
    CHECK(copy_members<Handle>(reader, base, 9, out, 2) == 2);                 // the capacity wins
    CHECK(copy_members<Handle>(reader, base, 0, out, 8) == 0);                 // nothing reported
    CHECK(copy_members<Handle>(reader, base, -1, out, 8) == 0);
    CHECK(copy_members<Handle>(reader, 0, 3, out, 8) == 0);                    // no array
    CHECK(copy_members<Handle>(reader, base + 0x1000, 3, out, 8) == 0);        // unreadable
    put32(0x10, 8);  CHECK(copy_members<Handle>(reader, base, 3, out, 8) == 0);   // not 16-byte elements
    put32(0x10, 16); mem[0x14] = 1; CHECK(copy_members<Handle>(reader, base, 3, out, 8) == 0);  // pointer elements
    mem[0x14] = 0; put32(0x08, 0); CHECK(copy_members<Handle>(reader, base, 3, out, 8) == 0);   // empty array
    put32(0x08, 3);
    // The array's count is not trusted beyond the capacity or the memory.
    put32(0x08, 1000);
    CHECK(copy_members<Handle>(reader, base, 1000, out, 8) == 0);             // 8 handles do not fit in the fake block
    put32(0x08, 3);

    // Roster: when the Native is called.
    Roster<Handle, int, 8> roster;
    int calls = 0;
    Fetch next = Fetch::Ok;
    std::int32_t produce = 2;
    auto fetch = [&](Handle (&list)[8], std::int32_t& count) { ++calls; for (int i = 0; i < produce; ++i) list[i] = Handle{std::uint64_t(i + 1), 7}; count = produce; return next; };
    Handle got[8]{};
    Event ev{};
    CHECK(roster.get(1, 1000, false, fetch, got, ev) == 2 && calls == 1 && got[1].a == 2 && ev == Event::None);
    CHECK(roster.get(1, 1100, false, fetch, got, ev) == 2 && calls == 1);       // cached: no Native call, no allocation
    CHECK(roster.get(1, 1499, false, fetch, got, ev) == 2 && calls == 1);
    produce = 3;
    CHECK(roster.get(1, 1500, false, fetch, got, ev) == 3 && calls == 2);       // refreshed after 500 ms
    CHECK(roster.get(1, 1600, true, fetch, got, ev) == 3 && calls == 3);        // forced (enable / disable)
    CHECK(roster.get(2, 1700, false, fetch, got, ev) == 3 && calls == 4);       // another ped: at once
    CHECK(roster.peek(2, got) == 3 && roster.peek(1, got) == 0);                // clear uses the cache of that ped only
    CHECK(!roster.unavailable());

    // A failed refresh (the scope was refused): player only, no new attempt for 10 s, event reported once.
    next = Fetch::Failed;
    CHECK(roster.get(2, 2200, false, fetch, got, ev) == 0 && calls == 5 && ev == Event::Failed && roster.unavailable());
    CHECK(roster.get(2, 2300, false, fetch, got, ev) == 0 && calls == 5 && ev == Event::None);
    CHECK(roster.get(2, 12199, false, fetch, got, ev) == 0 && calls == 5);
    next = Fetch::Ok;
    CHECK(roster.get(2, 12200, false, fetch, got, ev) == 3 && calls == 6 && !roster.unavailable());   // recovers

    // A fault: never called again, not even when forced or for another ped.
    next = Fetch::Faulted;
    CHECK(roster.get(2, 13000, true, fetch, got, ev) == 0 && calls == 7 && ev == Event::BecameDead && roster.dead() && roster.unavailable());
    next = Fetch::Ok;
    CHECK(roster.get(2, 13100, true, fetch, got, ev) == 0 && calls == 7 && ev == Event::None);
    CHECK(roster.get(5, 99999, false, fetch, got, ev) == 0 && calls == 7);
    CHECK(roster.peek(2, got) == 0);
}
}  // namespace

int main() {
    test_scope();
    test_scope_thread();
    test_group_members();
    test_tls_site();
    test_selection();
    test_root_and_rejections();
    test_sequence();
    test_results();
    if (g_failures) { std::printf("%d check(s) failed\n", g_failures); return 1; }
    std::printf("script_call tests passed\n");
    return 0;
}
