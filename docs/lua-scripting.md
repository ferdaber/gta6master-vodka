# Lua scripting

Reference for the `gta6master` Lua API. Back to the [README](../README.md).

Place Lua 5.4 source files in `%LOCALAPPDATA%\gta6master\scripts`, then select **Reload scripts** on the **Scripts** tab. Each `.lua` file can register one or more tabs. Script errors appear in the log and disable the affected script.

```lua
gta6master.register_tab("My menu", function(ui)
    ui.text("Single-player script example")
    if ui.button("Write to log") then
        gta6master.log("Menu button clicked")
    end
end)
```

Available controls are `ui.text`, `ui.button`, `ui.checkbox`, `ui.slider_int`, and `ui.separator`. Use `gta6master.on_tick(interval_ms, callback)` for tasks that run every 16 to 60,000 milliseconds, including while the menu is hidden. Use `gta6master.on_event(name, callback)` for `menu.open` and `menu.close`. The event callback receives the event name.

### Native calls

`gta6master.native.invoke(hash, signature, args, callback)` accepts a 64-bit hash as a Lua integer, a decimal string, or a hexadecimal string with a `0x` prefix. The script provides the signature. For example, `{ args = { "ped", "bool" }, returns = "void" }` describes arguments of the form `{ ped, true }`.

Supported types are `bool`, `int8/uint8`, `int16/uint16`, `int32/uint32`, `int64/uint64`, `float`, `double`, `pointer`, `string`, `guid`, `ped`, `entity`, and `vector3`. Pass pointer addresses as Lua integers or hexadecimal strings. The host passes string arguments as pointers to NUL-terminated buffers and returns `string` results as integer addresses. GUID, Ped, and Entity values use the array `{ low, high }` in both arguments and results. Indices `1` and `2` contain the low and high 64-bit Lua integers. Vector3 values use a three-number array. Each call can use up to 32 Native argument slots.

Angles: in this build `GET_ENTITY_HEADING` (`0x91D0AAF83DCF226A`) and `GET_GAMEPLAY_CAM_ROT` (`0xA7D6A859FDAD2D4A`) return radians, and `_CAM_SET_GAMEPLAY_WORLD_HEADING` (`0x224E1DBA852E7778`) takes radians, while the trainer's `set_heading` action takes degrees.

Queueing returns `true, request_id` on success or `nil, error` on failure. After execution the callback receives `true, result`, `true` for a `void` return, or `false, error`. [Native call example](../examples/native_invoke.lua)

**When a Native faults.** A Native given something it cannot use (a wrong signature, a stale or zero handle, or a call that only works from inside a game script) can fault inside the game, for example with an access violation. The trainer catches the fault and skips the call, so the game keeps running: the callback receives `false` and an error such as `Native 0x09692FFDAAB262AC faulted (0xC0000005); call skipped. ...`, and the trainer log gets one line with the same hash and exception code. Always check the callback's first value.

Treat a fault as a bug in the script and fix the call; do not use it as a way to probe whether a Native works. The fault interrupts the Native halfway through, and whatever it had done up to that point is not undone. In particular, every Native runs while one of the game's locks is held, and a caught fault can leave a lock held; UI Natives, such as the blip ones, are a known case. The game can then freeze or misbehave later, until it is restarted. The catch covers hardware faults only (access violation, illegal instruction, division by zero); it cannot stop a Native from corrupting game state without faulting.

### Trainer options API

`gta6master.trainer` switches the menu's built-in on/off options and runs its one-off actions (the buttons) by name. It works from tab callbacks, timers, and events.

| Function | Result |
| --- | --- |
| `list()` | Array of every option name |
| `available(name)` | `true` when the option's game handlers are present |
| `enabled(name)` | `true` while the option is on |
| `set(name, enabled)` | `true` when the request was accepted, otherwise `nil, error` |
| `actions()` | Array of every action name |
| `action_args(name)` | The action's arguments, such as `"[distance 1-50, default 6]"` |
| `action_available(name)` | `true` when the action can run now |
| `run(name, ...)` | Runs an action with its arguments: `true` when accepted, otherwise `nil, error` |
| `catalog(kind)` | Names actions accept: `"weapons"`, `"vehicles"`, `"locations"`, `"weather"` |
| `remove_tracker()`, `tracker_pending()` | The Remove tracker button (also the `remove_tracker` action), and whether a removal is in progress |

