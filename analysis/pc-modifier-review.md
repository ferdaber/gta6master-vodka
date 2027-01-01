# PC 修改器静态分析与 gta6master 对照

分析对象是当前 IDA GUI 中打开的 `GTA6.dll`，输入文件 SHA-256 为 `db6a720e7af16e69b5e9cf4390b256c16336e14f1dc53d221784aaf9d572402e`，ImageBase 为 `0x180000000`。以下 `0x180...` 是这个 DLL 的 IDA 虚拟地址，游戏 Native handler RVA 是另一套地址，不能混用。结论来自静态反编译和交叉引用，尚未在运行时逐项验证。

本轮增加了 Scarlett 目标侧对照：`F:\GTA6.Xbox.v1.0.2.1-CYBERLEEK\game_scarlett_master.exe.i64`，ImageBase `0x140000000`，SHA-256 `e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993`。该哈希与 `analysis/native-analysis-scarlett-1.0.2.1.md` 的映像一致，可用于验证目标版 Native stub 与内部实现；静态分析仍不能代替模拟器运行确认。

2026-12-04 复查 IDA MCP health，当前 PC `GTA6.dll` IDB 自动分析与 Hex-Rays 均 ready，数据库路径为 `C:\Users\w\Documents\GTA6_[unknowncheats.me]_\GTA6.dll.i64`。本轮围绕 `pl.heal` 请求/worker、`veh.autopilot` 参数 builder 和启停/任务清理路径做交叉引用与反汇编核对。Scarlett IDB 通过 IDALib 以关闭自动分析方式只读检查自动驾驶及清理 Native handler/worker，之后使用 `close_database(False)` 关闭，没有保存数据库。

此前 Victory runner PID 31772 已退出；`gta6master.exe` loader PID 34092 仍开着，当前没有运行中的游戏目标。2026-12-04 已构建并通过冒烟测试，将验证 DLL 复制到标准路径 `build/bin/Release/gta6master.dll`。标准版与 `build/verify-infinite-stamina/gta6master.dll` SHA-256 均为 `F6C48EE73A37C342CFEBFA4E668939ACAEA7FDC7622ED82F609AAB03CE0BDFA8`；覆盖前的 DLL 保存在 `build/bin/Release/gta6master.before-infinite-stamina.dll`，更早版本保存在 `build/bin/Release/gta6master.previous.dll`。此前 Victory 日志显示无敌重应用与自动维修请求；自动维修日志没有修复结果读回，不能据此判为功能已实测通过。

## 对当前实现的可执行改进

| 优先级 | gta6master 当前实现 | PC DLL 中观察到的实现 | 建议 |
| --- | --- | --- | --- |
| 高 | 车辆维修曾只调用 `SET_VEHICLE_FIXED` | `0x18015F0F0` 还将油量/电量设为 `1.0f`，逐个检查六个轮胎并在修复后读回 | 维修流程调用 `SET_VEHICLE_FIXED`，修复爆胎轮胎并回读状态，不调用未命名标量 Native。独立燃油按钮仅复现参考 Lab 菜单 `0x27AF2B2CB362AC7B(vehicle, 0.0/1.0)` 回调，没有燃油读回或效果确认，界面只报告请求已发送。仍爆胎时给出未确认状态 |
| 高 | 玩家无敌此前只对一个 Ped 调用 `SET_ENTITY_INVINCIBLE` | `0x180105640` 每次重应用时对同一 Ped 调用 `SET_PLAYER_INVINCIBLE` 与 `SET_ENTITY_INVINCIBLE`，并监测 health state；`0x180107E70` 在恢复条件满足时对两个 Native 都传 false | 已补齐两个 Native 的开启、周期重应用、换角色清理和卸载恢复。Native 表确认两者均接收 `Entity ped, BOOL`。PC DLL 的 revive/health-state 监测仍未迁入，当前无敌效果还需运行时确认 |
| 高 | Nitro 已按车辆部件读写 | `0x18016E410` 扫描四种 tracker id，要求 removable、队列可用和车辆 GUID，提交 `0xBAF45734DD937C4E` 后轮询部件状态；同一部件每 2 秒重试，最多 3 次 | Tracker 移除已接入，按车辆 GUID/内部实体 ID 跟踪，尊重 removable 标志并验证部件消失。当前构建版本的 component 布局仍要实机验证 |
| 中 | 标点/保存地点传送有碰撞加载、连续就绪检查和移动后坐标确认 | `0x18014B200` 保留传送前位置以提供 undo | 已新增撤销上次成功传送，仅接受同一角色及实体仍存在的目标 |
| 中 | Native wrapper 的返回值反映 handler 调用，不保证游戏状态变更成功 | `0x180098240` 也只报告 handler 是否调用；PC Tracker、轮胎维修和车辆 Mod 各自检查后续状态 | 新增事务按“请求已发出”和“状态已验证”显示结果。后续迁移也应保留状态读回 |

## 可新增功能

| 功能 | IDA 证据 | 可行性与边界 |
| --- | --- | --- |
| 自动驾驶至地图标记 | `0x18003C110` 验证道路车辆、玩家状态、活动 waypoint 和驾驶员 GUID；`0x18003E370` 提交 Native `0x9A6288581D5D55D0` | 中。已恢复主要入参构造，但 task flags/float 的业务含义仍需继续检查 helper 和运行时效果，先不要直接照搬为成品 |
| 车辆 Mod 菜单 | `0x18016A760` 建立可用 Mod/选项目录；`0x180162650` 检查车型兼容、旧部件能否移除，并执行添加/移除，哈希分别为 `0xF8D9720AB9633C40` 和 `0xBAF45734DD937C4E` | 中高。与已有 Nitro 组件操作共享代码。目录生成和 Mod 变更完成后都要做读回 |
| 运行时载具/模型目录 | `0x180132E40` 发现模型池并分类，日志记录有效槽、命名模型、跳过原因 | 菜单只用内置的静态 329 条候选；Scarlett 目录的读取路径见[载具模型目录分析](vehicle-model-catalog-scarlett.md) |
| 一键车辆推进 | `0x18015E6F0` 读取车辆前向基向量和速度，增加 12 m/s、将结果封顶于 90 m/s，至少间隔 300 ms | 目标版前向向量、绝对速度向量和速度 setter 有 PE 静态证据，名称语义和推进效果待确认；菜单未提供 |

## 已检查的维修细节

- `0x18015F0F0` 先节流 1 秒，再验证车辆维修条件和车辆 GUID。
- `0x562E51A9867EED7D` 是修复 Native。PC DLL 还把 `1.0f` 传给 `0x27AF2B2CB362AC7B`，但 Scarlett 端只确认 `{Vehicle,float}` ABI、`[0,1]` 范围和 type-18 记录更新，字段语义没有确认。该标量调用不属于手动或自动维修。按 gta6-menu-base Lab 菜单的明确 `Refuel`、`Empty fuel` 和 `Infinite fuel` 回调，gta6master 单独提供同 hash 的请求入口，保留 SDK 未命名状态，不将其标为已验证燃油接口或读回确认。Lab 全车维修回调另调用 `SET_VEHICLE_UNDRIVEABLE(vehicle, false)`，gta6master 维修现在也按该调用复位；PC trainer 回调没有此项，来源差异保留。
- `0x180161890` 遍历轮胎索引 0–5，使用 `0x0522993D57192214(vehicle, tyre, false)` 查询爆胎状态，发现爆胎时调用 `0xE96DF8FD94B93678(vehicle, tyre)` 修复，再读一次状态。
- 两个轮胎 Native 在本地 handler 表中分别对应 RVA `0x04A8AAF0` 和 `0x04A94CE0`。handler 映射用于 ABI 对照，不能替代运行时有效性检查。

## 当前后续顺序

1. 有模拟器运行窗口时，逐项验证已经迁入的 Native、组件字段和卸载恢复，尤其扶正读回。
2. 继续解析刹车/引擎调校的车型专属 handling 数据、共享记录冲突和卸载恢复；现有证据不足以直接写目标组件。
3. 完整车辆 Mod 目录仍缺稳定名称、分类、kit 等价关系和变更事务读回。只有补齐这些信息后，才将已确认的 token ABI 用于用户可见编辑器。
4. 继续追踪自动驾驶 task flags/float 语义，再实现路径、驾驶员检查、用户接管和到达确认。
5. 分模块评估 HeatFx、NPC/伙伴、WeaponFx、ESP、CameraFx 和 WorldFx，先恢复目标侧调用路由与完整清理路径。渲染/射击 detour 和存档写入功能保持独立评估。

## PC DLL 功能全景盘点

IDA 中有成组菜单配置项、操作说明、状态文案和实现日志。按这些证据将 DLL 功能归纳如下。这里区分了代码路径存在与已在当前模拟器实测。
表中的项目覆盖率描述初次对照时的基线；已迁入项的当前状态以本文件后面的“本轮迁入结果”表为准。

逐项配置字符串索引见 [pc-config-xrefs.tsv](pc-config-xrefs.tsv)：从当前 PC IDA 数据库按 14 个配置前缀提取 407 个唯一字符串，并记录字符串 VA、xref 数量/类型、已归属的函数和引用点。IDA 将字符串作为数据操作数引用，因此 `data_xrefs` 和所属函数只证明代码/数据位置引用了该键；它们不能单独证明配置被消费、对应功能活动或游戏状态发生变化。四项是格式模板，动态菜单还会生成编号键，所以 407 仍不是独立可执行功能数。后续功能判定必须继续追注册回调、状态 worker、目标写入和恢复路径。

| 模块 | IDA 中可确认的功能 | gta6master 当前覆盖 | 移植判断 |
| --- | --- | --- | --- |
| 玩家生存 | 无敌/受伤状态复位、生命恢复、无限体力/呼吸、禁止布娃娃、落地保护、枪弹/火焰/爆炸/近战抗性、停止当前动作、脱困、防止被抓走、即时交互 | 一次恢复生命/体力/护甲、保持护甲全满、无敌开关、无限体力、体力倍率 | 多数有 Native 或现有内存读取基础；落地保护需要健康状态监测，伤害抗性需状态读回/恢复流程，即时交互依赖版本特定 prompt 生命周期 |
| 伙伴与 NPC | 保护另一主角、非致命模式、伙伴召回/传送、关系组修改与保存恢复、和平关系、呼叫/解散最多六名保镖 | 双主角互相传送、关系分数编辑、角色进度选择 | 和平关系和 NPC 关系组修改依赖动态 group registry。NPC 生成未提供：`CREATE_PED` 需要真实的脚本帧，见 Native 分析文档 |
| 人物状态/成长 | 饥饿/疲倦锁定、体型和技能属性、犯罪记录、恋爱关系保持、XP/升级、技能上限、故事外的游戏升级列表与逐级解锁 | 生命/体力/技能属性、犯罪记录、关系值 | 易写入存档的永久升级、XP 和库存奖励须拆分，逐项确定持久化效果和回滚能力 |
| 警察与热度/收入 | 不增犯罪报告、静默商店/银行报警、清除/保持面部/服装/车辆/武器等识别记录、车辆热度、保持通缉值、游戏收入倍率 | 通缉星级与上限、清除通缉、永不通缉；PC 收入倍率没有对应 Scarlett 路由 | 永不通缉已迁入；HeatFx 按对象身份复核/恢复，收入倍率为永久保存且需目标交易回执，均未迁入 |
| 车辆基础 | 修复、自动修复、防爆胎、发动机/刹车调校和重置、燃油/电量、清洁、扶正、车身修复、无敌、车辆解锁/换座/翻车、追踪器移除、速度表、自动驾驶 | 修复、自动修复、清洁、扶正、参考 Lab 燃油请求、无敌、防爆胎、无限氮气、追踪器移除 | 燃油请求复现参考菜单但没有读回证据；维修读回、自动维修与 Tracker 可沿用当前架构；调校/Mod 更改有完整目录但要核对部件类别与车型兼容 |
| 车辆生成/改装 | 运行时车辆目录、生成配置、原车复制/重建且保留涂装和 Mod、车内生成、解锁生成、车身/车轮/灯光/内饰/涂装/性能 Mod 菜单、随机外观、进入最近载具 | 静态 329 车型候选，使用游戏自带的放置流程并让玩家入座 | 完整 Mod 商店需先恢复车型适配、稳定名称/分类和异步事务 |
| 武器 | 获取/解锁、补弹、获取时弹药数量、弹药不耗尽、无需换弹、无限投掷物、无后坐力、无散射、全自动、Rapid fire、修改射速/弹道、爆炸/火焰弹、伤害倍率/一击、武器磨损/过热/掉落、武器 Mod、非致命 | 武器目录/获取（固定数量）、装备、无限弹药和无限弹匣 | `wep.ammo` 与 `wep.noreload` 是不同 PC 配置；Scarlett 当前单个 Native 同时改 inventory 与当前 weapon 标志，尚未证明可分开对应。全自动/无限投掷物依赖 PC weapon record，Rapid fire 依赖射击 hook；`wep.nooverheat/nowear/giveall` 当前仅见配置元数据，无行为路由。均不计作已迁入 |
| 瞄准与射击 | 记忆/鼠标瞄准、目标骨骼/优先级/范围/预测、Silent/Magic、弹道标记/命中标记、去散布/瞬发 | 暂无 | 涉及渲染线程、镜头输入、射击 detour 与目标选择。应作为独立工程迁移，不能塞入 Native 菜单调用 |
| 人物 ESP/高亮 | 方框、骨骼、名称、生命、护甲、武器、阵营/帮派标签、视线检查、距离、颜色/透明度、游戏高亮、热成像风格效果 | 暂无 | 渲染器、Ped 池迭代、屏幕投影、阵营分类都未移植，属于大型独立模块 |
| 世界 ESP | 车辆/车况/追踪器、地面武器、拾取物、钱/贵重品/药品/藏匿点、收藏物、门、商店/活动/特技/交通/围栏、动物/危险/任务目标/地图标记 | 地图和保存地点工具 | 只读扫描可分类型逐步移植；脚本列表、世界对象类型、投影与绘制需拆成专门模块 |
| 相机与画面 | FOV、无镜头抖动、去雾/全亮/无效果/去草、夜视、热成像（当前 PC 构建会强制关闭）、隐藏 HUD、第一人称头部相机、自由相机 | 第一人称视角、游戏内置的屏幕滤镜 | 多数功能写游戏相机/后处理状态，存在脚本镜头冲突和卸载恢复要求，不能只加 Native 按钮 |
| 世界 | 时间/天气、人口与交通、世界重力/移动、环境效果、超级跳、地图标记/任务目标/准星/自定义坐标传送、上次传送撤销 | 时间、天气、风向、时间倍率、重力等级、随机警察/火车/船只开关、标点传送、保存地点 | 时钟/天气/时间倍率已覆盖；人口、超级跳等属于可独立验证的世界状态模块 |
| 物品与拾取 | 生成武器/物品实体拾取，清理本次生成物；按目标库存 catalog 给装备、工具、消耗品、收藏品；扫描并显示世界物品 | 武器获取、金钱/部分成长；通用 item count 尚无用户目录/操作 | PC Give 是带容量预检和提交后数量读回的游戏库存事务；Scarlett 有 generic item-count setter/getter，但标签/类别、资格位语义和 trailing 参数仍需确认 |
| 经济与库存 | 现金/银行/藏匿现金加减、余额设定、价格归零、背包物品数量与消耗/贵重物管理 | 通过库存交易增加现金 | 现金增量交易已实现；银行/藏匿点需走游戏付款交易；价格表覆盖和库存编辑需要可恢复事务 |
| 收藏与密码 | 收藏品/动物标签/升级目录，世界扫描；读取脚本中的安全屋/门锁代码并按位置匹配 | 暂无 | 密码扫描依赖游戏 script store 结构；收藏写档有不可逆结果，需要单独确认。两者都不宜从字符串直接推断偏移 |
| UI/配置 | 热键、配置档、自动保存、搜索/筛选、快速键、日志与功能状态、设置面板 | 基础 ImGui 菜单、日志、Lua GUI、语言 | UI 框架已有，可按迁入模块扩展；保留功能状态、事务反馈和配置序列化即可。

### 故事升级奖励与“全部解锁”

- PC 元数据函数 `0x180010620` 给出 19 条游戏升级目录，覆盖生命、体力、专注、装备包、金属探测器范围、弹药制作和制作配方。条目来自当前角色的游戏 award registry，菜单说明明确把故事/任务解锁、金钱和房产排除在列表外。`up.unlock` 对选中项逐级补齐较低等级；`up.all` 按最低等级优先处理尚未解锁项，并略过故事任务专属记录。两项都会写入游戏奖励进度，PC 菜单说明标记为永久存档结果。
- 初始化函数 `0x1800068A0` 注册选择/提交入口，状态页 `0x180005630` 显示当前升级、锁定理由和目录是否可读取。主状态循环 `0x18000F010` 周期刷新角色目录及已解锁位；请求 worker `0x18000F3A0` 仅在 award registry 检查通过时接受单项或全部解锁。单项提交前由 `0x18000BA50` 验证当前角色库存、award record、类别与版本门禁，并要求位于 PC 游戏脚本 drain 线程；实际奖励经已签名验证的游戏函数 `qword_1803D0228` 提交，再读回 award status。`0x1800143B0` 管理最多 19 条的顺序队列，遇到 story-only 条目会拒绝，遇到重复或无法确认的奖励会保留失败状态或停用本会话路由。
- Scarlett Native TSV 的 named entries 没有 `STATS` namespace，也没有已确认的 upgrade award、解锁列表或故事奖励回执接口。目标版只有 likely 的通用库存交易 `BEGIN 0x63DA4F4BDF9233AA`、`ADD_OP 0x3478D513180FEE2F`、`COMMIT 0x0F6ED769F4BE5742`，以及 `{Ped, item key, count}` 的 `_SET_INVENTORY_ITEM_COUNT 0xEE189281A02E1E0F`。这些接口尚未映射到 19 项升级 registry、玩家角色归属、逐级前置关系或游戏原生永久奖励事务。少数 `{character, key}` 玩家候选仍为 guess，也没有 upgrade ABI 证据。**迁移状态：未迁入。** 不能用改生命上限、属性 rank 或任意库存 item 计数替代这些游戏奖励。

### 玩家配置中的非活动条目

- PC 初始化函数 `0x18010AD40` 会对 `pl.size`、`pl.xp` 和 `pl.unlockall` 调用配置注册器 `0x1800A91F0` 与类型注册器 `0x1800AFDB0`。反编译显示这些返回值没有保存到运行时索引；同一 PC `.text` 对三个键的搜索都只命中这处初始化代码，也没有对应 `sub_180099000` 菜单回调注册。
- 这些配置字符串本身不能证明 PC DLL 存在可调用的改体型、加 XP 或解锁全部功能。本次不把它们加入可迁移功能统计。后续若其它注册表或二进制版本出现这些键的 handler/use-site，再按其具体路由复核。

### 银行与藏匿资金交易

- PC 菜单把开户、银行余额和 stash 余额/设值分别注册为 `pl.money.bankopen`、`pl.money.bank`、`pl.money.stash`、`pl.money.bank.set`、`pl.money.stash.set`。开户路径 `0x180069730` 先读取故事内角色与 inventory 数据，校验银行定义，再按可用空间建立并提交游戏库存事务。它只在游戏没有 checking place 时创建一次，并读回 checking place 是否存在。
- PC 付款 worker `0x1800718D0` 同时扫描 cash、bank、stash 三处库存余额和上限，按账户状态、库存是否 ready、当前账户是否已开放及剩余容量计算计划金额/位置。它通过支付定义验证后提交游戏付款事务，之后轮询目标账户余额；若角色或 inventory owner 变化则中断，提交后 10 秒仍未匹配预期余额则报告未确认。缺少 bank place 或 stash 时不自动开户，而是返回对应状态。
- 当前 gta6master 的 `player_progress::add_cash` 仅把现金作为目标账户，并通过当前 Ped、inventory owner、交易提交和 cash balance 读回完成分批事务；代码没有 bank/stash 账户选择、checking-place 开户或相应账户余额 getter。不得把现有现金交易成功当作银行/藏匿功能已迁入。
- Scarlett Native TSV 有库存交易 begin/add/commit/abort 等 likely 条目，以及 `_0xB5861D31A27F7772`（`invId,currency,location,amount,out`）likely 候选；它们的名称/参数语义未达到 confirmed，也未证明对应 PC 的 cash、checking、stash 枚举和付款定义。Scarlett 也未确认 PC 检查的 bank place 与 stash 生命周期对应关系。
- **迁移状态：未迁入。** 需要先在 Scarlett IDB 确认交易 Native 的 handler/worker、账户和货币枚举、容量读取及失败回滚，再为每类账户实现提交后读回和角色切换中断处理。开户和存款会修改进度数据，不能只接一个金额 setter。

### 商店免费购物与围栏售价倍率

- PC 菜单项为 `shop.free` 与 `shop.fence`。定价 worker `0x180068530` 先调用 `0x180074350` 解析当前游戏 price-list 头/记录区和本功能使用的价格来源，再将本次候选价格表交给 `0x18006B690` 做结构检查。检查包括记录顺序、option array 与 price array 的指针对齐/范围/最大条数、嵌套记录可读，以及记录内的 cash-price 类型 key。任何字段不可读或数组形状异常都会拒绝定价更新。
- `0x18006B690` 对价格字段建立 `{字段地址, 原值, 最近一次写入值}` 快照并关联当前 price-list owner。价格写入 helper `0x1800771F0` 每次先读当前字段；如果当前值不同于缓存的“最近写入值”，它放弃覆盖，保留游戏的新定价。Free shopping 将 cash price 设为 0；Fence multiplier 将原价乘以固定倍率，以整数缩放并四舍五入，最大限制为 100,000,000。这里不是游戏交易 Native，而是对当前 PC 游戏 price-list 字段做有所有权记录的临时 patch。
- 关闭任一开关时，`0x180075300` 逐条清理该功能标记，再经 `0x1800771F0` 恢复原值；只有当前值仍等于本功能上次写入值时才恢复，否则保留游戏或其他代码的新价格。price-list 地址/头改变、列表卸载或 shutdown 时，`0x180068530`、`0x180076F20` 检测 owner 不匹配后只丢弃快照而不向旧/新列表写值。此逻辑避免把旧价格写入重载后的表。
- Scarlett handler TSV 没有已确认的商店 price-list getter/setter，也没有可验证的 price record/option array layout 或版本签名。单纯查找相似的 shop/native 名称不能证明 Scarlett 价格表地址、cash-price key、围栏倍率语义和更新时机。当前目标进程也未运行，无法从模拟器比较开关前后价格字段。
- **迁移状态：未迁入。** PC 的事务状态机与快照/所有权模型已经恢复，但目标版缺表身份和读写路径证据。后续若目标 IDB 找到候选价格表，必须先证明列表 owner、记录 stride/嵌套数组、购买价与出售/围栏价类别，以及游戏重载后的恢复边界，再考虑迁移可恢复 patch；当前不把未知地址写入或用交易倍率替代全商店价格修改。

### 保镖与 NPC 关系子系统

- PC DLL 的保镖路由检查文案明确要求 13 个 Native/worker、relationship registry、玩家 group 表和 handle builder 均通过，失败时拒绝启用卡片。武器选择另有 inventory/loadout registry、give chain 与库存 getter 的独立检查。
- 生成事务会对每个新实体核对 handle、模型标签和玩家关系组成员身份。tick 监测 Ped 是否离开队伍、倒地或消失，队伍 slot 或关系组改变时重新加入；拒绝加入的 NPC 会被删除。Dismiss 和 unload 只释放本 DLL 自己创建的保镖，并记录未能移除的实例。
- **迁移状态：未迁入。** Scarlett 目标版尚未完成关系 registry、group slot、归属判定、武器 loadout 及删除语义的对应分析。仅调用一个 spawn Native 不能复现 PC 功能，也无法保证只管理本工具生成的 NPC。

