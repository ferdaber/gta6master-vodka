#include "player_progress.hpp"
#include "carried.hpp"
#include "cash_deposit.hpp"
#include "fault_guard.hpp"
#include "game_features.hpp"
#include "native_invoker.hpp"
#include "game_memory.hpp"
#include "logger.hpp"
#include "money_limits.hpp"
#include "script_call.hpp"
#include "script_heap.hpp"
#include "tool_unlocks.hpp"
#include <Windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <span>
#include <string>

namespace player_progress {
namespace {
using namespace native_invoker;
using i18n::Text;
constexpr std::uint32_t characters[]{0x2FE5AF54, 0x257E5BAC};
constexpr std::uint32_t scopes[]{0xB3634B85, 0x25350E5C};
constexpr std::uint32_t attribute_items[]{0x9DCAFF51, 0xBCE54899, 0x5370CE85, 0x3FCF821A};
constexpr std::uint64_t rank_set = 0xC9441974E6FA0BD7, stat_set = 0x6A19A1115B220A20;
constexpr std::uint64_t relation_set = 0xE511D254B392363D, relation_grade = 0x3F29BC097139E9E0;
constexpr std::uint64_t relation_get = 0x90E741FD01D39097;
// Criminal profile, from Kerosene's src/criminal.cpp (MIT; lixiangwuxian #35 found the score natives,
// Gamen0ut #55 the Irredeemable condition). The score setter applies at once.
constexpr std::uint64_t score_get = 0xDBC5FD94E329B1B7, score_set = 0x4FA3A918D3A62600;
constexpr std::uint64_t profile_get = 0x6FD083FFCF8D1155; // 7 Professional, 5 Hardened, 4 Violent, 2 Psycho
constexpr std::uint64_t condition_get = 0x8E7E5529D775CC9F, condition_set = 0xB99BA0E3611EFFBB;
constexpr int profile_values[]{7, 5, 4, 2};
constexpr float profile_scores[]{0.0f, -26.0f, -56.0f, -85.0f};
constexpr int irredeemable = 4, irredeemable_condition = 3;
constexpr std::uint64_t get_player = 0x2DFE46C8D8A0DAA1;
std::atomic<bool> cash_active{};
struct Cash {
    Ped ped{};
    void* inventory{};
    std::int64_t remaining{}, expected{};
    ULONGLONG submitted{};
    std::uint32_t transaction{};
} cash;
int pending_relation{-1};
bool relation_quiet{};
ULONGLONG relation_due{};
std::uintptr_t relation_owner{};
// Cached for the menu thread. watched is when the menu last asked; reads stop 2 s later.
std::atomic<ULONGLONG> watched{};
ULONGLONG now_due{}, profile_lock_due{}, relation_lock_due{};
std::atomic<int> profile_now[2]{-1, -1};
std::atomic<float> score_now[2]{NAN, NAN};
std::atomic<float> relation_value{NAN};
std::atomic<int> relation_low{-1}, relation_high{-1};
struct ProfileLock {
    std::atomic<bool> on{}, recapture{}; // recapture: switched on again, keep what the game has then.
    bool captured{}; // Script thread only, like the values it keeps.
    float score{};
    int condition{};
} profile_locks[2];
std::atomic<bool> relation_lock{}, relation_recapture{};
int relation_locked{-1}; // Script thread: the value the lock keeps, -1 until captured.
const char* const profile_names[]{"Professional", "Hardened", "Violent", "Psycho", "Irredeemable"};
const char* const character_names[]{"Lucia", "Jason"};

template<class T> bool read(std::uintptr_t at, T& value) noexcept {
    return at && game_memory::read(at, &value, sizeof(value));
}
bool executable(std::uintptr_t rva) noexcept {
    const auto base = game_image_base();
    MEMORY_BASIC_INFORMATION info{};
    return base && VirtualQuery(reinterpret_cast<void*>(base + rva), &info, sizeof(info)) &&
        info.State == MEM_COMMIT && info.AllocationBase == reinterpret_cast<void*>(base) &&
        !(info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
        (info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
}
bool handlers(std::initializer_list<std::uint64_t> values) noexcept {
    return ready() && std::all_of(values.begin(), values.end(), [](auto value) { return find_handler(value) != nullptr; });
}
struct RelationFields { int high{}, low{}; std::uint8_t blocked{}; };
// The relationship object, or 0 when its fields don't look like the relationship's (as Kerosene checks).
std::uintptr_t relationship(RelationFields* fields = nullptr) {
    std::uintptr_t result{};
    read(game_image_base() + 0x0A94B7A8, result); // Used by the three relationship workers.
    RelationFields value;
    if (result < 0x10000 || !read(result + 0x188, value.high) || !read(result + 0x18C, value.low) ||
        !read(result + 0x191, value.blocked) || value.low < 0 || value.high > 100 || value.low > value.high ||
        value.blocked > 1)
        return 0;
    if (fields) *fields = value;
    return result;
}
// Restore temporary bounds even if a worker fails. The requested relationship value persists.
bool submit_relationship(int points, std::uintptr_t object) noexcept {
    int high{}, low{};
    std::uint8_t blocked{};
    if (!read(object + 0x188, high) || !read(object + 0x18C, low) || !read(object + 0x191, blocked)) return false;
    return fault_guard::guarded_with_cleanup([&] {
        *reinterpret_cast<int*>(object + 0x188) = std::max(high, points);
        *reinterpret_cast<int*>(object + 0x18C) = std::min(low, points);
        *reinterpret_cast<std::uint8_t*>(object + 0x191) = 0;
        invoke<void>(relation_set, points, std::uint32_t{0});
    }, [&] {
        *reinterpret_cast<int*>(object + 0x188) = high;
        *reinterpret_cast<int*>(object + 0x18C) = low;
        *reinterpret_cast<std::uint8_t*>(object + 0x191) = blocked;
    });
}
bool submit_grade(int grade, std::uintptr_t object) noexcept {
    std::uint8_t blocked{};
    if (!read(object + 0x191, blocked)) return false;
    return fault_guard::guarded_with_cleanup([&] {
        *reinterpret_cast<std::uint8_t*>(object + 0x191) = 0;
        invoke<void>(relation_grade, grade);
    }, [&] {
        *reinterpret_cast<std::uint8_t*>(object + 0x191) = blocked;
    });
}
void* inventory() noexcept {
    void* result{};
    fault_guard::guarded([&] { result = reinterpret_cast<void* (*)()>(game_image_base() + 0x02EDE700)(); });
    return result;
}
bool cash_balance(void* owner, std::int64_t& result) noexcept {
    bool valid = false;
    fault_guard::guarded([&] {
        result = reinterpret_cast<std::int64_t (*)(void*, std::uint32_t, std::uint32_t)>(
            game_image_base() + 0x00B1EF00)(owner, 0x7C407083, 0x96F2DE61);
        valid = result >= 0;
    });
    return valid;
}
struct CashReward { std::uint32_t hash; float amount; std::uint32_t flags; };
struct RewardRequest {
    std::uintptr_t vtable; // Inventory grant request; constructor at the caller 0x0333C930.
    std::uint64_t context;
    std::uint32_t type;
    std::uint32_t flags;
    std::uint32_t reason;
    std::uint32_t reserved;
    std::uint32_t capacity, count;
    CashReward* rewards;
    std::uint32_t extra_capacity, extra_count;
    void* extra;
};
static_assert(sizeof(CashReward) == 12);
static_assert(sizeof(RewardRequest) == 0x40 && offsetof(RewardRequest, rewards) == 0x28);
bool grant_cash(void* owner, std::int64_t amount, std::uint32_t& transaction) noexcept {
    CashReward reward{0x64C35A35, static_cast<float>(amount), 0};
    RewardRequest request{game_image_base() + 0x0670ED20, 0, 0xBC9403C8, 0, 0xE9458527,
        0, 1, 1, &reward, 0, 0, nullptr};
    bool granted = false;
    fault_guard::guarded([&] {
        // The worker deep-copies both arrays before enqueueing its owned transaction object.
        reinterpret_cast<void (*)(void*, std::uint32_t*, const RewardRequest*, std::uint8_t)>(
            game_image_base() + 0x01BDFAB0)(owner, &transaction, &request, 2);
        std::uint32_t invalid{};
        granted = read(game_image_base() + 0x0AB3CD80, invalid) && transaction != invalid;
    });
    return granted;
}
void finish_cash(Text result) {
    cash_active.store(false);
    cash = {};
    game_features::report_status(result);
}
bool submit_cash_batch() {
    std::int64_t before{};
    if (!cash_balance(cash.inventory, before)) return false;
    const auto amount = std::min<std::int64_t>(cash.remaining, 100000);
    if (before > INT64_MAX - amount) return false;
    cash.expected = before + amount;
    if (!grant_cash(cash.inventory, amount, cash.transaction)) return false;
    cash.remaining -= amount;
    cash.submitted = GetTickCount64();
    gta6master_log::write("Cash reward transaction " + std::to_string(cash.transaction) +
        " submitted; awaiting balance " + std::to_string(cash.expected));
    return true;
}

// ---- BuckMe, the bank account -------------------------------------------------------------------------------------------
// Ported from Kerosene (https://github.com/ACDevkit/Kerosene, src/wallet.cpp, MIT, see LICENSE-Kerosene.txt), which credits
// realKarasu's pull request #98 and Storm's #125 for the deposit. The money is booked as a real deposit through the game's own
// transaction code with the bank's currency definition, so it can be spent, withdrawn and moved to savings. Writing the
// account's number instead only changes what the game shows, and the game then refuses every bank transaction until a reload.
// Nothing is called unless the first bytes of every function match this build; a fault switches BuckMe off for the session.
constexpr std::uint32_t money_item = 0x7C407083;   // joaat("currency_cash")
constexpr std::uint32_t bank_bucket = 0x545AA73A;  // PATHSET_PLAYER_CURRENCY_BANK
constexpr std::uint32_t deposit_reason = 0xBC9403C8;
constexpr std::int64_t bank_cap = 999999999;
constexpr std::uintptr_t local_player_info = 0x0AB56E38;  // +0x9C: the local player's ped handle
constexpr std::uintptr_t entity_from_handle = 0x050AB0D0; // entity* (uint32 handle)
constexpr std::uintptr_t bank_balance_getter = 0x00B7C910; // int64 (): the bank balance the game's screens show
constexpr std::uintptr_t inventory_ready = 0x00129270;    // uint32 (uint32 id, uint64 storage)
constexpr std::uintptr_t currency_definition = 0x03338D40; // void* (uint32 bucket hash)
constexpr std::uintptr_t new_transaction = 0x02EC2410;    // tx* (query*, uint32 reason, uint8 flags, uint32 zero)
constexpr std::uintptr_t find_slots = 0x008F8C70;         // uint8 (query*, item, amount, SlotList*, definition*, null)
constexpr std::uintptr_t make_change = 0x02EBA520;
constexpr std::uintptr_t add_change = 0x015A4F20;         // void (tx*, change*, uint8)
constexpr std::uintptr_t free_change = 0x00BFE920;        // void (change*)
constexpr std::uintptr_t commit_transaction = 0x00DAABA0; // void (query*, uint32* transaction, tx**): the game owns tx after this
constexpr std::uintptr_t game_free = 0x04D9C130;          // void (void*)
constexpr std::uintptr_t new_item_id = 0x0ABB6900;        // 16 bytes: the instance id for "a new one"
constexpr std::uintptr_t no_transaction = 0x0AB3CD80;     // uint32: the transaction id for "none"
constexpr std::uintptr_t inventory_query = 0x198, transaction_changes = 0x16C;
struct CodeBytes { std::uint32_t rva; std::uint8_t bytes[12]; };
constexpr CodeBytes bank_code[]{
    {bank_balance_getter, {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05, 0x1D, 0xA5, 0xFD, 0x09, 0x48}},
    {inventory_ready, {0x48, 0x89, 0xD0, 0x48, 0x85, 0xD2, 0x74, 0x0A, 0x89, 0xCA, 0x48, 0x89}},
    {currency_definition, {0x56, 0x48, 0x8B, 0x05, 0x58, 0xE8, 0x87, 0x07, 0x48, 0x85, 0xC0, 0x74}},
    {entity_from_handle, {0x48, 0x83, 0xEC, 0x28, 0xE8, 0x17, 0x00, 0x00, 0x00, 0x48, 0x85, 0xC0}},
    {new_transaction, {0x48, 0x83, 0xEC, 0x28, 0x89, 0xD0, 0x48, 0x8D, 0x54, 0x24, 0x27, 0x44}},
    {find_slots, {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81}},
    {make_change, {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x48}},
    {add_change, {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x18, 0x02, 0x00, 0x00}},
    {free_change, {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48}},
    {commit_transaction, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xD6, 0x49, 0x8B}},
    {game_free, {0xE9, 0x1B, 0x00, 0x00, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC}},
};
constexpr std::uint32_t slot_size = 0x38;
// What the slot search fills: it starts on its own four slots and moves to the game's heap when there are more.
struct alignas(16) SlotList {
    std::uint32_t capacity, count;
    std::uint8_t* data;
    std::uint8_t own[4 * slot_size];
};
static_assert(offsetof(SlotList, data) == 0x08 && offsetof(SlotList, own) == 0x10);
std::atomic<int> bank_code_state{}; // 0 not checked, 1 matches, -1 differs
std::atomic<bool> bank_active{};
std::atomic<std::int64_t> bank_cached{-1};
ULONGLONG bank_refresh_due{};
struct BankDeposit {
    std::int64_t before{}, requested{};
    ULONGLONG submitted{};
} bank;
enum class Deposit { Taken, NotReady, Refused, Full, Fault };

bool code_matches(std::span<const CodeBytes> expected, std::atomic<int>& state, const char* feature) noexcept {
    if (const auto known = state.load()) return known > 0;
    if (!ready()) return false; // Before game_image_base(): without a game image that scans memory on every call.
    const auto base = game_image_base();
    if (!base) return false;
    for (const auto& code : expected) {
        std::uint8_t now[12]{};
        if (!read(base + code.rva, now) || std::memcmp(now, code.bytes, sizeof(now)) != 0) {
            char rva[16]{};
            std::snprintf(rva, sizeof(rva), "%08X", code.rva);
            gta6master_log::write(std::string(feature) + " is off: the game code at RVA " + rva +
                " is not the expected one");
            state.store(-1);
            return false;
        }
    }
    state.store(1);
    gta6master_log::write(std::string(feature) + ": game code matches");
    return true;
}
bool bank_code_matches() noexcept { return code_matches(bank_code, bank_code_state, "BuckMe"); }
void bank_fault(const char* where) {
    if (!carried::get(Carried::BankFaulted)) {
        carried::set(Carried::BankFaulted);
        gta6master_log::write(std::string("BuckMe: ") + where + " faulted; BuckMe is off until the game is restarted");
    }
    bank_cached.store(-1);
}
bool read_bank_balance(std::int64_t& result) noexcept {
    const auto base = game_image_base();
    if (!fault_guard::guarded([&] { result = reinterpret_cast<std::int64_t (*)()>(base + bank_balance_getter)(); })) {
        bank_fault("the balance getter");
        return false;
    }
    return result >= 0;
}
struct Purse { std::uint64_t query{}, storage{}; std::uint32_t id{}; };
// The local player's story inventory: the one the game's bank getter reads.
bool story_purse(Purse& purse) noexcept {
    const auto base = game_image_base();
    std::uint64_t info{}, inventory{};
    std::uint32_t handle{};
    if (!read(base + local_player_info, info) || !info || !read(info + 0x9C, handle) || !handle) return false;
    if (!fault_guard::guarded([&] {
            inventory = reinterpret_cast<std::uint64_t (*)(std::uint32_t)>(base + entity_from_handle)(handle);
        })) {
        bank_fault("the player inventory lookup");
        return false;
    }
    std::uint64_t probe{};
    return inventory && read(inventory + 0x0C, purse.id) && read(inventory + 0x10, purse.storage) &&
        read(inventory + inventory_query, purse.query) && read(purse.query, probe);
}
// Pays `amount` into the bank. `fits` is how much of it the account has room for; that is what is paid in.
Deposit pay_into_bank(const Purse& purse, std::int64_t amount, std::int64_t& fits) noexcept {
    const auto base = game_image_base();
    using NewTransaction = std::uint64_t (*)(std::uint64_t, std::uint32_t, std::uint8_t, std::uint32_t);
    using FindSlots = std::uint8_t (*)(std::uint64_t, std::uint32_t, std::int64_t, SlotList*, void*, void*);
    using MakeChange = void (*)(void*, std::uint32_t, std::int64_t, const std::uint8_t*, std::uint32_t, std::uint8_t,
        std::uint32_t, const std::uint8_t*, std::uint64_t, std::uint8_t);
    using AddChange = void (*)(std::uint64_t, void*, std::uint8_t);
    using FreeChange = void (*)(void*);
    using Commit = void (*)(std::uint64_t, std::uint32_t*, std::uint64_t*);
    using Free = void (*)(void*);
    using DeleteTransaction = void (*)(std::uint64_t, std::uint32_t);
    fits = 0;
    Deposit result = Deposit::Refused;
    const bool completed = fault_guard::guarded([&] {
        if (!reinterpret_cast<std::uint32_t (*)(std::uint32_t, std::uint64_t)>(base + inventory_ready)(purse.id, purse.storage)) {
            result = Deposit::NotReady;
            return;
        }
        void* definition = reinterpret_cast<void* (*)(std::uint32_t)>(base + currency_definition)(bank_bucket);
        if (!definition) return;
        const auto none = *reinterpret_cast<const std::uint32_t*>(base + no_transaction);
        std::uint32_t transaction = none;
        std::uint64_t tx = reinterpret_cast<NewTransaction>(base + new_transaction)(purse.query, deposit_reason, 0, 0);
        if (!tx) return;
        SlotList slots;
        slots.capacity = 4;
        slots.count = 0;
        slots.data = slots.own;
        const bool found = reinterpret_cast<FindSlots>(base + find_slots)(
            purse.query, money_item, amount, &slots, definition, nullptr) != 0;
        for (std::uint32_t i = 0; found && slots.data && i < slots.count && i < 64; ++i) {
            const std::uint8_t* slot = slots.data + i * slot_size;
            const auto slot_id = *reinterpret_cast<const std::uint32_t*>(slot + 0x30);
            const auto part = *reinterpret_cast<const std::int64_t*>(slot + 0x20);
            if (!slot_id || !*reinterpret_cast<const std::uint64_t*>(slot) ||
                !*reinterpret_cast<const std::uint64_t*>(slot + 8) || part <= 0) continue;
            alignas(16) std::uint8_t change[0x200]{};
            alignas(16) std::uint8_t id[16];
            std::memcpy(id, reinterpret_cast<const void*>(base + new_item_id), sizeof(id));
            reinterpret_cast<MakeChange>(base + make_change)(change, money_item, part, slot, slot_id, 0, deposit_reason, id, 0, 1);
            reinterpret_cast<AddChange>(base + add_change)(tx, change, 0);
            reinterpret_cast<FreeChange>(base + free_change)(change);
            fits += part;
        }
        if (*reinterpret_cast<const std::uint32_t*>(tx + transaction_changes))
            reinterpret_cast<Commit>(base + commit_transaction)(purse.query, &transaction, &tx);
        else
            (*reinterpret_cast<DeleteTransaction**>(tx))[3](tx, 1);
        if (slots.data && slots.data != slots.own) reinterpret_cast<Free>(base + game_free)(slots.data);
        if (transaction != none) result = Deposit::Taken;
        else if (found && slots.count && !fits) result = Deposit::Full;
    });
    if (!completed) {
        bank_fault("the BuckMe deposit");
        return Deposit::Fault;
    }
    return result;
}
void finish_bank(Text result, std::int64_t balance) {
    gta6master_log::write("BuckMe " + std::to_string(bank.before) + " -> " + std::to_string(balance) +
        " (requested " + std::to_string(bank.requested) + ")");
    bank_active.store(false);
    bank = {};
    game_features::report_status(result);
}
// Runs on the script thread. `amount` is what to add to `before`, the balance just read.
Text deposit(std::int64_t before, std::int64_t amount) {
    if (before >= bank_cap) return Text::BankAtLimit;
    Purse purse;
    if (!story_purse(purse)) return carried::get(Carried::BankFaulted) ? Text::BankFaulted : Text::LocalPlayerNotReady;
    const auto pay = std::min(amount, bank_cap - before);
    std::int64_t fits{};
    const auto result = pay_into_bank(purse, pay, fits);
    constexpr const char* names[]{"taken", "inventory not ready", "refused", "account full", "fault"};
    gta6master_log::write("BuckMe " + std::to_string(before) + ": paying in " + std::to_string(pay) +
        ", the account takes " + std::to_string(fits) + ": " + names[static_cast<int>(result)]);
    switch (result) {
    case Deposit::Taken: break;
    case Deposit::NotReady: return Text::LocalPlayerNotReady;
    case Deposit::Refused: return Text::BankRefused;
    case Deposit::Full: return Text::BankAccountFull;
    case Deposit::Fault: return Text::BankFaulted;
    }
    bank = {before, before + pay, GetTickCount64()};
    bank_active.store(true);
    return Text::BankTransactionPending;
}
bool queue_bank(std::int64_t amount, bool absolute) {
    if (!bank_available() || amount <= 0 || amount > bank_cap || cash_busy()) return false;
    return game_features::queue_action(Text::ActionQueued, [amount, absolute] {
        if (cash_busy()) return Text::PlayerActionAlreadyQueued;
        std::int64_t before{};
        if (!read_bank_balance(before)) return carried::get(Carried::BankFaulted) ? Text::BankFaulted : Text::LocalPlayerNotReady;
        bank_cached.store(before);
        if (!absolute) return deposit(before, amount);
        if (amount == before) return Text::BankAlreadyAtAmount;
        if (amount < before) return Text::BankCannotLower;
        return deposit(before, amount - before);
    });
}

// ---- Deposit all cash ---------------------------------------------------------------------------------------------------
// The ATM's own transfer (cash_deposit.hpp), called on the player's wallet component. Script thread only, but for
// the atomics.
std::atomic<bool> deposit_all_active{};
std::atomic<std::int64_t> deposit_all_amount{}, deposit_all_limit{}, deposit_all_left{};
struct DepositAllPending {
    Ped ped{};
    void* inventory{};
    std::int64_t cash_before{}, bank_before{};
    cash_deposit::Plan plan;
    ULONGLONG submitted{};
} deposit_all;

void deposit_all_note(const std::string& line) { gta6master_log::write("Deposit all cash: " + line); }

// One call of a shared script function that takes the wallet first, then `args`. The wallet is checked again
// inside the lock, where the GC cannot move it.
script_call::Result call_wallet(const tool_unlocks::PlayerComponent& wallet, std::uint32_t function,
                                std::initializer_list<std::uint32_t> args, std::uint64_t& slot) {
    slot = script_call::kNoResult;
    auto fill = [&](script_call::CallSpec& spec) noexcept {
        if (const char* refusal = tool_unlocks::component_refusal(wallet)) {
            spec.refusal = refusal;
            return false;
        }
        spec.code_offset = function;
        spec.program = wallet.at.program;
        spec.args[0] = wallet.at.object;
        spec.argc = 1;
        for (const auto value : args) spec.args[spec.argc++] = tool_unlocks::script_int(value);
        spec.result_out = &slot;
        spec.result_count = 1;
        return true;
    };
    return script_call::invoke(wallet.context, "Deposit all cash", fill);
}
bool read_wallet(const tool_unlocks::PlayerComponent& wallet, std::uint32_t function,
                 std::initializer_list<std::uint32_t> args, std::int64_t& amount) {
    std::uint64_t slot{};
    const auto result = call_wallet(wallet, function, args, slot);
    if (cash_deposit::decode_amount(result == script_call::Result::Ok, slot, script_call::kNoResult, amount)) return true;
    deposit_all_note(std::string("a balance could not be read: ") + script_call::describe(result));
    return false;
}
// False when the transfer function cannot have run, so no money can have moved.
bool may_have_run(script_call::Result result) noexcept {
    using script_call::Result;
    switch (result) {
    case Result::Ok: case Result::CallFaulted: case Result::NotFinished: case Result::AfterFaulted:
    case Result::ExitFaulted: case Result::SlotNotRestored: case Result::UnlockFaulted: case Result::RestoreFaulted:
    case Result::CleanupNotVerified: return true;
    default: return false;
    }
}
Text start_deposit_all() {
    using namespace cash_deposit;
    if (cash_busy()) return Text::PlayerActionAlreadyQueued;
    const auto ped = invoke<Ped>(get_player, 0);
    auto* owner = inventory();
    std::int64_t cash_before{}, bank_before{};
    if (!ped.IsValid() || !owner || !cash_balance(owner, cash_before) || !read_bank_balance(bank_before))
        return carried::get(Carried::BankFaulted) ? Text::BankFaulted : Text::LocalPlayerNotReady;

    tool_unlocks::PlayerComponent wallet;
    std::string why;
    if (!tool_unlocks::find_player_component(kWalletTypeHash, wallet, why)) {
        deposit_all_note("the player's wallet was not found: " + why);
        return Text::DepositAllFailed;
    }
    std::int64_t on_hand{}, checking{}, limit{};
    if (!read_wallet(wallet, kCashFunction, {kCashItem}, on_hand) ||
        !read_wallet(wallet, kCheckingFunction, {kCashItem}, checking) ||
        !read_wallet(wallet, kLimitFunction, {kCheckingLocation, kCashItem}, limit)) return Text::DepositAllFailed;
    // With raised limits the account can hold more than the trainer pays in (bank_cap); -1 stays "no limit".
    const auto planned = plan(on_hand, checking, std::min(limit, bank_cap));
    deposit_all_note("cash " + std::to_string(on_hand) + ", BuckMe " + std::to_string(checking) + ", limit " +
        std::to_string(limit) + "; to deposit " + std::to_string(planned.amount));
    if (on_hand != cash_before || checking != bank_before)
        deposit_all_note("the game's other balance readers say cash " + std::to_string(cash_before) + ", BuckMe " +
            std::to_string(bank_before));
    switch (planned.step) {
    case Step::Deposit: break;
    case Step::NoCash: return Text::DepositAllNoCash;
    case Step::Full: return Text::DepositAllFull;
    case Step::NoAccount: return Text::DepositAllNoAccount;
    case Step::Invalid: return Text::DepositAllFailed;
    }

    std::uint64_t slot{};
    const auto result = call_wallet(wallet, kTransferFunction, {static_cast<std::uint32_t>(planned.amount),
        kOnHandLocation, kCheckingLocation, kCashItem, kAtmReason, 0, 0, 3, 0}, slot);
    deposit_all_note(std::string("transfer ") + script_call::describe(result));
    if (!may_have_run(result)) return Text::DepositAllFailed;
    deposit_all = {ped, owner, cash_before, bank_before, planned, GetTickCount64()};
    deposit_all_active.store(true);
    return Text::BankTransactionPending;
}
void finish_deposit_all(Text result, std::int64_t cash_now, std::int64_t bank_now) {
    const auto& done = deposit_all;
    deposit_all_amount.store(done.plan.amount);
    deposit_all_limit.store(done.plan.limit);
    deposit_all_left.store(done.plan.left);
    const std::string line = std::string("Deposit all cash: ") +
        (result == Text::DepositAllUnconfirmed ? "not confirmed" : "confirmed") + ", amount " +
        std::to_string(done.plan.amount) + "; cash " + std::to_string(done.cash_before) + " -> " +
        std::to_string(cash_now) + ", BuckMe " + std::to_string(done.bank_before) + " -> " + std::to_string(bank_now);
    deposit_all = {};
    deposit_all_active.store(false);
    game_features::report_status(result, line);
}
void advance_deposit_all() {
    using namespace cash_deposit;
    std::int64_t cash_now{-1}, bank_now{-1};
    // Another character carries other cash: nothing can be told from it any more.
    if (!(invoke<Ped>(get_player, 0) == deposit_all.ped) || inventory() != deposit_all.inventory) {
        finish_deposit_all(Text::DepositAllUnconfirmed, cash_now, bank_now);
        return;
    }
    if (!cash_balance(deposit_all.inventory, cash_now)) cash_now = -1;
    if (!read_bank_balance(bank_now)) bank_now = -1;
    switch (confirm(deposit_all.cash_before, cash_now, deposit_all.bank_before, bank_now, deposit_all.plan.amount,
        GetTickCount64() - deposit_all.submitted)) {
    case Progress::Waiting: return;
    case Progress::Done:
        if (bank_now >= 0) bank_cached.store(bank_now);
        finish_deposit_all(deposit_all.plan.left > 0 ? Text::DepositAllLimit : Text::DepositAllDone, cash_now, bank_now);
        return;
    case Progress::TimedOut: finish_deposit_all(Text::DepositAllUnconfirmed, cash_now, bank_now); return;
    }
}

// ---- No money limit -----------------------------------------------------------------------------------------------------
// What a slot can hold is a row of the money item in the game's catalog, which the game reads on every payment, so
// raising it there is enough for the game's own payments too. Money above a limit that was put back can be cut to it
// when the game next pays money in, and is when a save is loaded. The game loads the catalog with the save, not in the
// main menu, and the money less than two seconds later. So the menu's thread, which does not depend on the game's
// scripts, waits for it. The catalog can be loaded again; the next pass then raises the new one.
constexpr std::uintptr_t item_catalog = 0x0ABB75A0;
constexpr CodeBytes limit_code[]{
    {0x02EB6BB0, {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x68}}, // the limit of a slot
    {0x00B1ED80, {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x89, 0xD6, 0x48, 0x89, 0xCF, 0xE8}}, // the catalog lookup
};
std::atomic<int> limit_code_state{};
std::atomic<bool> limits_wanted{}, pocket_raised{};
// Menu thread only.
bool limits_raised{}; // At least one may be, so they have to be put back.
enum class LimitOutcome { None, NotLoaded, NoKnownRow, AsWanted };
LimitOutcome limits_reported{LimitOutcome::None};
ULONGLONG limits_due{};
int limit_faults{};

// False when the catalog faulted, which it can while the game is loading it.
bool apply_limits(bool raise) {
    std::span<money_limits::Row> rows;
    money_limits::Result result;
    const bool found = fault_guard::guarded([&] {
        rows = money_limits::find_rows(*reinterpret_cast<const std::uintptr_t*>(game_image_base() + item_catalog));
    });
    if (!found || !fault_guard::guarded([&] { result = money_limits::apply(rows, raise); })) {
        if (found && raise) limits_raised = true; // Some rows may have been written before the fault.
        pocket_raised.store(false);
        return false;
    }
    const bool loaded = !rows.empty();
    limits_raised = raise && result.held > 0;
    pocket_raised.store(result.pocket_raised);
    const auto outcome = !loaded ? LimitOutcome::NotLoaded :
        result.held ? LimitOutcome::AsWanted : LimitOutcome::NoKnownRow;
    // Every change, and once what stands in the way.
    if (result.changed || (outcome != LimitOutcome::AsWanted && outcome != limits_reported))
        gta6master_log::write(!loaded ? std::string("No money limit: the game has not loaded its item catalog yet") :
            std::string("No money limit: limits ") + (raise ? "raised" : "put back") + ", " +
            std::to_string(result.changed) + " slots changed, " + std::to_string(result.held) + " of " +
            std::to_string(std::size(money_limits::kRules)) + " as wanted");
    if (raise && outcome == LimitOutcome::NoKnownRow && limits_reported != outcome)
        game_features::report_status(Text::ProgressFailed);
    limits_reported = outcome;
    return true;
}

// Script thread from here to the end of the namespace.
float read_score(int character) { return invoke<float>(score_get, characters[character]); }
int read_condition(int character) { return invoke<int>(condition_get, characters[character]); }
// The profile as the menu lists it (0-4): the game's own profile, else the score's band.
int read_profile(int character) {
    if (read_condition(character) == irredeemable_condition) return irredeemable;
    const int value = invoke<int>(profile_get, characters[character]);
    for (int i = 0; i < 4; ++i)
        if (profile_values[i] == value) return i;
    const float score = read_score(character);
    if (!std::isfinite(score)) return -1;
    return score > -11.0f ? 0 : score > -41.0f ? 1 : score > -71.0f ? 2 : 3;
}
void refresh_profile(int character) {
    const float score = read_score(character);
    score_now[character].store(score);
    profile_now[character].store(std::isfinite(score) ? read_profile(character) : -1);
}
// Lock keeps what the character has now: after a change from the menu, that change.
void relock_profile(int character) {
    auto& lock = profile_locks[character];
    if (!lock.on.load()) return;
    const float score = read_score(character);
    lock.captured = std::isfinite(score);
    lock.score = score;
    lock.condition = read_condition(character);
}
std::string profile_log(int character) {
    char line[96];
    const int profile = read_profile(character);
    std::snprintf(line, sizeof(line), "%s, score %.1f, condition %d",
        profile >= 0 ? profile_names[profile] : "unknown", read_score(character), read_condition(character));
    return line;
}
Text apply_profile(int character, int profile) {
    if (profile == irredeemable) {
        invoke<void>(condition_set, characters[character], irredeemable_condition);
    } else {
        // Irredeemable (or another condition) goes first; the score then picks the profile.
        if (read_condition(character) != 0) invoke<void>(condition_set, characters[character], 0);
        invoke<void>(score_set, characters[character], profile_scores[profile]);
    }
    relock_profile(character);
    refresh_profile(character);
    const bool applied = read_profile(character) == profile;
    gta6master_log::write(std::string("Criminal profile: ") + character_names[character] + " -> " +
        profile_names[profile] + ": reads " + profile_log(character) + (applied ? "" : " (not applied)"));
    return applied ? Text::CriminalProfileApplied : Text::CriminalProfileNotApplied;
}
Text apply_score(int character, int score) {
    // A score is a profile, so Irredeemable goes.
    if (read_condition(character) == irredeemable_condition) invoke<void>(condition_set, characters[character], 0);
    invoke<void>(score_set, characters[character], static_cast<float>(score));
    relock_profile(character);
    refresh_profile(character);
    const float actual = read_score(character);
    const bool applied = std::isfinite(actual) && std::abs(actual - static_cast<float>(score)) < 0.5f;
    gta6master_log::write(std::string("Criminal score: ") + character_names[character] + " -> " +
        std::to_string(score) + ": reads " + profile_log(character) + (applied ? "" : " (not applied)"));
    return applied ? Text::CriminalProfileApplied : Text::CriminalProfileNotApplied;
}
// Lock: the game moves the score as you play and its scripts can set the condition.
void enforce_profile_lock(int character) {
    auto& lock = profile_locks[character];
    if (!lock.on.load()) { lock.captured = false; return; }
    if (lock.recapture.exchange(false)) lock.captured = false;
    if (!lock.captured) {
        relock_profile(character);
        if (lock.captured) {
            gta6master_log::write(std::string("Criminal profile locked: ") + character_names[character] + ", " +
                profile_log(character));
            game_features::report_status(Text::CriminalProfileLocked);
        }
        return;
    }
    const int condition = read_condition(character);
    if (condition != lock.condition) {
        gta6master_log::write(std::string("Criminal profile lock: ") + character_names[character] + "'s condition went " +
            std::to_string(condition) + ", back to " + std::to_string(lock.condition));
        invoke<void>(condition_set, characters[character], lock.condition);
    }
    const float score = read_score(character);
    if (std::isfinite(score) && std::abs(score - lock.score) >= 0.5f) {
        char line[128];
        std::snprintf(line, sizeof(line), "Criminal profile lock: %s's score went %.1f, back to %.1f",
            character_names[character], score, lock.score);
        gta6master_log::write(line);
        invoke<void>(score_set, characters[character], lock.score);
    }
}
bool start_relationship(int points, bool quiet) {
    const auto object = relationship();
    if (!object || !submit_relationship(points, object)) return false;
    pending_relation = points;
    relation_quiet = quiet;
    relation_due = GetTickCount64() + 250;
    relation_owner = object;
    return true;
}
void refresh_relationship() {
    relation_value.store(invoke<float>(relation_get));
    RelationFields fields;
    const bool known = relationship(&fields) != 0;
    relation_low.store(known ? fields.low : -1);
    relation_high.store(known ? fields.high : -1);
}
} // namespace

bool attributes_available() noexcept { return handlers({rank_set, stat_set}); }
bool set_attributes(int character, const int* ranks) {
    if (!attributes_available() || character < 0 || character > 1 || !ranks) return false;
    std::array<int, 4> values{};
    for (int i = 0; i < 4; ++i) values[i] = std::clamp(ranks[i], 0, 100);
    return game_features::queue_action(Text::ActionQueued, [character, values] {
        for (int attribute = 0; attribute < 4; ++attribute) {
            invoke<void>(rank_set, characters[character], attribute, values[attribute]);
            invoke<void>(rank_set, characters[character], attribute + 30, values[attribute]);
            struct StatId { std::uint32_t kind, item, scope; std::int32_t index; };
            for (auto kind : {0xE118B47Eu, 0x87F41B44u}) {
                StatId id{kind, attribute_items[attribute], scopes[character], -1};
                if (!invoke<bool>(stat_set, &id, values[attribute])) return Text::ProgressFailed;
            }
        }
        return Text::AttributesSent;
    });
}
bool relationship_available() noexcept { return handlers({relation_set, relation_grade, relation_get}); }
bool set_relationship(int points) {
    if (!relationship_available()) return false;
    points = std::clamp(points, 0, 100);
    return game_features::queue_action(Text::ActionQueued, [points] {
        if (!start_relationship(points, false)) return Text::ProgressFailed;
        if (relation_lock.load()) relation_locked = points;
        return Text::ProgressPending;
    });
}
float relationship_now() noexcept { watched.store(GetTickCount64()); return relation_value.load(); }
int relationship_low() noexcept { return relation_low.load(); }
int relationship_high() noexcept { return relation_high.load(); }
bool relationship_lock_enabled() noexcept { return relation_lock.load(); }
bool set_relationship_lock(bool enabled) {
    if (enabled && !relationship_available()) return false;
    if (enabled) relation_recapture.store(true);
    relation_lock.store(enabled);
    if (!enabled) gta6master_log::write("Relationship lock off");
    return true;
}
bool criminal_record_available() noexcept {
    return handlers({score_get, score_set, profile_get, condition_get, condition_set});
}
bool set_criminal_record(int character, int level) {
    if (level < 0 || level > 3) return false;
    return set_criminal_profile(character, 3 - level);
}
int criminal_profile(int character) noexcept {
    if (character < 0 || character > 1) return -1;
    watched.store(GetTickCount64());
    return profile_now[character].load();
}
float criminal_score(int character) noexcept {
    return character < 0 || character > 1 ? NAN : score_now[character].load();
}
bool set_criminal_profile(int character, int profile) {
    if (!criminal_record_available() || character < 0 || character > 1 || profile < 0 ||
        profile >= criminal_profile_count)
        return false;
    return game_features::queue_action(Text::ActionQueued, [character, profile] {
        return apply_profile(character, profile);
    });
}
bool set_criminal_score(int character, int score) {
    if (!criminal_record_available() || character < 0 || character > 1) return false;
    score = std::clamp(score, criminal_score_min, criminal_score_max);
    return game_features::queue_action(Text::ActionQueued, [character, score] {
        return apply_score(character, score);
    });
}
bool criminal_lock_enabled(int character) noexcept {
    return character >= 0 && character <= 1 && profile_locks[character].on.load();
}
bool set_criminal_lock(int character, bool enabled) {
    if (character < 0 || character > 1 || (enabled && !criminal_record_available())) return false;
    if (enabled) profile_locks[character].recapture.store(true);
    profile_locks[character].on.store(enabled);
    if (!enabled) gta6master_log::write(std::string("Criminal profile lock off: ") + character_names[character]);
    return true;
}
bool cash_transactions_available() noexcept {
    return handlers({get_player}) && executable(0x02EDE700) && executable(0x00B1EF00) && executable(0x01BDFAB0);
}
bool no_money_limit_available() noexcept {
    return code_matches(limit_code, limit_code_state, "No money limit");
}
bool no_money_limit_enabled() noexcept { return limits_wanted.load(); }
bool set_no_money_limit(bool enabled) {
    if (enabled && !no_money_limit_available()) return false;
    limits_wanted.store(enabled);
    return true;
}
void sync_money_limit() {
    const bool raise = limits_wanted.load();
    if (!raise && !limits_raised) {
        limit_faults = 0;
        return;
    }
    const auto now = GetTickCount64();
    if (now < limits_due) return;
    limit_faults = apply_limits(raise) ? 0 : limit_faults + 1;
    if (limit_faults == money_limits::kFaultsBeforeSlowPace)
        gta6master_log::write(std::string("No money limit: the item catalog keeps faulting; trying to ") +
            (raise ? "raise the limits" : "put the limits back") + " once a second from now on");
    limits_due = now + money_limits::next_pass_ms(limits_raised, limit_faults);
}
void release_money_limit() {
    limits_wanted.store(false);
    if (!limits_raised) return;
    constexpr int kTries = 10;
    for (int tries = 0; tries < kTries; ++tries) {
        if (tries) Sleep(100);
        if (apply_limits(false)) return;
    }
    gta6master_log::write("No money limit: the game's limits could not be put back in " + std::to_string(kTries) +
        " tries. They are still raised, until the game loads its item catalog again");
}
std::int64_t cash_limit() noexcept { return pocket_raised.load() ? money_limits::kPocketRaised : 10000000; }
bool add_cash(std::int64_t amount) {
    if (!cash_transactions_available() || amount <= 0 || amount > cash_limit() || cash_active.load()) return false;
    return game_features::queue_action(Text::ActionQueued, [amount] {
        if (cash_active.load()) return Text::PlayerActionAlreadyQueued;
        const auto ped = invoke<Ped>(get_player, 0);
        auto* owner = inventory();
        if (!ped.IsValid() || !owner) return Text::LocalPlayerNotReady;
        auto pay = amount;
        if (std::int64_t held{}; pocket_raised.load() && cash_balance(owner, held))
            pay = std::min(pay, money_limits::kPocketRaised - held);
        if (pay <= 0) return Text::CashTransactionFailed;
        cash = {ped, owner, pay};
        if (!submit_cash_batch()) { cash = {}; return Text::CashTransactionFailed; }
        cash_active.store(true);
        return Text::CashTransactionPending;
    });
}
bool cash_busy() noexcept { return cash_active.load() || bank_active.load() || deposit_all_active.load(); }
bool bank_available() noexcept { return !carried::get(Carried::BankFaulted) && bank_code_matches(); }
std::int64_t bank_balance() noexcept { return bank_available() ? bank_cached.load() : -1; }
std::int64_t bank_limit() noexcept { return bank_cap; }
bool add_bank(std::int64_t amount) { return queue_bank(amount, false); }
bool set_bank(std::int64_t target) { return queue_bank(target, true); }
bool deposit_all_available() noexcept {
    return bank_available() && cash_transactions_available() && script_call::usable() && script_heap::available() &&
        handlers({get_player, tool_unlocks::kEntityToHandleNative});
}
bool deposit_all_cash() {
    if (!deposit_all_available() || cash_busy()) return false;
    return game_features::queue_action(Text::ActionQueued, [] { return start_deposit_all(); });
}
DepositAll last_deposit_all() noexcept {
    return {deposit_all_amount.load(), deposit_all_limit.load(), deposit_all_left.load()};
}
void tick() {
    const auto now = GetTickCount64();
    if (pending_relation >= 0 && now >= relation_due) {
        const auto points = pending_relation;
        pending_relation = -1;
        const bool graded = relationship() == relation_owner &&
            submit_grade(relationship_grade(points), relation_owner);
        const auto actual = invoke<float>(relation_get);
        const bool applied = graded && std::isfinite(actual) && std::abs(actual - points) < 0.5f;
        char line[96];
        std::snprintf(line, sizeof(line), "Relationship: %d -> reads %.1f, grade %d%s", points, actual,
            relationship_grade(points), applied ? "" : " (not applied)");
        gta6master_log::write(line);
        if (!relation_quiet) game_features::report_status(applied ? Text::RelationshipApplied : Text::ProgressFailed);
    }
    const bool profiles = criminal_record_available();
    const bool relations = relationship_available();
    const bool shown = now - watched.load() < 2000;
    if (now >= now_due && (shown || profile_locks[0].on.load() || profile_locks[1].on.load() || relation_lock.load())) {
        now_due = now + 500;
        if (profiles) for (int character = 0; character < 2; ++character) refresh_profile(character);
        if (relations) refresh_relationship();
    }
    if (profiles && now >= profile_lock_due) {
        profile_lock_due = now + 1000;
        for (int character = 0; character < 2; ++character) enforce_profile_lock(character);
    }
    if (!relation_lock.load() || relation_recapture.exchange(false)) relation_locked = -1;
    if (relation_lock.load() && relations && pending_relation < 0 && now >= relation_lock_due) {
        relation_lock_due = now + 2000;
        const float value = invoke<float>(relation_get);
        if (relation_locked < 0) {
            if (std::isfinite(value) && value >= 0.0f && value <= 100.0f) {
                relation_locked = static_cast<int>(std::lround(value));
                gta6master_log::write("Relationship locked at " + std::to_string(relation_locked));
                game_features::report_status(Text::RelationshipLocked);
            }
        } else if (std::isfinite(value) && std::abs(value - relation_locked) >= 0.5f) {
            char line[96];
            std::snprintf(line, sizeof(line), "Relationship lock: moved to %.1f, back to %d", value, relation_locked);
            gta6master_log::write(line);
            start_relationship(relation_locked, true);
        }
    }
    if (now >= bank_refresh_due && bank_available()) {
        bank_refresh_due = now + 1000;
        std::int64_t balance{};
        bank_cached.store(read_bank_balance(balance) ? balance : -1);
    }
    if (bank_active.load()) {
        std::int64_t balance{};
        if (!read_bank_balance(balance)) finish_bank(Text::BankTransactionUnconfirmed, -1);
        else if (balance > bank.before)
            finish_bank(balance >= bank.requested ? Text::BankTransactionComplete : Text::BankTransactionPartial, balance);
        else if (now - bank.submitted > 10000) finish_bank(Text::BankTransactionUnconfirmed, balance);
    }
    if (deposit_all_active.load()) advance_deposit_all();
    if (!cash_active.load()) return;
    if (!(invoke<Ped>(get_player, 0) == cash.ped) || inventory() != cash.inventory) {
        finish_cash(Text::CashTransactionInterrupted); return;
    }
    std::int64_t balance{};
    if (!cash_balance(cash.inventory, balance)) { finish_cash(Text::CashTransactionInterrupted); return; }
    if (balance == cash.expected) {
        if (cash.remaining == 0) finish_cash(Text::CashTransactionComplete);
        else if (!submit_cash_batch()) finish_cash(Text::CashTransactionFailed);
    } else if (GetTickCount64() - cash.submitted > 10000) finish_cash(Text::CashTransactionUnconfirmed);
}
void shutdown() {
    pending_relation = -1;
    relation_lock.store(false);
    for (auto& lock : profile_locks) lock.on.store(false);
    if (cash_active.load()) finish_cash(Text::CashTransactionInterrupted);
    if (deposit_all_active.exchange(false)) deposit_all_note("unloaded before the game confirmed it");
    if (bank_active.exchange(false)) gta6master_log::write("BuckMe: unloaded before the deposit was confirmed");
}
} // namespace player_progress
