# Lua 脚本

[English](lua-scripting.md) | 简体中文

`gta6master` Lua 接口参考。返回 [README](../README.md)。

Lua 脚本放在 `%LOCALAPPDATA%\gta6master\scripts`，每个 `.lua` 文件可注册一个或多个页签。保存脚本后，在 **脚本**页面点 **重新加载脚本**。

```lua
gta6master.register_tab("我的菜单", function(ui)
    ui.text("单机脚本示例")
    if ui.button("写入日志") then
        gta6master.log("菜单按钮已点击")
    end
end)
```

目前脚本控件 API 包含 `ui.text`、`ui.button`、`ui.checkbox`、`ui.slider_int` 和 `ui.separator`。周期任务通过 `gta6master.on_tick(interval_ms, callback)` 注册，间隔范围为 16 到 60000 毫秒，即使菜单隐藏也会运行。`gta6master.on_event(name, callback)` 支持 `menu.open` 和 `menu.close`，回调收到事件名参数。

`gta6master.native.invoke(hash, signature, args, callback)` 接受 Lua 整数、十进制字符串或 `0x` 十六进制字符串作为 64 位 Native hash。签名由脚本指定，例如 `{ args = { "ped", "bool" }, returns = "void" }` 对应 `{ ped, true }`。支持 `bool`、`int8/uint8`、`int16/uint16`、`int32/uint32`、`int64/uint64`、`float`、`double`、`pointer`、`string`、`guid`、`ped`、`entity` 和 `vector3`。整数指针地址可用 Lua 整数或十六进制字符串传入。字符串参数按 NUL 结尾缓冲区地址传递，字符串返回签名按指针地址整数返回。GUID、Ped 和 Entity 的参数与回调结果均使用 `{ low, high }` 数组，下标 `1` 和 `2` 分别存放低位和高位的 64 位 Lua 整数。Vector3 使用含三个数字的数组表。每个调用最多占用 32 个 Native 参数槽。

角度单位：在此版本中，`GET_ENTITY_HEADING`（`0x91D0AAF83DCF226A`）和 `GET_GAMEPLAY_CAM_ROT`（`0xA7D6A859FDAD2D4A`）返回弧度，`_CAM_SET_GAMEPLAY_WORLD_HEADING`（`0x224E1DBA852E7778`）也接受弧度，而修改器的 `set_heading` 操作使用角度。

成功入队返回 `true, request_id`。参数、签名或运行时检查失败时返回 `nil, error`。异步执行后的回调收到 `true, result`、`true`（`void` 返回）或 `false, error`。完整示例见 `examples/native_invoke.lua`。脚本错误会写入日志并停用对应脚本。脚本以 Lua 5.4 源码加载。

**Native 出错（fault）时。** 如果传给 Native 的内容无法使用（签名错误、句柄已失效或为零，或者该调用只能在游戏脚本内部执行），它可能在游戏内部出错，例如访问违规。修改器会捕获这个错误并跳过该调用，游戏继续运行：回调收到 `false` 和类似 `Native 0x09692FFDAAB262AC faulted (0xC0000005); call skipped. ...` 的错误信息，修改器日志中也会写入一行，包含相同的 hash 和异常代码。请务必检查回调的第一个值。

请把这类错误当作脚本的 bug 来修复，不要用它来试探某个 Native 是否可用。出错会让 Native 中途停止，此前已经做的事情不会撤销。尤其是每个 Native 运行时都持有游戏的一把锁，被捕获的错误可能导致锁一直不释放；UI 类 Native（例如地图标记相关的）就是已知的例子。游戏之后可能卡死或行为异常，直到重新启动。只能捕获硬件异常（访问违规、非法指令、除以零）；如果 Native 没有出错却破坏了游戏状态，修改器无法阻止。

### Lua 开关接口

`gta6master.trainer` 按名称开关菜单内置的开关选项，并执行菜单中的一次性操作（按钮），可在页面回调、周期任务和事件中使用。