```lua
local trainer = gta6master.trainer
gta6master.on_tick(1000, function()
    if trainer.available("never_wanted") then trainer.set("never_wanted", true) end
end)
trainer.run("set_clock", 12, 0)                                   -- noon
trainer.run("spawn_vehicle", trainer.catalog("vehicles")[1])
trainer.run("acquire_weapon", trainer.catalog("weapons")[1])
```

Most options and actions apply on the game script thread, so `set` and `run` only queue the work, and `enabled` reports a change once the game has applied it. Results are shown in the menu status and the log. Like the menu, the trainer runs one queued player action at a time: `set` and `run` return `nil, error` while another action, teleport, spawn, or cash transaction is pending, and the script can retry on a later tick. Requesting the state an option already has returns `true` without queuing anything, so a timer can reassert options cheaply. Switching an option on, or running an action, requires it to be available; switching an option off is always attempted. Unknown names and invalid arguments return `nil, error`, and nothing runs. `acquire_weapon` and `spawn_vehicle` also refuse surplus arguments. [Trainer options example](../examples/trainer_options.lua)

| Section | Options |
| --- | --- |
| Player | `invincibility`, `keep_vitals`, `infinite_stamina`, `infinite_focus`, `drunk_effect`, `first_person`, `invisible`, `disable_strength_decay`, `disable_cardio_decay`, `disable_hunger`, `disable_tiredness`, `disable_strength_cooldown`, `disable_cardio_cooldown`, `lock_lucia_profile`, `lock_jason_profile`, `lock_relationship`, `no_money_limit` |
| Vehicle | `auto_repair`, `auto_upright`, `infinite_fuel`, `nitro`, `vehicle_invincible`, `bulletproof_tyres`, `vehicle_invisible` |
| Weapons | `infinite_ammo_clip`, `infinite_ammo` |
| Teleport | `auto_waypoint` |
| World | `pause_clock`, `pause_game`, `game_speed`, `random_police`, `random_trains`, `random_boats` |
| Gameplay | `never_wanted`, `everyone_ignore`, `police_ignore`, `auto_skip_journey`, `scooter_bros_credits`, `better_scooter_delivery`, `scooter_bros_boats`, `no_bret_pickup_cooldown`, `bret_pickups_as_lucia`, `save_during_missions` |

`set_weather` takes a game weather name from `catalog("weather")` (such as `am_clear` or `am_highpressure`), an English kind such as `"Rain"`, or a weather hash as an integer or `0x` string. Names are matched against the types the game has loaded; `catalog("weather")` shows unknown types as their hash. `clear_weather_override` hands the weather back to the game.

The progress locks put a character's criminal profile and score back within a second, and the relationship within 2 s, when the game moves them; setting a new profile, score or relationship while locked keeps the new value. `set_criminal_profile` takes 0 Professional, 1 Hardened, 2 Violent, 3 Psycho or 4 Irredeemable; `set_criminal_score` takes -100 to 10 and removes Irredeemable. `set_criminal_record` (level 0 Psycho to 3 Professional) sets the matching profile.

| Section | Actions |
| --- | --- |
| Player | `restore_all`, `extinguish_player`, `suicide`, `set_max_health`, `set_health_recharge`, `set_stamina_modifiers`, `reset_stamina_modifiers`, `set_focus_depletion`, `reset_focus_depletion`, `set_opacity`, `set_sweat`, `bring_secondary_player`, `teleport_to_secondary_player`, `set_attributes`, `set_criminal_record`, `set_criminal_profile`, `set_criminal_score`, `increase_fitness_level`, `set_fitness_multiplier`, `set_relationship`, `add_cash`, `add_bank`, `set_bank`, `deposit_all_cash` |
| Vehicle | `repair_vehicle`, `clean_vehicle`, `upright_vehicle`, `fill_fuel`, `extinguish_vehicle`, `mark_vehicle_owned`, `remove_tracker`, `empty_fuel`, `dirty_vehicle`, `burst_tyres`, `kill_engine`, `break_doors`, `explode_vehicle`, `spawn_vehicle` |
| Weapons | `acquire_weapon`, `equip_weapon` |
| Teleport | `teleport_to_waypoint`, `undo_teleport`, `cancel_teleport`, `clear_waypoint`, `teleport_to`, `set_heading`, `save_location`, `teleport_to_location`, `delete_location` |
| World | `set_clock`, `clock_add_hours`, `set_clock_speed`, `restore_clock_speed`, `set_time_scale`, `restore_time_scale`, `set_gravity_level`, `set_weather`, `clear_weather_override`, `set_wind_direction` |
| Gameplay | `clear_wanted_level`, `set_wanted_level`, `set_max_wanted_level` |

