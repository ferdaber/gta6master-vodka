# GTAVI Master for vodka

[English](../README.md) | **简体中文** | [Deutsch](README.de.md) | [Français](README.fr.md) | [Español](README.es.md) | [Italiano](README.it.md) | [Português (Brasil)](README.pt-BR.md) | [Nederlands](README.nl.md) | [日本語](README.ja.md) | [العربية](README.ar.md)

适用于 Windows x64 的 GTA VI 单机修改器，配合 [vodka](https://github.com/skuza-oss/vodka)（larp）和 [VIctory](https://github.com/Marvisak/VIctory) runner 使用，目标游戏版本为 Scarlett `1.0.2.1`。本项目 fork 自 [oakboat/gta6master](https://github.com/oakboat/gta6master)，并针对 vodka 做了适配。

<p align="center">
  <a href="https://www.buymeacoffee.com/dliedke" target="_blank" rel="noopener noreferrer"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" height="45"></a>
</p>

<p align="center">☕ 如果这个修改器让你的游戏更有趣，欢迎请我喝杯咖啡，这能让更新持续下去。非常感谢你的支持！❤️</p>

<p align="center">
  <img src="images/menu-favorites.png" alt="收藏" width="49%">
  <img src="images/menu-vehicle.png" alt="载具" width="49%">
</p>

## 快速开始

1. 启动 `vodka.exe` 并进入单机剧情。
2. 运行 `gta6master.exe`，`gta6master.dll` 和 `gta6master-cli.exe` 需放在同一目录。
3. 修改器会自动注入 `vodka.exe`。如需手动选择窗口，在 **选项** 菜单中取消勾选 **自动注入 vodka.exe**，选中窗口后点 **注入 DLL**。
4. 在游戏中按 **Insert** 或 **Home** 打开菜单，按 **Esc** 或点 **X** 关闭。
5. 不关闭游戏而移除修改器：点 **卸载 DLL**，或直接关闭 `gta6master.exe`。关闭加载器会从它注入过的所有游戏中卸载修改器。

请注入 `vodka.exe`，不要注入 `vodka-launcher.exe`。菜单打开时，游戏不会读取键盘和鼠标输入。

发行包附带的 [使用说明](../使用说明.txt) 包含更详细的操作步骤和常见问题。

## 本 fork 的新功能

- **搜索。** 在菜单顶部的 **搜索 (Ctrl+F)** 框中输入，即可在所有页中查找选项。复选框可直接在结果中切换；其他结果会打开所在页并高亮该控件。点击空的搜索框可查看最近的搜索。
- **收藏。** 点击选项旁的 ☆ 星标即可加入收藏。至少收藏一项后会出现 **收藏** 页。拖动收藏项的手柄或使用其箭头即可调整顺序。
- **启动时开启收藏。** 在 **收藏** 页勾选 **修改器启动时自动开启收藏的选项**。游戏就绪后，收藏的选项会依次开启。开启顺序与列表一致；关闭某个收藏项的 ▶ 按钮即可让它在启动时保持关闭。
- **菜单打开时暂停。** 在加载器的 **选项** 菜单中勾选 **显示修改器前先暂停游戏（Esc）**。用快捷键打开修改器时会先在游戏中按一次 Esc，关闭菜单时会再按一次 Esc 恢复游戏。游戏已暂停时请勿使用，否则 Esc 会恢复游戏。
- **注入后自动最小化。** 修改器注入成功后，加载器会隐藏到通知区域（时钟旁的图标）。单击其图标即可恢复窗口，右键单击可关闭加载器。可在 **选项 > 注入后最小化加载器** 中关闭此功能。
- **从 vodka 的 mods 文件夹启动。** 在加载器中勾选 **选项 > 在 vodka 的 mods 文件夹中保留一份副本**，修改器就会随游戏启动，无需运行 `gta6master.exe`。加载器会自动找到正在运行的 vodka，否则会让你选择其文件夹。加载器每次启动时都会更新这份副本，因此请不时打开它以获取新版本。在 vodka 中禁用的修改器会保持禁用。取消勾选即可移除副本。
- **手柄。** 按住 **RT (R2)** 并按 **十字键左** 打开或关闭菜单。十字键在菜单中移动，**A (×)** 选择，**B (○)** 返回或关闭菜单，**LB / RB (L1 / R1)** 切换标签页，**Y (△)** 将当前选中项添加到收藏或从收藏中移除。在滑块上，十字键左 / 右调整数值。可在 **设置** 中关闭此快捷键。
- **自动更新。** 加载器启动时会在 GitHub 上检查新版本，发现新版本后会列出新功能，并先询问再安装。安装时会校验下载文件、卸载修改器、替换文件并重新启动。可在 **选项** 菜单中取消勾选 **启动时检查更新**，或点 **立即检查更新** 手动检查。拒绝某个版本后，启动时不会再提示该版本。
- **更多语言。** 英文、简体中文、德语、法语、西班牙语、意大利语、巴西葡萄牙语、荷兰语、日语和阿拉伯语。
- **自动注入。** 加载器发现 `vodka.exe` 后会自动注入，会先等待游戏运行约 15 秒。手动卸载后，不会再次注入同一个游戏窗口。
- **关闭即卸载。** 关闭 `gta6master.exe` 会从它注入过的游戏中卸载修改器。
- **修改器图标。** 程序使用带红色 “T” 角标的 GTA VI 图标。
- 菜单快捷键避开了 vodka 的 F5–F10：**Insert**/**Home** 打开菜单，**End** 传送到标点，可在 **设置** 页修改。
- **玩家** 页新增 **上帝模式** 复选框，**武器** 页新增 **所有武器无限弹药**。

## 功能

| 页面 | 主要功能 |
| --- | --- |
| 玩家 | 上帝模式、生命与护甲、无限体力、通缉等级与永不通缉、快速奔跑、隐身、禁止倒地、射线命中秒杀、传送到射线命中点 |
| 载具 | 按分类、收藏和最近从 329 种车型中刷车、喷漆（主颜色和副颜色）、维修与自动维修、加速、氮气、防弹轮胎、无限燃油、车门、车灯、配件 |
| 武器 | 获取和装备武器、武器组合、补充弹药和无限弹药 |
| 游戏内秘籍 | 游戏自带秘籍，可自由组合：免疫摔伤、燃烧弹药、爆炸霰弹枪、屏幕滤镜、现金、护甲、降落伞、时间与天气、秘籍载具 |
| 传送 | 标点传送与自动传送、保存位置、坐标传送、撤销传送 |
| 世界 | 时间和天气控制、游戏速度（0.1x-2x）、交通和行人密度、停电效果、周边区域操作 |
| 进度 | 角色属性等级、犯罪档案与分数、伴侣关系（两者都可锁定）、现金和 BuckMe（银行）存款 |
| 脚本 | 你自己的 Lua 页面和自动化脚本 |
| 设置 | 语言、菜单快捷键和标点传送键、速度表悬浮窗与单位、日志 |

本修改器不提供穿墙：在 vodka 运行器中它会导致游戏崩溃（[#9](https://github.com/dliedke/gta6master-vodka/issues/9)）。请改用 [Kerosene](https://github.com/ACDevkit/Kerosene) 模组的穿墙功能。

界面支持英文、简体中文、德语、法语、西班牙语、意大利语、巴西葡萄牙语、荷兰语、日语和阿拉伯语。默认跟随 Windows 显示语言，不支持时使用英文。也可在加载器的 **语言** 菜单中选择。语言、收藏和设置会保存到当前 Windows 用户。

## Lua 脚本

将 `.lua` 文件放入 `%LOCALAPPDATA%\gta6master\scripts`，然后在 **脚本** 页点 **重新加载脚本**。脚本可以添加页面、开关修改器选项、调用游戏 Native 和读写内存。详见 [Lua 脚本参考](lua-scripting.zh-CN.md) 和 [示例](../examples/)。

## 命令行

```powershell
.\gta6master-cli.exe list
.\gta6master-cli.exe attach <PID>
.\gta6master-cli.exe detach <PID>
```

## 常见问题

- 日志位于 `%LOCALAPPDATA%\gta6master\logs\gta6master-<PID>.log`，**设置** 页的 **日志** 部分会显示最新消息。
- 如果选项一直是灰色，说明游戏仍在加载，请稍候。注入后修改器会在几分钟内持续重试。
- 许多功能尚未在游戏中完整测试，如遇问题欢迎反馈。

## 构建

需要安装带 C++ 桌面开发工作负载的 Visual Studio，以及 CMake 3.24 或更高版本。

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

程序输出到 `build\bin\Release`。每次推送到 `main` 时，GitHub Actions 也会构建 Release ZIP。

## 致谢

- **[oakboat/gta6master](https://github.com/oakboat/gta6master)**（oakboat 及贡献者）是原版修改器，这里几乎所有内容都来自该项目。请为原项目点星支持。
- **[vodka](https://github.com/skuza-oss/vodka)** 和 **[VIctory](https://github.com/Marvisak/VIctory)** 是修改器配合使用的 runner。
- **[Dear ImGui](https://github.com/ocornut/imgui)**、**[MinHook](https://github.com/TsudaKageyu/minhook)** 和 **[Lua](https://www.lua.org/)** 按各自许可证使用，许可证随发行 ZIP 一同提供。

## 提示：圆满结局

GTA VI 有一个圆满结局 **Two Years Later**（两年后），杰森和露西亚都活了下来，并和儿子在一起。下面有剧情结局的剧透。

<details>
<summary>如何达成 <b>Two Years Later</b> 结局</summary>

**1. 最后一个任务之前**

| 条件 | 要求 | 在修改器中 |
| --- | --- | --- |
| 伴侣关系 | 🔥 最高等级（4/4） | **进度** 标签页：把 **伴侣关系点数** 设为 100，点击 **设置**，然后打开 **锁定伴侣关系** |
| 杰森的犯罪档案 | 职业 | **进度** 标签页，**杰森**：在 **杰森的档案** 中选择 **职业**，然后打开 **锁定杰森的档案** |
| 露西亚的犯罪档案 | 职业 | **进度** 标签页，**露西亚**：在 **露西亚的档案** 中选择 **职业**，然后打开 **锁定露西亚的档案** |
| BuckMe 家庭储蓄 | 2,000,000 美元 | **进度** 标签页，**资金与福利**：存入金额，然后在游戏中转入家庭储蓄 |

钱必须存在家庭储蓄中，个人账户里的钱不算。

**2. 最终任务中的选择**

1. 射杀 Méndez，拒绝他的交易。
2. 在桥上选择 **Swim for It**（游泳逃走）。
3. 出现 **Exit**（下车）选项时，在时间结束前和露西亚一起下车。
4. 杰森必须徒手下车，不能拿武器。

**3. 圆满结局会发生什么？**

杰森被捕，露西亚成功逃脱。两年后，她用这笔钱换回了杰森的自由，两人带着儿子一起离开。

如果你已经通关，不一定要重新开始。片尾字幕之后，你仍然可以提升犯罪档案并攒钱。但伴侣关系等级会被固定，可能需要读取更早的存档。

</details>