### 保护未控制的故事主角 (`pl.partner.god`)

- PC 配置注册器 `0x1800F9960` 将 `pl.partner.god` 作为 Partner 页开关。说明文案明确目标是 Jason/Lucia 中当前未控制的一位，并通过同一 player/entity 双重无敌路径避免受伤；任务场景需要另一主角受伤或倒地时可能等待，因此用户可关闭功能。
- 启用前，`0x1800FE840` 检查 `GET_PLAYER_PED`、player-level invincibility、entity-level invincibility、座位查询及内部 handle builder 的版本签名和锁对象关系，任一不符就将 Partner protection route 标为 refused。`0x1800FCF60` 通过签名核验的 handle builder 解析候选实体，并再次取得当前玩家 Ped，拒绝把玩家自己当作伙伴。周期 worker `0x1800FCA00` 只在 route proven 且候选角色记录有效时，对同一伙伴 Ped 分别调用 `SET_PLAYER_INVINCIBLE(true)` 与 `SET_ENTITY_INVINCIBLE(true)`；记录伙伴身份和最后成功操作状态。关闭、角色切换或目标记录变化时，清理路径验证原伙伴记录仍匹配后再发送双 Native false。另有 partner health-state cap 路由，在状态已被游戏改写时有限恢复，不能把它与无敌 Native 调用混为一项。
- Scarlett 有已确认的双无敌 setter，但目前未恢复与 PC handle builder 等价的“另一位故事主角”身份/记录查询，也未证明目标版玩家索引 1 是另一名故事角色。简单地对当前玩家再次调用无敌 Native 会保护错误实体；遍历任意 Ped 池也无法确认 Jason/Lucia 身份和任务归属。**迁移状态：未迁入。** 仍需目标版两名故事角色的稳定身份路由、实体池/角色切换关系、非当前主角状态读回及条件恢复证据。

### 人物与动物生成

- 为了核对 `spawn.ped` 而在本机 IDA 9.4 对 PC DLL 原文件重新建立了临时 IDB。输入 SHA-256 为 `db6a720e7af16e69b5e9cf4390b256c16336e14f1dc53d221784aaf9d572402e`，与本文记录的 PC DLL 一致。配置字符串表确认 `spawn.ped.type/pick/go`、`spawn.ani.type/pick/go` 和 `spawn.obj.type/pick/go` 分别是人物、动物、物件的选择与提交入口；模型枚举由 `sub_180131240` 每个游戏脚本周期检查模型池、流送状态并建立候选列表。
- PC DLL 对人物/动物创建有单独运行时路由标志。`sub_180131240` 调用 `sub_180131F90` 执行代码与 Native 路由检查，并在 `byte_180BE06FA` 未通过时将 People/animal 提交功能标成当前游戏版本不可用。该字段是运行时检查结果，离线 IDB 不能证明模拟器当前取值；因此配置键存在不能当作此 PC 构建中人物生成已经可用的证据。
- Scarlett `CREATE_PED` handler `0x144BC8DC0` 已反编译确认它把模型 key、Vector3、heading 及额外标志解析后交给 worker `0x142145CF0`，返回 16-byte Entity；公开 Native 表对应 hash `0xC3A8018F37C83A00`，confidence 为 `likely`。这只证明调用 ABI/目标 worker 存在，没有证明模型可生成、人物池登记、任务/关系初始化、删除归属或与 PC 路由行为一致。
- 当前 Scarlett handler 解析 `CREATE_PED` 的 model key、Vector3、heading 和额外值并将 Entity 返回给调用方；`IS_MODEL_A_PED`、`REQUEST_MODEL`、`HAS_MODEL_LOADED`、`IS_ENTITY_A_PED`、`DELETE_ENTITY` 均有对应目标 handler，另有单模型 release handler。Scarlett 模型标识为 64 位，不对普通模型名套用 32 位 JOAAT。从修改器调用 `CREATE_PED` 会在查询当前脚本程序时出错，菜单未提供 Ped 生成；证据见 Native 分析文档的 December 16 小节。
- 模型 key 输入格式错误时 UI 状态栏明确提示 64 位十六进制格式，且不会退回名称哈希。当前本机未发现用户提到的 SDK dump 路径，也没有目标 Ped catalog 可安装，因此模型目录仍为缺失项。
- **迁移状态：基础 Ped 创建已接入，PC People/animal 子系统未完整迁入。** PC 的 People/animal 路由受运行时验证结果控制，Scarlett 目标也没有等价模型目录、动物分类、队伍关系、保镖任务和武器 loadout。手动输入的 64 位模型 key 是否存在于本 build、流送状态、创建后的实体类型/任务初始化及清理效果仍需模拟器验证。未创建完成的模型请求会在超时或卸载时释放；已创建实体只按本工具记录清理。

### 物件生成

- PC DLL 的配置表确认 `spawn.obj.type/pick/go` 是独立的类型选择、模型选择和提交入口。现存静态证据还确认模型候选由 `sub_180131240` 周期性从游戏模型池及流送状态构造，但尚未恢复物件提交路径如何验证模型、取得位置、建立实体句柄、登记归属和回收。
- Scarlett Native 表中 `0x5E25DF8A99A4AFA9` 的类别标为 `OBJECT`，confidence 是 `guess`，名称仍为 `_0x...`，表中 return type 为 void。handler `0x144C12B10` 将 13 个参数复制到请求块后调用 `0x144C20EE0`；worker 继续构造内部请求、调用 `0x141276FA0` 并将结果作为异步 registry slot（`qword_14AAE3868+96`）索引登记。完成路径 `0x141DFADA0` 根据 slot/hash 找到 40-byte 条目，再由 callback `0x14192D780` 清掉相应 slot 字段；这说明了异步请求状态回收，但没有提供对象 GUID/池注册结果。当前静态调用链没有可确认的 Entity/Object 返回值或从该请求 slot 到 entity pool 的配对路径。
- **迁移状态：未迁入。** 当前 Native 名称与语义未确认，不能因为分类文本包含 `OBJECT` 就接入用户可调用 Native。需要先在目标 IDB 确认候选 worker 的被调函数语义、实体登记/返回路径及配对删除路径，再与 PC 提交函数逐项对照。即便创建 Native ABI 得到确认，功能仍需只跟踪本工具创建对象，并在清理时验证对象身份。

### Pickup 放置与本工具生成物清理

- PC DLL 的菜单字符串明确区分 Give 与 Drop。`spawn.item.drop` 把有游戏 pickup 定义的条目放在玩家前方约 3 米，`spawn.wpn.drop` 使用游戏自己的武器 pickup；没有 pickup 定义的条目会拒绝放置，并提示改用 Give。`spawn.drop.clear` 只清除当前会话由工具放置且仍在世界中的 pickup，已经被拾取的项目保留。
- PC DLL 的日志/错误字符串明确有独立创建与删除 handler 交叉验证，创建路由未通过时关闭放置功能；此外会检查 pickup list 结构、当前附近自建数量上限、游戏暂停/加载状态、玩家位置/朝向、前方地面命中、目标 pickup 是否仍存在及本次实体是否属于分组随机项。卸载时如果脚本线程没有运行，剩余自建 pickup 留在世界，并记录数量；不能宣称卸载会强制删除。
- Scarlett Native 表没有确认的 CREATE_PICKUP / REMOVE_PICKUP 路由。唯一物件创建候选 `0x5E25DF8A99A4AFA9` 仍是 guess、void 返回；其异步 registry slot 由完成 callback 清理，没有证明返回 pickup/object handle 或登记至可遍历池。`DOES_OBJECT_OF_TYPE_EXIST_AT_COORDS` 只提供位置/半径/模型的存在查询，不能代替创建或归属追踪。
- **迁移状态：未迁入。** PC 字符串给出功能和失败条件证据，不足以证明目标游戏 pickup 表布局、创建返回值或 Remove 对本工具实体的归属语义。需要先确认目标版创建/移除 handler、句柄生命周期、实体列表配对和被拾取后的失效状态，再迁移异步事务。不能用对象存在查询模拟生成确认，也不能在没有所有权判定时批量移除世界 pickup。

PC IDA 当前字符串扫描得到 **407 个唯一前缀字符串**：`spawn` 42、`up` 4、`aim` 21、`wep` 16、`wfx` 14、`esp` 83、`wesp` 86、`veh` 39、`cam` 14、`cop` 14、`pl` 33、`stat` 22、`wld` 17、`shop` 2。早期的 388 统计遗漏了 `wld` 和 `shop` 两个命名空间。407 中有四条是格式模板（例如 `esp.col.gang.%s`、`veh.mod.%d.%zu`），且动态菜单还会生成按列表项编号的键，因此这不是独立可执行功能数。`esp` 与 `wesp` 还包含大量颜色、距离与绘制样式参数。配置字符串只用来补全清单；功能是否实际运行仍看调用路由、数据写入和状态读回。

## 移植排期与边界

**已迁入，仍待实机验证**：车辆轮胎维修和读回、自动维修、Tracker 移除、撤销传送、无敌重应用。

**仍有目标版证据缺口的车辆扩展**：车辆 Mod 基础浏览/编辑、刹车调校/恢复。

**需要先补齐 IDA 语义/数据布局再移植**：自动驾驶参数、HeatFx、NPC 关系/伙伴、汽车重建、完整车辆 Mod、拾取物生成、银行/藏匿交易、人物成长奖励、世界对象扫描。

**生成物件暂缓**：PC 的菜单入口已确认，Scarlett 中唯一候选 Native 仍是 `guess`，其 13 参数 handler 与异步 worker 尚未证明会创建可追踪的 Object。对象生成、拾取物生成和 NPC 生成分别保留独立证据链，不共用未经确认的实体类型或删除流程。

**建议作为独立子系统实现**：Aimbot/Silent、人物和世界 ESP、Freecam/后处理、武器对象修改、保镖/任意 Ped 生成。它们依赖 render thread、detour、对象池遍历或复杂 unload 恢复，规模远超单个功能按钮。

**不应从本 DLL 的文案直接迁入**：加密游戏脚本里的 cheat 页面调用。DLL 日志明确表示作弊码在加密脚本中，没有可用的引擎触发路由。对故事/任务物品的库存改写也不能当作普通可逆开关。

## 已实现功能

| 功能 | 实现 | 证据依据 |
| --- | --- | --- |
| 六部位护甲请求 | 玩家页逐项查询目标版部位数值，对非正值跳过，并向 0–5 号部位提交该数值。目标 Native handler 静态确认 GUID、float、int 和 float 返回的 ABI，目标 resolver 只检查索引上界，因此代码保持固定非负索引。目标 setter 读取记录首个 float 并按条件提交更新，但其字段名和比较的游戏语义尚未确认。界面和日志只报告已提交请求数量，不声称恢复已读回 | Scarlett handler RVA `0x04BCD1B0` / `0x04BD79E0`，实现 `0x144BE9730` / `0x144BE2480`，每部位记录 resolver `0x142B84B60`；具体解包和记录证据见 Native 分析文档 |
| 车辆维修 | `game_features::repair_current_vehicle` 调用目标 `SET_VEHICLE_FIXED`，按 Lab 回调解除不可驾驶状态，检查 0–7 号轮胎，逐个修复爆胎并再次查询。自动维修提交后也读回轮胎与 type-18 状态。维修不调用语义未确认的 `{Vehicle,float}` 标量 Native；单独的燃油按钮只复现 Lab `0.0/1.0` 请求，没有燃油读回或效果确认 | PC `0x18015F0F0`、`0x180161890`、常量 `0x1801E1C68`；Lab `src/Lab.cpp` 的维修与燃油回调；Scarlett handler `0x144A94CE0`、worker `0x144A9BD80`、component update `0x141363800` |
| 清洁当前载具 | 载具页调用 `SET_VEHICLE_DIRT_LEVEL(vehicle, 0.0f)`。Scarlett IDA 观察到该 Native handler 接收 16-byte Vehicle Entity 和 float。当前目标 Native 清单没有对应 dirty-level getter，界面只报告请求已发送，不把清洁结果显示为读回确认 | PC 配置键 `veh.clean` 在 `0x180225658`，注册于 `0x18015CD00` 并由车辆菜单/worker 路径消费；目标 handler ABI 记录于 `analysis/native-analysis-scarlett-1.0.2.1.md` |
| 自动维修 | 载具页开关。每 3 秒检查已确认的六个轮胎状态，发现爆胎立即修复；无爆胎时每 10 秒做一次周期维修。离开或切换车辆后重置计时 | PC DLL 的 `veh.autorepair` 配置项 `0x180225610`、状态读取 `0x180167E80` 和提交函数 `0x1801698C0` |
| 移除追踪器 | 载具页操作。使用当前游戏版本的 mod component 枚举追踪器类别，只处理四个已确认 tracker id，尊重 removable 标志。提交移除后按车辆 GUID 和内部实体 ID 持续读回，2 秒重试一次，最多 3 次；车辆变化、读取失败和不可移除均显示不同结果 | `0x18016E410`、`0x1801616C0`；tracker 类别由 IDA `int_convert` 验证为 `0x8C570222` |
| 撤销传送 | 在 waypoint/保存地点等本程序传送成功后保存原坐标和朝向；菜单提供“撤销上次传送”，复用碰撞加载及坐标验证。只在同一角色和同一 Ped/车辆实体仍存在时执行 | PC DLL `0x18014B200`；本项目既有 `trainer_features::begin_teleport` 状态机 |
| 无敌保持 | 无敌开启期间每秒重应用到当前玩家 Ped。角色切换时关闭旧 Ped 的无敌并应用到新 Ped；卸载时恢复当前及旧 Ped 状态 | PC DLL `0x180105640`；现有 SET_ENTITY_INVINCIBLE Native |
| 时间倍率 | 设置后读取游戏倍率全局确认结果；后续设置和关闭前先验证当前值仍等于本功能最后应用值。游戏另行修改时释放快照，不覆盖游戏值；恢复后再次读回确认 | PC WorldFx worker `0x1801A6E90` 保存倍率并检测外部更改；Native 审计确认 `SET_TIME_SCALE` handler 写入 RVA `0x06DD88F4` |
| 天气设置与重置 | 设置时把目标 weather key 同时作为前后状态，blend 设为 0 并置入目标 bool。「Reset weather」清除覆盖，把天气交还游戏；卸载时，若天气由修改器设置则同样重置。handler 静态确认参数为两个 32-bit key、float、bool，worker 将两 key 映射后写入状态 globals | Scarlett handler `0x143E92010` → `0x142370DB0`；`world_features::set_weather` 与 `clear_weather_override` |
| 时钟速度倍率 | 世界页独立倍率控件。保存当前毫秒/游戏分钟值，按倍率反向换算并调用确认的 getter/setter Native；精确读回，关闭或卸载时按最后写入值条件恢复 | PC `wld.clockspeed` 配置与 `0x1801A6E90`；Scarlett `SET_MILLISECONDS_PER_GAME_MINUTE` / `GET_MILLISECONDS_PER_GAME_MINUTE` |
| 载具无敌重应用 | 首次处理后每秒读取 `GET_ENTITY_CAN_BE_DAMAGED`，只有游戏恢复可受损时才重应用 `SET_ENTITY_INVINCIBLE`；切车或关闭时恢复原记录，避免每帧重复提交 | PC `0x180161FA0` 先读取原无敌状态，仅在当前车辆尚未无敌时提交 `SET_ENTITY_INVINCIBLE`，之后回读并在换车/卸载时处理原状态 |
| 永不通缉 | Gameplay 页开关。启用时保存最高通缉等级、清除当前星级并设上限为 0，读回二者；关闭或卸载时仅在上限仍为 0 时恢复保存的上限 | PC 配置 `cop.neverwanted` 和 `0x180152050`；`SET_MAX_WANTED_LEVEL` 为 confirmed，`GET_MAX_WANTED_LEVEL` / `GET_PLAYER_WANTED_LEVEL` 在 Scarlett 表为 likely |
| 无限体力 | 玩家页开关。启用时每 500 ms 对当前玩家 Ped 调用 `SET_PED_STAMINA_FULL_FRACTION(ped, 1.0f)`，角色切换后立即重新应用；关闭后停止周期补充 | PC `pl.stamina` 在 `0x18010A300` 更新开关状态；`0x180106F50` 每 500 ms 在启用时走 Native 路由，数据 `qword_1803B9D98` 的 hash 为 `0x76405DE098A97F2F`。Scarlett Native 表确认该 hash 接收 `Entity ped, float fraction`。Native handler/worker 目标已知，实际效果待模拟器验证 |

## 已分析但菜单未提供的操作

| 操作 | 证据 |
| --- | --- |
| 让 Ped 坐进载具 | Native `0xEE3A097B6582F6EB`，handler 表确认名为 `SET_PED_INTO_VEHICLE`，签名 `Entity ped, Entity veh, int seat`，驾驶位为 `-1`；PC `0x18012E550`（`spawn.veh.inside`）与 `veh.warp`（菜单注册 `0x180168990`：最近、空驾驶位、75 米、每秒限频）均使用该调用。`GET_PED_IN_VEHICLE_SEAT` `0x011502588BA7C4E6` handler `0x144A83EA0` 解析两参数并返回 16-byte Entity |
| 解锁载具 | PC `0x1801317E0` 提供调用流程；Scarlett `0x144A92FE0` → `0x140FC4FD0` → `0x140FC5030` 通过车辆 handle 的专用动态池访问器解析 lock record，并写入该 record `+0xF4C`。`0x144A93EA0` / `0x144A93F00` 分别修改 component type 18 `+0x10` 的 `0x2000/0x1000` 位（热启动） |
| 保持时刻 | PC `wld.time` 文案和 `0x1801A0B50`；Scarlett `SET_CLOCK_TIME`、`GET_CLOCK_HOURS`、`GET_CLOCK_MINUTES` |
| 车速读数 | PC `0x18003D8E0` 对当前载具 Native、`GET_ENTITY_SPEED` 及其 worker 做版本签名校验；Native hash `0x5ACC207E04945AEF`，配置键 `veh.speedo`/`veh.speedo.unit` |
| 车辆推进 | PC `0x18015E6F0` 每 300 ms 最多提交一次，沿前向增加 12 m/s 并限制为 90 m/s，再调用 `SET_ENTITY_VELOCITY`。Scarlett handler `0x143C09E60`/worker `0x145DAB210` 返回对象 `+0x50` 的 16-byte 向量，前向 Native 名称仍为 guess |
| 读取运行时车型目录 | Scarlett IDB 目录 global `0x0A922F30`、存储区 `0x0AB83EC0`，目录头 `+0x14/+0x18`，entry `+0x19/+0x20`；名称 Native `0x18E48FD30685E9FA` 与文本查询 RVA `0x010FBF80` |
| 水下呼吸 | PC `pl.breath` 路径 `0x180144F60/0x180147CC0` 调用 `0x16CA1E254AE061BD(false, 100.0f)`；Scarlett handler `0x144504530` 的 BOOL/float ABI，worker `0x144514AE0` 写入 type-26 `+0x5F14` 空气计时 |

2026-12-04 本次续跑在 `build/current-goal-verify` 重新配置并完成 Windows x64 Release 全量构建，CLI/GUI attach-detach 两项 CTest 均通过。该隔离构建 DLL SHA-256 为 `C641A133CDA4465E956F098F8B79AEE57D68D006F437937C83D8E94B987767D2`。标准输出目录中的 `gta6master.exe` 正被 PID 34092 占用，因此没有覆盖正在使用的 loader；隔离构建已验证当前源代码，标准目录 DLL 未由本次复制替换。当前会话未暴露 IDA MCP 工具，故本轮只基于已有 IDA 证据继续核查，没有新增反编译结论，也没有模拟器运行时目标可用于 Native 效果验证。

## 仍需移植的模块

1. **车辆 Mod 目录和改装界面**。`0x18016A760` 构建受当前车型支持的选项，`0x180162650` 对比旧部件、检查移除条件并提交添加/移除。目录与交互状态机还未移植。
2. **运行时人物/动物/物件生成和 pickup 放置**。从修改器创建 Ped 需要真实脚本帧；PC 的人员目录、动物模式、关系/任务管理未迁入；物件 Native 语义未确认，pickup 创建/移除 ABI 与对象归属仍缺证据。
3. **车辆重建、自动驾驶、速度表与引擎/刹车调校**。type-18 发动机健康读数已接入。自动驾驶主入口为 `0x18003C110`，目标 `0x9A628...` 的 task flags/float 语义仍不完整。车辆重建会复制 paint/mod 并延迟删除旧车，需补完整事务。
4. **玩家与 NPC**。基础无敌和双主角互相传送已有实现。PC `pl.partner.god` 的角色选择、profile record 与条件恢复现已完成静态复核，但 Scarlett 的稳定故事角色身份路由仍无证据，故保护伙伴暂不迁入。Protection/落地保护、非致命、和平关系、保镖依赖关系表、NPC 分类/任务和角色记录需分模块迁移。
5. **武器和瞄准**。现有武器获取、无限弹药和无限弹匣覆盖一部分；WeaponFx 要解析武器对象池并按对象身份更新。Aim 还包含 render-thread pull、camera Native、Silent shot detour、Magic muzzle 检查和命中验证，不能仅凭 hash 搬入。
6. **ESP、HeatFx、WorldFx 与 CameraFx**。ESP 依赖世界/脚本列表和渲染线程；HeatFx 校验七段代码并更新识别记录；CameraFx 涉及 FOV/stop-shake/HUD/freecam 路由；WorldFx 有冻结、时钟、天气、通缉/报警、人口、重力和地图显示等多条校验路径。时钟速度、暂停时钟等 WorldFx 子功能已按小节接入，其余功能仍需分路由分析。
7. **库存、经济、升级和收藏**。现金已有部分实现。银行/藏匿资金必须走付款事务；升级/收藏品会写入存档，须逐项恢复物品与保存语义后迁移。

上述模块不是由静态文案确认的“已经迁入”。每项都要先对入口、调用链、恢复路径和游戏版本检查，再接入 gta6master；涉及渲染 hook、射击 detour 或大规模 object pool 遍历的功能要独立分阶段实现。

## 当前移植门槛与下一步

| 阶段 | 功能 | 当前证据与状态 | 后续动作 |
| --- | --- | --- | --- |
| 1 | 车辆 Mod 目录和编辑 | PC 的 kit/option/filter/fit/remove/异步回读已从 `0x180169E30`、`0x18016A760`、`0x180162650` 跟踪；Scarlett 有 token registry、车型 availability 和 add/remove handler，但尚无可证明等价的用户标签、性能阶段、kit 映射 | 继续从目标 registry 关联记录解析选项元数据；只在恢复稳定标签与分组并覆盖逐车 readback 后接入编辑器，不显示裸 token 目录 |
| 2 | 自动驾驶 | PC 入参与完整启停清理路径已恢复；Scarlett 同名 task Native 会转换 flags，且清理 Native 没有目标 task identity 参数 | 在标志位条件和任务归属都未证明前保持不迁入，转为目标 IDB 静态确认或运行时实验，不复制 PC 的常量调用 |
| 3 | 引擎/刹车调校与车辆重建 | PC handling 记录、实例归属、共享检测与条件恢复已分析；Scarlett 对应实例布局未确认。重建依赖 paint/mod 克隆和延迟删除事务 | 先追目标版 handling/paint 记录身份和恢复路径，完成跨车辆共享检查后再写入；否则继续只记录为不迁入 |
| 4 | NPC/伙伴、HeatFx、WeaponFx、Aim、ESP、CameraFx | PC Aim 的 512 候选筛选、相机 reader/writer 自检、Mouse/Memory 输入和 Silent/Magic 射击确认已复核；PC 伙伴无敌及通用镜头抖动路径也已复核。Scarlett 缺稳定故事角色身份、相机 read/write、LOS/骨骼和射击事件归属。其它子系统依赖目标池、渲染/射击路由或内部记录 | 伙伴保护/传送先等目标故事角色身份；Aim 先恢复目标点、相机和 LOS，Silent/Magic 还须有逐发射击归属与 hook 清理证据；ESP 先恢复投影和池身份；CameraFx 的 FOV/HUD/freecam/后处理路由仍待确认 |
| 5 | 人物 ESP、游戏高亮与世界 ESP | PC 人物 ESP 绘制器 `0x18004BDF0`、world-to-screen 投影 `0x180055A20`、WESP 22 类配置刷新及标记渲染路由 `0x18019FE50/0x1801908E0/0x1801929A0` 已复核。Scarlett 当前只有已确认的 Entity 坐标 Native 和已分析的车辆池；没有已确认的 view-projection/readback，也无 Ped、pickup、world-marker 池迭代器 | 先从 Scarlett PE 找到稳定的相机矩阵/投影来源和带 generation 检查的 Ped/对象池，再按目标分类和对象身份实现只读标记；不把 PC 记录布局或猜测 camera Native 直接搬入 |
| 6 | 运行时验收 | 当前代码已有多项静态双侧 ABI/布局证据；本轮没有 Victory/GTA6 目标可运行 | 目标进程可用时按功能执行开关、角色/车辆切换、游戏覆盖写入、关闭和卸载恢复用例，并记录日志结果 |

