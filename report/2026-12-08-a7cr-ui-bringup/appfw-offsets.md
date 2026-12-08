# A7CR 2.01 appFw.so 关键地址定位（只读）

> 早期静态调查记录。后续 GOT 核对将表基址修正为 `0x58dbf18`，create_screen 槽在 `+0x20`；当前 JSON 已同步更正。原厂主界面、MENU、DOWN 导航已实际通过，见 [最终验收](README.md)。下文旧推导和未定位项保留为调查历史。

日期：2026-12-08。范围：本机只读静态逆向，不改固件、不运行 guest、不写 `/tmp`。

## 0. 对象身份（实测）

对象不是 `im.elf`。`im.elf` 只是 loader stub，A7CR 与 A7M4 **字节相同**：

| 对象 | 大小 | SHA-256 |
| --- | --- | --- |
| `im.elf`（A7CR = A7M4） | 40,920 | `5171f576d8b76cfbf15581389183b390c445bd6ff9dd97fd6668c5f64e77dc91` |
| A7CR `usr/lib/appFw.so` | 99,960,744 | `6848096ac8c0c736dd084ee813215c2937c055908c36660cf274ba7249db608e` |
| A7M4 `usr/lib/appFw.so` | 98,212,632 | `1e1b9202eaa69198f20df03dbfdab2f103b206cc4ebcd2e7bd817e6a710018a2` |

A7CR 路径 `final/a7cr-qemu/runtime/analysis/menu-root/usr/lib/appFw.so`；A7M4 对照
`final/a7m4-qemu/runtime/analysis/menu-root/usr/lib/appFw.so`。两者均 `DYN`、stripped
（`.dynsym` 各只有 1 个具名定义）。

两文件第一个 `PT_LOAD` 均为 `p_offset=0 / p_vaddr=0`，因此 **`.text`、`.rodata`、
`.rela.dyn` 内 `file_offset == VA`**；`.data.rel.ro` 段另有 `+0x10000` 的偏移
（A7CR `sh_addr=0x51b82a0` vs `sh_offset=0x51a82a0`），表中已分别给出两个值。

## 1. 结果

| 对象 | A7CR VA | 段 / 文件偏移 | 证据 | 等级 |
| --- | --- | --- | --- | --- |
| `Application_System_Init` | `0x17969f8` | `.text` / `0x17969f8` | `readelf -sW` 唯一具名导出，`FUNC GLOBAL size=264`（A7M4 同法得 `0x183dbc0` size=232，与已知值一致） | 实测 |
| `entry_thread` | **unknown** | — | A7M4 `0x183dfe8` 已由反汇编确认是 `uxengine_init2(...)` 的线程入口（`sub sp,sp,#0xbc0` 后紧跟 `bl uxengine_init2@plt`）。A7CR 侧用 `adrp`+`add` 交叉引用未命中（见 §4，工具对两个目标均返回 0 组，说明该扫描器未工作，不能据此否定），raw 8B 指针扫描也只命中 `.dynsym` 自身，故 **未定位**，不猜 | unknown |
| `view::create_screen` 实现 | `0x17cdbe0` | `.text` / `0x17cdbe0` | 常量签名全中且唯一（§2） | 实测 |
| view 分发表 slot 0 | `0x58dbf38` | `.data.rel.ro` / `0x58cbf38` | `.rela.dyn` 中 `R_AARCH64_RELATIVE`，`rela[567075]`（表项文件偏移 `0xd0a4a0`），`addend = 0x17cdbe0`，`r_offset = 0x58dbf38` | 实测 |
| view 分发表基址 | `0x58dbf28` | `.data.rel.ro` / `0x58cbf28` | 由上项按 A7M4 已验证的“slot 0 在基址 +0x10”规则反推；与 A7M4 报告引用的 A7C2 布局 `0x58dbf28/0x58dbf38` 完全一致 | 推导（表头字节未 dump） |
| `AppConfig.so` 比较串 | `0x370cdb0` | `.rodata` / `0x370cdb0` | 文件内 `"AppConfig\0"` 全局仅 1 处 | 实测 |

### 1.1 需更正的对照值

任务书给出 A7M4 `AppConfig.so` 比较串为 `0x5db99a8`，**实测不成立**：A7M4 该串只有
一处，位于 **`0x37b7680`**（`.rodata`）。`0x5db99a8` 落在 `.bss`
（A7M4 `.bss` 起 `0x5db9328`），无文件内容，不可能是字符串。

## 2. `create_screen` 序言：常量相同，寄存器不同

A7M4 `0x186a51c`（逐条）：

```
186a51c: a9b17bfd  stp  x29, x30, [sp, #-240]!
186a520: d28bc108  mov  x8, #0x5e08
186a53c: 91463321  add  x1, x25, #0x18c, lsl #12
186a544: 91392021  add  x1, x1, #0xe48
186a554: d29f4802  mov  x2, #0xfa40
186a568: b900001f  str  wzr, [x0]        ; 0xfa4 步长清零循环
186a56c: 913e9000  add  x0, x0, #0xfa4
```

A7CR `0x17cdbe0`：

```
17cdbe0: a9b07bfd  stp  x29, x30, [sp, #-256]!
17cdbe4: d28bc108  mov  x8, #0x5e08
17cdbfc: 914632e2  add  x2, x23, #0x18c, lsl #12     <-- Rt/Rn 与 A7M4 不同
17cdc04: 91392042  add  x2, x2, #0xe48              <-- Rt/Rn 与 A7M4 不同
17cdc10: d29f4803  mov  x3, #0xfa40                   <-- Rd 与 A7M4 不同
17cdc2c: b900001f  str  wzr, [x0]
17cdc30: 913e9000  add  x0, x0, #0xfa4               ; 同一 0xfa4 步长清零循环
```

