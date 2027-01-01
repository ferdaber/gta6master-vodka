# Scarlett 载具模型目录与名称解析

日期：2026-11-30。目标为 Scarlett 1.0.2.1。此次只读取游戏 EXE、游戏 IDB 和既有 PS5 菜单，未连接运行中的游戏、执行游戏函数、运行测试或改动修改器功能。游戏 IDB 关闭自动分析，退出不保存。

## 结论

可以继续扩充刷车列表，已定位游戏的模型目录、名称标签查询和文本解析链。目录由游戏运行时建立，当前 EXE 中的对应全局变量是占位值，不能从静态文件报告 Scarlett 已加载车型的实际数量。

另已完整导出 PS5 菜单的 **327 条模型记录、24 个分类、41 个显式备用名称**。通过 Scarlett EXE 中的字符串和 64 位模型哈希算法，匹配出其中 **30 个模型内部名称**；两组去重后，69 条记录已有可读名称，其余 258 条仍需游戏文本查询。导出文件为 [ps5-vehicle-catalog.csv](ps5-vehicle-catalog.csv)。

327 是 PS5 菜单候选记录数，不是 Scarlett 的车型总数，也不是已验证可以生成的车型数量。表中包括挂车、列车等条目，需要单独处理。

## 游戏目录的读取路径

以下均为 Scarlett RVA，运行时需加游戏映像基址；IDA VA 为 `0x140000000 + RVA`。

| 项目 | RVA | 证据 |
| --- | --- | --- |
| 按模型 key 索引的目录全局指针 | `0x0A922F30` | 多处按 entry `+0x20` 的 uint64 比较模型 key |
| 目录记录存储区全局指针 | `0x0AB83EC0` | 目录数组存的是相对此区域的 uint32 偏移 |
| 目录构造 | `0x05D50280` | 分配 `0x30` 字节，vtable `0x063E6360`，写入全局指针 |
| 目录条目添加 | `0x032E4FC0` | 将 `entry - storage_base` 作为 uint32 偏移追加，增加 count |
| 条目删除 | `0x032E4E20` | 按模型 key 查找，删除数组元素，并减少 count |
| 按模型 key 查找的示例 | `0x000C6700` | 同时存在顺序查找和二分查找路径，检查 entry 就绪状态 |

目录头的已确认字段：

| 偏移 | 类型 | 含义 |
| --- | --- | --- |
| `+0x10` | uint32 | 数组容量 |
| `+0x14` | uint32 | 当前条目数 |
| `+0x18` | uint32* | 条目相对偏移数组；每项 4 字节 |
| `+0x20` | uint8 | 排序模式标志 |
| `+0x21` | uint8 | 排序尚需更新的标志 |

条目本身的已确认字段：

| 偏移 | 类型 | 含义 |
| --- | --- | --- |
| `+0x10` | pointer | 元数据 payload |
| `+0x19` | uint8 | 就绪状态；游戏查询方要求为 1 |
| `+0x20` | uint64 | 模型 key，与实体 archetype `+0x60` 使用的 key 对应 |

遍历可按下面的只读逻辑进行，不需要调用游戏的添加、删除或排序函数：

```text
catalog = *(image_base + 0x0A922F30)
storage = *(image_base + 0x0AB83EC0)
count   = *(uint32*)(catalog + 0x14)
offsets = *(uint32**)(catalog + 0x18)
for each offset in offsets[0 .. count):
    if offset == 0: skip
    entry = storage + offset
    if *(uint8*)(entry + 0x19) != 1: skip
    model   = *(uint64*)(entry + 0x20)
    payload = *(pointer*)(entry + 0x10)
```

此目录还服务车辆配置、改装和名称等元数据查询；“存在条目”不能代替模型有效性检查。实现时应在脚本线程分批读取、核对头部和指针稳定性、限制 count，并将名称和 key 复制成菜单使用的快照。目录变动后重新获取，不能跨帧长期保留 entry/payload 指针。