2026-12-04 本轮再次从 `build/current-goal-verify` 完成 Windows x64 Release 全量构建，GUI loader、CLI loader 与 DLL 均成功，CTest 的 `load_menu_and_unload` 和 `gui_loader_attach_and_detach` 2/2 通过。默认 `build` 目录的 DLL/CLI/test-host 目标也成功构建并通过相同测试；全量默认构建的 GUI 链接因 `build/bin/Release/gta6master.exe` 被 PID 34092 占用而未完成。隔离 DLL SHA-256 为 `C0E1D1C42C2CC69645A3EE584F3D2DC32FE244FB90AA0B4A7E70A2AC05391C89`，默认目录 DLL SHA-256 为 `71E864A8C6238DBDE4AB3E44BC20FE3333D2F8CD1D9FA2958FBB04829DCDC7C8`，哈希不同，因此不把两个输出视为字节相同的发行物。CMake 安装清单已加入 PC 修改器迁移分析和 Scarlett Native 分析文档，隔离安装检查确认两个文件都进入 `analysis/`。此前未使用 IDA MCP；本轮改用本机 IDA 9.4 headless，在 Scarlett 数据库副本上继续静态分析。没有 Victory/GTA6 目标进程，迁入功能的游戏内行为仍未由本轮验证。

2026-12-04 继续用 IDA 9.4 headless 对 PC DLL 原文件建立临时分析数据库，文件 SHA-256 与本文记录匹配。沿 `spawn.ped/ani` 配置、`sub_180131240` 与 `sub_180131F90` 确认 People/animal 提交入口受运行时 route check 控制；Scarlett `CREATE_PED` handler `0x144BC8DC0` 解析参数后调用 `0x142145CF0` 并返回 Native Entity 结果。继续反编译 Scarlett health component type-68 updater `0x141971180` 及状态更新上下文 `0x142DB10B0`，仍未找到能将 PC Heal `+0xA8` 状态范围映射到目标版本的证据；目标上下文的同偏移字段按 float 使用，不能按偏移相同推断等价。两项发现补入相应小节。本轮没有 C++ 修改；当前隔离 Release DLL SHA-256 仍为 `C0E1D1C42C2CC69645A3EE584F3D2DC32FE244FB90AA0B4A7E70A2AC05391C89`，CTest 2/2 通过，安装检查包含更新后的迁移分析。未运行模拟器目标。

2026-12-04 根据 Scarlett type-18 调用点对照，修正 `vehicle_spawn::engine_condition` 数组 float 顺序，读取 `+0` 为 current、`+4` 为 maximum。目标 IDA 的 `0x14012A890/0x14012A940` 给出 `+196/+200` 列表、20-byte stride 和差值聚合，`0x144E68650` 的 `max(0, second-first)` 支持 Scarlett 记录顺序为 current/max；`0x144E68600` 比值 helper 单独不能判定字段语义。后来复查发现 PC DLL 的同类 type-18 记录顺序相反，PC `0x180167E80` 将 `+0` 累计值送到最大值输出、`+4` 累计值送到当前值输出。gta6master 必须按 Scarlett 自身布局读取，不能套用 PC 偏移语义。Windows x64 Release 全量构建成功，CTest 2/2 通过，安装检查确认更新后的双侧分析文档入包；最终隔离 DLL SHA-256 为 `5D1BA155AB6315889BF5E68A2927243E0ADBAECE471495A37FB63310442F7A7E`。该 DLL 已同步到标准路径 `build/bin/Release/gta6master.dll`，原功能修正版备份为 `build/bin/Release/gta6master.before-type18-engine-fix.dll`，同步前注释版备份为 `build/bin/Release/gta6master.before-type18-engine-comment.dll`；最终 DLL、隔离构建 DLL 与两个备份的 SHA-256 均已检查。没有运行中的 Victory/GTA6 目标，发动机损伤读回、自动维修提前触发仍需运行时验证。

获取武器的数量：PC `spawn.wpn.ammo` 预览按配置数量显示发放量，投掷类最多 99，其它武器最多 999；Scarlett 请求解析器 `0x14192DA80` 按数量模式将计算结果写入库存请求 `+0x74`，`0x142EE4C60` 的库存分支消费该字段。gta6master 固定提交 999 发，爆炸物为 99 发。没有弹药数量 getter，因此对已拥有的武器只报告请求已接受、数量未读回。

2026-12-04 继续检查物件生成：PC 配置表确认 `spawn.obj.type/pick/go`，Scarlett Native 表中唯一候选 `0x5E25DF8A99A4AFA9` 仍为 `OBJECT / guess`。已反编译候选 handler `0x144C12B10` 和 worker `0x144C20EE0` 的既有导出结果，handler 接收 13 个参数并进入异步请求路径；worker 伪代码没有确认的 Object/Entity 返回与实体池登记证据。正式分析记录了未迁入理由及继续检查回调/删除配对的要求，没有把该猜测 Native 暴露给 Lua 或 GUI。当前会话未提供 IDA MCP 工具，尝试从 `idat.exe` 对分析副本执行新脚本时，IDA 报 `Failed to initialize IDA as library (error code 1)`，因此本条只使用已保存的 IDA 反编译结果，不声称获得新的 worker 语义结论。隔离 Windows x64 Release 全量构建成功，CTest 2/2 通过，安装检查确认迁移文档已入包；DLL SHA-256 为 `7A2EC51F79D2289EE1011EF62728D9D929F65635006873D6538BB674CE82E408`，与当前标准 Release DLL 一致。没有运行中的 Victory/GTA6 目标。

2026-12-04 为补齐可迁移基础功能的 Native 证据，直接解析 SHA-256 与目标一致的 Scarlett PE，并以 Capstone 反汇编六部位护甲相关 handler、实现与记录 resolver。确认 `0x9B2B5774602469A3` 的 ABI 为 `{Entity, int32 part} -> float`，`0xC3357AF4A6E5DEC9` 为 `{Entity, float amount, int32 part} -> void`；记录 resolver 接受 part 0–5，查询读每条 24-byte 记录的 `+4`，setter 读取 `+0` 并按条件提交。字段语义与更新效果未由静态指令完全确定。gta6master 以固定非负索引提交，并不宣称 Native 无返回值的 setter 已完成。补充结论写入 Scarlett Native 分析和功能迁移矩阵。该操作没有改动 C++ 源码，因此沿用本轮已通过的 Release 构建和 CTest 2/2 结果；新文档内容仍需重新执行安装检查。没有模拟器目标用于验证实际护甲变化。

2026-12-04 延伸审计当前实现所用的 weather、time-scale、vehicle-scalar、tyre-state 和 underwater-duration Native wrappers。根据 SHA 匹配的 Scarlett handler 指令，分别补录天气四参数 state setter、时间倍率单 float setter、车辆标量 `{Vehicle,float}` ABI 及 `[0,1]` 范围、轮胎查询 `{Vehicle,int,bool}->bool`、水下时长 `{Entity,float}` ABI。天气 worker 将两个 weather key 转为内部值并写入 state globals，车辆标量 worker 使用 component type 18 的记录列表。相关 Native 的 public name confidence 和实际游戏行为没有因此升级。

2026-12-04 使用目标可执行文件的 PE exception directory 自动确定函数范围，重新反汇编车辆完整修复、轮胎查询/修复、标量车辆更新和 type-18 聚合调用点。目标轮胎修复 Native 解码 `{Vehicle,int32}` 后经索引表定位轮子状态并进入组件更新函数；完整修复 Native 还会更新车辆组件的 `+0x268` 字段并走后续组件 worker。标量 Native `0x27AF...` 将 type-18 每个 20-byte 记录的第二 float 更新为第一 float 按请求比例缩放后的值，表名仍未确认，因此不把它宣称为已验证燃油 setter。type-18 汇总的 `(second-first)` 差值及 `sum(second)/sum(first)` 证明字段参与组件比例运算，但不单独证明字段语义；文档将当前解释标为工作模型，等待运行时样本。自动维修现在在请求后再次读取六个轮胎状态和发动机汇总，并把前后读数写入日志。Release 构建成功，CTest 2/2 通过，DLL SHA-256 为 `3C57D85A754C29E5B6AACBB7964AFB2C5B36B718E13218385CB028DAE2B1C9AF`。未检测到 Victory/GTA6 运行目标，维修效果和燃油读数待模拟器验证。

2026-12-04 新增基础 Ped 创建入口。目标 Scarlett handler 指令确认 `IS_MODEL_A_PED`、`REQUEST_MODEL`、`HAS_MODEL_LOADED`、`CREATE_PED`、`DELETE_ENTITY` 与单模型 release 的参数读取形状。车型模型数据确认为 64 位 key，故 UI 接受十六进制 key 而不以 32 位 JOAAT 伪造目标模型 key。工具检查 Ped 模型类型，在 20 秒内异步等待流送完成后于同一玩家前方 2.5 米提交一次 CREATE_PED；提交后只有返回 GUID 通过实体存在查询才记入最多八项的本工具列表。手动清理和卸载只尝试删除这些已跟踪 GUID，且清理后读取存在状态。此项只迁入基础 Ped 创建/生命周期子集，不包含 PC 的人物/动物目录、目标队伍关系、保镖任务及武器 loadout。当前没有游戏进程，模型 key 选择、模型流送、创建成功、实体任务状态和删除读回均待模拟器运行确认。Windows x64 Release 全量构建和 CTest 2/2 通过，隔离安装检查包含 README 与双侧分析更新；DLL SHA-256 为 `F3DD32E0036FBFCA737D59C89F73366C71AACD34015D11A0EA7DFE3E56B6C384`，已同步至 `build/bin/Release/gta6master.dll`，覆盖前备份为 `build/bin/Release/gta6master.before-ped-spawn.dll`，复制前后哈希已核对。无 Victory/GTA6 运行目标。

2026-12-04 继续从 PC DLL 汇编导出核对车辆重建的状态入口 `0x18012D370`、主 worker `0x1801302C0`、旧车数据采集 `0x18012D440`、切换/删除观察 `0x18012DCD0` 与总结/失败分支 `0x18012CD70`。补录车辆类型、驾驶位、乘客、保存车辆、任务状态、直立、位置/座位可读性和道路净空等前置门禁，并确认 paint/mod 复制在旧车 deferred delete 前；复制失败会保留旧车，删除超时保留替代车并报告。对照现有 Scarlett 请求结构，最多九个 recipe token 有证据，但没有与 PC paint fields、tracker/wear 排除策略及旧车 deferred-delete 所有权闭环对应的字段/事务。因此仅补齐证据和计划，没有暴露“重建”按钮或改写旧车。安装检查确认 PC 对照文档已入包；本轮没有 C++ 变更，沿用已通过的当前 Release/CTest 2/2 结果。没有运行时模拟器目标。

2026-12-04 扩展 Ped 创建结果验证，按目标 handler `0x143C0D880` 使用 `IS_ENTITY_A_PED(0xD225B15A307E896E)` 检查 `CREATE_PED` 返回对象。只有实体存在且类型查询为 Ped 才加入跟踪表；存在但非 Ped 时只删除本次返回 GUID 并做存在读回。全量 Release 构建成功，CTest 2/2 通过，安装检查确认 README 和双侧分析文档已打包。DLL SHA-256 为 `FE3B7CDE2C9F2E9FEF19941354672B4F1C7D7CBE43AD50F896EFAE69B623F28E`，已同步至标准路径，覆盖前 DLL 备份为 `build/bin/Release/gta6master.before-ped-type-readback.dll`，哈希已核对。创建返回类型、删除读回和游戏模型仍待模拟器确认。

2026-12-04 复查 PC pickup Drop 子系统的静态证据并写入单独分析段落。PC strings 确认独立创建/删除路由交叉检查、pickup list 验证、附近自建数量限制、地面/方向检查及“只清本工具生成且仍存在的 pickup”语义；Scarlett handler 表没有 CREATE_PICKUP 或 REMOVE_PICKUP 项，现有 `OBJECT` guess 也未证明返回句柄，因此未迁入。

2026-12-04 再从 PC IDA 汇编核对 pickup 初始化和运行时 gate：`sub_180040D50` 注册 item/weapon/equipment Drop 与清理行，`sub_180045F80` 对创建/移除调用点和预期代码签名作交叉验证，失败时禁用放置功能。目标 Scarlett Native 表没有 pickup create/remove 的 confirmed/likely route；只有 `DOES_OBJECT_OF_TYPE_EXIST_AT_COORDS` 存在查询，不能替代创建及归属句柄。Ped 创建方面，目标 `IS_ENTITY_A_PED` handler RVA `0x03C0D880` 反汇编结果被接入为返回 GUID 的类型读回；非 Ped 返回对象会对该 GUID 请求删除并读回。当前隔离构建 SHA-256 为 `FE3B7CDE2C9F2E9FEF19941354672B4F1C7D7CBE43AD50F896EFAE69B623F28E`，CTest 2/2 通过且分析文档安装验证通过。该版本已同步到标准 Release DLL，覆盖前 DLL 备份为 `build/bin/Release/gta6master.before-ped-type-readback.dll`，哈希核对完成。无模拟器运行目标。

2026-12-04 为弹药数量事务增加结果日志，记录 weapon key、请求数量、提交前是否已持有以及最终状态。全量 Release 构建和 CTest 2/2 通过；隔离 DLL SHA-256 为 `7A2EC51F79D2289EE1011EF62728D9D929F65635006873D6538BB674CE82E408`，已同步到标准 Release DLL，覆盖前版本备份为 `build/bin/Release/gta6master.before-weapon-ammo-result-log.dll`，SHA-256 已分别核对。该日志提升了运行时结果的可追溯性，但不替代当前缺失的实际弹药数量读回。未运行模拟器目标。

## 尚未确认

- PC DLL 反编译出的代码路径不证明 GTA6 当前构建/模拟器环境中的实际效果。
- 自动驾驶 Native 的任务 flags 和浮点参数语义仍未确认。
- IDA 静态函数名目前多为 `sub_...`，本文用地址标识，避免把推测语义当成原始符号。

## 本轮补充的 IDA 跟踪

2026-12-04 通过 `D:\Program Files\IDA Professional 9.4\idat.exe` 在 `build/current-goal-verify/target-ida-readonly/` 的 Scarlett IDB 副本只读导出 NoRagdoll 相关伪代码与指令字节。副本与原始 `game_scarlett_master.exe.i64` SHA-256 均为 `B7910E2E66B30DEDE5E7406D44C34E7B3AA2587E3D298E8864C6DE4267CBECA4`，确认原 IDB 未被改写。确认 `0xA95AB1D54ED7C88F` 的目标 handler/worker、Ped type-56 component getter、`+0x4AC` 低 nibble 和 direct setter `0x00EC7D40` 的副作用。gta6master 现对实体 resolver、component getter 与 setter 校验构建签名；每次关闭 NoRagdoll 请求后读取低 nibble，要求为 0，连续三次未确认即停用并尝试恢复原值；恢复状态也做字段读回并最多重试三次。Windows x64 Release 全量构建成功，CTest 2/2 通过，`git diff --check` 通过。无 Victory/GTA6 运行目标，游戏效果仍待模拟器验证。

### 玩家伤害抗性位掩码

- `0x1801066D0` 是玩家 proof-mask 更新路径，对当前 Ped 查询 component type 79，并在切换角色时尝试恢复保存的原始值。它从记录 `+0x10` 读取 32-bit engine flag word，再将 bit 0、1、6、2、3、8、9、11 映射为八位 mask 的 bit 0..7。配置键确认其中四项是 `pl.proof.bullet`、`pl.proof.fire`、`pl.proof.explosion`、`pl.proof.melee`。
- 设置由 `0x1801049D0` 发出，Native hash 为 `0x9076F4470511F663`，调用 builder 的参数形状为当前实体、8-bit mask、一个从 engine flag bit 10 或旧记录读取的 8-bit 状态值。更新逻辑将 DLL 请求位、当前游戏位与上一次 DLL 位合并，避免删除游戏刚设置的抗性；停用/换角色时会恢复记住的 mask。
- 目标版的 handler `0x143C14AC0` 已从本映像确认 Native 参数是 16-byte Entity、32-bit mask、bool。它将 Entity 交给 `0x1407BA630`，再通过 `0x14157B710` 取得动态 proof 记录；`0x145BF2BC0` 把 mask bits 0–7 分别映射到记录 word `+0x10` 的 bits 9、8、3、2、6、1、11、0，最后的 bool 单独设置 bit 10。PC DLL 的 `0x1801066D0` 使用同一组记录位并反向读取 mask。
- 菜单没有单类型防护开关。PC 配置为 `pl.proof.bullet/fire/explosion/melee`。Native mask bit 0、1、2、4 分别对应这四个菜单项，bit 3 对应碰撞抗性。

### 防布娃娃与跌落保护的行为差异

- `0x180106A10` 至少每 2 秒检查一次当前角色的 ragdoll state，并跳过状态值 3–254 或健康/倒地检查指示游戏正在处理倒地的情况。开关期间记录原状态；当游戏将角色置入 ragdoll state 3+ 时，通过 Native table row 3 对 Ped 发起恢复操作，并在角色切换或关闭后恢复记录。row 3 字符串为 `CLEAR_PED_TASKS_IMMEDIATELY`，hash `0x8A0947B3918CD635`，代码还传一个 bool 参数。
- Scarlett handler `0x144BD83B0` 对 unnamed Native `0xA95AB1D54ED7C88F` 解出 Ped GUID 与 bool，worker `0x144BE1B40` 通过 component type 56 getter `0x1450F21C0` 读取 `+0x4AC` 低 nibble；false 请求将状态提交为 0，true 请求只在当前状态为 0 时提交状态 2。直接 setter `0x140EC7D40` 写回低 nibble，并在跨过状态 4 时更新关联组件位及调用状态转换 helper。gta6master 仍使用该目标组件路径，与 PC 观察到的 ragdoll 检查及 Clear Ped Tasks Native 不同。现已对实体 resolver、type-56 getter 和字段 setter 加目标构建签名检查，启用后逐次读回状态为 0；连续三次未确认会停用。关闭或失败清理时，只有低位仍为本功能写入的 0 才恢复快照；读到其他状态就保留游戏值并记录状态冲突。**迁移状态：组件写入、逐次读回和所有权条件恢复均已按 Scarlett 布局验证；它能否阻止所有受击、跌落和任务 ragdoll 仍待模拟器对照。** PC Clear Ped Tasks 的附加 bool 语义以及两版行为是否等价仍未确认。
- PC NoFall 更新函数 `0x1801058B0` 读取 component type 37 中关联角色 GUID 和 falling bit（bit 3），每 150 ms 计算垂直坐标变化；若 falling 路由连续 64 次不可读，回退为 tumbling state 与垂直速度。它在 falling bit 变为 true、ragdoll/tumbling state 达到触发状态，或 fallback 检测到垂直下降超过 3 m/s 时打开保护观察窗口，并尝试快照当前/最大生命、当前和最低生命、health-state enum 与 revive 计数。
- 玩家调度 worker `0x180106F50` 在 fall window 活跃且常规 God mode 未接管时调用 `0x180105640`。后者通过 PC invincibility route 分别启用 player-level 与 entity-level invincibility；窗口关闭或角色切换时进入释放路径。落地 worker `0x180107680` 比较最低生命、最大生命、health-state enum 和 revive 计数，确认伤害/状态恶化时会将 NoFall 关闭至本次会话结束并记录警告；保护成功则报告 health 未变。PC 的“无跌落伤害”依赖这个临时双 Native 保护和事后自检，不是只观察落地结果。
- Scarlett 有已确认的玩家级及实体级无敌 Native，但当前无经确认的 falling-bit/下落速度触发数据链，也没有已证明等价于 PC health-state enum 与 revive counter 的目标记录。对 SHA-256 与本文一致的 Scarlett IDB 做了 `fall`、`ragdoll`、`tumble`、`landed`、`ground` 字符串及 xref 搜索，命中的是天气名 `FallenSnow`、terrain fallback、`falloffExp` 和通用 `groundLevel` 等资源/渲染项，没有命中玩家下落状态路由；字符串搜索本身不能证明目标代码不存在该状态。目标 NoRagdoll type-56 low nibble 不能直接替代 PC component type 37 的 falling bit，type 编号和字段值都需按 Scarlett 自身语义确认。**迁移状态：未迁入。** 在目标版恢复下落触发、临时无敌的所有权/释放、health 与 revive 读回之前，不能仅包一层现有无敌开关宣称 NoFall 已移植。

2026-12-04 继续反编译 PC NoFall `0x1801058B0`、落地检查 `0x180107680` 和调度器 `0x180106F50`。确认 `pl.nofall` 控制项进入 falling-bit/tumbling/垂直速度观察；fall window 活跃时由共享 invincibility worker 暂时提交 player+entity 双重无敌，之后按生命、health-state 和 revive 读回检验并在失效时关闭 NoFall。目标 Native 清单虽有两种 invincibility setter，但没有已确认的 falling-bit、health-state 或 revive 路由，因此保持未迁入。本轮只补充静态分析，没有代码变更；目标效果仍待模拟器核验。

2026-12-04 修正 NoRagdoll 状态恢复所有权：关闭开关或连续三次读回失败后，仅当 type-56 `+0x4AC` 低 nibble 仍为本功能写入的 `0` 时才恢复初始低位；若游戏已改为其他值则保留当前值并记录冲突。恢复写入仍要求低位读回与快照一致，最多三次。Windows x64 Release 全量构建成功，CTest 2/2 通过；无模拟器运行实例。

### 饥饿/疲倦与体型/技能锁定

- PC 的 Survival 页面配置 `stat.needs.full` 和 `stat.needs.rested`。菜单说明称它们分别每约一小时游戏时间为 Jason 与 Lucia 续一次“刚吃过”或“刚睡过”的状态，让游戏按原有路径处理饥饿、健康恢复和耐力恢复。这里是 needs 状态续期，不是反复调用无限体力 Native。`stat.body.lock` 和 `stat.skill.lock` 则约每秒读取两名角色的 body/skill 值，游戏降低时恢复已保存值；玩家主动提高值后会更新该锁定基线。
- PC 菜单与更新入口可由 `0x1801444B0`、`0x1801441A0`、`0x1801439B0` 及 `0x180140240/0x1801402B0/0x180140280` 对照确认。三个 setter 只改变 PC worker 的原子开关/计数器，真正的游戏状态仍由其统计子系统负责。Scarlett handler TSV 的名称搜索没有发现已确认的饥饿、疲倦、肌肉、体重或属性锁定 Native；现有 stamina fraction setter 只证明耐力补充接口，不能代替吃饭/睡眠状态或跨角色成长锁定。
- **迁移状态：未迁入。** 目标版尚无 needs/stat 记录身份、周期单位、两名角色的 owner 路由及写后读回证据。需先在 Scarlett 数据中找到状态 accessor 和角色归属，再确定是否存在可复用的游戏事务 Native。

