#include "carried.hpp"

#include <cstdio>

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (ok) return;
    std::printf("FAIL: %s\n", what);
    ++failures;
}
}  // namespace

int main() {
    volatile LONG slots[carried_slots]{};
    const auto at = [](Carried slot) { return static_cast<std::size_t>(slot); };
    slots[at(Carried::PersonSpawnFaulted)] = 1;  // set by an earlier build

    check(!carried::get(Carried::ScriptCallSuspect), "nothing is set at first");
    carried::set(Carried::ScriptCallSuspect);
    check(carried::get(Carried::ScriptCallSuspect), "set without a session is kept in memory");

    carried::attach(slots);
    check(slots[at(Carried::ScriptCallSuspect)] == 1, "attach copies a value set before it");
    check(slots[at(Carried::PersonSpawnFaulted)] == 1, "attach keeps a value another build set");
    check(carried::get(Carried::PersonSpawnFaulted), "get reads a slot another build set");

    carried::set(Carried::PaySprayUnlockFaulted);
    check(slots[at(Carried::PaySprayUnlockFaulted)] == 1, "set after attach writes the slot");

    carried::detach();
    for (std::size_t i = 0; i < carried_slots; ++i) slots[i] = 0;
    check(carried::get(Carried::ScriptCallSuspect) && carried::get(Carried::PersonSpawnFaulted) &&
        carried::get(Carried::PaySprayUnlockFaulted), "detach keeps the values readable");
    check(!carried::get(Carried::GroupListFaulted), "an unset slot stays unset");

    return failures ? 1 : 0;
}