## 模型编号、名称和年份

| 信息 | 已确认入口 | 实际行为 |
| --- | --- | --- |
| 模型是否有效 | hash `0xF848F103C6D37271`，handler `0x0445F9B0` | 调用 `0x0166AE10`，检查模型索引或后备解析 |
| 模型是否属于载具 | hash `0xD21824F5CAB09D98`，handler `0x04460540` | worker `0x05E523C0`：解析 archetype，检查 `(*(byte*)(arch+0x99) & 7) == 5` |
| 模型显示名称标签 | hash `0x18E48FD30685E9FA`，handler `0x04A82D90` | worker `0x04AB2A70(outLabel*, uint64 model)`，读取 archetype `+0x118`，输出 uint32 |
| 现有实体的名称标签回退 | worker `0x04AAA8C0` | 先查实体特定配置；失败后读模型目录 payload `+0xB0` 的 uint32 标签 |
| 车型年份候选接口 | hash `0xE88BDD93351703EB`，handler `0x04A87560` | worker `0x04AAA3F0`，读取 payload `+0x14` 的 int32 |

`0x18E48FD30685E9FA` 的返回值是**名称标签编号**，不是 `char*`。应使用 `invoke<uint32_t>(hash, uint64_model)`，再查文字。模型 key 本身必须保持完整 uint64，不能截断为 GTA V 风格的 uint32。

payload `+0x14` 曾作为分类候选检查，但 `0x00685010` 将同一字段与 1995、2005 比较，支持其为车型年份的解释，**不能用它作为 24 类菜单分类**。尚未完整确定这些菜单分类与 Scarlett 元数据枚举的对应关系。

目录 payload `+0x08` 还被 `0x032E4E20` 传给 `0x04F66800(5, text)`，生成模型 key。`0x032E4FA0` 也使用同一路径。哈希候选 `0x04F66DE0` 和 `0x04F67220` 处理 NUL 结尾的字节字符串；前者经过字符映射。对 EXE 中的小写车型字符串使用对应的 MurmurHash3 x64 128 算法、取最终低 64 位，成功与 PS5 表的 30 个 key 对应。

这提供内部模型名称的提取线索，但内部名不是品牌名或本地化显示名。CSV 的 `technical_name` 仅记录已经与目标 key 匹配的字符串，不猜测其他名字。

## 名称标签到文字的调用链

已定位 Scarlett 内部文本查询，既有车辆显示调用方提供了交叉证据：

```cpp
// 语义签名，非数据库中已有的原始符号名。
const char* LookupLabel(uint64_t* reference, uint32_t label, bool empty_on_missing);
// RVA 0x00B85CF0

const char* LookupLabelWithoutReference(uint32_t label, bool empty_on_missing);
// RVA 0x010FBF80
```

`0x010FBF80` 建立值为 `0xFFFFFFFF00000000` 的 8 字节临时引用，再调用 `0x00B85CF0`。后者进入文本锁 `0x0AB444B8`，调用 `0x0375D280(reference, label, 0)`，释放锁并返回字节字符串指针。第二个布尔参数为 false 时，未命中保留空指针；为 true 时回退到空串。

`0x0088B5E0` 读取实体 archetype `+0x118` 标签，调用 `0x010FBF80(label, true)`，再复制到界面缓冲区，是实际游戏调用方。另一调用方 `0x022C9FF0` 按两个标签依次查询，并调用 `0x04DAC8F0`，该函数明确逐字节复制至 NUL，因此这里不是 UTF-16 字符串指针。

建议在脚本线程调用并立即复制到自有字符串，不把游戏返回指针直接交给界面长期使用。文本资源可能未加载、语言可能变化，查询失败需显示内部名/备用名，并允许后续刷新。游戏文本语言与修改器自身的中英文选项需要分别处理；静态分析未验证所有语言的实际文本和编码内容。

## 已导出的 PS5 候选表