| 接口 | 结果 |
| --- | --- |
| `list()` | 所有选项名称组成的数组 |
| `available(name)` | 选项所需的游戏接口存在时为 `true` |
| `enabled(name)` | 选项开启时为 `true` |
| `set(name, enabled, ...)` | 请求被接受时返回 `true`，否则返回 `nil, error`。锁定类选项可带参数（见下文） |
| `actions()` | 所有操作名称组成的数组 |
| `action_args(name)` | 操作的参数说明，例如 `"[radius 5-300, default 30]"` |
| `action_available(name)` | 操作当前可执行时为 `true` |
| `run(name, ...)` | 带参数执行操作：被接受时返回 `true`，否则返回 `nil, error` |
| `catalog(kind)` | 操作可接受的名称：`"weapons"`、`"ammo_types"`、`"weapon_collections"`、`"vehicles"`、`"locations"`、`"weather"` |
| `remove_tracker()`、`tracker_pending()` | “移除追踪器”按钮（也可用 `remove_tracker` 操作），以及移除是否仍在进行 |

```lua
local trainer = gta6master.trainer
gta6master.on_tick(1000, function()
    if trainer.available("never_wanted") then trainer.set("never_wanted", true) end
end)
trainer.set("hold_clock", true, 12, 0)                 -- 锁定在正午
trainer.run("spawn_vehicle", "current", 8, true)       -- 当前车型，8 米外，生成后上车
trainer.run("acquire_weapon", trainer.catalog("weapons")[1], 100)
```

多数选项和操作在游戏脚本线程生效，因此 `set` 和 `run` 只负责入队，游戏应用后 `enabled` 才会返回新状态，结果显示在菜单状态栏和日志中。与菜单相同，同一时间只执行一个排队的玩家操作：已有其他操作、传送、刷车或现金交易进行时，`set` 和 `run` 返回 `nil, error`，脚本可在之后的周期重试。请求的状态与当前状态相同时直接返回 `true`，不会入队，因此周期任务可以低成本地反复确认开关状态。开启选项或执行操作要求其可用，关闭选项则总会尝试。未知名称和无效参数返回 `nil, error`，不会执行任何操作。完整示例见 `examples/trainer_options.lua`。

| 分类 | 选项 |
| --- | --- |
| 玩家 | `invincibility`、`infinite_stamina`、`keep_vitals`、`disable_special_ability`、`one_shot_kill`、`teleport_gun`、`auto_walk`、`drunk_effect`、`first_person`、`fast_run`、`no_gravity`、`entity_no_gravity`、`no_ragdoll`、`invisible`、`infinite_breath`、`auto_heal`、`no_damage`、`freeze_position`、`no_collision`、`only_player_damage`、`infinite_focus`、`disable_strength_decay`、`disable_cardio_decay`、`disable_hunger`、`disable_tiredness`、`disable_strength_cooldown`、`disable_cardio_cooldown` |
| 通缉 | `never_wanted`、`disable_wanted`、`everyone_ignore`、`police_ignore` |
| 传送 | `auto_waypoint`、`auto_skip_journey` |
| 进度 | `scooter_bros_credits`、`better_scooter_delivery`、`no_bret_pickup_cooldown`、`bret_pickups_as_lucia`、`save_during_missions`、`lock_lucia_profile`、`lock_jason_profile`、`lock_relationship` |
| 载具 | `auto_repair`、`vehicle_invincible`、`vehicle_invisible`、`bulletproof_tyres`、`nitro`、`infinite_fuel`、`auto_upright`、`vehicle_no_gravity` |
| 武器 | `keep_weapons_on_death`、`auto_refill_ammo`、`infinite_ammo_clip`、`infinite_ammo` |
| 世界 | `follow_system_clock`、`pause_clock`、`pause_game`、`blackout`、`random_peds_flee`、`game_speed`、`traffic_density`、`pedestrian_density`、`ambient_density`、`random_police`、`random_trains`、`random_boats`、`hold_clock`、`hold_weather` |