### Can't be grabbed (`pl.nograb`) 静态分析记录（当前功能已移除）

- PC 配置键在 `0x180225270`，菜单项在 `0x180147F60`。更新 worker `0x1801453B0` 首先验证当前玩家、角色状态和两组 flag 路由。它通过 `0x180147830` 读取 21 个 flag slots 的可读/当前 mask，计算当前尚未置位的项，掩码 `0x1FF7FF` 后调用 Native `0x988D727BD996A138`。随后重新读取 mask，只记录本次实际新置位的 bits。角色切换、玩家倒地、关闭或卸载会进入恢复路径 `0x180147900`，确认还是同一 Ped 且相关 flags 仍可读后，以 Native `0x302FF5B42792EFE0` 清除本功能确实置位的 bits。若无法确认记录身份或部分 flags 仍开，日志会反映未完全恢复。
- PC 路由验证器 `0x180146DE0` 还要求内部 flag gate 明确接受 Ped config flag 105 与 3，并验证 take-down 与 drag-out 路径仍读取同一 flag gate。目标版 Scarlett IDA 确认 `SET_PED_CONFIG_FLAG(0x40BE3B9CE6EC01B3)` 和 `GET_PED_CONFIG_FLAG(0x376D4AEC811ACEE7)` 的 Entity/uint32/bool 参数形状及 type-64 flag record 读写；bulk setter/clearer `0x988D...` / `0x302FF...` 则通过最多 21 个 slot 管理同一组状态。目标构造函数 `0x143981E50` 从四组静态常量初始化 `0x149097100`，恢复出的 descriptor 与两个 bulk worker 的位地址计算一致。已移除的 gta6master 实现曾按这些 descriptor 读取可用/当前位，只对当前未置位的可用 slot 发送 PC 使用的 `0x1FF7FF` mask，并对本功能记录的变化位执行恢复。**迁移状态：当前版本未实现；以上仅为旧版实现的静态依据记录。**

### Peaceful relationships (`pl.ignored`)

- PC 菜单状态读取器 `0x180108580` 只显示共享状态文本；实际 worker `0x180105F20` 枚举 group registry，跳过玩家自己的组以及任务/脚本明确控制的敌对组。它记录每个被修改 group 的对象身份、key、原 disposition 和相关状态，只把会主动攻击玩家的 disposition 改为 0，并按当前角色组变化或任务接管重新处理。关闭时 `0x180108350` 逐项验证对象仍是原 group、当前值仍为 0 且 PC 恢复路由可用，才写回原 disposition；记录变化或对象重建时保留游戏值。
- Scarlett Native handler 清单没有已确认的 relationship group registry、group disposition setter 或等价 getter，因此无法安全枚举/编辑完整组关系，也不能复现任务敌人排除及按对象身份恢复。**迁移状态：未迁入。**

### Instant interact (`pl.interact`)

- PC 状态由 `0x180061530` 观察配置并调用 `0x180110B20` 通知内部 QTE/prompt 模块。开启文案为按键一旦注册就立刻完成 hold prompt；关闭文案说明模块会释放仍在运行的 hold prompt。状态检查器 `0x1800615E0` 读取该开关并报告提示语。此功能复用 PC DLL 的 prompt 模块协作标志，不是普通的交互时长 Native。
- Scarlett Native handler 清单没有已确认的 prompt hold、QTE completion 或同类交互请求入口。**迁移状态：未迁入。** 仅缩短未知交互 Native 参数或替换一次性任务调用都不能保持 PC 的 prompt 生命周期与释放语义。

### Get unstuck

- PC 菜单配置键为 `pl.unstuck`，说明明确限定步行使用，并提示它会取消当前动作、可能干扰任务过场。PC 路由检查 `0x180108FE0` 会检查 clear-tasks Native 与 worker 的指令形状；出现版本变化时将 Get unstuck 关闭。其不是持续开关。
- Scarlett IDA 的 handler `0x1444C1F80` 与 hash `0x8A0947B3918CD635` 对应，只解出一个 16-byte Entity/Ped 值，再进入 worker `0x1444F2040`。worker 将 GUID 解析到实体任务对象并调用任务接口的操作值 5。Native TSV 原始来源 confidence 仍为 `guess`，静态形状与任务对象调用支持将其作为 likely 的目标版清任务入口，但没有游戏状态读回。
- **迁移状态：未提供。** 目标 handler 与 worker 有 Scarlett IDA 静态证据；实际解除动画和剧情任务副作用未验证。

### 无限体力

- PC 配置 `pl.stamina` 由 `0x18010A300` 更新状态。周期函数 `0x180106F50` 读取该状态，在本机玩家 Ped 有效且 Native 路由通过时，以至少 500 ms 间隔重新发出 stamina fraction setter；超过 500 ms 的刷新是在该功能启用时的兜底 tick。`qword_1803B9D98` 的实际 hash 为 `0x76405DE098A97F2F`，helper 按玩家 GUID 和 float fraction 组装 Native 请求。
- Scarlett handler `0x144BD54C0` 明确解出 float 参数 `+0x10`，将玩家 GUID 解析为实体，再取 component type 18 并调用 worker `0x145B7EF60`。该 worker 拒绝 NaN/超范围值，解析体力相关子对象后传入下一层更新 helper。Native TSV 将 `SET_PED_STAMINA_FULL_FRACTION` 标为 confirmed，签名 `Entity ped, float fraction`。gta6master 的“无限体力”开关以 500 ms 周期对当前角色请求 fraction `1.0`，玩家切换后立即对新 Ped 应用；关闭仅停止后续补充，不尝试回写体力值。
- **迁移状态：已实现，PC 调度周期与 Native hash 已由 IDA 数据和 Scarlett Native 表交叉确认；实际奔跑、游泳、攀爬时的消耗表现和角色切换效果仍需模拟器验证。**

### PC 无限呼吸

- 本轮通过 PC IDA 的配置键 `pl.breath`、菜单注册函数 `0x180147F60`、更新 worker `0x180144F60` 和状态读取器 `0x180147CC0` 核对。PC 文案明确是“空气不会耗尽”，不修改最大憋气秒数；worker 读取 component type 26 的当前水下计时，在计时大于 0.25 秒且满足间隔时调用 Native `0x16CA1E254AE061BD`，参数为当前玩家 Ped 与 `100.0f`，随后必须重新读取计时并确认降至 `0.05` 秒以内。游戏原生最大憋气时间来自独立全局，仅用于确认玩家已经超过正常时限仍可持续潜水。连续三次 Native 请求未能降低计时会关闭本次功能并报告失败，跟踪状态不可读时等待而不写入。
- Scarlett IDA 反编译确认 `0x16CA1E254AE061BD` 的 handler ABI 为 `BOOL, float`，worker `0x144514AE0` 通过当前玩家的 component type 26 把 `+0x5F14` 计时写为零。**迁移状态：未提供。**

### 任务目标与准星传送

- PC 菜单注册独立的 `mv.tp.objective` 与 `mv.tp.crosshair` 项。任务目标入口 `0x18008C9E0` 从游戏地图标记服务读取当前 mission objective；如果没有活动任务目标，则读取地图上的 mission start。标记表暂不可读或当前没有有效目标时拒绝请求，并把选中的点交给公共传送事务。文案说明步行或驾驶时均会把玩家/载具带到目标点。
- 准星入口 `0x18008C390` 先要求公共 teleport 路由、地面查询及 LOS 自检通过，再读取相机位置和朝向，归一化方向向量并检查玩家位于相机前方。它将目标限制在玩家前方最多 12 米处，按玩家/车辆类别构造 shape-probe 请求，异步等待前向命中与地面命中结果，并验证返回位置仍在准星射线上；结果无效、探测未启动/超时或方向反转时拒绝传送。PC 公共传送状态还会检查碰撞加载和落地后坐标，连续两次未能保持位置会在该会话停用传送。
- 当前 gta6master 只实现地图 waypoint：先查询活动标点，再验证三个坐标有限且不全为零，选择当前载具或玩家实体，交给共享传送状态机处理碰撞加载与位置确认。目标 handler TSV 中 `IS_WAYPOINT_ACTIVE` hash `0x3954A11BDFD4E440` 与 waypoint coords hash `0x3C0878C4D64CF2F8` 都存在，但以 unnamed/Any、零参数原型登记；代码当前的 bool/Vector3 使用尚无该表所能证明的 ABI，仍需目标 handler 指令和模拟器读回来确认。
- PC 准星探测 hash `0xC22B06F181160A27` 也出现在 Scarlett TSV，但登记为 unnamed/Any 且无参数签名。PC 地图揭示使用的另一 hash `0xA99134918CCB7BFD` 也在目标表中以同样未命名状态出现，与准星传送无关。hash 存在只能证明映像中有对应 Native handler slot，不能证明其返回结果、输出结构或 PC 用法在 Scarlett 中等价。Scarlett 的目标任务标记 registry、当前 objective/mission-start 选择，以及 shape-probe/ground-hit 的异步结果链尚未确认。
- **迁移状态：地图 waypoint 代码已接入但 Native ABI 与实机行为待确认；任务目标和准星传送未迁入。** 在目标 handler 反汇编确认参数/返回/输出缓冲区并完成地面命中、碰撞加载、载具携带、切换角色和卸载测试前，不基于同 hash 增加目标/准星按钮。

### Warp into nearest vehicle

- PC 配置键 `veh.warp` 的说明字符串明确要求在 75 米内选择最近的驾驶位空闲车辆，并最多每秒一次。菜单元数据及说明在 `0x180168990` 初始化，字符串位于 `0x1803565D8/0x180356600`。
- 目标版实现沿用已验证的 Scarlett 车辆池布局，检查 slot generation 在扫描过程中是否变化，将 pool entry 转成 GUID，读取位置和驾驶位 occupant；找到最近候选后再次核对 slot 与 pool identity，再请求座位 `-1`。`GET_PED_IN_VEHICLE_SEAT` handler `0x144A83EA0` 解出 `{vehicle Entity, int seat}`，向 16-byte 输出写入 occupant Entity；`SET_PED_INTO_VEHICLE` `0xEE3A097B6582F6EB` 的 ABI 为 `{Ped, Vehicle, int seat}`。
- gta6master 每次最多提交一个请求，随后最多等待 2 秒，以当前车辆 Native 读回确认；玩家实体变化、载具消失或读回超时会结束事务。**迁移状态：代码已实现，PC 范围/限频及目标版座位 Native ABI 有静态证据；未在本轮新 DLL 上模拟器实测，且加载后的实体池筛选仍待运行验证。**

### 无敌 Native 双调用

- `0x180105640` 每次开启或重应用会调用两次 `0x180104920`，参数行号分别为 0 和 1，目标都是当前 Ped GUID，bool 参数为 true。IDA 数据行第一项的字符串为 `SET_PLAYER_INVINCIBLE`，Native hash 为 `0x3CDC5451252F7504`；第二项为 `SET_ENTITY_INVINCIBLE`，hash 为 `0x3BD903475A3C78C9`。`0x180107E70` 在游戏记录表可用后，对两项分别传 false 并清除持有状态。
- 本项目的本地 Native 分析表将 `0x3CDC5451252F7504` 标为 confirmed，原有代码此前只调用实体级 Native。本轮已把玩家级调用加入开关、每秒重应用、换角色时清理旧 Ped 和卸载恢复，并将两个 handler 都作为可用条件。IDA 中另一条 revive 分支会观察 health-state，但会在若干受保护状态下触发，本轮未迁入该逻辑，需单独确认安全触发条件和角色状态语义。

### 恢复生命与 PC Heal 的差异

- PC 菜单项配置键为 `pl.heal`，元数据地址 `0x18010C7B0` 的描述明确说明其要补满数值生命并清理 injury/knockout state。前一版把 `0x18010A130` 误记为该按钮回调；菜单索引在 `0x18010AD40` 表明它实际响应 `pl.stamina.now`。`pl.heal` 的菜单处理路径在 `0x18010C450` 中调用 CRT 原子交换 helper `0x180054AA0`，该 helper 将 `dword_1805791BC` 置 1；游戏 worker `0x180052450` 消费该请求。Heal 分支通过 `0x180051FE0` 取得两个关联对象，若当前生命低于最大生命则将生命对象 `+0x40` 更新为 `+0x38` 处的最大值，并在另一对象的 `+0xA8` 状态值处于 1–6 时清零。附近另一分支单独查 component type 68，因此不能仅凭同一 worker 就将 component type 68 归到 Heal 分支。IDA 中这段实现支持“数值生命与独立生命状态一起重置”的描述，但 `+0xA8` 的枚举语义仍未完全命名。`0x180106F50` 消费的则是另一处 `dword_1806A29C0` 请求，并调用 `qword_1803B9D98` 对应的 `SET_PED_STAMINA_FULL_FRACTION`；`0x1803B9D38` 对应的 `CLEAR_PED_TASKS_IMMEDIATELY` 被脱困 worker `0x180106C50` 使用，不能当作 Heal 的 injury 清理 Native。
- 当前 gta6master 的“Restore all”对生命调用目标版 `SET_ENTITY_HEALTH`，把生命设到 `GET_PED_MAX_HEALTH` 并读取 `GET_ENTITY_HEALTH` 确认。当前代码没有清除 Scarlett 的 knockout/injury state，也没有宣称能恢复“生命值非零但角色仍不可行动”的情形。
- 本轮在 Scarlett IDB 副本中进一步反编译 `0x141971180`。该 type-68 更新 helper 除生命相关 float 计算外，还按实体状态分支更新 component `+0x78` 的 byte 与 `+0x98` 的 float，并调用其他健康/状态 helper；没有读取或清零可与 PC Heal `+0xA8` 状态对象对应的字段。目标 Native `SET_ENTITY_HEALTH` 路径因此不只是对一个公开标量写值，但目前的反编译也不能把目标这些 component 字段解释为 PC 的 injury/knockout 枚举。**迁移状态不变：仅生命数值补满已迁入；独立状态清理没有安全可移植的字段或 Native 证据。**
- 延伸追踪发现目标状态更新器 `0x142DB10B0` 将自己的上下文对象 `+0xA8` 作为 float 参与健康更新公式；`0x141971320` 检查的是实体相关记录的 flags，`0x141971360` 根据 health component 数值计算边界。这些调用没有提供 PC `+0xA8` 取值范围 1–6 的目标语义。另一个未命名 Native `0xDDEAD1843B42BA2C` 的 handler 实际把两个 32-bit key 交给多形状/几何更新 helper，不能据其附近位置解释成 Heal 状态 setter。它们都不足以支持增加目标状态写入。
- **迁移状态：生命数值补满已迁入并读回；PC `pl.heal` 的独立状态清理尚未迁入。** 这是 PC DLL 自己的 component 写入路径，并非 Native。Scarlett Native `SET_ENTITY_HEALTH` handler `0x144BC75B0` 将浮点参数交给 `0x144BEED10`，后者通过实体记录的 component type 68 解析健康组件并调用 `0x141971180` 更新生命值，证明目标版数值生命路径存在；这条 setter 路径没有证明 PC Heal 状态对象 `+0xA8` 的目标等价字段或状态复位语义。不能将 PC 偏移直接用于模拟器版本。后续需继续追目标版 health-state 写入函数的记录身份、状态范围与恢复条件，再以目标版读回验证实现。

### 时间倍率读回与恢复归属

- PC WorldFx worker `0x1801A6E90` 读取请求倍率全局，并在首次启用时保存原值。倍率更新采用约 `0.004` 的容差；检测到游戏覆盖后按 tick 节流重发目标倍率；关闭时只有请求值仍等于本功能最近设定值才恢复旧值。连续读写失败会停用该项。
- 项目 Native 审计确认 `SET_TIME_SCALE` hash `0xAF7AB7A9697D509F` 的 handler `0x03E91720` 接收 float，并写入游戏映像 RVA `0x06DD88F4`。gta6master 保存原始倍率，设置及重应用后读回校验，检查当前值归属，并在恢复后验证原值。游戏覆盖后的目标倍率重应用已接入 `world_features::tick`，恢复时仍只在当前值等于功能目标值时写回快照。

### 永不通缉

- PC 菜单配置 `cop.neverwanted` 的 tick 在 `0x180152F00` 读取开关。`0x180152050` 在 wanted-record 路由可用时读取并保存最高星级和额外 points 字段，将两者设零；关闭时通过 `0x180151F50` 恢复。文案明确现有星级会清除且不会在关闭时恢复。
- 当前项目新增玩家页开关，使用 `SET_MAX_WANTED_LEVEL` 将上限设为 0，并用 `SET_PLAYER_WANTED_LEVEL` 清除当前星级，随后分别调用 getter 确认都为 0。关闭与卸载前检查上限仍为 0，只有本功能看起来仍持有该值时才恢复保存的上限。当前 Native 表把 `SET_MAX_WANTED_LEVEL` 标为 confirmed，两个 getter 标为 likely，运行时模拟器效果仍需确认。
- PC 专属的 wanted-points 字段未找到跨版本已验证的 Scarlett ABI，当前实现不改写这段私有记录。因此只迁入可由确认/候选 Native 表达的核心效果，不等同于 PC 的完整字段级迁移。

### 载具无敌状态确认

- PC 配置项 `veh.god` 由 `0x18015CD00` 注册。主 tick `0x180161FA0` 首次处理时保存车辆标识及原有 invincible 状态；若 `sub_180168210` 表明游戏已设置无敌，会保留该状态。否则调用 `SET_ENTITY_INVINCIBLE(vehicle, true)`，随后回读确认；三次未接受会停止。换车和卸载进入 `0x180161E80` 恢复路径。
- 当前项目已有相同 Native 和 `GET_ENTITY_CAN_BE_DAMAGED` 状态查询，但此前每帧重复提交 `SET_ENTITY_INVINCIBLE(true)`。本轮改为每秒核验一次，仅在当前载具重新可受损时重应用，关闭时仍恢复进入功能前的状态。车辆实际免伤范围需模拟器验证。

### 车速 Native

- PC 速度表 `veh.speedo` 注册于 `0x18003CD90`。路由检查 `0x18003D8E0` 验证 `GET_VEHICLE_PED_IS_IN`、`GET_ENTITY_SPEED` 及实体速度 worker 的机器码形状，成功后记录速度相关 Native 已验证。单位选择 `veh.speedo.unit` 有 mph 与 km/h 两项；说明文案描述为游戏底部覆盖层并同时显示发动机健康。
- `vehicle_spawn::engine_condition` 对当前车辆每 500 ms 读取一次 component type 18，并在换车时立即刷新。PC `0x18003CDD0` 以同样的 20-byte 记录聚合 `+0` 与 `+4` 字段，计算 `round(current / maximum * 100)` 并将上限截为 100；引擎数据无效时写入 -1。PC 绘制函数 `0x18003D150` 仅在车辆速度表有效时显示 `Engine N%`，车辆速度按 `dword_18050598C` 转为 mph 或 km/h；自动驾驶有效时还显示剩余 waypoint 距离及对应单位。gta6master 载具页只显示 current/maximum 和百分比。**迁移状态：发动机状态已接入，速度表未提供。**
- 目标 Scarlett handler `0x143C0A900` 将 `GET_ENTITY_SPEED` worker `0x142084A20` 的 scalar result 以 `vmovss` 写入 Native return slot；worker 读取 entity velocity vector 并计算长度，因而目标 ABI 为 float，补足 handler TSV 中的 `Any` 返回标注。相邻 `GET_ENTITY_SPEED_VECTOR` handler 输出 16-byte Vector3；其 true 分支会把向量投影到目标 motion record `+0x40/+0x50/+0x60` 三个基向量上，表明它执行 basis-relative 变换，但具体轴方向仍需实机验证。

### 自动维修周期

- `veh.autorepair` 的配置索引在 `0x18015CD00` 注册，设置后由 `0x1801677C0` 复制到运行状态。主车辆 tick `0x1801601E0` 每 3 秒调用 `0x180167E80` 汇总 component type 18 中最多 16 个 20-byte 记录的两组 float；若一组总量乘 `0.999` 后仍大于另一组，就判为受损并调用 `0x1801698C0`。无受损读数时 10 秒周期仍会维修。PC `0x1801698C0` 验证车辆后调用 `SET_VEHICLE_FIXED`、设置燃油为 1.0，并调用轮胎修复路径 `0x180161890`。gta6master 自动维修调用 `SET_VEHICLE_FIXED` 和轮胎 repair Native，并回读轮胎与 type-18 状态；维修不会调用未命名标量 Native。独立燃油入口照参考 Lab 回调提交请求，实际字段语义及效果没有已确认读回。
- 当前目标 IDB 确认 Scarlett 的组件表访问器 `0x144E681D0` 使用 entity handle 的 slot/generation、组件索引表和 component page/stride 表解析动态组件。源码 `component_by_type` 所用的 Scarlett RVA `0x0ABBDFF0`、`0x0ABBDfe4`、`0x0ABBE000` 与 `0x14006D460` 对 component index 3 的访问方式相符，说明通用表寻址模型方向一致。
- Scarlett 调用点 `0x14012A890` 从 type-18 component `+196` 读取记录数、`+200` 读取数组，并调用 `0x14012A940` 按 20-byte stride 遍历每条记录的两个 float。聚合 helper `0x144E68650` 计算 `max(0, second-first)`，支持目标字段 `+0=current, +4=maximum`；`0x144E68600` 计算第二字段合计除以第一字段合计，但该比值本身不能给字段命名。PC DLL 的 `0x180167E80` 读取同类数组时把 `+0` 累计值输出为 maximum、`+4` 累计值输出为 current，PC/Scarlett 字段顺序不同。gta6master 使用 Scarlett 自身顺序。**迁移状态：Scarlett type-18 列表 ABI 与字段顺序已有目标调用点交叉确认；这些记录是否覆盖所有会影响维修的损伤种类，以及提前触发体验仍需模拟器读回验证。** 数值不可读或记录数超过目标读取器上限时仍走 10 秒维修兜底。
### Scarlett 车辆锁状态与热启动 Native

- 目标 Native handler `0x144A92FE0` 对 `0xF8A2AA2669087595` 解包一个 16-byte Vehicle 和一个 32-bit enum，并调用 `0x140FC4FD0(vehicle, enum)`。该 worker 经 `0x140D35050` 验证 Vehicle GUID（vtable query key `0xF820AAA9`），从解析对象 `+0x9C` 取 handle，再经 `0x1400F7490(handle)` 解析 lock record 并进入 `0x140FC5030`。后者直接读取/写入该 lock record `+3916`，即 `+0xF4C`。查询路径 `0x140FC5EE0` 通过 `0x144EB3780` 使用同一 `+0x77` selector 解析 lock record，`0x143703B20` 在 lock state `1` 时得到 true 并据此判断车辆可交互；PC `0x1801317E0` 也只在原始状态不等于 1 时提交 setter，再要求读回为 1。两侧证据支持 state 1 是 PC 功能所需的解锁状态。
- `0x144A93EA0` 的 hash `0xE0EF4FFB6A7C23C7` 将 `{Vehicle, bool}` 交给 `0x145E8B530`；该 worker 经 `0x1450572A0(handle)` 解析 component type 18，读取 `component+0x10`，按 bool 设置/清除 bit 13，再调用组件的 dirty/update 函数。`0x144A93F00` 的 hash `0xEF7185CF3B34C7C6` 同样处理 bit 12。该 type-18 accessor 使用的 index/count/page 根表和 `vehicle_spawn::component_by_type` 相同，因而支持项目现有 type-18 读取路径。`0x140FC5030` 在特定 lock enum 分支也通过组件 type 18 设置 bit 13。
- lock record 由 Native 的专用 pool accessor 解析，没有证据证明它等同于通用 entity pointer 的 `+0xF4C`。目标 Native ABI 与 type18 bit effects 已从 Scarlett IDA 静态确认，但 lock-record 与通用组件表 index 的映射仍缺证据。**迁移状态：未提供。**

