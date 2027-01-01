# 菜单功能对照

比较对象为本地参考源码 `build/reference-gta6-menu-base`、`build/reference-scripthook-vi` 与 gta6master 当前菜单。功能名、参数及操作顺序只从参考项目的实际菜单回调和 SDK 包装中读取，不用 gta6master 本地 Native 分析表为接口命名或补参数。参考项目自身标记为 guess/experimental 的代码不作为已确认实现迁入。

两份参考菜单的实现有差异时，按具体来源分别记录，不把一方的参数或状态机套到另一方。Scarlett 专属内存结构不作为菜单功能对齐依据。

## 菜单功能覆盖

| 功能域 | 参考项目覆盖 | gta6master 当前覆盖 | 后续实现边界 |
| --- | --- | --- | --- |
| 玩家状态 | 无敌、生命/护甲/体力/呼吸、移动能力、警察状态和外观 | 组合无敌（保存/恢复 proofs 与可受伤状态）、一次恢复生命/体力/六部位护甲、保持护甲全满、无限体力和专注、体力与专注消耗倍率、最大生命、生命恢复倍率、不透明度、汗液、隐身、醉酒效果、第一人称视角、灭火、自尽、通缉设置与读回、永不通缉、所有人/警察忽略玩家、双主角互相定位 | 玩家模型切换、持续超级跳和外观改动还需处理模型/游戏状态与实体生命周期 |
| 角色与 NPC | 换模型、服装、动画、克隆、保镖及群体行为 | 角色属性、犯罪档案、健身、关系和资金的编辑 | 换模型、服装、关系组和批量 NPC 管理依赖目标版注册表、模型池和清理事务，未确认前不提供通用按钮 |
| 载具 | 生成、改装、车库、传送、维修、特殊驾驶模式和性能调整 | 按内置目录生成、维修、自动维修（车身/发动机/轮胎状态检查）、燃油加满/清空/周期补充、清洁/最高脏污、发动机健康置零、扶正和自动扶正、追踪器移除、防爆胎、无限氮气、隐身/无敌、拆门、爆胎/爆炸/灭火/拥有人状态、发动机读数 | 车库和完整改装店需要目录 ABI、车型兼容性、异步回读与撤销机制；燃油控制沿用参考 Native 的未命名 hash 和明确参数，不解释内部字段 |
| 武器 | 武器/物品管理、装弹、射击效果、瞄准和弹道功能 | 获取武器（固定 999 发，爆炸物 99 发）、装备已持有武器、无限弹药、无限弹匣 | 瞄准和射击效果需要游戏输入/射击事件、镜头和渲染链，不能用普通 Native 菜单项替代 |
| 地图与世界 | 位置列表、安全传送、时间、天气、世界事件 | 标点传送/清除/变化时自动传送、撤销、收藏地点、坐标传送、朝向设置、设置/暂停游戏时钟、整点加减/预设时刻、时钟速度/时间倍率、已加载天气/重置天气/风向、整局暂停/重力等级、禁用随机警察/火车/船只 | 引擎流式坐标传送的 Native flag 在参考中标为 guess；附近行人批处理仍缺少目标枚举依据；自由相机、投影标记需要生命周期与渲染实现 |
| 画面与音频 | 镜头震动、色彩滤镜、屏幕效果、电台切换 | 游戏内置的 16 种屏幕滤镜（In-Game Cheats 页） | 参考菜单未提供独立滤镜预设或音频控制页面 |
| 扩展与调度 | ScriptHook VI 提供 Native SDK、脚本 tick、事件和插件界面；菜单基座提供按帧脚本更新 | Lua 5.4、自定义 GUI、循环任务、事件、Native invoke、菜单状态事件和可配置热键 | 继续保留游戏脚本线程调度、参数边界、队列上限与脚本错误隔离，不把渲染线程当作 Native 执行线程 |

## 尚未迁入的参考菜单条目

以下是源码中存在但当前菜单没有对应功能入口的主要项目。参考源码自身标为 guess/experimental、SDK wrapper 没有明确参数 ABI，或缺少目标版对象/资源生命周期证据的项目不以猜测实现。此表记录的是差异，不代表这些功能已覆盖。