分析对象为 `LeonidaLoader V0.2_简体中文_katou整合.elf`，外层 SHA-256：`e6a4d11ca71b46412052aa1c3f5d4f33893fda7b69dd08570b4077e765efdb8b`。内层 ELF 从外层文件偏移 `0x12180` 开始。

- `kVeh` 内层 RVA `0xA1490`，大小 `0x1470`，327 条，每条 `0x10` 字节。
- 记录布局为 `{uint64 model; uint32 label; uint8 category; uint8 flags; uint16 name_offset;}`。
- `kVehClass` 内层 RVA `0xA3610`，24 条，每条 12 字节：`{uint16 first; uint16 count; uint32 name_offset; uint32 label;}`。
- 中文版代码实际使用内层 RVA `0xDAF60` 的新文字池。`get_item` 的 `0x22A88` 和 `gfx_tick` 的 `0x15C9A` 均通过 RIP 相对 LEA 引用它；**不能直接用旧 `kVehText` 符号的基址加新版 offset**，否则名称会错位。英文分类由原池前 24 个分类名按序对应；中文分类及显式备用名称取实际新池。
- 已核对所有分类范围、327 个非重复的 uint64 模型 key，备用名称共 41 条。
- `ps5_flags` 仅原样导出，未完整解释；尤其不能将该字段当作已经验证的可生成标志。

部分已有内部名称的车型：

| 内部名 | 模型 key | PS5 分类 |
| --- | --- | --- |
| `yosemite` | `0x3A3B70BC9FAEDEE9` | 肌肉车 |
| `bison` | `0x81BDC927EE9C8D03` | 皮卡 |
| `caracara4x4` | `0x72FF33CB56CBAFCB` | 皮卡 |
| `sandkingxt` | `0x0BC314DB3E5FF14F` | 皮卡 |
| `swamp` | `0x1064EA864C37F874` | 越野车 |
| `bulldozer` | `0xDB4399E43A1C19DE` | 工业车辆 |
| `digger` | `0xC5D7B9CD1CA9D5DE` | 工业车辆 |

CSV 中 `technical_name_image_rva` 是对应字符串在 Scarlett 映像中的 RVA，不是文件偏移，也不是函数入口。327 条表项并未在游戏中逐一请求或生成。

## 菜单使用的目录：vehicles.tsv

用户提供的 `vehicles.tsv` 包含 `model/mm3_lo64/label/display` 四列，共 329 个非重复模型。离线计算确认全部模型 key 与小写内部名的 MurmurHash3 x64 128、seed 0、h1 一致；其中包含以上 PS5 表全部 327 个 key，另外两个是 `annihilator`、`jetmax`。325 条有显示名称，4 条（`annihilator`、`bus2_dmg`、`bus2_frag`、`jetmax`）用内部名回退。

原始表保存在 [data/vehicles.tsv](../data/vehicles.tsv)，由 [tools/import_vehicle_catalog.py](../tools/import_vehicle_catalog.py) 生成 [src/vehicle_catalog.inc](../src/vehicle_catalog.inc)。导入器按完整 key 合并 PS5 分类、拒绝重复/无效字段并按显示名称排序；另外两个车型暂归入“其他”，不推测平台目录分类。普通 C++/CI 构建直接使用已提交的生成文件，不依赖 Python 或用户下载目录；修改数据后需重新运行导入器并编译 DLL。

菜单提供 329 个候选、24 类加“其他”和名称/内部名搜索，不读取上文的运行时目录。不同条目以稳定索引区分，重名不互相覆盖；筛选不重置已选模型，界面另显示已选车型。刷车按 uint64 key 进行，流程见[车辆生成分析](vehicle-spawn-scarlett.md)。

`label` 保留在 TSV 中用于溯源，显示名称直接来自 `display`，不将标签字符串当模型名或模型编号。车型名称随原始表。收录在目录中不代表 329 个模型均已在游戏内验证，尤其挂车、列车仍有独立生成流程的限制。