### 世界重力与超级跳

- 配置 `wld.gravity` 在世界更新函数 `0x180152F00` 中作为倍率和开关传给 WorldFx。周期 worker `0x1801A6E90` 读取游戏重力 magnitude、向量 Z 和 C1，保存进入功能前的值，逐帧调整实体运动相关值，并在检测到游戏重新派生重力副本时重写。它会扫描车辆列表更新车辆重力状态；如果游戏改变 gravity magnitude，会让出控制权并停用当前会话功能。该路由同时依赖实体/车辆列表和多个内部 gravity copy 指针，不能以一个全局 float 写入替代。
- `wld.speed` 的 `0x1801A0D70` 会调用已确认的 `SET_TIME_SCALE(0xAF7AB7A9697D509F)` 并检查目标倍率。WorldFx 更新 worker `0x1801A6E90` 将用户倍率限制到 `0.1–1.0`；PC 调度计数器 `qword_180F44B70` 由 `0x1801A1090` 每次 WorldFx tick 加一。目标倍率改变时首个 Native 请求立即提交；检测到游戏值不同后按 30 或 300 个 WorldFx tick 的间隔重试，关闭时恢复保存倍率。gta6master 复用了同一 Native、目标倍率范围和 `0x06DD88F4` 状态读回。本轮把 500 ms 粗轮询替换为 WorldFx tick 计数，正常目标验证每 30 tick 检查，重应用成功后将下一次冲突检查延到 300 tick；连续 64 次读/写/读回失败则释放功能快照并记录停用。用户关闭或卸载时仍只在当前倍率等于本功能目标值时恢复快照，避免覆盖其他系统后续写入。**迁移状态：倍率 Native、目标状态读回、游戏覆盖后的重应用、失败停用和条件恢复均已实现；游戏任务/过场覆盖频率仍需模拟器验证。**
- 超级跳 tick `0x18008F0F0` 只在步行、未倒地且移动状态可读时运行。`0x180093290` 读取 movement component type 37 的 jump-state 数据；`0x180093FB0` 通过 Native `SET_ENTITY_VELOCITY(0x91692E90E3664484)` 调整垂直速度。状态机监测上升速度和 peak speed，游戏连续三次覆盖目标时自动停用；下降速度超过 6 m/s 时另请求 soft-landing 速度，起跳后从未上升则记录失败。Native 可复用，但 component jump-state 布局、游戏操作状态和 soft-landing 数据链尚未迁入，因此不能仅按键触发一次速度写入就视为等价移植。

### 人口生成限制与周边角色冻结

- PC `wld.emptystreets` 在 `0x1801A6E90` 中使用 WorldFx type-7 两个全局路由分别读取 Ped 与车辆人口上限，启用时保存原上限并写入 `0.0`，关闭时恢复快照。日志在启用/关闭时输出两类 cap 的原值/恢复值。它阻止后续生成，不会立即删除已经存在的行人或车辆。该路径是两个经签名校验的 PC 内部 float 状态，不是逐帧调用 population Native。
- PC `wld.freezenpc` 属于 NPCFx 的池遍历功能。菜单说明把作用范围限定为附近的人、动物与交通，并排除玩家、当前载具、鸟类/飞行动物及游戏本身正在控制的角色。自检日志统计移动中的角色/车辆是否被保持；运行状态记录 frozen、waiting、game-held skipped、flyers skipped 及 flag set/unset/unknown 数量。清理路径逐实体释放并报告已消失、未提交和仍在等待的实体数量；这要求跨 tick 保存对象身份并处理动态池变化。
- Scarlett handler TSV 仅有 `FREEZE_ENTITY_POSITION(Entity, BOOL)` 的 likely 项和 `SET_PED_CONFIG_FLAG` 的 likely 项，没有已确认的 Ped/车辆人口 cap setter，也没有可证明等价的周边实体分类、池遍历和批量恢复服务。一个实体冻结 Native 无法重现 PC 的范围过滤、游戏控制状态排除和池变动清理事务。
- **迁移状态：均未迁入。** 人口 cap 尚无目标版 ABI，周边冻结缺少目标池身份与清理闭环。只有逐项验证 Scarlett 人/动物/载具池、每类排除条件和对象生命周期后，才能评估是否复用目标实体冻结调用；不在目标进程写入 PC cap 地址。

### 永不通缉

- PC 配置键 `cop.neverwanted` 在 `0x180152F00` tick 里周期读取。`0x180152050` 在 wanted record 路由可用时读取并保存最高星级和额外 points 字段，写零；关掉时经 `0x180151F50` 恢复这两个字段。说明文案确认现有星级也会下降，不会恢复已清掉的星级。
- 本项目新增开关使用当前 Native 路径：保存 `GET_MAX_WANTED_LEVEL`、设置 cap=0、对当前 Ped 发送 `SET_PLAYER_WANTED_LEVEL(0)`，并读回确认两值为 0。关闭和卸载仅在 cap 仍为 0 时恢复先前 cap，以免覆盖游戏/其它功能的新设置。PC 内部 points 字段没有跨版本可用的已验证 Native，因此本实现迁入的是用户可见的核心效果，不是其内部状态结构的一比一移植。

### 清除通缉

- PC `cop.clearwanted` 由 `0x180151C20` 消费一次性菜单请求并进入 `0x1801518C0`。调用前 `0x180151DB0` 对 Native `0x6D738559B1B46693`、玩家句柄 Native `0x2DFE46C8D8A0DAA1` 和 clear 函数调用点分别做机器码签名验证；任一路由不符即 REFUSED。
- 清除路径解析当前玩家的 wanted component type 74，先确认组件中的 Ped 身份和 wanted 数据，再调用该 Native，最后重新读 wanted level 与 points，日志输出前后值。Scarlett handler 表将 `0x6D738559B1B46693` 记为 unnamed，参数和返回类型为空/Any，没有可复用的签名证据。
- 当前 gta6master 的“清除通缉等级”只使用已确认的 `SET_PLAYER_WANTED_LEVEL(ped, 0)` 并显示请求已发送，没有宣称 points、追捕关系和身份识别状态均被清除。**迁移状态：核心星级请求已迁入，PC 的完整 escape 清理未迁入。** 未知 Native 与 PC wanted component 不具备 Scarlett ABI/布局验证，不应直接按 PC 代码调用。

### 刹车倍率

- 刹车 tick 为 `0x18015D1C0`，总控 `0x1801601E0` 在周期循环中调用它。开关关闭或切车时进入 `0x18015CF30`，只在车辆标识、handling record、当前值仍等于本功能最后写入值时恢复原始 float。若游戏自己改写刹车值，tick 会停止覆盖并保留游戏写入。
- 本轮通过 PC IDA MCP 对 `0x18015D1C0`、`0x18015CF30`、`0x180165440`、`0x180162330`、`0x18016EEF0`、`0x180165060` 重新反编译，并检查 tick、恢复入口及 validator 的调用点。`0x180165440` 先从组件/descriptor 中读取 drive handling key，要求 signed `-302742510`，再校验刹车 worker/调用位置的指令签名和相对调用目标；它是 PC DLL 对游戏内部路由的版本门禁，不是目标版通用签名，也不是可直接复用的游戏 Native。
- `0x180162330(component23, category)` 从 component 23 的配置表逐条读 144-byte 记录，每条最多检查 16 个槽，匹配启用槽中的类别 key 后，通过索引表返回 handling record。刹车类别在调用点以 `3992224786` 传入，按 32-bit 位型是 `0xEDF48412`。目标 float 位于 record `+0xB4`。
- `0x18016EEF0(vehicle, record)` 通过 vehicle 的 type-50 drive component 检查 collection 所属 vehicle、最多 32 个实例，并要求实例同时指向预期 vehicle 与 handling record；无轮组返回 0，数据读取/归属不符返回 `-1`。`0x180165060(vehicle, record)` 扫描池中符合类型与 generation 检查的其他实体，解析其 component 23 handling 集合，并对持有同一 record 的其他车辆计数；读取失败返回 `-1`，共享数量大于 0 时拒绝修改。
- 初次进入时会验证刹车 float 为有限值且位于 `[0.001, 50.0]`，只允许独占记录的车辆保存原值。倍率非有限或低于 1 时回落为 1，最大 3；目标值为原始值乘倍率。tick 每次在写之前检查当前值是否仍等于自己最后写入值；游戏外部覆盖时停用并保留游戏值。写入后立即读回，偏差超过 `1e-5` 则停止该车辆功能。连续 64 次读取失败会关闭周期车辆读取。恢复前再次验证 vehicle identity、handling collection、record 与当前目标值，只有仍由本功能控制才写回快照。
- PC 菜单注册还确认倍率控件范围为 `1.0x` 至 `3.0x`、默认 `1.5x`，显示标签为 Brakes。PC 状态页只在该开关开启时显示刹车倍率及有刹车/无刹车条件下测得的最大减速度；这些测量值不参与 handling 写入。该 UI 与状态输出不补足 Scarlett 端缺少的 handling 实例身份及共享检测证据。
- **迁移状态：未迁入。** 项目已有 `process_memory` 的受检读写和车辆池快照，但尚未还原 `sub_180051D30` 的 component 路由、drive-handling 实例结构、车辆池完整扫描和 route validator 所读运行时代码的版本身份。只加 `record+0xB4` 写入会绕过 PC DLL 的关键前置条件。下一步应先恢复完整 component/handling 指针链并证明池扫描可唯一识别目标车辆，再实现带切车/关闭恢复、共享拒绝、写入读回和版本路由自检的独立调校模块。

### 引擎动力倍率与重置原厂调校

- PC 配置键 `veh.speed` 的 UI 标签是 “Top speed”，但说明文本明确说它增加发动机动力、让车辆加速更强并达到更高极速；仅作用于当前车辆，关闭、离车或按 Reset to stock 后回到原厂。控件范围为 `1.0x–5.0x`、默认 `1.5x`。因此不应把它实现成速度 Native 的简单倍率，也不应把 UI 标签当作底层字段语义。
- 周期 worker `0x18016D910` 由车辆总控 `0x1801601E0` 调用。它先验证 PC 路由 `0x180165FA0`，解析当前车辆 type-12 记录并检查 vehicle 归属，读取 `record+176/+180/+184` 与 `record+120` 的状态。若进入时游戏已自行控制动力则让出；boost flags 非零时等待；配置倍率限制为 `[1,5]`，实际写入的内部增量为 `倍率-1`。变化后通过 `0xAD41E5E73182066B` 请求游戏重新应用，并从响应中检查结果；连续三次未获确认后停用该版本功能。原值、车辆 identity 和当前写入值都纳入会话状态。
- 恢复函数 `0x18016D760` 只在车辆仍存在、车辆记录仍属于该车且当前值等于本功能最后写入值时恢复快照，并将 apply 标记复位；游戏已覆盖或车辆/记录改变时不覆盖它的状态。按键 `veh.tune.reset` 另有即时请求路径，目标同时是本车动力增量和刹车倍率，不是持久化配置清除。
- Scarlett handler 清单将 `0xAD41E5E73182066B` 记为 `_0xAD41E5E73182066B` / UNKNOWN / unnamed。对目标 handler RVA `0x04A92630` 与 worker `0x04A9E620` 的 IDALib 反编译确认：正常参数路径解包 16-byte Vehicle 与 float，Vehicle 先经 `0x140D35050` 类型校验，随后 `0x144EC2D10(handle)` 按 Scarlett 通用动态组件表解析 component type 12。worker 构造 32-byte 更新 payload，将输入 float 放在首字段，经过组件更新 helper 后写到目标 component `+0x78`（组件内偏移 `+120`），并将 `+0xD9` 标为 dirty。该路径为目标版“可能可复用的车辆参数 Native”提供了直接 ABI 与写入位置证据，但 UNKNOWN hash 的公共语义仍未确认，也没有证据证明它与 PC type-12 `+184` 是同一字段。
- **迁移状态：暂未迁入。** 目前还不知道这个 32-byte payload 中另外 28 bytes 的具体含义、Native 组合/dirty 更新的完整效果，也没有独立 getter/条件恢复闭环。以原 float 调回 Native 会重新构造并覆盖整个 32-byte 子记录，不能证明能恢复调用前的所有字节；直接只写首 float 又会绕过目标更新机制。只有继续追该 payload 的消费者、组件数据初始化及游戏状态读回，确认同一车辆唯一归属并证明完整 32-byte 可逆恢复后，才能实现动力倍率或 reset 功能。运行时加速、范围边界和切车/卸载行为仍需 Victory 验证。

2026-12-04 继续完成刹车倍率条目的 PC IDA 复核。IDA MCP health 返回当前 PC IDB `D:\\gta6master\\build\\pc-modifier-analysis.i64`，ImageBase `0x180000000`，自动分析和 Hex-Rays 均 ready。反编译确认原路径包含 type-50/type-23 归属检查、最多 32 个 drive instance 检查、按实体池 generation 扫描共享车辆、目标值读回、外部覆盖让出、64 次失败停用和条件恢复；`0x180165440` 对 PC 内部代码位置做签名/调用目标校验。Scarlett 侧当前可复用证据覆盖通用组件表和已分析的 type-18 车辆状态，但不证明 handling 记录语义：现有目标分析没有确认 drive-handling record 的字段、类别 token `0xEDF48412` 的对应关系、跨车共享引用链或可匹配的目标路由签名。该缺口不是只缺 `+0xB4` 偏移，而是缺记录解析和所有权闭环；因此本轮不迁入刹车/引擎调校，不以一次性 Native 写入替代 PC worker。下一步要在 Scarlett IDB 中直接追踪目标车辆 handling collection 及组件消费者，若仍不能证明唯一归属与安全恢复则维持不迁入。没有 Victory/GTA6 运行目标用于模拟器读回。

2026-12-04 额外以 IDALib 只读核对 Scarlett 通用组件 getter 的直接调用点。`0x144E681D0` 在当前 IDB 中有 48 个代码引用、分属 46 个函数，调用点前 24 条指令范围内未找到 immediate component index 23；`0x1450572A0` 有 386 个代码引用、分属 371 个函数，调用点前 18 条指令范围内未找到 immediate index 12（唯一 `0x0C` 命中是 `and r8d, 0Ch` 位掩码，不是组件编号）。这是对通用 getter 调用点的窄范围筛查，不能排除其它 accessor 或间接构造 index 的路径。随后追踪到独立 type-12 accessor `0x144EC2D10` 和 Native `0xAD41E5E73182066B` 的写入链，确认其 payload 写点，但 payload 与 PC type-12 记录字段对应关系及完整恢复语义仍未证实。IDA 数据库以 `close_database(save=False)` 关闭，未保存目标 IDB。

本轮文档更新后以 `build/current-goal-verify` 完成 Windows x64 Release `ALL_BUILD`，GUI loader、CLI loader 和 DLL 均通过链接；CTest 的 `load_menu_and_unload` 与 `gui_loader_attach_and_detach` 2/2 通过。DLL SHA-256 为 `F18CF7E848BA5945B25D2AB3B1DE632ABA370B49724CE2401CAD9D3B6C10D0FC`。`cmake --install` 的隔离安装检查确认 PC 配置 xref、PC 修改器审查、Scarlett Native 分析和 handler 表均进入 `analysis/`。本轮只更新审查文档，没有 C++ 改动；未覆盖标准输出目录中正在使用的 loader/DLL。

随后补入 `veh.speed` 引擎动力倍率与 `veh.tune.reset` 的 PC 调用链说明。再次安装到隔离目录并核对副本与源码内容一致；该追加仅改分析文档，不改变已构建源码；`git diff --check` 通过。

### 车辆重建

- PC `spawn.veh.rebuild` 由 `0x18012D370` 提交给脚本循环，`0x1801302C0` 执行重建状态机，`0x18012D440` 获取并快照当前车辆数据，`0x18012DCD0` 完成新旧车辆切换和旧车删除观察，`0x18012CD70` 汇总结果。入口文案与检查分支拒绝非驾驶位/无当前车、有人乘坐的车辆、不能安全生成的车辆类别、未直立车辆、自有保存车辆、任务期间、位置或座位数据不可读，以及地面/道路状态不满足的情况。
- 读取旧车的 paint 和可复制 mod 后，状态机先找旧车旁边的净空区域，排队生成替代车，复制可读 paint/mod，并略过 tracker 与 wear state。任一步失败时保留旧车，并按失败阶段删除或保留新车。仅在新车创建、复制和放置流程完成后才安排玩家进入新车，并经游戏 deferred-delete 路由排队删除旧车。旧车删除还会读回状态，最多观察 3 秒；如果仍在场，日志报告删除未确认并保留新车，不把替代品称为完整重建成功。
- 当前 Scarlett `vehicle_spawn::Request` 能创建单一车辆并传入最多 9 个 32-bit recipe token，但 PC 重建所需的 paint 字段、车型 mod option 目录、tracker/wear 排除规则和旧车 deferred-delete 所有权流程尚未与该请求结构对应。现有的新车池差分确认、上车和解锁子状态只提供重建事务的部分组件，不能直接组成 PC 等价重建。
- **迁移状态：未迁入。** 需要先验证目标版 paint 读写 ABI/数据、车型 mod 全部可复制 token 与排除项映射、替代车净空检测及 deferred delete 的安全调用和读回，再实现“失败保留旧车”的完整事务。模拟器测试还需覆盖任务期间、非驾驶位、乘客、保存车辆、拥挤道路、复制失败和旧车删除超时。

### Mod 商店与自动驾驶

- `0x180169E30` 是目录生命周期状态机。它从车辆 component 30 的 `+0x2E0` 读取 kit id，通过 `0x180164800` 在游戏 image RVA `0x0AB56668` 的 kit 表中二分查找，再由 `0x180163CA0` 解析 kit 配置，最后进入 `0x18016A760` 生成接受的 mod、每个部件选项及性能选项目录。该状态机会按车辆/kit 变化重建并清理旧目录，最多每 5 秒检查缓存。
- `0x180162650` 是单项 fit/remove 状态机。它在记录 `+0x78` 缓存兼容性检查结果，在移除时要求选项 record `+0x19` 可拆，再验证当前槽位后提交 Native `0xF8D9720AB9633C40` 添加或 `0xBAF45734DD937C4E` 移除。fit 先调用 Native `0x2A3EF9B7C56C783A` 验证该车型是否接收此部件。异步操作保存时间戳和状态，目录回读后才完成。主菜单 handler `0x180162DB0` 也承载清洁与复制外观流程。**迁移状态：部分目标 ABI 已由 Scarlett IDB 静态确认，目录/UI 尚未迁入。** 目标版 handler `0x144A7E390` 将 `F8D...` 解码为车辆实体和 32-bit token，解析实体后转入 recipe-token fit helper `0x143D1E490`；`0x144A8CF40` 的 `BAF...` 调用 token remove helper `0x143D1E200`；`0x144A89070` 的 availability handler 返回 bool，并调用 `0x143817CB0` 按车型检查 token。目标版内部全局 registry 通过 count、offset array 和 token record 管理数据，token 位于 record `+32`，record `+25` 有可操作标志。仍缺少稳定的用户可见名称、性能/外观分类和 kit 目录等价关系，不能把 token 号列表冒充完整改装商店。
- 本轮重新通过当前 PC IDA 数据库反编译核对目录构造与操作状态机。`0x18016A760` 汇总“accepted mods”“parts”“named options”“without a readable name”和“performance parts”，并按车辆 kit、PC 游戏 mod list、part definition 和 part record 构造选项。它会从数据记录解析显示名称并区分性能项目，生成的目录行与本车状态绑定。`0x180169E30` 先验证车辆/kit 路由，再读取游戏 mod list 和 part records，读取失败会转入错误状态并清理已有目录。`0x180162650` 对 fit 检查是否已装、目标版本 availability Native 和车型兼容；对 remove 检查 record `+25` 可拆标志以及当前车辆列表中确实存在该 token，之后才提交 add/remove Native，并记录异步回调状态等待下一轮目录刷新。由此确认 Scarlett 侧仅枚举兼容 token 仍不足以重现 PC 菜单的选项语义、性能分类、移除限制和结果确认。本轮没有新增改装代码，避免向用户展示无法解释或无法确认结果的裸 token 操作。
- 对 PC `.text` 的 `extra` 字符串全局搜索只命中窗口额外字节字段、射击/视觉日志和天气名，没有车辆 extra 配置或 Native builder 调用点。Scarlett Native 表虽有 likely `SET_VEHICLE_EXTRA(0xADABD80B915ED8C2)`，但无 PC 对应功能、车型可用 extra 列表或状态 getter 证据，因此不把它记作本次 PC 修改器迁移项；如以后作为新增目标能力评估，仍需先确认 setter ABI、有效 extra id、布尔值语义及可读回状态。
- 进一步交叉分析确认 `0x143812A30` 不是简单的 registry 列表输出：它消费上游按当前 kit/车型生成的选项序列，按记录 kind 分支，筛选 `record+25` 可操作条目，并通过关联的选项记录处理显示/分组冲突；它还会构造用于当前载具 Mod 会话的选项列表。原生 add 路径 `0x143D1E490` 只按 token 找 registry record，并要求该记录 `+25 == 1`，随后交给 `0x143D1E560` 更新载具会话。移除路径 `0x143D1E200` 还会验证当前车型可用性和 Mod 组件状态。
- `sub_143817BC0` 从 Scarlett recipe token record 的 `+16` 关联对象 `+12` 读取同类 32-bit key；`sub_143812A30` 将它用于 option 分组与冲突过滤。它是内部关联键，没有对应到游戏显示标签。目标 image 的静态字符串搜索也没有找到 engine/transmission/turbo 等 token 标签。因此目前可以枚举候选并查询车型兼容，但还没有证据把 token 映射为稳定的显示名称、外观/性能类别或升级阶段。没有这些信息时，直接展示并批量提交数字 token 会绕过 PC DLL 的 kit 目录、选项分组与异步状态管理，当前仍不迁入 Mod 编辑 UI 或 `veh.mod.max`。
- 本轮使用 IDA 9.4 `idat.exe` 在 Scarlett `.i64` 的副本上恢复 Hex-Rays 伪代码，没有打开或保存源 IDB。对 `0x143816A70` 与 `0x143816C10` 的追踪显示，recipe record 的 `+44/+48` 与 `+60/+64` 是两组关联记录指针数组；helper 读取关联记录的 token `+32`，加入上游的候选序列。`0x1432EC820` 是数组/子对象复制路径，复制 `+44/+48`、`+76/+80`、`+92/+96` 所描述的计数与数据区。当前静态证据没有把这些字段连接到稳定显示标签或性能阶段。结合 `0x143817BC0` 只读取关联对象 `+12` 的 32-bit key，token 和关联记录目前支持兼容性、分组及会话构造，仍不足以生成可解释的用户菜单。
- 新追踪到 `0x143817A10` 是 `0x1432ECB40` 的调用者。它先按当前车辆 model id `vehicle+736` 在接受 recipe registry 中取可操作记录，再遍历该 record 的 `+76/+80` 子对象，根据每个子对象的关联 id 与调用方提供的六字节选择 mask 过滤候选；最后将子对象中的 recipe id 与已选候选对照后送入输出集合。这是受当前车型与现有选择影响的候选过滤路径，未出现本地化文本查询。IDB 的字符串索引检索 `engine/transmission/turbo/vehicle part/recipe/performance/upgrade` 未找到可对应 catalog 行的显示标签，命中项是 `engineSettings_*`、渲染器 `alphaTransmission*` 等无关字符串。该结论进一步说明缺的是游戏运行时资源或字符串-key 到 UI 文本的关联链，单靠静态 recipe token 表不能恢复 PC DLL 的车型改装菜单。
- 目标 Native `SET_VEHICLE_PRESET`（`0x6641A3E95C5A9BCF`）的 Scarlett handler `0x144A7E950` 将 `Entity + uint32` 交给 `0x144ABD8E0`，后者调用通用 Mod 会话 helper `0x143815BE0(vehicle, 0, token, 0)`。这说明它进入 token/recipe 操作路径，不能仅按公开 Native 名称解释为“设置车辆预设”。PC 的 `veh.mod.random` 由 `0x18015CD00` 注册并在 `0x180166ED0` 消费，但当前证据未把其随机选择、排斥规则和状态回读对应到该单 token 调用。**迁移状态：暂不把此 Native 接成随机改装按钮。** 仍需恢复 PC 随机选择目录与每车型可用项的对应关系，或验证游戏自身的随机 preset 业务语义。
- `veh.mod.max` 在 `0x180168990` 注册为一次性性能升级。说明明确列出发动机、变速箱、涡轮/机械增压、进气/空气滤清器和电动机，并按当前车型支持情况逐项选择最高阶段，再维修车辆；个人车辆会把改装保存进游戏进度。操作依赖车型 kit 与被接受的部件目录，不只是通用 mod type 循环。Scarlett 表中对应的 token 型添加/移除 Native 仍为 likely 且没有确认的完整目录/兼容性 ABI，因此尚不能据 PC 逻辑直接迁入。
- 自动驾驶配置 `veh.autopilot` 的描述要求地图 waypoint，速度调节为 20–150 km/h、默认 60 km/h；配置记录位于 `0x18003E140`。主 tick `0x18003C110` 验证当前驾驶员、道路载具、玩家状态、活动 waypoint 和任务数据，任务提交 helper `0x18003E370` 最终调用 PC Native `0x9A6288581D5D55D0`。PC Native builder 的入参顺序可从 `0x1800985E0`、`0x180098650`、`0x1800985C0` 和 `0x180098610` 确认：玩家 Ped GUID、载具 GUID、waypoint Vector3、缩放后的行驶速度、uint32 `0`、uint32 `0`、uint32 `786603`、以及两个常量 float。速度参数直接读取 `xmmword_180505AA0 + 0x0C`，除以 `dword_1801FE568` 后传入。waypoint 向量取自同一全局的前 12 字节。主循环 `0x18003B540` 在角色变化、离车、接管、车辆 10 秒未起步、无法读到路点等情况下停用，并按移动距离或速度变化重新发任务。关闭流程 `0x18003E950` 会先经 `0x18003E630` 验证 Ped 的 component type 70、任务对象和车辆记录仍相符，再分别调用 Native `0x7283AAD6EBE439B3(vehicle)` 与 `0xE9500D321E10C3ED(ped, false)` 清理车辆与角色任务，若任务数据不可读最多保留 5 秒并重试。Scarlett 目标 handler `0x1444C9120` 解包两 Entity、waypoint Vector3、速度和选项并转给 `0x1444DA850`。目标 worker 读取 `+0x38` selector 到 `r15d`、`+0x40` option word 到 `r14d`，候选执行 `option | 0x400` 后 `cmp selector, 2; cmovne r8d, option`，所以 `0x400` 仅在 selector 为 2 时保留。PC builder 使用 selector 0、option 0，第三个整数 786603 (`0xC00AB`) 则复制进独立任务字段；此前把它解释为变成 `0xC04AB` 是对条件 move 方向的误读，现已更正。目标 Native 名称与其它 option 位仍未知。两个目标清理 handler 分别接收 Ped+bool 与 vehicle-only；vehicle 清理 worker 会读取当前车辆任务对象并检查内部状态位，但 Native 参数中没有提交时返回的任务对象身份。**迁移状态：未迁入。** 目标任务提交、参数变换与通用清理路由已由 SHA 匹配 PE 静态证据确认，但还不能证明清理只作用于本工具创建的任务；仍需确认任务所有权、其它 flag 语义及模拟器启停/用户接管效果。

