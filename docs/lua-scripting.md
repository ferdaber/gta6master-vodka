# Lua scripting

English | [简体中文](lua-scripting.zh-CN.md)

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
| `set(name, enabled, ...)` | `true` when the request was accepted, otherwise `nil, error`. Holds take values (below) |
| `actions()` | Array of every action name |
| `action_args(name)` | The action's arguments, such as `"[radius 5-300, default 30]"` |
| `action_available(name)` | `true` when the action can run now |
| `run(name, ...)` | Runs an action with its arguments: `true` when accepted, otherwise `nil, error` |
| `catalog(kind)` | Names actions accept: `"weapons"`, `"ammo_types"`, `"weapon_collections"`, `"vehicles"`, `"locations"`, `"weather"` |
| `remove_tracker()`, `tracker_pending()` | The Remove tracker button (also the `remove_tracker` action), and whether a removal is in progress |

```lua
local trainer = gta6master.trainer
gta6master.on_tick(1000, function()
    if trainer.available("never_wanted") then trainer.set("never_wanted", true) end
end)
trainer.set("hold_clock", true, 12, 0)                 -- hold noon
trainer.run("spawn_vehicle", "current", 8, true)       -- the current model, 8 m away, and get in
trainer.run("acquire_weapon", trainer.catalog("weapons")[1], 100)
```

Most options and actions apply on the game script thread, so `set` and `run` only queue the work, and `enabled` reports a change once the game has applied it. Results are shown in the menu status and the log. Like the menu, the trainer runs one queued player action at a time: `set` and `run` return `nil, error` while another action, teleport, spawn, or cash transaction is pending, and the script can retry on a later tick. Requesting the state an option already has returns `true` without queuing anything, so a timer can reassert options cheaply. Switching an option on, or running an action, requires it to be available; switching an option off is always attempted. Unknown names and invalid arguments return `nil, error`, and nothing runs. [Trainer options example](../examples/trainer_options.lua)

| Section | Options |
| --- | --- |
| Player | `invincibility`, `infinite_stamina`, `keep_vitals`, `disable_special_ability`, `one_shot_kill`, `teleport_gun`, `auto_walk`, `drunk_effect`, `first_person`, `fast_run`, `no_gravity`, `entity_no_gravity`, `no_ragdoll`, `invisible`, `infinite_breath`, `auto_heal`, `no_damage`, `freeze_position`, `no_collision`, `only_player_damage`, `infinite_focus`, `disable_strength_decay`, `disable_cardio_decay`, `disable_hunger`, `disable_tiredness`, `disable_strength_cooldown`, `disable_cardio_cooldown` |
| Wanted level | `never_wanted`, `disable_wanted`, `everyone_ignore`, `police_ignore` |
| Teleport | `auto_waypoint`, `auto_skip_journey` |
| Progress | `scooter_bros_credits`, `better_scooter_delivery`, `no_bret_pickup_cooldown`, `bret_pickups_as_lucia`, `save_during_missions`, `lock_lucia_profile`, `lock_jason_profile`, `lock_relationship` |
| Vehicle | `auto_repair`, `vehicle_invincible`, `vehicle_invisible`, `bulletproof_tyres`, `nitro`, `infinite_fuel`, `auto_upright`, `vehicle_no_gravity` |
| Weapons | `keep_weapons_on_death`, `auto_refill_ammo`, `infinite_ammo_clip`, `infinite_ammo` |
| World | `follow_system_clock`, `pause_clock`, `pause_game`, `blackout`, `random_peds_flee`, `game_speed`, `traffic_density`, `pedestrian_density`, `ambient_density`, `random_police`, `random_trains`, `random_boats`, `hold_clock`, `hold_weather` |

`set("hold_clock", true, hour, minute)` holds a time; without the time it holds the current game time. `set("hold_weather", true, weather)` and `set_weather` take a game weather name from `catalog("weather")` (such as `am_clear` or `am_highpressure`), an English kind such as `"Rain"`, or a weather hash as an integer or `0x` string. Names are matched against the types the game has loaded; `catalog("weather")` shows unknown types as their hash. Passing new values while a hold is on changes it.

The progress locks put a character's criminal profile and score back within a second, and the relationship within 2 s, when the game moves them; setting a new profile, score or relationship while locked keeps the new value. `set_criminal_profile` takes 0 Professional, 1 Hardened, 2 Violent, 3 Psycho or 4 Irredeemable; `set_criminal_score` takes -100 to 10 and removes Irredeemable. `set_criminal_record` (level 0 Psycho to 3 Professional) sets the matching profile.