结论：**代码形状与 4 个常量一致，寄存器分配不一致**。A7M4 的逐字节指令匹配
（`91463321` / `91392021` / `d29f4802`）在 A7CR 上会失败——A7CR 只有
`mov x8,#0x5e08` 一个字面完全相同；`add x1,x25,#0x18c,lsl#12` 与 `mov x2,#0xfa40`
在 A7CR 全文件出现 **0 次**。定位必须把 Rd/Rn 字段（bit 0..9）屏蔽后再匹配。

匹配法（`tools/a7cr_appfw_offsets.py`）：`movz #0x5e08`、`add #0x18c,lsl#12`、
`add #0xe48`、`movz #0xfa40` 四个字族在 ±0x30 字节窗口内同时出现即命中；函数起点取
最近的前置 `stp x29,x30,[sp,#imm]!`。两文件各命中 **1 个**候选，A7M4 落回已知
`0x186a51c`，A7CR 得 `0x17cdbe0`。签名扫描不会与 A7CR 的 `0x17cdb00`（另一函数，
无 `0xfa40`）混淆。

## 3. A7M4 偏移不能按常量差直接套用

| 度量 | 结果 |
| --- | --- |
| 独立定位的两个锚点差值 | `Application_System_Init`: `0x17969f8 - 0x183dbc0 = -0xa71c8`；`create_screen`: `0x17cdbe0 - 0x186a51c = -0x9c93c` |
| 差值是否恒定 | **否**，两值差 `0xa2ec` |
| `.text` 同偏移 4 KiB 块逐字节相同比例 | **4 / 8342 = 0.05%** |

两者共同说明：A7CR 与 A7M4 的 appFw 是独立构建，布局已重排。**任何 A7M4 偏移
（含 `0x584e0a8`、`0x183dfe8`）都不得平移到 A7CR**，必须逐项独立定位。A7CR 的
分发表落在 `0x58dbf38` 而非 `0x584e0a8`，即为反例。

## 4. 未解决 / unknown

1. **`entry_thread`（unknown）**：A7M4 `0x183dfe8` 的语义已确认（`uxengine_init2`
   调用者），但 A7CR 对应函数未定位。`tools/a7cr_appfw_xref.py` 对 A7M4 已知的
   `create_screen` 也返回 0 组 `adrp`+`add` 对，说明该 ADRP 解码路径本身有缺陷
   （本文件 `create_screen` 确有 `.rela.dyn` 引用，必然存在取址代码）。因此 A7CR
   的“0 组”不能作为否定证据，`entry_thread` 保持 unknown。下一步应先用 objdump
   在 A7CR `0x17969f8 + 0xe8` 之后逐个函数核对 `uxengine_init2@plt` 调用者。
2. **`dispatch_base = 0x58dbf28` 为推导值**：只证明了 slot 0 在 `0x58dbf38`；
   表头（`0x58dbf28` 起）字节未 dump，槽位数量与相邻槽语义未验证。
3. `create_screen` 是否在 A7CR 实际运行中被调用，本次**未做动态验证**（只读静态）。
   `0x17cdbe0` 是静态地址，不能当作“UI 已建屏”的证据。

## 5. 复现（只读）

```bash
cd final/a7cr-qemu
export TMPDIR=$PWD/runtime/analysis/tmpdir
mkdir -p "$TMPDIR"
python3 runtime/analysis/tools/a7cr_appfw_offsets.py \
        --json runtime/analysis/a7cr-appfw-offsets.json
python3 runtime/analysis/tools/a7cr_appfw_xref.py \
        runtime/analysis/menu-root/usr/lib/appFw.so 0x17cdbe0 0x17969f8
```

反汇编窗口（无需 python）：

```bash
O=aarch64-linux-gnu-objdump; F=runtime/analysis/menu-root/usr/lib/appFw.so
$O -d --start-address=0x17cdbe0 --stop-address=0x17cdc60 $F   # create_screen
$O -d --start-address=0x17969f8 --stop-address=0x1796b00 $F   # Application_System_Init
readelf -sW $F | grep Application_System_Init
readelf -rW $F | grep -i 17cdbe0
```

`a7cr_appfw_offsets.py` 同时重算 A7M4 侧四项，A7M4 输出与已发布值
（`0x183dbc0`/`0x186a51c`/`0x584e0a8`）逐项相同，作为方法自检。

## 6. 工具

| 路径 | 作用 |
| --- | --- |
| `runtime/analysis/tools/a7cr_appfw_offsets.py` | 身份、具名导出、签名定位、`.rela.dyn`、`AppConfig`、相似度；`--json` 输出本次结果 |
| `runtime/analysis/tools/a7cr_appfw_xref.py` | 单 VA 交叉引用：`adrp`+`add/ldr`、`R_AARCH64_RELATIVE`、raw 指针；已知 ADRP 解码有缺陷，见 §4.1 |
| `runtime/analysis/a7cr-appfw-offsets.json` | 机器可读结果 |

均只以 `rb` 打开目标文件；未修改固件，未改动 `runtime/analysis` 下既有 `.py`，
未写 `/tmp`（临时目录为项目内 `runtime/analysis/tmpdir/`，本次未落任何文件）。