### 载具座位操作范围

- PC `0x18012E550` 是载具生成后的上车路径：验证玩家未倒地、目标车仍有效且驾驶座空闲，再提交驾驶座 `-1` 的 `SET_PED_INTO_VEHICLE`，之后检查游戏是否完成上车。配置项对应生成流程的 `spawn.veh.inside`。**迁移状态：未使用。** 菜单的生成流程由游戏自身让玩家入座。
- 对 PC 配置区的 `seat` / `veh.seat` 检索没有发现独立的当前载具换座配置项。现有证据只支持“生成后进入驾驶位”，不支持增加任意乘客位切换菜单。

### 载具扶正

- PC `veh.flip` 先读取当前方向，拒绝不可读方向及已基本直立的车辆，再调用 `SET_ENTITY_ROTATION`，设置旋转顺序 2，最后一个布尔参数为 false，并再次检查方向数据是否可读。
- 当前目标版 setter handler `0x143C14D00` 确认参数布局为 Entity、16-byte Vector3、32-bit rotation order、bool；getter `0x143C0A7B0` 返回 16-byte Vector3。gta6master 的扶正不使用这两个 Native，而是调用 `SET_VEHICLE_ON_GROUND_PROPERLY`。
- **迁移状态：代码已更新，目标 Native ABI 静态确认；方向单位、1° 容差的适用性与模拟器实际效果仍待运行验证。** 目标版 getter 在 Native 表中 confidence 为 likely，运行时 readback 是当前确认关口。

### 武器 Full Auto

- 配置键 `wep.fullauto` 在 `0x180175250` 注册，菜单快照由 `0x18017FD60` 写入 `dword_180D0136C`。WeaponFx 周期入口 `0x180178730` 先验证玩家触发逻辑、`[CWeapon+0x28]` 与 `[record+0x74]` 的 bit-test 形状；只有这三处机器码签名和调用路由互相吻合，才把 route 状态置为 proven。校验失败会以 `route REFUSED` 拒绝功能。
- 更新函数 `0x18017B1C0` 经 `0x180182230` 解析当前手持武器及记录，检查武器对象、数据记录和复制 flags 的交叉一致性。只改写 weapon data record `+0x74` 的 32-bit bit 1。原本已自动的武器不修改，bolt/pump action 由另一组记录 flags 排除；进入写入前用受检页面写权限检查，之后立即读回 bit 1。数据记录 flags 与 weapon data 副本不一致时保留原值。
- 它保存 weapon record 地址和 weapon key。切枪、关闭设置、路由失效或卸载时，`0x180182AC0` 先验证 record 仍属于同一 weapon，再确认当前 bit 1 仍由功能置位后清除；记录身份变化或游戏已清掉该位时，不尝试写回旧地址。
- 效果通过实际开火验证，而非只读 flags。`0x18017B1C0` 监控持有开火输入期间弹匣弹数变化，`0x180179370` 等至少 600 ms 后判断是否有 3 发以上变化。连续 5 次仅射出 1 发会调用关闭/恢复路径并将该会话状态置为 refused；成功时记录 full-auto confirmed。连续 64 次读失败也会停用本会话功能。
- **迁移状态：未迁入。** 这个开关不是 Native 路由，依赖 PC 构建的 CWeapon/weapon record 对象布局、PC 代码签名和输入检测路径。虽然项目有通用受检内存访问器，但当前 Xbox/Scarlett 目标没有同一对象布局和 bit-test 路由的交叉证据。不可把 PC 偏移 `+0x74` 直接写入 Scarlett 武器对象。当前可复用的是它的迁移原则：记录身份核验、保留原值、写后读回、切枪条件恢复及真实开火效果验证。

### 非致命模式

- PC 配置键 `wep.nonlethal` 和 `wep.nonlethal.mission` 在 `0x1800FFBA0` 注册。说明文案区分普通敌人和任务敌人，任务敌人默认保持原有致死行为，只有第二个选项启用时才纳入非致命处理。
- 启用前 `0x1800FE630` 验证损伤记录 accessor、生命上限读取器、`can-die` gate 及 `SetHealthState(+0xA8)` 写入函数的代码签名与调用关系。`0x1800FEDB0` 进一步验证引擎 Dying decision 函数、`IsDead`/health getter/`SetHealth` 路由、mission-entity 检测及健康钳位代码；任一路由不符就拒绝开启。
- `0x1800FD860` 在确认上述路由后，对 Dying decision 安装 5-byte `mov edi, 5` detour。周期状态跟踪扫描附近实体，只登记经实体/损伤记录身份核验的敌方角色，记录模型/实体/损伤对象身份与原生命状态。任务实体是否纳入由 `wep.nonlethal.mission` 控制；任务期间倒地状态还会参与筛选。
- `0x1800FD080` 只对跟踪对象执行 health-state 读回；当状态为 knocked-out 且生命不大于零时，通过已验证的 PC `SetHealth` body 给予最少 1 点或最大生命的 5% 生命，并重新读取生命和状态确认。管理路径周期检查跟踪实体，离开范围/死亡/身份变化时释放；若标记对象进入 dying health-state、hook 被其它代码修改或 detour 线程不符，`0x1800FD590` 会关闭本会话功能并移除 detour。卸载函数 `0x1800FFEB0` 在 script hook 清理阶段移除 detour 并释放关联状态。
- Scarlett 可调用的 `SET_ENTITY_HEALTH` 只能改变数值生命，已分析的目标 component type 68 更新路径没有提供等价的 dying-decision 拦截和 PC health-state `+0xA8` 状态路由。数据库中的 `SET_PED_CONFIG_FLAG` 也未证明可代替这个事务。将单次加血或配置 flag 暴露成“非致命”会漏掉任务敌人过滤、状态跟踪、自检和 detour 清理。
- **迁移状态：未迁入。** 这是依赖 PC 引擎死亡判定 detour 的复合功能。Scarlett 没有已确认等价死亡拦截点/状态记录，也没有经目标代码签名保护的 hook 安装与退出路径。要迁移必须先在目标映像恢复完整的死亡判定/状态更新链与任务实体来源，再验证 detour 安装线程、恢复、游戏冲突和卸载时机。PC 地址和字段不可复制到目标映像。

### 获取武器时的弹药数量

- PC 武器菜单注册 `spawn.wpn.give`、`spawn.wpn.pick`、`spawn.wpn.type` 和 `spawn.wpn.ammo`。界面读取可配置数量，并在获取预览中显示武器名与弹药数；投掷类武器预览上限为 99，其他武器上限为 999。此功能控制获取时的数量，与单独 `wep.refill` 当前武器补弹不同。
- Scarlett 的目标请求解析器 `0x14192DA80` 按数量模式计算最终发放量并写入库存请求 `+0x74`。单件武器路径把该数量传给 `0x142EE4C60` 库存事务。gta6master 固定提交 999 发，Explosives 分类为 99 发。
- **迁移状态：数量请求已接入，目标事务字段与模式计算有 Scarlett IDA 证据；逐武器库存增量仍需模拟器读回。** 爆炸物分类的 99 上限依据 PC 投掷物预览与当前 catalog 分类设置，游戏是否对每个条目施加相同上限尚未验证。这里的请求结构 `+0x74` 是库存事务数量字段，与上节 PC weapon data record 的 `+0x74` 完全不同。

### 无限弹药与无需换弹

- PC 武器卡分别注册 `wep.ammo`、`wep.noreload` 和一次性 `wep.refill`。主菜单配置字符串还把 `cheat.ammo.inf` 描述为“弹药不耗尽”，把 `cheat.ammo.noreload` 描述为“弹药不耗尽且无需换弹”；不能将两种持续开关合并成一个等价行为。
- gta6master 目前暴露单个“无限弹匣”开关，调用 Scarlett handler VA `0x144A90C30` / hash `0x494358BE0455E1F9`。目标 handler 转入 worker RVA `0x04AA0800`（VA `0x144AA0800`），该 worker 解析当前 Ped 的 inventory component `+0x44E` bit 0 和当前 weapon component `+0x15D4` bit 11，并根据 toggle 一起更新。项目关闭时分别保存并恢复原位，因此实现保留了游戏启动前这两个标志可能不同的情况。
- 目标 Native 名称和公开参数语义仍是 unnamed；静态代码可以确认两个目标标志随同一次 `{Ped, BOOL}` 请求被写入，但无法证明它们分别实现 PC `wep.ammo` 与 `wep.noreload` 中的哪一种行为，也没有单独只控制其中一位的已验证 setter。**迁移状态：单一“无限弹药/弹匣”操作已接入并按目标标志恢复；PC 两个独立选项尚未分别迁入，也没有在本机模拟器验证是否仍需换弹。** 不新增第二个视觉开关去重复调用同一 Native 冒充独立功能。
- PC `wep.refill` 是当前武器的一次性补弹。目标 refill handler `0x144A8CA20` 接收 Ped GUID 并返回 bool。**迁移状态：未提供。**

### 无限消耗品

- PC 配置 `inv.consumables` 的状态由 `0x18006BD60` 维护。功能启用或侦测到 inventory owner/角色变化时，它从当前库存基线重新建立堆栈集合，并保存 item key 与基线/已补目标数量；周期路径比较同 key 堆栈的当前数量，统计一次性下降数量、将可用数量回补到保存值。若多组 stack 同时下降，PC 将其视为加载或库存整体变化，重建基线而不补充。项目在连续读到库存空页时放弃相应条目，单个堆栈连续三次请求没有空间/被拒绝后停止该堆栈回补。关闭时清理跟踪集合，不会把已消费物品重新改回更早存档快照。
- 该功能使用 PC 自身 AddItem 事务路径 `0x18006DC60`，对 item key、请求数量和游戏 AddItem 调用点做代码签名检查，再提交增量并等 inventory snapshot 回读。它不直接把库存内存计数写成初始值；补充请求提交后会以实际缺少量补充，并按读取到的最新持有数量更新状态。
- Scarlett Native `_SET_INVENTORY_ITEM_COUNT(0xEE189281A02E1E0F)` handler `0x144A90910` 解包 Ped、32-bit item key、int32 count 和额外 int32。worker `0x145BEBE90` 检查 catalog root 的 count/offset registry 并要求 item record `+25 == 1`，然后转入 `0x141DE4920`；后者以当前 inventory count helper `0x140D15860` 读数，再按与目标 count 的差量提交游戏 Add/Remove inventory transaction。Registry entry record `+32` 存放 32-bit item key，理论上可迭代候选 item，但 `+25` 只代表 setter 接受该项，不证明类别是 consumable。
- 新发现的 unnamed count getter `0xAA86B93EC62DDFCE` handler `0x144A84F50` 解包 Ped 与 32-bit item key，再调用 `0x145E8BEC0`，并将当前库存数量作为 32-bit 结果写入 Native return slot。此项提供了静态 count-readback route，尽管 handler TSV 的名称/返回标注仍是 unnamed/Any。setter 仍无可用提交结果读回；还需依据 getter 轮询目标数量，并确认事务完成超时/角色切换语义。
- 修正前文宽度记录：Scarlett item key 是 32 位，先前写作 64 位有误。完整 PC 无限消耗品仍未迁入，原因是目标 registry 缺少已确认的 consumable 类别语义，且尚未将目标 setter/getter 与库存枚举接成安全异步事务。
- **迁移状态：未迁入。** 目前没有 Scarlett 上能生成与验证 consumable item key 的全量库存遍历器，也未确认哪些 catalog record `+25` 项属于 PC 的 consumables。实现还需要角色/库存 owner 变化重新基线、逐项 count readback 和请求完成/失败处理。不能对武器或任意 item key 泛化地周期补量，避免给非消耗品或任务物品重复改计数。

对 Scarlett IDB 的 read-only string scan 只找到 `ItemName` / `ItemRecipe` / `ItemFlg` 等 Scaleform/schema 字段名和 XStore consumable fulfillment/balance API 字符串，没有 baked 的 PC 风格 `CONSUMABLE_` item label 列表。运行时 registry 可能仍由游戏资源填充名称/类型，这个扫描不能证明不存在动态分类；它说明静态字符串不足以给 `+25` catalog entries 做 consumable 分类。本轮以函数 xref 再确认数量 getter handler `0x144A84F50` / hash `0xAA86B93EC62DDFCE` 返回 int32，补充到目标 Native 文档。

### WeaponFx 的伤害、精度与镜头后坐力

- 伤害倍率路由由 `0x18017DBC0` 通过签名定位 damage-table getter，并解码静态表、guard、alternate table 和 selector vfunc。只有多个指针与边界检查通过才置 route proven；查找失败或解码异常会禁用整组 damage rows。配置触发及表读写 worker 分布于 `0x180178120` 及 WeaponFx 周期更新路径。它修改的是武器伤害表项，当前 Scarlett handler 数据没有与之对应的已确认通用 Native 原型。
- No spread / No recoil 共用 accuracy-record 路由。`0x180174350` 按当前武器解析记录，读取 spread、base 与 recoil maximum 并交叉检查记录身份；读取连续失败 64 次会关闭这组功能。它保留原始值并检查游戏是否自行修改，只有数值仍由功能控制时才在关闭/换武器时恢复。效果涉及武器精度记录字段，不能从 PC 偏移推断 Scarlett 记录布局。
- 镜头后坐力另走相机 shake 元数据路由。`0x18017E600` 校验签名、ammo 路径的 `+0x94` 以及 CWeaponInfo `+0x22C/+0x230` 路径和 shake hash-map/store 结构；日志明确 null shake 会跳过。其数据模型是 PC 构建的相机元数据与 weapon-info 记录，不等价于只关闭一次 Native camera shake。
- **迁移状态：未迁入。** 这些功能的配置和状态机可以移植，游戏写入目标却依赖 PC 的内部 damage table、accuracy record、CWeaponInfo 和 shake store。当前目标缺少相同布局与路由自检证据，Native 表也没有足以替代这套读写的已确认 handler。后续只有在 Scarlett 侧先建立独立版本验证和字段读回，再考虑做同一用户功能。

### 夜视和热成像

- PC CameraFx 初始化 `0x18016F5C0` 注册 `cam.nightvision` 和 `cam.thermal`。夜视状态由周期 worker `0x180173B90` 从配置读取并写入 `dword_180CE5F08`；它依赖 PC visual 路由状态，并与 timecycle modifier 的可读性/当前图像路由一同更新。PC 的夜视并非此处可见的通用 Native 按钮，具体显示效果由 PC 自身 visual effect 路由控制。
- 热成像只有菜单元数据和配置注册。刷新函数 `0x180173890` 在初始化调用或配置值变为开启时都会将 `cam.thermal` 清为 0，并写回“关闭”状态；当前 PC DLL 没有留下可启用的热成像路由。因此它不计入本 build 的实际可迁移功能。
- Scarlett Native 清单没有已命名确认的夜视/热成像 setter，也未发现目标 camera/timecycle record 的对应路由。**迁移状态：夜视未迁入，热成像在 PC 当前构建中已停用。** PC visual modifier 记录和效果字段均不能直接套用到 Scarlett。

### 通用镜头抖动关闭

- PC CameraFx 路由入口 `0x180027900` 校验两个停止抖动 Native 路由，hash 分别为 `0x6F049A061F21BC2D` 和 `0x06AE570AB66D82EB`，并检查两个 shake gate 测试最终解析到同一个状态字段。路由不符时功能拒绝启用。
- 开启路径 `0x1800295A0` 先保存 camera-shake gate 原字节，再经内部 setter 清除此 gate，并调用两个停止 Native 清除当前 gameplay/script shakes。关闭与卸载路径 `0x180028E40` 恢复启用前的 gate 字节。此功能覆盖通用镜头抖动来源，与 WeaponFx 按当前武器修改 CWeaponInfo shake 元数据的后坐力选项是两条独立路径。
- Scarlett Native 表未列出上述两个 hash，也没有目标版 gate 字段及其 setter/query 的版本匹配证据。不能仅迁移“停止当前抖动”调用来声称持续关闭效果。
- **迁移状态：未迁入。** 等目标版找到对应停止调用与 gate 状态，并完成状态读回、脚本镜头冲突处理和卸载恢复后再实现。PC 字段地址或布局不用于 Scarlett。

### 第一人称头部相机与第三人称配置项

- PC 注册器 `0x1800564A0` 将 `cam.firstperson` 注册为动态开关，把 `cam.thirdperson` 注册成类型 3 配置值；第三人称键的字符串 xref 只有这个注册器和菜单显示文本，没有状态循环、worker 或游戏写入点，故在这个 PC DLL 中是未消费的配置元数据，不能算作实际第三人称功能。
- 第一人称开关由周期状态函数 `0x180056720` 读取并传给 `0x180029160`；该 setter 只在 CameraFx 未拒绝时更新启用位。已确认的调度调用来自 `0x18009A1D0`。实际 worker `0x180026E50` 还要求玩家/游戏状态和脚本对象有效，游戏窗口在前台；暂停、角色/镜头状态异常时会让出视图。持有带瞄准镜部件的武器并进入瞄准时也会暂停该效果。
- PC worker 从玩家对象读出身体位置，并经位置 accessor 得到头部位置，只有三轴头身偏差均小于 3 米才接管 view。它锁定缓存的偏差向量，调用 `0x18002A280(4)` 安装经过 24 字节预期指令检查的 view detour；随后用视图确认计数检查“视图由角色头部构成”。连续 64 次失败读写、5 秒内未确认、接管失败或游戏/镜头状态改变都会停用或暂停。这里的“第一人称”是 PC DLL 基于自有 viewport detour 的 trainer head camera，不是一个单独 Native 开关，也不等于游戏原生第一人称相机。
- Scarlett CAMERA handler 表目前只有 `0xA7D6A859FDAD2D4A` 与 `0x7A22D9359FD97A42` 两项，数据库置信度均为 `guess`、参数均标作 `int mode`、返回 Vector3。没有已确认的 target view takeover、head-position camera builder、view-source readback 或相机恢复路由。这两个向量候选不足以替代 PC 的 detour、持续 viewport 验证和失败恢复。
- **迁移状态：第一人称头部相机与第三人称均未迁入。** PC 第三人称配置在当前构建中没有活动行为；PC 第一人称实现依赖版本特定 viewport hook，而 Scarlett 没有对应受检接管和读回链。不得将猜测 CAMERA 向量 Native 作为可用相机模式按钮。

### HUD、FOV 与自由相机

- CameraFx 总路由 `0x180027900` 汇总 `noshake`、`hidehud`、`freecam` 和 `fov` 四个子路由，并记录 shake gate、gameplay/script director、stop-all shake、HUD request、FOV detour、cache、viewport 和 rendered-camera 路径。该汇总在每个功能启用前验证对应机器码/Native 调用形状；单个子路由失败时以 `feature %d REFUSED` 拒绝该项。
- HUD 路由逐项校验 hide-HUD Native handler、请求调用点和代码签名。菜单说明限定效果为隐藏游戏自身 HUD。静态日志显示关闭时发送 HUD request off。它不是隐藏整个 ImGui trainer 界面。
- FOV 使用相机 view detour，并通过 cache、viewport 和 rendered-camera 路径核验并改写游戏渲染帧中的视场参数。卸载日志逐帧统计改写与跳过帧，随后移除 detour。当前证据表明这是 PC DLL 的视图渲染路径，不是一个菜单 Native setter。
- 自由相机由 `0x180025AA0` 的周期 worker 驱动。开启流程要求本会话曾观察到开关为关闭，拒绝直接从持久化开启状态启动；运行时检查玩家角色、倒地状态、控制权和游戏相机是否夺回镜头。它在自由相机期间保持角色或载具静止，并持续验证 viewport 是否实际采用请求相机；游戏连续夺回镜头时停止。关闭路径通过 Native 请求解除对已记录 Ped/车辆的保持，再读回保持状态，并清除实体 GUID、角色/载具类型及快照字段；异常时记录释放失败。日志记录已显示帧数和释放结果。
- Scarlett handler TSV 没有 FOV setter、HUD hide request 或相机 director/viewport 控制的 confirmed handler。当前未发现与 PC FOV detour、freecam 周期状态和实体保持事务等价的目标路由，因此不把 `CREATE_CAM` 类似名称或通用摄像机 getter 当成可移植实现依据。
- **迁移状态：均未迁入。** HUD、FOV、自由相机各自有独立的 PC 版本检查和清理要求，不能由通用 stop-shake 路由替代。下一步必须在 Scarlett 映像确认相机与 HUD 的目标调用链及生命周期，并建立目标版 view/readback 与恢复验证。