| Section | Actions |
| --- | --- |
| Teleport | `teleport_to_waypoint`, `undo_teleport`, `cancel_teleport`, `clear_waypoint`, `teleport_forward`, `teleport_up`, `teleport_down`, `teleport_to`, `set_heading`, `save_location`, `teleport_to_location`, `delete_location` |
| Weapons | `acquire_weapon`, `equip_weapon`, `set_ammo_by_type`, `give_weapon_collection`, `give_largest_weapon_collection`, `refill_current_weapon`, `fill_best_weapon_clip`, `drop_current_weapon`, `remove_all_ammo`, `hide_carried_weapons` |
| World | `set_clock`, `clock_add_hours`, `set_clock_speed`, `restore_clock_speed`, `set_time_scale`, `restore_time_scale`, `set_traffic_density`, `set_pedestrian_density`, `set_weather`, `restore_weather`, `random_weather`, `clear_weather_override`, `set_wind_direction`, `set_gravity_level`, `clear_area`, `stop_fires`, `repair_nearby_vehicles`, `launch_nearby_vehicles`, `explode_nearby_vehicles`, `set_camera_shake`, `stop_camera_shake`, `set_timecycle_strength`, `clear_screen_effects`, `skip_radio_station`, `explosion_ahead` |
| Player | `restore_health`, `restore_vitals`, `set_vital`, `set_max_health`, `set_health_recharge`, `set_opacity`, `clean_player`, `activate_special_ability`, `launch_upward`, `jump`, `suicide`, `extinguish_player`, `set_accuracy`, `set_sweat`, `set_move_rate`, `refill_armour`, `clone_player`, `spawn_ped`, `delete_spawned_peds`, `restore_stamina`, `get_unstuck`, `bring_secondary_player`, `teleport_to_secondary_player`, `set_stamina_modifiers`, `reset_stamina_modifiers`, `set_focus_depletion`, `reset_focus_depletion` |
| Wanted level and progress | `clear_wanted_level`, `set_wanted_level`, `set_max_wanted_level`, `add_cash`, `add_bank`, `set_bank`, `deposit_all_cash`, `set_attributes`, `set_criminal_record`, `set_criminal_profile`, `set_criminal_score`, `set_relationship`, `increase_fitness_level`, `set_fitness_multiplier` |
| Vehicle | `refresh_vehicle_catalog`, `collect_nearby_vehicle_models`, `spawn_vehicle`, `cancel_vehicle_spawn`, `repair_vehicle`, `burst_tyres`, `explode_vehicle`, `remove_tracker`, `unlock_vehicle`, `warp_into_nearest_vehicle`, `boost_vehicle`, `stop_vehicle`, `set_power_increase`, `set_max_speed`, `set_steer_bias`, `vehicle_engine`, `kill_engine`, `fill_fuel`, `empty_fuel`, `clean_vehicle`, `dirty_vehicle`, `upright_vehicle`, `launch_vehicle`, `mark_vehicle_owned`, `extinguish_vehicle`, `vehicle_handbrake`, `vehicle_burnout`, `vehicle_alarm`, `vehicle_seatbelt`, `vehicle_hazards`, `vehicle_interior_light`, `vehicle_fullbeam`, `set_vehicle_lights`, `set_door_lock`, `open_doors`, `close_doors`, `break_doors`, `toggle_extra` |

`action_args` lists each action's arguments and ranges, which match the menu's sliders. Optional arguments take the menu's defaults. While the menu's World tab is open, its density sliders set the multipliers again every frame, overriding `set_traffic_density` and `set_pedestrian_density`. `set_time_scale` sets the game speed (0.1-2) and turns `game_speed` on. Below 1 it uses the game's own slow motion. The game caps that at 1, so above 1 the trainer patches the frame timer update and multiplies the game timers' scale; the game still limits each frame to 1/15 s, so the real speed is lower at low frame rates (about 2x at 30 FPS), and physics, animations and missions may misbehave; the menu slider shows and changes the same value. `restore_time_scale` turns it off and restores the previous speed. When a mission asks for a slower speed, the game uses the slower of the two. The speedometer overlay and the Spawn button's "enter", "unlocked" and "game's spawn placement" checkboxes are menu settings rather than game options: use `spawn_vehicle`'s arguments instead. With its fifth argument (`game placement`) set to `true`, the game picks the place as for its vehicle cheats and puts you in the vehicle; the vehicle is then unlocked, and the distance, "enter" and "unlocked" are ignored. `set_criminal_record` levels are the game's Criminal Profile tiers, from most to least violent: 0 Psycho, 1 Violent, 2 Hardened, 3 Professional. The permanent Irredeemable tier cannot be set. `increase_fitness_level(character, skill)` raises Strength, Cardio, or Focus (`"strength"`, `"cardio"`, `"focus"`) by one level for Lucia (`0` or `"lucia"`) or Jason (`1` or `"jason"`). `set_fitness_multiplier(skill, multiplier)` sets the shared gain multiplier (`1`, `2`, `4`, `8`, or `16`) for that skill for both characters.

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