| 功能域 | 尚未迁入项目 | 证据边界 |
| --- | --- | --- |
| 玩家能力 | 特殊能力充能、重置 | `VI_CHARGE_SPECIAL_ABILITY` 和 `VI_RESET_PLAYER_SPECIAL_ABILITY` 的 SDK wrapper 标为 `inferred-medium`，暂不接入 |
| 角色 | 更换玩家模型 | 参考 trainer 明确将请求/加载/换模序列标为 guess，尚未迁入 |
| 附近行人 | 附近行人控制 | 附近行人批处理依赖参考 SDK 的 `shvi::world_get_all(SHVI_ENTITY_PED, ...)`，当前独立 DLL 未集成 ScriptHook VI runtime API，目标池读取器也没有已确认的 Ped 类型值，故不猜测枚举 |
| PS5 Lab 专属交互 | 爆炸弹、60 FPS 全局覆盖 | 爆炸弹的 `ADD_OWNED_EXPLOSION` wrapper confidence 为 `guide-order-conflict`；60 FPS 直接覆盖 PS5 映像内五个帧率相关全局并在关闭时恢复快照，地址不适用于当前 PC 目标 |
| 天气 | 雨量、风速 | 参考菜单源码直接标记为 guess，并记录无明显效果的读回结果，未作为确认功能迁入 |
| 交互与战斗 | 结束当前动作、瞄准辅助与射击渲染效果 | 结束当前动作在参考源码标为可能崩溃的 experimental；瞄准辅助和命中标记依赖参考项目的输入、相机与渲染链 |
| 时间控制 | PC 修改器睡眠阶段自动解除并重新冻结时钟 | 参考 PC 菜单行为不是独立 Native toggle，当前没有可复用的睡眠生命周期事件入口 |
| 传送 | 手动坐标的引擎流式传送与取消 | `START_PLAYER_TELEPORT` 的参考回调将六个 flag 标为 guess，未迁入 |

## 菜单项的参考依据