### 人物 ESP、游戏高亮与世界 ESP

- PC 人物 ESP 的逐帧入口 `0x18004BDF0` 由 `0x18005E7D0` 调度，先检查游戏/渲染状态，再遍历快照中的 528-byte Ped 行。它跳过 invalid/loading 等状态，必要时刷新实体位置和骨骼坐标，按 enemy/friendly/neutral/police/gang/companion 等分类调用 `0x1800B0920` 检查 profile 启用项、类别开关与最大距离；对世界点和骨骼点调用 `0x180055A20` 做矩阵投影，再由 `0x18004B600` 绘制骨架、`0x18004D570` 绘制边框/距离/名称等信息。该投影 helper 读 PC 相机矩阵和 viewport，做正向深度与屏幕边界判断，不是 Scarlett Native。
- 人物 ESP 的 `esp.*` 配置同时含显示开关、最大距离、淡化、线宽、骨骼和颜色等设置。`0x18004F810` 注册大部分用户选项，`0x1800A8A10` 组合当前 profile 中的显示参数，`0x18004BDF0` 才是实际逐帧绘制路径；`esp.chams` 是另一条依赖游戏自身 focus/highlight 机制的选项，PC 菜单说明列出 enemy/police/friendly 类别、距离限制和关停时移除本工具添加的 highlight。它不等于普通 2D ESP，也不是隐藏实体。
- 世界 ESP 配置注册函数 `0x18019FF70` 依据目标类别动态生成 `wesp.*.dist`、`wesp.*.col` 等距离和颜色键；`0x18019FE50` 每次状态刷新读取 22 类可见开关、范围和颜色。`0x18019FDA0` 把类别索引 0–3、10、18、20–21 归到 Items，5–6 归到 Things to find，8 为 Animals，9/16 为 Vehicles，17 为 Script lists，19 为 Objectives，其余归到 Places。世界标记绘制主入口 `0x1801908E0` 汇总 `0x180191DE0`、`0x1801929A0`、`0x1801916C0` 等类别渲染器。`0x1801929A0` 刷新带共享锁的 marker 快照，要求缓存年龄不超过 1.5 秒，逐条检查类型开关、最远距离与屏幕投影，再通过 `0x180192300` 绘制；其中能看到 Objective、Cash、车辆占用/锁定、Tracker 和发动机百分比等标签路径。WESP 配置含 marker 样式、拥挤标签合并、22 个类别及相应颜色/距离；键或 UI 描述本身不说明该类别一定有目标版数据源。
- Scarlett 侧目前的 Native 表确认 `GET_ENTITY_COORDS(0x6C660BB25792A0F9)` 返回 Vector3，`GET_ENTITY_TYPE(0x5B994B1F68096953)` 仍为 likely，`GET_PED_BONE_COORDS(0xBF1794B1E83F8039)` 是 guess；相机 namespace 仅有两条 `int -> Vector3` 的 guess 项。当前没有已确认的 world-to-screen Native、渲染相机 view-projection 读回或 Ped/pickup/world-marker 枚举器。项目可用的 D3D11/ImGui overlay 只画固定位置的速度/发动机状态，没有实体投影或目标分类；目前已经验证的 Scarlett 池扫描范围是载具池，不能据此套用 PC 的 528-byte Ped 行或世界 marker 记录。
- **迁移状态：人物 ESP、游戏高亮和世界 ESP 均未迁入。** 可复用的只有目标 Entity 坐标 Native、现有载具池快照模式和 ImGui 绘图基础。迁移前仍需从 Scarlett 对应映像确认相机矩阵/屏幕尺寸关系、Ped/对象池身份与变化检测、各目标数据类别和逐项屏幕读回，再按单一类别搭建只读绘制流程；不得把 `SET_ENTITY_VISIBLE` 的 guess 用作 highlight，也不得使用 PC 地址/stride。

### Aim、Silent/Magic 与游戏锁定距离

- PC `aim.*` 的配置读取器 `0x180018F00` 每轮采集 enabled/key/method/bone/priority/smooth/FOV/sticky/team/max-distance/visibility/downed/predict 设置，并以共享状态交给线程 worker。独立线程入口 `0x18001BF30` 在脚本 tick 与 render-pull 之间传递状态；配置和状态字符串明确列出 Mouse、Memory、Silent、Magic。Mouse 使用 `SendInput`，并按相机是否实际跟随鼠标位移读回确认；Memory 要先证明目标版 PC camera director、相机读取和请求 Native 的机器码/参数形状，再逐相机帧核验 heading/pitch 是否跟随请求。检测到控制器时会改用 Memory，避免虚拟鼠标与摇杆输入争抢。
- 目标筛选 helper `0x180017550` 遍历 PC 本地 528-byte Ped 快照行，最多处理 512 个候选；会排除无效/加载中/玩家自身和部分实体类别，按 downed/team/同组条件、最大距离、FOV 投影距离和选中骨骼点过滤，再依 priority 排序并支持 sticky 目标。它通过屏幕投影矩阵判断 FOV 区域；当前 tick 没有骨骼时会回退到人物 box point。该行格式是 PC DLL 自己构造的快照，不是可复用的游戏 ABI。
- Silent/Magic 与 Mouse/Memory 的相机转向不同：它们要求 PC 枪弹路由和逐发射击 detour 通过签名检查，辨认本地玩家射击，再将子弹方向重定向至已选目标；Magic 还要求证明近距离 muzzle-wall 检查的距离 gate。shot helper `0x18001AA00` 按实际命中/目标生命变化累计反馈，失败或无法把 shot shooter、muzzle 和 bullet record 配对时会关闭相应路由；清理路径移除 detour。预测路径还以实测 bullet speed 和目标移动记录估算 flight time，若预测误差未持续优于静止目标则关闭 lead。PC 自身文案说明 Silent/Magic 不改变其他角色子弹，近身爆炸有距离保护，空射不触发。
- `aim.lockrange` 是另一个 PC 内部功能：`0x180016B20` 在 `0x18001BF30` 周期内检查 targeting-difficulty selector 与多段 lock-on modifier 的版本签名，保存并调整六个 modifier，观察游戏外部覆盖后按条件再应用，卸载时恢复仍归本功能管理的值。它不是 aimbot 的 `aim.maxdist`。配置键 `aim.kr`、`aim.kr.radius`、`aim.trigger` 在当前配置 xref 索引中只有静态数据表引用、没有可归属的行为函数，因此暂列为未证实活动项。
- Scarlett 当前 Native 表中 `GET_ENTITY_COORDS` 是 confirmed，但 `GET_PED_BONE_COORDS` 仍是 guess；没有已确认的 target camera rotation read/write、Ped 候选池和骨骼映射、LOS/可见性判断或玩家射击事件/子弹方向 detour。两个 `CAMERA int -> Vector3` 行也仍为 guess。项目的 D3D11 overlay 没有 world-to-screen 或游戏输入 hook。
- **迁移状态：Aim、Silent/Magic 与 PC lockrange 均未迁入。** 现有目标证据不能复现 PC 的目标选择、相机写入、每发射击归属、命中反馈、detour 拆除或 modifier 条件恢复；只添加 Native 按钮、以实体坐标冒充骨骼目标或把 PC offsets 用到 Scarlett 都不构成迁移。若目标版后续提供可验证的 aim point、相机 reader/writer 与 LOS，可先单独评估只读目标选择，再独立验证镜头转向；Silent/Magic 仍需目标 shot route 和可回滚的本工具 detour。

2026-12-04 经 PC IDA MCP 复核 camera view 路由：`cam.thirdperson` 只在 `0x1800564A0` 注册并出现在菜单文本，没有活动消费 xref；`cam.firstperson` 的状态循环 `0x180056720` 调用一个受 CameraFx 状态门控的开关，`0x180026E50` 在头/身体坐标可读、偏差小于 3 米时安装经指令签名校验的 viewport detour，并按游戏焦点、瞄准镜、镜头接管和连续读写失败让出/停用。目标 Scarlett 相机表仅有两项 mode→Vector3 且 confidence=guess，没有相机接管和视图读回证据；不迁移相机功能。本轮仅补充 PC/目标证据，不改 C++。

2026-12-04 继续用 PC IDA MCP 追踪 ESP/WESP 绘制路由。人物 ESP 从 `0x18005E7D0` 到 `0x18004BDF0`，逐行遍历 Ped snapshot 并经 `0x180055A20` 投影、`0x18004B600/0x18004D570` 绘制；WESP 的 `0x18019FE50` 刷新 22 类配置，`0x1801908E0` 汇总实体/marker renderer，`0x1801929A0` 对共享锁 marker cache 做 1.5 秒新鲜度、类别、距离和投影检查后绘制 Objective、Cash、车辆锁/占用、Tracker、发动机状态等标签。目标 TSV 仅有 Vector3 坐标 confirmed、Entity type likely、Ped bone coords guess，没有 confirmed 投影 Native/相机矩阵，也未验证 Ped 和世界 marker 池。现有 D3D11/ImGui overlay 只支持固定位置速度表，故本轮记录迁移缺口，没有把 PC snapshot、projection 或 marker stride 套到 Scarlett。

2026-12-04 继续从 PC IDA MCP 跟踪 Aim：`0x180018F00` 汇总 aiming 配置并交给 `0x18001BF30` worker；相机初始化 `0x180017EF0/0x1800186C0` 验证 camera director、读写 handler 和调用形状。`0x180017550` 对最多 512 个 PC Ped cache 项按类别、FOV、骨骼 point、距离、优先级与 sticky/LOS 条件筛目标；Mouse/Memory 分别以鼠标输入和相机请求工作并做相机运动读回；Silent/Magic 依赖射击函数签名/逐发归属 detour、Magic muzzle-distance gate 和实际命中/生命变化反馈。`0x180016B20` 另外管理并在 unload 时条件恢复六段 lock-on modifier。Scarlett 仅 `GET_ENTITY_COORDS` 是 confirmed，Ped bone Native 为 guess，当前缺 target camera read/write、LOS、Ped 池、射击事件与相应清理路由。分析已写入迁移边界；本轮无 C++ 变更。

2026-12-04 继续审计 CameraFx：从 PC IDA 入口 `0x180027900` 核实 stop-shake 路由与 gate 字段一致性检查，从开关入口 `0x1800295A0` 和 cleanup `0x180028E40` 核实保存/恢复 gate 及清除当前 shake 的调用顺序。Scarlett Native handler 表缺少两个 stop-shake hash，未发现可据此复用的目标 gate route，因此未新增 GUI 控件。静态对照已写入本节与迁移门槛表，尚未运行模拟器，目标端功能仍未实现。

2026-12-04 扩展 CameraFx 静态覆盖：PC IDA 路由汇总 `0x180027900` 明确包含 hide-HUD、FOV detour 和自由相机子路由。结合 `0x180025AA0` 与其日志/检查分支，记录了自由相机的会话启动门禁、角色/镜头接管检查、实体保持、viewport 读回、连续失败退出和释放清理；HUD 仅针对游戏 HUD，FOV 则通过 PC rendered-camera detour 更新。Scarlett handler TSV 没有相应的 FOV/HUD confirmed route，现有目标摄像机 guess 不足以证明这些行为可移植。本轮仅完善证据矩阵，没有添加控件或改动 C++。

2026-12-04 从当前 PC IDA MCP 的字符串缓存重新提取 14 个命名空间前缀，共 407 个配置键，并逐个查询 xrefs，生成 `analysis/pc-config-xrefs.tsv`。索引保留地址、xref 类型、调用者函数和引用点；407 行中 155 行没有 IDA 可归属的函数，xref 全部未截断。由于配置字符串引用通常被 IDA 标成 data xref，这份索引只作覆盖审计入口，不把字符串存在或数据引用视作活动功能证明。将索引加入 CMake 安装清单。Windows x64 Release `ALL_BUILD` 成功，CTest 2/2 通过；隔离安装包含三个分析文件，TSV 与 PC 分析文档的安装副本哈希逐字节一致。DLL SHA-256 为 `F18CF7E848BA5945B25D2AB3B1DE632ABA370B49724CE2401CAD9D3B6C10D0FC`。本轮无 C++ 变更，也没有 Victory/GTA6 运行目标。

2026-12-04 继续从 PC IDA `0x1801A6E90` 核实 `wld.emptystreets` 的 Ped/车辆人口 cap 保存、置零和恢复路径，并从 NPCFx 菜单文案与自检/清理日志补齐 `wld.freezenpc` 的实体排除、池变化跟踪和逐实体释放约束。Scarlett Native 表没有已确认人口 cap ABI；单实体冻结候选为 likely，未能证明可替代 PC 的批量分类和生命周期管理。本轮仅完善不可迁移边界，没有代码变更或模拟器运行。

本次 Release 全量构建成功。首次 CTest 因当前进程继承的 `LIB=lib\\um\\x64` 让 PowerShell `Add-Type` 编译器解析无效路径而在测试前置阶段失败；仅在测试子进程将 `LIB` 清空后，`load_menu_and_unload` 与 `gui_loader_attach_and_detach` 均通过（2/2）。隔离安装检查确认 PC 修改器分析、Scarlett Native 分析与 handler TSV 均进入安装包，`git diff --check` 通过。构建 DLL SHA-256 为 `6582B571D5CF7F9B0F76E69949BEAF55B305401AFE0EE52F1E22C9C1421CE644`。本轮仅更新分析文档，没有修改代码，也没有运行 Victory/GTA6。

### 子弹下坠开关

- PC 配置目录含 `wep.nodrop` / “No bullet drop”，但其说明字符串 `0x180364690` 明确写道，GTA VI 子弹沿开火线直线飞行，没有 bullet drop 可移除。对应 key 和提示语作为静态字符串存在，未形成一个需迁移的游戏状态写入路径。
- **迁移状态：无需添加实现。** 这是 PC UI 中对游戏既有直线弹道行为的说明项，直接再加一个无效开关会误导用户；也没有 Scarlett 状态字段需要读写。该结论来自 PC DLL 自身说明，仍不等同于已在 Victory 实机测试所有武器弹道。

### ShotFx 爆炸弹与燃烧弹

- PC `0x180124850` 先对 explosion/probe Native 与游戏爆炸标签表做路由检查；只有探测到唯一有效的 Native builder、标签表同时包含 grenade 与 molotov tag，才置 route proven。单发处理 `0x180123650` 把 owner、位置、标签、伤害和其他参数装入 Native 并调用 `ADD_OWNED_EXPLOSION`。其上游 `0x180126180` 根据当前射击记录中的 impact/end 坐标生成 explosive 或 fire 事件；另一路 `0x180126400` 会依据射弹速度和射击方向延伸检测点，并请求游戏自己的 raycast/probe Native。主更新 `0x180127790` 对该组路由做签名检查和状态汇总。
- Scarlett handler `0x143C04BB0` 已确认 hash `0x9B2B2FE927B56E85` 的 ABI 为 Entity、Vector3、int、float、bool、bool、float；`IS_EXPLOSION_IN_SPHERE` 候选 handler `0x143C0E9D0` 的返回值也可见为 byte bool，Native 表 confidence 为 likely。项目目前没有把射击事件和命中位置对应起来的目标版接口，也没有目标版爆炸标签表到 PC grenade/molotov tag 的语义映射。
- **迁移状态：未迁入。** 单独调用已确认的 `ADD_OWNED_EXPLOSION` 只能在调用方给定坐标生成爆炸，不能把每一发玩家子弹正确映射为命中爆炸/火焰。PC 方案依赖游戏射击/弹丸事件数据、路由签名验证和碰撞位置处理，不能把 Native 本身当成完整爆炸弹功能。若日后目标版能确认射击事件与 hit-coordinate 的等价路由，再做独立迁移并检查真实命中效果。

### 时钟速度倍率

- PC 配置 `wld.clockspeed` 定义为只改变时间流逝速度，`0.1x` 至 `30x`，不会改变其他游戏模拟速度。WorldFx worker `0x1801A6E90` 保存原倍率，按 64 次失败读写停用，并在关闭时恢复原值。此 PC 实现写入专用 clock-speed 字段，并非整体慢动作 `wld.speed`。
- 当前 Scarlett Native 表确认 `SET_MILLISECONDS_PER_GAME_MINUTE(0xB7253097FB1124C7, int ms)` 与 `GET_MILLISECONDS_PER_GAME_MINUTE(0x9AFE13AD1B3472ED)`。gta6master 新增独立时钟速度控件，以启用时读到的毫秒数作为基准，按 `原毫秒数 / 倍率` 计算 Native 请求，之后要求整数读回完全一致。改倍率时沿用原始基准；若游戏或其他功能先改变当前间隔，则放弃快照，不覆盖新值。关闭和卸载时，仅在当前间隔仍等于最后写入值时恢复。
- **迁移状态：代码已迁入，目标 IDA 已确认 getter 返回 32-bit 整数，模拟器效果待确认。** Scarlett handler stub `0x143CD24F0` 将 getter 结果写为 int，调用 `0x14208DC30` 后进入 `0x1403639B0`，实际读取 `dword_147F028E4`；setter stub `0x143CD7780` 解出 int 后经 `0x143CDD800` / `0x1430138D0` 更新该全局。Native 名称表仍将 getter 的返回类型标为通用 `Any`，目标 IDA 反编译补足了该 ABI 证据。倍率换算的实际时间表现、游戏默认间隔及睡眠/任务期间的行为仍需模拟器验证。

### 保持时刻与冻结时钟的迁移边界

- PC `wld.time` 在 `0x1801534A0` 说明为“保持所选小时，关闭后从该时刻继续”。`0x1801A0B50` 调用 PC Native hash `0x1772F4E2FE7B8AF5`，按小时、分钟、秒零和 fire-event bool 的顺序设置，然后读取 PC clock record 核验结果。Scarlett 的对应 setter 是不同 hash `SET_CLOCK_TIME(0x04D21127C5AD3A60)`，本项目按目标版 ABI 调用它设置时间；目标 handler 将三个 getter 的 worker EAX 结果 sign-extend 后写入 Native return slot，补足 TSV 的 Any return 标注。持续保持时刻未提供。
- PC `wld.freezetime` 是另一项开关，worker `0x1801A6E90` 经解析出的内部 clock-stop 状态字节读写，保存旧字节并在关闭时恢复。其说明还要求睡眠/等待时允许时间推进，之后重新冻结。Scarlett 目标版的 `PAUSE_CLOCK(0x6D40C881B2E5A6F3)` setter 与 `_IS_CLOCK_PAUSED(0xE140157F368C1995)` query 的 ABI/状态读回已有 PE 汇编证据；setter 更新全局 pause byte 与 clock object bit `0x02`。gta6master 世界页提供“Pause time of day”：保存原 paused bool、调用 setter 并立即 query 确认，关闭/卸载时仅在时钟仍 paused 时恢复先前状态。**迁移状态：目标原生时钟暂停核心已接入；PC 的睡眠/等待阶段放行并重新冻结仍未迁入。** 目标阶段检测链尚未确认，不能假定持续暂停等价于 PC sleep-aware freeze。

### 警察状态与不报告犯罪

- PC 配置 `wld.police.off`、`wld.police.noreports` 分别由 `0x180152330` 注册，状态在 `0x180152F00` 读取。WorldFx worker `0x1801A6E90` 将两项功能合并更新同一个解析出的内部 police byte `qword_180F44308`：警察关闭设置 bit 7（`0x80`），不报告犯罪设置 bit 5（`0x20`）。它保存各自进入功能前的位值、合并保留另一个开关的位，并在关闭时仅按原位条件恢复；写入有内存页检查和 64 次失败停用机制。
- 本地 Scarlett Native 表没有确认的 `SUPPRESS_CRIME_THIS_FRAME` 或可替代这段共享 police byte 的 setter。`SET_PLAYER_WANTED_LEVEL` 只能操作星级，不能证明犯罪报告本身被抑制。**迁移状态：未迁入。** 不能在当前 build 上直接写 PC 内部字节，也没有证据表明一个通用 Native 可以保留其报告抑制效果；需要先找到 Scarlett 的等价脚本状态/已验证 Native，再实现两项共享字段的冲突与恢复管理。
- 目标 Scarlett IDB 的字符串扫描找到 `CrimeStg`、`CrimeCurr`、`CrimeRep`、`CrimeTgt`、`CrimeChainId` 与 `CrimeStgEndRsn`，但交叉引用进入通用字段 serializer `0x142634AF0`。这只证明目标保存/序列化模型有这些 crime-state 名称，不证明存在阻止新犯罪上报或警察派遣的游戏状态 setter。Native handler TSV 没有确认的 dispatch、police population 或 crime-report suppress 原型，因此不把这些字段名当成可迁移功能路由。

### 揭示完整地图

- PC 配置键 `wld.revealmap` 的菜单在 `0x180152F00` 实现两次确认：第一次提示 4 秒内再次按下，超时或再次确认以外的状态不会启动。文案说明它会把探索结果写入当前进度，不能撤销，并要求用户先手动存档。
- 实际 worker `0x1801A5FB0` 先检测地图 fog 路由，再遍历约 `609 × 609` 个世界网格点，采样间距 64 米、坐标范围约 `-16384` 至 `+22528` 米。每个样本先经查询 Native `0x7F9AA9034D23A7FB` 检查是否已覆盖，只对未覆盖点调用 `0xA99134918CCB7BFD`；批处理后再次扫描样本验证，若仍有覆盖点则约每 5 秒重试，直到完成或路由失败。通知将“全部揭示”明确描述为游戏随进度保存的永久变化。
- Scarlett handler TSV 没有这两个 map reveal hash，也没有发现带 reveal/discovery/radar 语义的已确认 handler。目标版静态数据不足以证明 fog-of-war 的坐标网格、写入 Native ABI 或存档持久化行为与 PC 相同。
- **迁移状态：未迁入。** 该操作会修改存档进度且 PC 实现本身不可撤销；在 Scarlett 侧确认整张地图的状态格式、目标调用和写后读回前，不把未知 Native 或 PC 网格逻辑接入 GUI。若将来迁移，界面必须保留二次确认和不可逆提示，并先做目标版手动存档/恢复实验。

2026-12-04 从 PC IDA 复核完整地图揭示：菜单确认窗口为 4 秒，worker `0x1801A5FB0` 扫描 609×609 网格并对未覆盖采样点调用两个 fog-of-war Native，完成后再次读取并每约 5 秒重试剩余点。PC 菜单与结果消息确认探索状态写入进度且不可撤销。Scarlett TSV 未包含这两个 hash，也没有已确认的地图发现 Native，故记录为不可直接迁移的存档写入项，没有新增按钮或代码。

2026-12-04 核对 PC 银行开户 `0x180069730` 与付款 worker `0x1800718D0`，确认其按 cash/bank/stash 定义规划库存支付，并在角色或 inventory 变化时中断、对目标余额做 10 秒读回确认。对照 `src/player_progress.cpp`，gta6master 当前只有 cash 账户分批交易。Scarlett handler TSV 的 inventory transaction 与账户候选均为 likely，未确认账户枚举、容量和支付语义，银行/stash 未迁入。