`set("hold_clock", true, hour, minute)` 锁定指定时间，省略时间时锁定当前游戏时间。`set("hold_weather", true, weather)` 和 `set_weather` 接受 `catalog("weather")` 中的游戏天气名称（如 `am_clear`、`am_highpressure`）、英文天气类别（如 `"Rain"`），或以整数或 `0x` 字符串表示的天气 hash。名称只匹配游戏已加载的天气类型；`catalog("weather")` 将未知类型显示为 hash。锁定开启时再次传入新参数即可修改锁定值。

进度锁定会在游戏改变时把角色的犯罪档案和分数在一秒内恢复，伴侣关系在 2 秒内恢复；锁定期间设置新的档案、分数或伴侣关系会保留新值。`set_criminal_profile` 接受 0 职业、1 老练、2 暴力、3 疯狂或 4 无可救药；`set_criminal_score` 接受 -100 到 10，并移除无可救药。`set_criminal_record`（等级 0 疯狂到 3 职业）设置对应的档案。

| 分类 | 操作 |
| --- | --- |
| 传送 | `teleport_to_waypoint`、`undo_teleport`、`cancel_teleport`、`clear_waypoint`、`teleport_forward`、`teleport_up`、`teleport_down`、`teleport_to`、`set_heading`、`save_location`、`teleport_to_location`、`delete_location` |
| 武器 | `acquire_weapon`、`equip_weapon`、`set_ammo_by_type`、`give_weapon_collection`、`give_largest_weapon_collection`、`refill_current_weapon`、`fill_best_weapon_clip`、`drop_current_weapon`、`remove_all_ammo`、`hide_carried_weapons` |
| 世界 | `set_clock`、`clock_add_hours`、`set_clock_speed`、`restore_clock_speed`、`set_time_scale`、`restore_time_scale`、`set_traffic_density`、`set_pedestrian_density`、`set_weather`、`restore_weather`、`random_weather`、`clear_weather_override`、`set_wind_direction`、`set_gravity_level`、`clear_area`、`stop_fires`、`repair_nearby_vehicles`、`launch_nearby_vehicles`、`explode_nearby_vehicles`、`set_camera_shake`、`stop_camera_shake`、`set_timecycle_strength`、`clear_screen_effects`、`skip_radio_station`、`explosion_ahead` |
| 玩家 | `restore_health`、`restore_vitals`、`set_vital`、`set_max_health`、`set_health_recharge`、`set_opacity`、`clean_player`、`activate_special_ability`、`launch_upward`、`jump`、`suicide`、`extinguish_player`、`set_accuracy`、`set_sweat`、`set_move_rate`、`refill_armour`、`clone_player`、`spawn_ped`、`delete_spawned_peds`、`restore_stamina`、`get_unstuck`、`bring_secondary_player`、`teleport_to_secondary_player`、`set_stamina_modifiers`、`reset_stamina_modifiers`、`set_focus_depletion`、`reset_focus_depletion` |
| 通缉与进度 | `clear_wanted_level`、`set_wanted_level`、`set_max_wanted_level`、`add_cash`、`add_bank`、`set_bank`、`deposit_all_cash`、`set_attributes`、`set_criminal_record`、`set_criminal_profile`、`set_criminal_score`、`set_relationship`、`increase_fitness_level`、`set_fitness_multiplier` |
| 载具 | `refresh_vehicle_catalog`、`collect_nearby_vehicle_models`、`spawn_vehicle`、`cancel_vehicle_spawn`、`repair_vehicle`、`burst_tyres`、`explode_vehicle`、`remove_tracker`、`unlock_vehicle`、`warp_into_nearest_vehicle`、`boost_vehicle`、`stop_vehicle`、`set_power_increase`、`set_max_speed`、`set_steer_bias`、`vehicle_engine`、`kill_engine`、`fill_fuel`、`empty_fuel`、`clean_vehicle`、`dirty_vehicle`、`upright_vehicle`、`launch_vehicle`、`mark_vehicle_owned`、`extinguish_vehicle`、`vehicle_handbrake`、`vehicle_burnout`、`vehicle_alarm`、`vehicle_seatbelt`、`vehicle_hazards`、`vehicle_interior_light`、`vehicle_fullbeam`、`set_vehicle_lights`、`set_door_lock`、`open_doors`、`close_doors`、`break_doors`、`toggle_extra` |