- 玩家隐身：参考 SDK 和 ScriptHook VI trainer 的 `SET_ENTITY_VISIBLE(entity, !enabled)`，关闭时设为可见。gta6-menu-base 主菜单另有 `(entity, !enabled, false)` 的三参数路径，属于来源差异。
- 玩家无敌：以参考 trainer 的 `SET_ENTITY_INVINCIBLE` 为主体，并按 PC 参考菜单 `StepGod` 的回调组合：保存 `GET_ENTITY_PROOFS` 与 `GET_ENTITY_CAN_BE_DAMAGED`，启用时设 proofs 为 `0xFF`、禁止受伤并设置实体无敌，关闭、切换角色和卸载时恢复保存状态。
- 最大生命：参考 trainer 的 100–10000 范围，先 `SET_PED_MAX_HEALTH`，再以相同值调用 `SET_ENTITY_HEALTH`。生命上限查询为 `GET_ENTITY_MAX_HEALTH(ped, false)`。
- 生命恢复倍率：`SET_PLAYER_HEALTH_RECHARGE_MULTIPLIER(GET_PLAYER_INDEX(), value)`，范围 0–20。
- 六项 vital：index `0–5` 和 Native 参数顺序沿用参考菜单回调与 SDK wrapper，用于恢复全部和保持护甲全满。
- 无限体力：`_RESTORE_PED_STAMINA(ped, _GET_PED_MAX_STAMINA(ped))`，按参考 interval 周期重应用。
- 不透明度：`SET_ENTITY_ALPHA(ped, alpha, false)`，范围 0–255。自尽、灭火和汗液的范围与参数直接对应参考菜单回调。
- 醉酒效果：按 PC 参考菜单源码顺序停止/启动镜头震动并调用 `_SET_PED_DRUNKNESS(ped, enabled, 1.0f)`；切换角色、关闭和卸载时向关联角色发送关闭值。
- 第一人称视角：限制为步行时启用，调用 `_0xF800DCFF50A3EC2B(bool)`；关闭或卸载时发送 `false`。
- 双主角互相定位：获取 secondary player ped 并使用其坐标/前向向量与 `SET_ENTITY_COORDS` 回调参数；传送到同伴时拒绝 `z > 2000` 的离图位置。
- 通缉：按参考 trainer 的 `CLEAR_PLAYER_WANTED_LEVEL` 与 `VI_RAISE_PLAYER_WANTED_LEVEL` 顺序，先清除再按 0–5 提升；永不通缉每个 interval 设上限为 0 并清除现有星级，关闭或卸载时恢复参考源码默认上限 5。当前等级通过 `GET_PLAYER_WANTED_LEVEL` 异步读回。所有人忽略玩家和警察忽略玩家在角色切换和卸载时对旧 Ped 提交关闭值。
- 载具无敌：参考 trainer 的组合调用，包括实体无敌、车辆强度、轮胎爆胎开关和可见损伤开关；按其 interval 周期重应用，关闭时执行参考源码写出的默认值。
- 载具隐身：按参考 interval 重应用，换车、下车或卸载时恢复已跟踪载具可见。
- 载具维修：`SET_VEHICLE_FIXED`，检查并修复 8 个轮位（`0–7`），发动机、车身和油箱健康设为 `1.0f`，并调用 `SET_VEHICLE_UNDRIVEABLE(vehicle, false)`。自动维修另读 `GET_VEHICLE_BODY_HEALTH`，并结合轮胎与发动机状态；参考回调的 `900.0f` 阈值与目标版 `0–1` 生命值范围不一致，未采用。
- 燃油：gta6-menu-base Lab 回调的未命名 `0x27AF2B2CB362AC7B(vehicle, float)`。加满和清空分别传 `1.0` 和 `0.0`，无限模式每 30 个脚本 tick 传 `1.0`。
- 清洁和最高脏污：`SET_VEHICLE_DIRT_LEVEL(vehicle, 0.0f / 1.0f)`。摧毁发动机：`SET_VEHICLE_ENGINE_HEALTH(vehicle, 0.0f)`。灭火：`STOP_ENTITY_FIRE(vehicle, false, true)`。
- 扶正：`SET_VEHICLE_ON_GROUND_PROPERLY(vehicle, true, 0, false)`，按其 bool 返回值报告结果。自动扶正每 30 个脚本 tick 调用 `IS_ENTITY_UPSIDEDOWN(vehicle)`，倒置时执行同一调用。
- 拥有人状态：依次调用 `SET_VEHICLE_HAS_BEEN_OWNED_BY_PLAYER(vehicle, true)` 和 `SET_VEHICLE_IS_STOLEN(vehicle, false)`。拆下车门：遍历 0–5 并调用 `SET_VEHICLE_DOOR_BROKEN(vehicle, door, false)`。
- 无限弹匣：`SET_PED_INFINITE_AMMO_CLIP(ped, enabled)`；关闭、切换角色和卸载时对关联 Ped 发送关闭调用。
- 装备所选武器：先确认当前角色持有该武器，再调用装备 Native 并读取当前装备核实；无法确认时尝试恢复此前装备的武器。
- 时钟：`SET_CLOCK_TIME(hour, minute, second, false)`，用于设定时间、整点加减和六档预设。
- 风向：`SET_WIND_DIRECTION(direction)`，范围 `0–6.28` 弧度取自参考菜单，SDK wrapper confidence 为 `inferred-medium`。四档重力等级和清除天气覆盖按参考 trainer 的参数值与执行顺序实现。
- 整局暂停：`SET_GAME_PAUSED(toggle)`，卸载时请求解除暂停。
- 随机警察、火车、船只生成：按参考 trainer `Hold::Interval` 回调对三项 `SET_*` Native 传入 `!enabled`，关闭或卸载时恢复 `true`。
- 传送：坐标传送的参数范围和 `SET_ENTITY_COORDS` 调用 flags 取自参考 trainer，朝向角从度数转换成弧度。自动标点传送按 Lab 的坐标变化条件监视活动标点：相对上次处理位置变化达到 2 米且当前传送事务空闲时，复用 waypoint 安全传送状态机。