2026-12-04 从 PC IDA 追踪 `shop.free` / `shop.fence` 定价保护：`0x180068530` 解析并校验当前 price list，`0x18006B690` 遍历多层 option/price 数组并过滤 cash-price 记录，`0x1800771F0` 对单价执行 owner-tracked 条件写入；关闭及 shutdown 时只恢复仍等于本功能写入值的条目，price-list 重载时丢弃旧 owner 快照。目标 Scarlett handler 与现有 Native 分析没有确认等价 price-list 结构或读写路由，因此未迁入价格 patch。
### 实体隐身

- 参考实现使用两种入口。ScriptHook VI trainer 和 gta6-menu-base 的 `Lab4.cpp` 调用命名的 `SET_ENTITY_VISIBLE(entity, toggle)`。gta6-menu-base 的 `Gta6.cpp` 主菜单另调用三参数路径 `(entity, toggle, false)`。
- gta6master 现按 ScriptHook VI trainer 的命名 setter 执行隐身开关。关闭时请求可见，周期应用仍由 trainer tick 管理。组件 RVA 读写和三参数隐藏调用已移除，不再依据本地分析数据库给该三参数路径命名。

### 与参考 trainer 的玩家/载具调用对齐

- 玩家无敌使用 ScriptHook VI trainer 的 `SET_ENTITY_INVINCIBLE(ped, enabled)` 单一调用。参考 trainer 没有配对调用 `SET_PLAYER_INVINCIBLE`，因此该额外调用已从启用、周期重应用和清理路径移除。
- 恢复生命（Restore all 的一部分）使用 trainer 源码中的 `GET_ENTITY_MAX_HEALTH(ped, false)`，再调用 `SET_ENTITY_HEALTH` 并保留当前项目的读回确认。
- 载具无敌按 trainer `veh.god` 回调组合调用 `SET_ENTITY_INVINCIBLE`、`SET_VEHICLE_STRONG`、`SET_VEHICLE_TYRES_CAN_BURST` 和 `SET_VEHICLE_CAN_BE_VISIBLY_DAMAGED`。重应用按其 interval 机制限频，关闭时采用参考源码明确写出的默认参数。
- 玩家关闭重力使用 `SET_PED_GRAVITY(ped, !enabled)`；车辆关闭重力使用 `SET_VEHICLE_GRAVITY(vehicle, !enabled)`。

## 本轮构建验证

- 2026-12-04 接入 Scarlett `PAUSE_CLOCK`/`_IS_CLOCK_PAUSED` 时钟暂停开关并更新世界页说明。Native readback 与卸载恢复路径均先检查目标 handler 可用。Windows x64 Release 全量构建成功，CTest 2/2 通过，安装检查确认中英文 README 与双侧迁移分析入包。隔离 DLL 与标准 Release DLL SHA-256 均为 `6582B571D5CF7F9B0F76E69949BEAF55B305401AFE0EE52F1E22C9C1421CE644`；覆盖前备份 `build/bin/Release/gta6master.before-clock-pause-handler-check.dll` SHA-256 为 `EC239B14281B9E1E08D4D5495386D46CF2E94AC9641077B553ED422ABF9700C0`。没有运行中的 Victory/GTA6 目标，Native 暂停效果、任务冲突和卸载恢复尚未实机验证。
- 2026-12-04 将 PC `wld.speed` 的目标倍率重应用、tick 间隔和失败停用迁入 `world_features::tick`。Windows x64 Release 全量构建成功，CTest 2/2 通过，安装检查确认本文进入包内 `analysis/`。隔离 DLL 与标准 Release DLL SHA-256 均为 `ECB0EDB3176CB50E2C9FA87ECBA8514A9FBB25513623A0A50930A96B1EBD02D9`；覆盖前 DLL 备份 `build/bin/Release/gta6master.before-time-scale-tick-backoff.dll` 的 SHA-256 为 `E8BCE725AD2877A003F75A686AE0AC596CC73FCD741D0C9DEC334759B9CC5AB0`。当前没有 Victory/GTA6 目标，游戏任务/过场期间 Native 的实际覆盖频率尚未实机验证。
- 2026-12-04 通过当前 PC IDA MCP health 确认 PC IDB 为 `GTA6.dll` SHA-256 `DB6A720E7AF16E69B5E9CF4390B256C16336E14F1DC53D221784AAF9D572402E`，ImageBase `0x180000000`。`xrefs_to` 将 engine percent global `0x1803B0E20` 指向 PC speedometer calculator `0x18003CDD0` 和绘制函数 `0x18003D150`；反编译确认 500 ms engine refresh、有效性 sentinel -1、`round(current/max*100)` 和上限 100。绘制路径还在自动驾驶有效时输出剩余 waypoint 距离。已据此把 overlay 计算调整到相同百分比口径。
- 2026-12-04 依据 PC 与 Scarlett type-18 不同字段顺序补充代码注释和对照记录。Release 全量构建成功，CTest 2/2 通过，安装检查包含更新后的两份分析文档。DLL SHA-256 为 `A2E30EBCD5D8CF135856C3436C3A4CA28228D0BD398465E20E2E9215A04B46C4`，已同步至标准 Release 路径；覆盖前 DLL 备份为 `build/bin/Release/gta6master.before-engine-layout-crosscheck.dll`。
- 2026-12-04 使用 `build/current-goal-verify` 完成 Release 全量构建，`ctest --test-dir build/current-goal-verify -C Release --output-on-failure` 两项测试通过。
- 构建 DLL 已同步到 `build/bin/Release/gta6master.dll`。SHA-256 为 `3E637B563E96C889D98B7242B4BB8BFBCD12774DB8C93612D73025D4A33B3682`，覆盖前版本保存在 `build/bin/Release/gta6master.before-visibility-fix.dll`。
- 当前无 Victory/GTA6 运行实例，本轮没有隐身功能的游戏内读回/画面验证。
- 2026-12-04 对当前工作区重新执行 `cmake --build build/current-goal-verify --config Release --target ALL_BUILD`，GUI、CLI、注入 DLL 和 test host 均构建成功；`ctest --test-dir build/current-goal-verify -C Release --output-on-failure` 通过 2/2。隔离 DLL SHA-256 为 `AEA43669B9B16670318B4D71AD6AB4AE0CFFF521FF03F5C5FE09141374A0FB34`。该验证覆盖装载/卸载和 GUI attach/detach，不覆盖游戏内 Native 效果；当前没有运行中的 Victory/GTA6 目标。

2026-12-04 恢复 PC IDA MCP 只读连接并确认当前数据库仍是本文哈希对应的 `GTA6.dll`（ImageBase `0x180000000`，自动分析及 Hex-Rays ready）。重新反编译 `0x1800F9960`、`0x1800FE840`、`0x1800FCF60`、`0x1800FCA00` 及恢复 helper `0x1800FE150`：PC `pl.partner.god` 确由 Partner 菜单注册；启动前验证 player/entity 双 Native、座位 Native、同一 Native lock 和内部 handle builder 的代码形状。伙伴解析会拒绝无效/当前玩家句柄；启用路径对另一角色分别提交 player 与 entity 无敌 Native，同时以已确认的 profile record 身份将 health-state cap 清零并周期回读；切换角色/伙伴、关闭时仅对身份匹配的记录恢复此前 cap/无敌状态。以上确认 PC 行为与本节描述一致，但不能填补 Scarlett 缺少 Jason/Lucia 稳定身份 accessor 的证据缺口，因此本轮仍不迁入保护伙伴或伙伴传送。没有 C++ 变更；运行时验收仍需 Victory/GTA6 目标进程。

该轮文档同步后重新执行 Windows x64 Release `ALL_BUILD`，GUI loader、CLI loader、注入 DLL 与 test host 全部成功；在测试子进程清空无效 `LIB` 后，CTest 的 `load_menu_and_unload`、`gui_loader_attach_and_detach` 通过 2/2。安装检查确认本分析文档进入隔离安装目录，源文档与安装副本 SHA-256 一致。隔离 DLL SHA-256 为 `AEA43669B9B16670318B4D71AD6AB4AE0CFFF521FF03F5C5FE09141374A0FB34`。本轮未修改 C++，无 Victory/GTA6 运行目标；当前 DLL 验证覆盖 loader attach/detach，不覆盖游戏内 Native 效果。


2026-12-04 从 PC IDA MCP 配置清单与 xref 追踪补出车辆一次性推进 `veh.boost`：PC worker `0x18015E6F0` 读取实体前向基向量及世界速度，增加 12 m/s、合成向量上限 90 m/s，并以 300 ms 限频；验证输入方向有限后才调用 `SET_ENTITY_VELOCITY(0x91692E90E3664484)`。对映像哈希匹配的 Scarlett PE 按 exception directory 精确划分函数并用 Capstone 复核：`GET_ENTITY_FORWARD_VECTOR` handler `0x143C09E60` 将 16-byte Entity 交给 `0x145DAB210`，worker 从实体对象 `+0x50` 返回 16-byte vector；`GET_ENTITY_SPEED_VECTOR` handler `0x143C0A880` 解码 Entity/bool 并返回 Vector3；`SET_ENTITY_VELOCITY` handler `0x143C14F10` 解码 Entity/Vector3 并调用实体速度更新 helper。前向 Native 的名称在目标表仍为 guess。**迁移状态：未提供。**

### HeatFx、商店报警静默与游戏收入倍率

- `0x180056AD0` 注册 `cop.heat.holdall/clearall`、面部/服装/车辆/武器/同伙/CCTV 热度、`wld.noalarms`、`cop.heat.unnoticed` 和 `pl.money.earnx`。PC `0x180058600` 在允许读取前验证七个代码/数据区片段及 heat manager 路由，任一散列或范围检查失败就拒绝该组路由；`0x180057190` 另验证 crime suppression byte-test 和四个 store-alarm patch sites，收入 reader/grant 路由由 `0x1800575A0` 单独验证。静态配置注册不代表所有选项都能启动。
- `cop.heat.clearall` 的 `0x180056DE0` 按当前角色取得三个 heat record，逐条读取 officer/mark 等身份和状态后执行 clear；在 2 秒与 10 秒窗口复查同一记录。如果同一 officer 或 script mark 让热度立即回来，会累计连续复发次数并在第二次后停用该类清除。它清理的是 police recognition/heat records，不是当前 wanted stars。
- `wld.noalarms` 由 `0x180054DB0` 先校验四个店铺报警站点的预期 compare 值，再逐个改写并读回；任一点失败会回滚已改站点，只有 4/4 一致才置为成功。关闭和 DLL shutdown 都要求恢复到预期代码，否则记录失败。Scarlett 当前没有相同四站点、版本签名或目标报警控制路由的证据，不能套用 PC RVA。
- `cop.heat.unnoticed` 通过 `0x180057190` 的 suppression test 对一处 PC 代码分支做有签名检查的 patch，关闭及 shutdown 再尝试恢复；菜单说明只保证无新增犯罪报告和星级，不会清掉已有 stars/heat，并提醒任务脚本、店铺报警和目击者仍可能触发警察。Scarlett Native TSV 没有已确认的 crime-report suppression 或 dispatch setter，目标序列化字段名不能替代可逆 gameplay setter。
- `pl.money.earnx` 不是修改一次现金值。菜单说明为 1–10 倍，并标记永久保存；`0x1800575A0` 校验 money reader 和 cash-grant 路由，按角色、inventory owner、item-store owner 建立基线，暂停/读档/切角色时重新基线；它区分 trainer grant、现金转入转出、围栏倍率和收入到账延迟，只把满足条件的游戏收入净增额乘以倍率后经 PC cash-grant 路由补发现金，并受 cash 上限约束。`0x180058900` 仅在 cash limit 可读且未与 fence multiplier 冲突时启用。目标版目前只有 likely 的库存交易候选，没有已确认的“游戏收入事件 → 付款确认 → 永久存档”链及现金 grant 回执，因此不迁移这个持久化倍率。
- **迁移状态：HeatFx、商店报警静默与收入倍率均未迁入。** 目标 Scarlett 当前已实现的 Wanted Level 操作只清星/设星级上限；它不等价于 heat-record 身份清理或 crime dispatch suppression。单独写一个全局 bool、调用 wanted Native 或修改 PC 的四个代码点都不能复现以上事务语义。若目标 IDA 后续找到对应目标版记录/事件接口，应分别建立角色与记录身份、写后读回、关闭恢复及失败停用路径；收入倍率还需保存影响确认与 cash-cap 处理。

### 武器配置键的剩余路由：全自动、投掷物与 Rapid fire

- `wep.fullauto` 在 `0x180175250` 注册并由 `0x18017FD60` 快照。PC `0x18017B1C0` 要求 WeaponFx 与 ammo 路由均 proven；解析当前持有武器并核对 Entity/weapon record 身份，读取 record `+0x74` 的 flags，只对原本未置位、且不是 bolt/pump 类的武器设置 bit `0x2`，再读回确认。日志说明该 flag 对所有持有同型号枪械的角色共享；目标内部武器记录与 PC 字段布局不同，Scarlett 未确认同等 weapon record/flag setter，现有 unnamed 无限弹药 Native 不足以证明有全自动语义。未迁入。
- `wep.grenades` 是实际活动的无限投掷物功能，不是 UI 占位。PC `0x18017FD60` 快照开关，并在 `0x180178730` 周期调用 `0x180174E90`。后者验证当前武器对象和弹药记录身份；类别为 throwable 时记录当前计数（最高基线 99），只在消耗后将同一武器记录的计数补回基线。连续 64 次读取失败会停用 ammo rows，记录变化后会重新建立基线。目标 Scarlett 有 generic inventory item count setter/getter，但没有经确认的“当前 throwable → inventory item key”映射、throwable 集合与类型分类；按未知 key 周期补量不能保证只改投掷物。未迁入，待目标目录与当前武器/弹药关系可逐项读回。
- `wep.rapid` 属于 ShotFx，不是把武器 fire-rate 字段设大。PC `0x180124C80` 注册状态；`0x180124DF0` 先校验游戏 bullet Native 的机器码形状，主更新 `0x180127790` 在路由有效且开关开启时处理射击记录，`0x1801242F0` 将 origin、方向、damage 与时间写进有锁的队列，间隔门限为 30 ms；附加射击经 PC bullet Native 路径提交并检查首个额外弹丸是否出现，失败会拒绝/停用本会话路由。Scarlett 目标没有已确认的玩家 bullet event hook、对应射击记录和额外弹丸生命周期接口；一次性 `ADD_OWNED_EXPLOSION` 不能替代。未迁入。
- `wep.nooverheat`、`wep.nowear`、`wep.giveall` 出现在 PC 一般 weapon menu 的 bool descriptor 表（表 RVA `0x00361A00`，type 3，默认 false），但配置字符串 xref 未进入具有 handler 的函数，当前 `.text` 没有相应周期状态、设置/读回或恢复路由。它们不计作此 DLL 构建中可执行功能，也不作为迁移项；`wfx.unlockall` 是另一项有真实路由的永久解锁功能，不能与 `wep.giveall` 字面相似而合并。
- **本轮迁移结论：** 上述两项活动功能分别依赖 PC weapon record 写入和 PC bullet hook；Scarlett 目标没有足够等价的对象身份/事件路由。投掷物补量可复用的仅是“已知 item key 的读写与读回”原则，不能对 catalog 中所有 eligible item 启动无限补量。当前不新增 GUI 开关，避免用未经证明的目标 Native 冒充这些功能。

### PC 按目录给予库存物品 (`spawn.item.give`)

- PC 在 `0x180069D30` 为 Inventory 页注册 `spawn.item.type/pick/amount/give`。`0x18006F410` 读取当前游戏 inventory item list：确认 list owner、count 和 stride 后，每轮最多复制 256 个 104-byte entry，使用最多约 2 ms 预算逐批转换；读取失败、list generation 改变或无法解析记录时停止当前批次。它过滤现金/货币、容器和 storage 记录，再对候选的 game item key 调用版本内名称 resolver，构造 156-byte 命名/分类显示行。目录完成后明确报告具名、无名、无可用位置、游戏账户/储物等被过滤项数量，不把任意库存项暴露成可给付候选。
- 用户选中的列表行大小为 112 bytes，item key 位于 `+108`，显示名从行内 string 读取。`0x180073D70` 拒绝无效选项、0 key、现金 key、非正数量以及已有 Give 事务，按游戏 cash/item capacity 限制请求量并登记 pending owner。主 worker `0x18006EF60` 再确认 story/inventory 上下文和 `sub_18006C930` 的游戏 ready gate，通过 `sub_180075E10` 查询当前 item 可用位置/额度，随后经 `sub_180067910` 提交 game item grant（reason 常量 `1766650179`）。之后 `sub_18006C4B0` 读取实际数量，短间隔最多重试三次；仅当数量增加达到预期时报告完成，否则报告游戏已接受但库存未回读，或因容量/上下文拒绝。
- Scarlett 已有 `SET_INVENTORY_ITEM_COUNT(0xEE189281A02E1E0F)` 和 unnamed getter `0xAA86B93EC62DDFCE` 的 handler/worker 证据。Setter 通过目标 catalog `qword_14A922F80` 查找 32-bit item key，只接受 record `+0x19 == 1` 的条目，再把 count 差额交给游戏库存 transaction add/remove helper；getter 同 catalog/组件路由返回 int32。目标 item UI metadata producer `0x141A1FC30` 会遍历 catalog 子数组中的 `{record offset, uint32 value}` 对，只对 `+0x19 == 1` 条目将 `{item record pointer, value}` 追加进数值/几何 UI 数据；它没有调用通用 label resolver `0x010FBF80`，因此这不是可显示名称或分类表。label resolver 的存在不能证明 item record 有相连 label hash。
- add 分支经 `0x1411FC930` 进入 generic game add worker `0x142EC47E0`，其交易 builder 会验证上下文/返回对象并构造 per-item add operation。当前看到的游戏调用者从自有记录传入 reason/context 与其它配置，未证明一个任意 GUI Give 请求可用的通用 context。remove helper `0x1411FC840` 明确只接受五个常量，但该白名单只约束 remove；不能把它推成 add reason 列表，也不能把零或某个 remove 常量填进 setter trailing argument。
- **迁移状态：未迁入完整 `spawn.item.give`。** 静态分析确认 catalog key 迭代、数量读回原语和部分数值 UI metadata，但仍缺稳定名称/分类到显示字符串的链、目标可给予资格、用户 Give 对应的 add context 和容量/库存位置预检。因此不能将 Scarlett 的 eligibility、UI metadata 或 PC 的 item-name/entry layout 直接当作 PC Give 等价目录。完成迁移前还需建立有效名称与分类来源，并用目标 add 路由和 count getter 验证一次请求提交后的实际增量。
2026-12-04 扩展 PC 配置清单引用审计：当前 IDA MCP `GTA6.dll` 字符串扫描得到 407 个唯一前缀项，包含早期 388 统计遗漏的 `wld` 17 项和 `shop` 2 项；四项为格式模板，动态菜单另会生成编号键。沿 `spawn.item.give` 反编译目录和提交路由：`0x18006F410` 以 104-byte game-list entry 分批构造 156-byte 命名/分类目录，`0x180073D70` 按 112-byte UI row 取 item key 并 queue grant，`0x18006EF60` 做资格/容量读取、调用 game grant helper 并轮询数量差异。对照 Scarlett `SET_INVENTORY_ITEM_COUNT` 与 unnamed count getter 的现有 IDA 证据，确认有目标 count 原语但未证明 item name/category、可给予资格、容量语义及 trailing 参数等同 PC。故只新增了 PC 路由与迁移门槛分析，没有做裸 item-key 控件。Windows x64 Release 源码未变；隔离 DLL 沿用 `F18CF7E848BA5945B25D2AB3B1DE632ABA370B49724CE2401CAD9D3B6C10D0FC`，最近一次全量构建和 CTest 2/2 仍覆盖当前代码。本轮重新安装并逐字节核对分析文档副本，无模拟器目标可做库存效果验证。

2026-12-04 补查 Scarlett item catalog 消费链，直接对 SHA 匹配的游戏 PE 按 PE exception table 函数边界反汇编，不再做全 `.text` 扫描。确认 catalog lookup `0x141A1FCE0` 的 root count 位于十进制 `+20`（`+0x14`）、offset-array 位于 `+24`（`+0x18`），ready 状态 byte 在 `+0x20/+0x21`；item key 在 record `+0x20`，库存 setter/getter 资格检查 `+0x19`。运行时 UI helper `0x140E77940` 会从 record `+0x2C/+0x30` 按索引选一个 64-bit descriptor；独立 selector `0x1432EC2C0` 仅做边界检查和 array[index] 返回，descriptor 后续被复制进几何/UI数据。目标通用 label helper `0x010FBF80` 能把 label hash 解析成 NUL 结尾字节串，但本轮没有把 item descriptor 的字段和这个 label hash resolver 连起来。另核实 inventory count setter 第四参数一路传到 `0x141DE4920` 的 add/remove transaction helper；remove helper `0x1411FC840` 对 context/reason 有显式常量白名单，故不能假定 trailing 参数取零就是安全的 give reason。更新两侧分析文档并修正目标物品目录的迁移边界；没有 C++ 修改，Release 隔离 DLL 仍为 `F18CF7E848BA5945B25D2AB3B1DE632ABA370B49724CE2401CAD9D3B6C10D0FC`，沿用最近全量构建与 CTest 2/2。文档重新隔离安装并核对 SHA-256，一致；没有运行 Victory/GTA6 实例。

2026-12-04 再对 SHA-256 匹配的 Scarlett PE 做 item 目录/事务定向反汇编。metadata worker `0x141A1FC30` 遍历 catalog subrecord `+0x1C/+0x20` 中的 8-byte `{record offset, uint32 value}` 项；只对 ready record 调 `0x145807460`，后者把 `{record pointer, value}` 追加成 16-byte 数值/几何 UI metadata pair。直接 consumer `0x1432C9E90` 做 catalog key/ready 检查并初始化 UI metadata，不调用通用 label resolver；因此目前没有名称/分类链证据。正向数量差经 `0x1411FC930 -> 0x142EC47E0` 进入通用 add worker，经 context/capacity builder 和 per-item operation builder 提交；观测到的游戏调用者从自有记录提供 context/metadata，没有证明任意 GUI Give 的可用 context。remove helper `0x1411FC840` 有五个 reason 常量白名单，该限制不能推演为 add reason。更新迁移边界，未添加 key-only Give。分析 PE SHA-256 `e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993`；无 C++ 改动。

2026-12-04 继续审查 Scarlett 唯一 OBJECT 候选 `0x5E25DF8A99A4AFA9`：从 handler `0x144C12B10` 看到 13 参数请求块被传给 `0x144C20EE0`；SHA 匹配 PE 的 `.pdata`/Capstone 跟踪显示 worker 调 `0x141276FA0` 得到内部 slot 索引，完成路径经 `0x141DFADA0` 查 request registry，并调用 `0x14192D780` 清理完成槽。Native 清单将该 handler 标为 `OBJECT/guess/void`；目前没有返回实体 GUID、配对删除或该请求注册 entity pool 的证据。修正文档以区分请求状态槽和游戏实体所有权；候选可能有其它副作用，但不能据此接入对象/Pickup 生成控件。无 C++ 修改。

2026-12-04 校正自动驾驶 Scarlett 参数条件：重读 SHA 匹配目标 PE  x1444DA850 汇编，条件序列是先 
8d = +0x40 | 0x400，再比较 +0x38 selector 与 2，并在不等时 cmovne r8d, r14d 恢复原 option。因此仅 selector 为 2 时保留 0x400；PC builder 的 selector/option 均为 0，第三个整数 786603 ( xC00AB) 单独进入任务字段，不会被改成  xC04AB。同步更正 Native 与迁移文档。清理 Native 仍无 task identity 参数，所以未接入自动驾驶。无 C++ 变更。
