# PS5 菜单功能迁入 GTAVI Master

日期：2026-11-30。目标：VIctory 的 Scarlett 1.0.2.1。范围为静态逆向、源码实现和 Release 编译；没有运行测试、启动分析对象或进行游戏内验证。

用户验证反馈（2026-11-30）：用户确认生命、刷车正常，并反馈当前功能均没有问题。此处记录用户实机反馈，未额外运行测试；下文未验证说明描述此前静态分析阶段的状态。

## 分析对象与定位方法

- PS5 菜单：`LeonidaLoader V0.2_简体中文_katou整合.elf`。
- 对照映像：`game_scarlett_master.exe`，SHA-256 为 `E95020B2FA4A721DB3DF59FDECF75621730AC559D8835252F6C3B658D5A08993`。
- Native 关联表：[native-handlers-scarlett-1.0.2.1.tsv](native-handlers-scarlett-1.0.2.1.tsv)。附件中的类型注释只作为线索，参数需检查 Scarlett handler/worker。

外层 ELF 文件偏移 `0x12180` 内嵌第二个 ELF，其符号表保留了功能名称。按内层程序头 PT_LOAD 映射文件偏移和虚拟地址，可以读出代码、数据和段尾字符串。当前外层 IDA 数据库中，内层代码地址为 `内层 RVA + 0x12180`；不要将这个关系当成游戏内部地址的跨平台换算。

| 内层符号 | 内层 RVA | 当前外层 IDA 地址 | 作用 |
| --- | --- | --- | --- |
| `script_hook` | `0x32` | `0x121B2` | 消费菜单请求、持续更新 |
| `tp_entity` | `0x19F15` | `0x2C095` | 玩家/载具选择 |
| `stats_attr_set` | `0x1B939` | `0x2DAB9` | 属性等级及统计同步 |
| `rel_set` | `0x1BA8D` | `0x2DC0D` | 伴侣关系点数与延后等级同步 |
| `veh_nitro_refill_tick` | `0x1C918` | `0x2EA98` | 氮气资源补满 |
| `run_action` | `0x25B0D` | `0x37C8D` | 菜单动作分派 |

PS5 菜单的固定 Native 地址与表中 `database_handler_rva + 0x400000` 对应，再按同一 hash 查找 Scarlett 的 `image_rva`。例如 PS5 `0x6EEEB50` 对应 hash `0xE5D157829F6B52FE`，Scarlett handler 为 `0x04BF5050`。这只建立 Native 的对应关系，普通内部函数必须重新定位。

下文 Scarlett 地址均为 RVA，需要加映像基址。运行时沿用工程对 PE 时间戳 `0x6AF783D4`、映像大小 `0x0B06D000` 的检查；内部调用另检查执行页并使用异常保护。

## 角色与传送

实现：[trainer_features.cpp](../src/trainer_features.cpp)。所有游戏调用和状态恢复均在脚本线程执行，界面线程仅提交动作和更新原子配置。

| 功能 | Native hash / Scarlett 证据 | 实现 |
| --- | --- | --- |
| 隐身 | ScriptHook VI trainer 和 gta6-menu-base `Lab4.cpp` 使用 `SET_ENTITY_VISIBLE`；gta6-menu-base 主菜单另有三参数调用 | gta6master 按命名 SDK setter 执行 `SET_ENTITY_VISIBLE(entity, !enabled)`，不以本地 handler 数据库或组件偏移重命名三参数 Native |
| 护甲 | max `0x9B2B5774602469A3`，set `0xC3357AF4A6E5DEC9` | 「Restore all」和「Keep armor full」遍历部位 0–5，按 float 上限补充；setter 参数为 Ped、float、部位 |

通用 GUID 解析入口为 `0x007BA630(const Entity*)`，解析实体 `+0x9C` 得到组件实体 ID。不能用只解析 Ped 的 `0x0526E340` 处理车辆。

`FREEZE_ENTITY_POSITION` 为 hash `0x294E68AB82610485`，handler `0x03C08A00` → worker `0x03C32630`，与 PS5 `nc_set` 调用的 `0x6F641E0` 对应。冻结状态 getter `0xA848BFF0F7C2B682` 为 handler `0x03C0DE10` → worker `0x020842F0`，读取实体 `+0x36` 的 `0x02` 位；碰撞状态 getter 为 `0xF0BA562555D0522C`。

原公开表将 `0x2142081B5B71B7FE` 标为 likely `FREEZE_ENTITY_POSITION`，该标签不适用：其 Scarlett worker `0x01A0F640` 操作可选交互组件（getter `0x00A0AA60`、`+0x180` 的 `0x400` 位）等状态。原始 TSV 保留来源元数据，不能将此候选名称作为已验证接口。