## gta6master 有、参考菜单没有的项目

本表按两个参考仓库实际提供给用户的菜单功能比较。Native 数据库中存在某个接口、日志里能执行一次探测，或底层框架允许开发者自行编写代码，都不视为参考菜单已经提供该功能。

| gta6master 菜单功能 | 参考菜单中的相近功能 | 差异 |
| --- | --- | --- |
| Lua 5.4 用户脚本运行时，可注册自定义 ImGui 页签、周期任务和菜单事件 | ScriptHook VI 提供 C++ 插件、tick/fiber 和菜单 SDK；PS5 菜单基座以 C++ 模块提供按帧更新 | 两个参考菜单都没有内置 Lua 5.4 用户脚本运行时及 Lua 自定义页签 API |
| Lua 脚本按 hash 和类型签名异步调用 Native，并通过 Lua 内存接口读写游戏进程 | ScriptHook VI 提供静态类型 Native SDK；PS5 菜单基座由 C++ 直接调用 Native 和游戏内部函数 | 参考项目可由 C++ 插件作者扩展调用，但菜单没有向用户脚本暴露这套 Lua invoke/memory API |
| Lucia/Jason 属性等级、犯罪档案等级和伴侣关系点数的专用进度编辑页 | 参考菜单有角色切换、NPC 关系行为和通用 Native/Inventory 数据 | 参考菜单源码没有提供这三类进度字段的成组编辑控件；Native 列表中的单项接口不计为菜单功能 |
| 玩家页持续显示当前通缉等级的异步读回值 | 参考菜单提供清除、设置、最高等级和永不通缉；ScriptHook VI 也可在诊断日志中探测 wanted level | 参考菜单没有在玩家功能页持续展示当前星级的读数控件 |

## 静态迁移与自动化验证边界

本次迁移只依据两个参考项目的菜单回调与对应 SDK wrapper，不通过 gta6master 本地 Native 分析数据库补全接口，也不将参考项目标记为 guess/experimental 的代码当作确认行为。自动化验证覆盖编译、菜单加载/卸载、GUI loader 与 Native 调用上下文边界，不启动 Victory 或游戏，因此不宣称运行效果已确认。

## 剩余差异的工作量估计

以下是尚未迁移功能的实现工作量粗估，包含按参考源码核对、实现、静态审查和自动化构建测试，不包含游戏运行验证。

| 阶段 | 覆盖范围 | 估计工作量 | 完成条件 |
| --- | --- | --- | --- |
| 菜单基础补齐 | 参考菜单中仍有明确回调和 SDK 签名、且当前缺少的玩家/载具/武器操作 | 3–7 个工作日 | 每项有引用源码与 SDK 证据、参数范围/顺序对照、实体切换与清理审查、Release 构建和自动化测试 |
| 内容型功能 | 动画目录与播放、载具改装目录/单项事务、NPC 模型与基础管理 | 2–4 周 | 明确 ABI 与资源生命周期，异步操作可取消，状态能读回，卸载有清理路径，模块通过自动化测试 |
| 画面与交互系统 | 人物/世界 ESP、自由相机、瞄准/射击扩展、群体世界事件 | 4–8 周以上 | 完成相机、对象引用和渲染接口的静态证据审查，完成可自动化的性能、边界与退出清理测试 |

按参考仓库的主要菜单能力做源码驱动迁移，预计约 **6–12 周**。逐项覆盖其中所有小游戏、实验功能和平台特有行为，需要更长周期，部分项目可能没有 Scarlett 等价接口。当前 Release 和 CTest 验证菜单加载、卸载及 Native 参数边界，不构成游戏运行效果验证。

动画是内容型阶段的一个明确依赖点。Scarlett 的 `TASK_PLAY_ANIM` wrapper 接收指向游戏堆内描述结构的指针，并检查地址范围；PS5 参考实现自行组装的描述结构不能直接当作 Scarlett ABI。开始动画菜单前需要从目标 worker 确认描述结构字段、播放状态查询和停止/字典释放路径。