`action_args` 列出每个操作的参数和范围，与菜单滑块一致；可选参数使用菜单默认值。菜单的世界页面打开时，其密度滑块每帧都会重新设置倍率，覆盖 `set_traffic_density` 和 `set_pedestrian_density`。`set_time_scale` 设置游戏速度（0.1-2）并开启 `game_speed`。低于 1 时使用游戏自带的慢动作；游戏把它的上限限制为 1，所以高于 1 时修改器会修补帧计时器更新函数并放大游戏计时器的倍率。游戏仍把每帧限制为 1/15 秒，所以帧率较低时实际速度会更低（30 FPS 时约 2x），物理、动画和任务也可能表现异常；菜单滑块显示并修改同一个值；`restore_time_scale` 关闭它并恢复之前的速度。任务要求更慢的速度时，游戏使用两者中较慢的那个。速度表叠加层以及刷车按钮旁的“生成后上车”、“解锁生成”和“使用游戏自带的生成位置”复选框属于菜单设置而非游戏选项，请改用 `spawn_vehicle` 的参数。第五个参数（`game placement`）为 `true` 时，由游戏像载具秘籍那样选择位置并让你直接上车，载具也已解锁，此时忽略距离、“上车”和“解锁”参数。`set_criminal_record` 的等级对应游戏的犯罪档案（Criminal Profile），从最暴力到最不暴力：0 精神变态（Psycho）、1 暴力（Violent）、2 老练（Hardened）、3 专业（Professional）。无法设置永久性的“无可救药”（Irredeemable）档案。`increase_fitness_level(character, skill)` 为露西亚（`0` 或 `"lucia"`）或杰森（`1` 或 `"jason"`）提升 1 级力量、心肺或专注（`"strength"`、`"cardio"`、`"focus"`）。`set_fitness_multiplier(skill, multiplier)` 为两位主角设置对应技能的增长倍率（`1`、`2`、`4`、`8` 或 `16`）。

### Lua 内存接口

`gta6master.memory` 提供以下异步接口。提交成功返回 `true, request_id`，提交失败返回 `nil, error`。执行失败时回调收到 `false, error`。

| 接口 | 成功回调 |
| --- | --- |
| `find_pattern(module, section, pattern, callback)` | `callback(true, address)` |
| `read(address, type, callback)` | `callback(true, value)` |
| `write(address, type, value, callback)` | `callback(true)` |
| `read(address, "bytes", length, callback)` | `callback(true, data)` |
| `write(address, "bytes", data, callback)` | `callback(true)` |

`find_pattern` 在一个 PE 节的可读区域内查找唯一匹配。模块可以是 `"game"`（已识别的游戏映像）、`"self"`（当前进程的主程序）或已加载模块的文件名。节名示例为 `".text"`，特征示例为 `"48 8B ?? 89"`，其中每个 `??` 匹配一个字节。特征最多 256 字节，零匹配和多重匹配会分别报错。

地址使用非零 Lua 整数、十进制字符串或 `0x` 字符串。类型支持 `bool`、`int8/uint8`、`int16/uint16`、`int32/uint32`、`int64/uint64`、`float`、`double` 和 `pointer`。`bool` 占一个字节，`pointer` 占八个字节。高位为 1 的 `uint64` 值在 Lua 中用带符号整数保留原始位。原始字节以可包含 NUL 的 Lua 字符串表示，单次访问 1 到 65536 字节。写入目标须为可写的非执行页面。

扫描在单独的后台线程执行。所有读写请求在内存工作线程按提交顺序执行，回调由 Lua 调度器执行。扫描、读写和 Native 队列各自调度，可以在完成回调里提交下一步。游戏可能同时修改这些数据，多字段读取结果可能来自不同更新时刻。重载会取消旧脚本尚未开始的内存请求并丢弃旧回调，已经开始的写入可能完成。