镜头旋转 hash `0xA7D6A859FDAD2D4A` → handler `0x03CD1FC0` → worker `0x03CE1FF0` → 矩阵转 Euler `0x01B4F1D0`。结果直接以弧度返回，后两层没有角度换算。

传送顺序为：选择当前实体 → 设置焦点 → 请求碰撞 → 查询地面/等待就绪 → 设置坐标朝向 → 延后读回确认 → 清理焦点。连续就绪样本至少 3 次，并等待至少 200 毫秒；12 秒超时。取消、实体变化和卸载均清理焦点。标点传送将高度落在查询地面上方，收藏地点保留原高度。未实现 PS5 的道路、水面和室内专用落点分支。

| 用途 | Native hash |
| --- | --- |
| 当前载具（不包括上一辆） | `0xE5D157829F6B52FE`，第二参数 false |
| 焦点设置 / 清理 | `0x99BABF1DDA091077` / `0x1B6C104179335083` |
| 请求碰撞 | `0xAF2E76B07C5728E9` |
| 位置碰撞就绪 | `0xEC63BA54940423B9`，实际输入为 Vector3，附件中的 Entity 标注不适用 |
| 地面高度和法线 | `0x9CE61954D5D63565`，Vector3、float*、Vector3* |
| 坐标和朝向 | `0xA3DF0FC3F6E71CA9` |

## 载具资源与氮气部件

- 车辆标量 Native `0x27AF2B2CB362AC7B`：Scarlett 目标分析只确认 `{Vehicle,float}` ABI、`[0,1]` 范围和记录更新，没有确认字段语义或读回结果。参考 PC Lab 菜单明确用该未命名 hash 实现 `Refuel`、`Empty fuel` 和每 30 个 tick 重发 `1.0` 的无限燃油开关，因此产品保留这些逐项按参考回调实现的请求入口；界面不把它们标为已验证燃油效果，也不在维修路径调用该 Native，详见 [Scarlett Native audit](native-analysis-scarlett-1.0.2.1.md)。
- 防弹轮胎：hash `0xCAEF901A142F5B16`。getter `0x0515D910` 组件 `+0x10` 的 `0x20` 位表示不能爆胎；保存原状态，关闭或换车时恢复。
- 氮气部件：类别 `0xCF237743`，部件 `0x587B20F4`。添加 hash `0xF8D9720AB9633C40`，移除 hash `0xBAF45734DD937C4E`。先查询原装部件，再提交一次替换，跨更新读取安装结果；超过 5 秒不确认则停止自动安装并请求恢复。
- 原装部件读取：`0x01244DC0(uint32_t* out, uint32_t entityId, uint32_t category)`，内部使用 getter `0x04E681D0`。数量 `+0x304`、数组 `+0x308`；**Scarlett 条目值为 `+0x20`，PS5 为 `+0x1C`**。
- 氮气补充：hash `0xF8608BD96BB7A1E7` → handler `0x04A907B0` → worker `0x04AA0F10`。worker 用实体 ID 调用引擎 getter `0x050572A0`，执行 `engine[+0xA4] = engine[+0xA8] * ratio`。`0x049A7360` 也以 current/capacity 计算比例，提供第二处交叉证据。实现直接调用此 Native、传比例 1，无需每帧直接写组件。

氮气开关只有在读到目标部件后才持续补充。关闭、下车、换车或卸载时请求恢复原部件；原来已装氮气的载具不会被卸掉原装氮气。卸载后游戏拥有的改装请求仍可能继续执行，DLL 不能保证卸载瞬间恢复已经完成。使用游戏的氮气操作，没有添加独立键位或速度强推。

## 属性、犯罪档案、伴侣关系

实现：[player_progress.cpp](../src/player_progress.cpp)。

属性设置 hash `0xC9441974E6FA0BD7` 参数为角色 key、属性编号和等级（0–100），同时设置编号 `+30` 的对应项。`STAT_ID_SET_INT` hash `0x6A19A1115B220A20` 使用 16 字节 `{kind, item, scope, index=-1}`。

| 项 | 值 |
| --- | --- |
| 露西亚 / 杰森 key | `0x2FE5AF54` / `0x257E5BAC` |
| 对应统计 scope | `0xB3634B85` / `0x25350E5C` |
| 四项属性 item | `0x9DCAFF51`, `0xBCE54899`, `0x5370CE85`, `0x3FCF821A` |
| 两类统计 kind | `0xE118B47E`, `0x87F41B44` |