`action_args` lists each action's arguments, ranges and defaults. `restore_all` sets health, stamina and body armor to their maximum. `acquire_weapon(weapon)` takes a name from `catalog("weapons")` or a weapon key, and always gives 999 ammo, or 99 for explosives. `spawn_vehicle(model)` takes a name from `catalog("vehicles")`. The game picks the place, as for its vehicle cheats, and puts you in the vehicle, which is then unlocked. Trailers and trains are spawned 6 m ahead instead. `set_time_scale` sets the game speed (0.1-2) and turns `game_speed` on. Below 1 it uses the game's own slow motion. The game caps that at 1, so above 1 the trainer patches the frame timer update and multiplies the game timers' scale; the game still limits each frame to 1/15 s, so the real speed is lower at low frame rates (about 2x at 30 FPS), and physics, animations and missions may misbehave; the menu slider shows and changes the same value. `restore_time_scale` turns it off and restores the previous speed. When a mission asks for a slower speed, the game uses the slower of the two. `set_criminal_record` levels are the game's Criminal Profile tiers, from most to least violent: 0 Psycho, 1 Violent, 2 Hardened, 3 Professional. The permanent Irredeemable tier cannot be set. `increase_fitness_level(character, skill)` raises Strength, Cardio, or Focus (`"strength"`, `"cardio"`, `"focus"`) by one level for Lucia (`0` or `"lucia"`) or Jason (`1` or `"jason"`). `set_fitness_multiplier(skill, multiplier)` sets the shared gain multiplier (`1`, `2`, `4`, `8`, or `16`) for that skill for both characters.

### Memory API

`gta6master.memory` provides asynchronous operations. Submission returns `true, request_id` or `nil, error`. An execution error reaches the callback as `false, error`.

| Function | Success callback |
| --- | --- |
| `find_pattern(module, section, pattern, callback)` | `callback(true, address)` |
| `read(address, type, callback)` | `callback(true, value)` |
| `write(address, type, value, callback)` | `callback(true)` |
| `read(address, "bytes", length, callback)` | `callback(true, data)` |
| `write(address, "bytes", data, callback)` | `callback(true)` |

`find_pattern` looks for a unique match in the readable regions of one PE section. Select `"game"` for the detected game image, `"self"` for the process's main executable, or provide the file name of a loaded module. For example, use `".text"` as the section and `"48 8B ?? 89"` as the pattern. Each `??` matches one byte. Patterns support up to 256 bytes. Zero matches and multiple matches produce separate errors.

Pass addresses as nonzero Lua integers, decimal strings, or hexadecimal strings with a `0x` prefix. Read and write support `bool`, `int8/uint8`, `int16/uint16`, `int32/uint32`, `int64/uint64`, `float`, `double`, and `pointer`. A `bool` occupies one byte and a pointer occupies eight bytes. Lua represents a `uint64` with its highest bit set as a signed integer with the same bit pattern. Raw transfers support 1 to 65,536 bytes in a Lua string, including embedded NUL bytes. Writes require writable, non-executable pages.

Pattern scans run on a dedicated worker. A separate memory worker processes reads and writes in submission order, and the Lua scheduler delivers the callbacks. Scans, memory transfers, and Native calls use separate queues. Chain dependent operations in their completion callbacks. The game can update the same data concurrently, so reads of several fields can reflect different game updates. Reloading scripts cancels their queued memory requests and drops their old callbacks. A write already in progress can still finish.
