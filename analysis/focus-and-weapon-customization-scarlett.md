# GTAVI Master：专注力与武器改装核查

核查日期：2026-12-05。检查本仓库源码、目录数据、已有静态分析和用户提供的 Xbox 包，并用发行方和平台方的一手资料核对外部事实。没有启动真实游戏；自动化测试使用合成计量对象和测试宿主。

用户提供的 `GTA6.Xbox.v1.0.2.1-CYBERLEEK` 中，`MicrosoftGame.Config` 第 6–9 行声明 Scarlett `1.0.2.1` 和目标 `game_scarlett_master.exe`。实际文件 SHA-256 为 `e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993`，与[项目记录](../docs/README.zh-CN.md)一致。此检查只确认文件与已有分析来自同一构建，不验证实机效果。

## 项目身份

`gta6master`（GTAVI Master）是面向 Windows x64 的第三方单机剧情 Trainer：加载器和 Trainer DLL 面向 VIctory runner，Native runtime 只识别项目标记为 Xbox Scarlett `1.0.2.1` 的目标映像（按 PE 时间戳及映像大小匹配）。它不负责把 Xbox 游戏移植到 PC，也不是 Rockstar 的原生 PC 版或 Xbox 串流工具。证据：[项目说明](../README.md#L1-L5)、[构建目标](../CMakeLists.txt#L1-L8)、[目标映像判定](../src/native_invoker.cpp#L112-L123)。[Rockstar 上市公告](https://www.rockstargames.com/VI/out-now)列出 2026-11-19 上市平台为 PS5 和 Xbox Series X|S；[Xbox 官方说明](https://news.xbox.com/en-us/2026/11/23/grand-theft-auto-vi-xbox-cloud-and-remote-play/)另有主机到 PC 的远程串流，并非 PC 原生运行。没有官方证据把本仓库的 Scarlett 标识与零售更新版本对应起来。

## 专注力：属性上限与当前消耗是两条路径

- 「Player」页的「Attribute ranks」为露西亚、杰森分别提供 **专注上限等级 0–100**。`player_progress::set_attributes` 一次提交当前所选角色的四项等级，同时写对应的统计项；没有实时专注值读回。由于界面初始四项都填 `100`，点击应用不是只改专注一项，也不应把界面数值当成当前游戏等级。证据：[属性界面](../src/app.cpp#L2443-L2452)、[默认值](../src/app.cpp#L4270)、[提交逻辑](../src/player_progress.cpp#L635-L651)、[界面文案](../src/translations.inc#L121-L126)。
- 未在目标版源码或已命名的本地 Native 记录中找到可确认的**当前专注槽**读取、回充、消耗控制或锁定接口。「无限体力」是体力逻辑；传送中的 `focus` 是流送焦点，均不能替代专注力。另一个 PC DLL 的 `stat.focus` 和 `stat.skill.focus` 也只提供线索。目标版 handler 表确有候选 `0x82569A0F4E9DDC34` 和 `0x4FA3C27CD75EC409`，但均标为 `UNKNOWN/unnamed`，也未被现有源码调用；仅有 handler 不能证明其操作的是 GTA VI 的战斗专注槽。证据：[体力刷新](../src/game_features.cpp#L983-L997)、[传送请求](../src/trainer_features.cpp#L569-L574)、[PC 配置索引](pc-config-xrefs.tsv#L219-L226)、[Scarlett handler 表](native-handlers-scarlett-1.0.2.1.tsv#L3885-L3902)。[Rockstar 无障碍说明](https://support.rockstargames.com/articles/5g5CmDTne3WcpK7nsWsMR8/grand-theft-auto-vi-accessibility-features)确认游戏有 Focus Mode 且可调整触发输入，并另外列出用于狩猎追踪的 Focus Trails 显示选项；该说明没有提供专注槽接口。

### Scarlett 1.0.2.1 的当前专注槽

- 线索来自 `maa`（mandreev）发布的 [FearLess Xbox / VIctory 表](https://fearlessrevolution.com/viewtopic.php?f=4&t=41660)及其 [v3 附件](https://fearlessrevolution.com/download/file.php?id=83862)。只读取了 XML，没有运行表或采用其注入脚本。下列 RVA 均与用户提供的映像静态核对。
- `0x008DC650` 的 Windows x64 参数是计量子对象（RCX）、有符号变化量（XMM1）及模式（R8D）。正值在 `0x008DC673` 后走加回路径；`0x008DC6D6` 的负值路径调用 `0x008DC880`。后者在 `0x008DC8B1` 将变化量加到解码后的当前浮点值，钳制到零，并在 `0x008DC8E6` 写回加密字段。这不是等级或容量写入。
- `0x028114A0` 构造函数设置对象虚表 `0x062F8CA0`；基类构造路径在 `0x05A7F950` 初始化对象 `+8` 的计量子对象，并在对象 `+0x20` 注册回调 `0x05B5AB80`。两项分别对应计量子对象 `-0x08` 和 `+0x18`，必须同时匹配才干预。
- [实现](../src/focus_lock.cpp)在映像及扣减代码通过检查后才允许开启。只将匹配记录的负变化量置零，其余记录及回充不变。不改存档文件、专注上限等级或面板显示。关闭开关后原样转发，卸载时恢复原入口。已核对静态路径；仍需在剧情模式验证露西亚、杰森、关闭后恢复消耗，以及狩猎追踪或任务阶段是否共用该槽。

## 武器：可请求获取和装备，未接入自选配件发放

- 「武器」页按目录选择武器，提交 `acquire_weapon(weapon)`（固定 999 发，爆炸物 99 发），再通过 `HAS_PED_GOT_WEAPON` 确认原先未持有的武器入库；已有武器的弹药数量没有读回。`equip_weapon(weapon)` 独立校验持有并读回当前装备。目录的 106 个 PS5 来源候选仅提供武器 key、名称和分类，Scarlett 是否加载相应定义由游戏检查；它不是配件兼容表。证据：[界面](../src/app.cpp#L2041-L2081)、[目录模型](../src/app.cpp#L283-L292)、[候选来源](weapon-acquisition-scarlett.md#L57-L65)、[获取与装备](../src/game_features.cpp#L1912-L1959)、[库存读回](../src/game_features.cpp#L609-L631)。
- 现有发放请求没有用户可选的配件、涂装或改装参数，也没有针对武器实例的部件清单、兼容性检查和安装结果读回。已有 Scarlett 分析中的「配置编号」分支解析的是武器定义，不能证明它接受任意配件组合；PC DLL 的 `wfx.mod.slot/part/fit/off/max` 也不等于 Scarlett 已有这些入口。证据：[请求结构与赋值](../src/game_features.cpp#L559-L587)、[Scarlett 已有分析](weapon-acquisition-scarlett.md#L9-L24)、[PC 配置索引](pc-config-xrefs.tsv#L381-L385)。[Rockstar 终极版](https://www.rockstargames.com/VI/add-ons/ultimate-edition)与 [Xbox 官方介绍](https://news.xbox.com/en-us/2026/11/10/grand-theft-auto-6-comes-to-xbox-cloud-gaming-november-19/)确认杰森的 Girardi ES9 和露西亚的 Klose K17 有预设雕刻变体，但未公开任意搭配或发放改装武器的 API，也不能由此给本地目录里的同名武器认定变体身份。

武器自选改装尚未实现；需要验证配件槽及兼容性、具体库存实例和安装结果读回。不能把获取武器请求当作改装已完成。