犯罪档案按 PS5 `script_hook` 内层 `0x9000–0x92FD` 的阶段流程实现。游戏枚举 2/4/5/7 分别映射为菜单 0/1/2/3。最多 6 次转换，每次等待 1.5 秒后回读；仍未达到目标时，按 PS5 表 `[-85,-56,-26,0]` 设置分数一次，再读回确认，失败不报告成功。

| 用途 | Native hash | Scarlett handler / worker |
| --- | --- | --- |
| 查询档案等级 | `0x6FD083FFCF8D1155` | 以实际枚举确认 |
| 查询转换状态 | `0x8E7E5529D775CC9F` | `0x04501FA0` / `0x045162F0` |
| 清理转换状态 | `0xB99BA0E3611EFFBB` | `0x04508C60` / `0x0450FBE0` |
| 发起档案事件 | `0x708516B9C4A33070` | `0x044FC1C0` / `0x0451CE00` |
| 设置档案分数 | `0x4FA3A918D3A62600` | 角色 key + float |

提升事件为 `0xA03E7082`，降低时枚举 4 使用 `0x6D9937B9`，其他已映射档案使用 `0x5BF31C91`。转换事件附带零 Vector3；转换状态为 3 时先清为 0。没有混用普通通缉等级接口。

伴侣关系对象全局指针 RVA `0x0A94B7A8`。临时放宽对象 `+0x188/+0x18C` 上下界，清除 `+0x191` 阻止标志，调用点数 hash `0xE511D254B392363D`；无论是否异常，都恢复临时约束。延后 250 毫秒，以阈值 21/61/86 计算 0–3 等级并调用 `0x3F29BC097139E9E0`。getter `0x90E741FD01D39097` 返回 float 点数，用于回读确认。对象更换后不继续操作旧对象。

## 库存奖励增加现金

现金功能只保留交易式增量入口。库存 getter `0x02EDE700`；总量查询 `0x00B1EF00(inventory, 0x7C407083, 0x96F2DE61)` 返回 int64。

Scarlett `0x0333C930` 提供真实请求构造方；`0x01BDFAB0` 深拷贝奖励数组和额外数组后才入队。实现按该构造方组织 `0x40` 字节请求，不能将普通提交入口 `0x02ED4920` 当成同一签名调用。

| 请求字段 | Scarlett 值 |
| --- | --- |
| vtable | image base + `0x0670ED20` |
| context / flags | 0 / 0 |
| type / reason | `0xBC9403C8` / `0xE9458527` |
| capacity / count | 1 / 1 |
| rewards 指针偏移 | `+0x28` |
| 单个奖励（12 字节） | `{hash=0x64C35A35, amount=float, flags=0}` |
| 额外数组 | 空 |
| 函数签名 | `void(inventory*, uint32_t* outTransaction, request*, uint8_t flags)`，flags=2 |
| 无效交易标记 | 从 RVA `0x0AB3CD80` 读取 |

每批最多 100000，保证 float 精确表示整数；本次最多增加 10000000。先读取总余额，提交一次，等待余额恰好变为预期才发下一批。10 秒没有确认就停止，不重复提交同一批次。外部消费/奖励造成余额不同也会停止。换角色、库存对象改变和卸载会停止后续批次，但不能撤回已交给游戏的请求。

余额回读只证明余额变化，不能证明存档持久化，也不能替代游戏交易完成回执。暂未实现交易式扣款、银行操作和将目标余额自动转换为增减交易。

## 暂未迁入的部分

- **车辆生成的完成回执**：车辆生成已实现，见[车辆生成 IDB 分析](vehicle-spawn-scarlett.md)；游戏对单次请求的精确完成回执未接入。
- **完整喷漆/改装列表**：Scarlett 部件目录全局指针为 `0x0AB83EB8/0x0AB83EC0`，目录数量 `+0x14`、u32 偏移数组 `+0x18`。PS5 的 RGB UI 实际匹配目录颜色，附带多个涂层和类型定义。仅确认部件 hash 字段差异不足以迁入完整颜色对象、适配车型和名称查询。
- **操控调整及 PS5 平台补丁**：未迁入；不能把 PS5 组件偏移、游戏固定地址或 60 FPS 补丁直接用于 Scarlett。

## 构建与检查

`BUILD_TESTING=OFF`，仅编译 Release 和检查改动格式。输出在 `build/cash-release/bin/ps5-port`，避免覆盖仍在运行的旧加载器。实际效果、换实体恢复、交易和角色进度持久化仍需游戏内确认。
