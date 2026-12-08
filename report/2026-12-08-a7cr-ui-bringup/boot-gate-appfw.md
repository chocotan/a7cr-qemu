# A7CR `create_screen(0x308)` 之后的启动门与拍摄界面 id（只读静态逆向）

> 这是早期静态调查的范围与未知项记录。后续原线程快照确定音频等待，修复后原厂主界面、MENU、DOWN导航均已通过；无需完整成像模拟，见 [最终验收](README.md)。表基址更正已同步至 JSON。

日期：2026-12-08。对象：`final/a7cr-qemu/runtime/analysis/menu-root/usr/lib/appFw.so`
（99,960,744 B，SHA-256 `6848096ac8c0c736dd084ee813215c2937c055908c36660cf274ba7249db608e`）。
只读：以 `rb`/objdump 读取，未改固件、未改既有 `.py`、未写 `/tmp`。
机器可读结果：`runtime/analysis/a7cr-boot-gate.json`。

## 0. 结论速览（先给判据，再给细节）

| 问题 | 结果 | 等级 |
| --- | --- | --- |
| 1) 0x308 建屏后的后续 step 函数 | **unknown**（A7CR 的 `sequence_boot::run_i` / `run_i` 等价物未定位到函数地址） | unknown |
| 1b) `create_screen` 调用点 `0x1decf64` 的性质 | **不是 `bl create_screen`**：全文件 `bl 0x17cdbe0` 命中 **0** 次；该窗口用 `blr x8`（`i_view` 虚表 +0x10）**间接**调用 | 实测 |
| 1c) 该调用点所在函数 | `0x1dece20`，是 **presenter 工厂**（`cons/create_presenter_prop.h`），不是 sequence step | 实测 |
| 2) 该 step 等待的队列 id / 检查字段 | **unknown**（未定位到 step 函数，故未取到队列 id 与字段） | unknown |
| 3) promise/future 及满足者 | **unknown**，但给出 `i_sequence::impl::await_i` 字符串地址与非命中证据 | unknown |
| 4) 拍摄主界面 screen id 候选 | 候选 `0x308` 本身（=776，`scr0039_boot` 为启动屏）与 `0x1cf`(463)、`0x5d4` 字面量来源已定位；**真正的拍摄主屏 id 未证实** | 部分实测 |

任务书给的三条线索里，**两条在本文件上不可复现**（见 §2、§3），已按实测更正，未按线索臆测。

## 1. 已复核的锚点（与既有报告一致）

`create_screen` = `0x17cdbe0`，自有反汇编复核：

```
17cdbe0: a9b07bfd  stp  x29, x30, [sp, #-256]!
17cdbe4: d28bc108  mov  x8, #0x5e08
17cdbfc: 914632e2  add  x2, x23, #0x18c, lsl #12
17cdc04: 91392042  add  x2, x2, #0xe48
17cdc10: d29f4803  mov  x3, #0xfa40
17cdc2c: b900001f  str  wzr, [x0]          ; 0xfa4 步长清零循环
17cdc30: 913e9000  add  x0, x0, #0xfa4
```

`0x17cdbe0` 内部无任何 screen id 立即数、无 `create_screen` 递归、无日志字符串，
即**建屏动作本身不决定"等什么"**，门在调用者一侧 —— 与 A7C2 的形态一致。

### 1.1 分发表实测值（更正既有报告的表头假设）

`.rela.dyn` `R_AARCH64_RELATIVE` 逐项读出（`r_offset` = 槽 VA）：

```
0x58dbf08 -> 0x3743418    0x58dbf28 -> 0x17cdb00
0x58dbf10 -> 0x58dbef0    0x58dbf30 -> 0x17cdbb4
0x58dbf20 -> 0x58dbf00    0x58dbf38 -> 0x17cdbe0   <-- create_screen
0x58dbf40 -> 0x17b388c    0x58dbf48 -> 0x17ce918
0x58dbf50 -> 0x17b38f0    0x58dbf58 -> 0x17b396c   ...
```

`0x58dbf18` 被 GOT `0x5b9d240` 引用 → 该虚表基址是 **`0x58dbf18`**（不是 `0x58dbf28`）。
因此 `create_screen` 在这张表里是 **+0x20 槽**，`+0x00` 是 `0x58dbf18` 指向的 `0x3743418`。
既有 `a7cr-appfw-offsets.json` 的 `dispatch_base=0x58dbf28`（confidence: derived）**应视为不准**：
它把"slot0 在 base+0x10"这条 A7M4 规则套了过来，而 A7CR 上 `base+0x10` 恰好是 `0x17cdb00`。
本报告不改那份 JSON，只在此标注。

## 2. 线索复核：`0x1decf64` 到底是什么

### 2.1 `create_screen` 无直接调用者

```
$ grep -cE "bl\s+17cdbe0" runtime/analysis/tmpdir/appfw.dis
0
```

`0x17cdbe0` 只经 `.rela.dyn`（槽 `0x58dbf38`、GOT `0x5b9d240`→`0x58dbf18`）被引用，
即**只从虚表调用**。任务书把 `0x1decf64` 记为"create_screen 调用者"，
按指令读该处是：

```
1decf58: f9400828  ldr  x8, [x1, #16]
1decf5c: b9404a61  ldr  w1, [x19, #72]
1decf60: d63f0100  blr  x8            <-- 间接调用 i_view 虚表 +0x10
1decf64: aa1303e0  mov  x0, x19       <-- 返回后第一条，不是调用
1decf68: 940ac946  bl   209f480
```

`x1 = [x0]`，`x0 = [x19, #56]` = 该对象的 `i_view*`，`[+0x10]` 是 `i_view` 的
"建屏/建 presenter"槽。**结论：`0x1decf64` 是 `blr` 的返回地址，不是调用指令地址**；
把它当"调用点"会指向错误的语义。经由虚表就是为什么静态 `bl` 扫描必然为 0。

### 2.2 该函数是 presenter 工厂，不是 sequence step

`0x1dece20`（含上述 `blr` 的函数）逐段读：

```
1dece20: a9bc7bfd  stp  x29, x30, [sp, #-64]!
1dece54: b9000a65  str  w5, [x19, #8]        ; 存 screen kind
1dece78: f9400001  ldr  x1, [x0]             ; i_view vtable
1dece7c: f9401821  ldr  x1, [x1, #48]        ; +0x30 get_xxx
1dece98: d63f0020  blr  x1
1decea0: d2902500  mov  x0, #0x8128
1deceb4: d2800382  mov  x2, #0x1c            ; 0x1c = 28 B：ds_screen_id 组
1decebc: d290f001  mov  x1, #0x8780
1decee4: ... bl 1ca5128 / 1fcfb74 / 1ca5134 ; lock / 设置 / unlock
1decf04: cmp  w22, #0x4                      ; switch (kind) 0..4
1decf0c: adrp x0, 0x3ed8000 ; add #0xc58     ; 跳转表（字节偏移，sxtb*4）
1decf24: add  x1, x19, #0xe20
1decf8c: add  x1, x19, #0xe40
1decf94: add  x1, x19, #0xe60
1decf9c: add  x1, x19, #0xe80
1decfa4: adrp x22, 0x3d81000 ; add #0x2fa     ; "cons/create_presenter_prop.h"
1decfa8: adrp x24, 0x3704000 ; add #0xd68     ; "assert at %s:%d"
1decfd4: adrp x20, 0x3ee7000 ; add #0x6a8     ; "scr0039_boot_presenter::scr0039_boot_presenter(...)"
```

即：`0x1dece20` 用 5 路 switch 走不同子对象偏移，越界分支打印
`assert at %s:%d` + `cons/create_presenter_prop.h` + `scr0039_boot_presenter::...`。

跳转表已逐字节解码（`0x3ed8c58` = `00 1a 1c 1e 1e`，`sxtb#2` 相对 `0x1decf24`）：

| case | offset | 目标 | 子对象 |
| --- | --- | --- | --- |
| 0 | 0 | `0x1decf24` | `+0xe20` |
| 1 | +26 | `0x1decf8c` | `+0xe40` |
| 2 | +28 | `0x1decf94` | `+0xe60` |
| 3, 4 | +30 | `0x1decf9c` | `+0xe80`（3/4 共用） |

四个分支都汇合到 `0x1decf28` → `bl 0x1ac58d8`（登记该子对象的 `ds_screen_id` 组，`x2=#0x1c`=28 B），
**没有任何分支去 receive / await**。
这是 **`create_presenter_prop`（presenter 工厂）的 A7CR 实现**，
`scr0039_boot_presenter` 只是它的一个 case 标签（与 `0x308 = scr0039_boot` 互证），
**它不是 boot sequence 的 step，也不等任何消息队列**。原始推断"向上找 run_i"在这里断链。

## 3. A7CR 侧 `sequence_boot` / `run_i` / `await_i` 的定位状态

### 3.1 语义所需的字符串都在（供后续定位用，本次未连到代码）

| 字符串 | VA | 含义 |
| --- | --- | --- |
| `sequence_boot` | `0x4c04370` | 序列名 |
| `sequence/sequence_boot.cpp` | `0x4c14f4a` | 源文件 |
| `sequence_boot::run` | `0x4c1510e` | 入口 |
| `void model::sequence_boot::run_i()` | `0x4c155b8` | **step 本体名** |
| `void model::sequence_boot::run_procam()` | `0x4c153d8` | 子步 |
| `N5model13sequence_bootE` | `0x4c14c08` | typeinfo |
| `model::i_sequence::result_t model::i_sequence::impl::await_i(const uint32_t*, uint32_t)` | `0x4c0f880` | **promise/await 等价物** |
| `sequence_cold_boot` / `sequence_ssbi_cold_boot` | `0x4c04345` / `0x4c04358` | 冷启动序列 |

`await_i(const uint32_t*, uint32_t)` 的签名本身就是"**等一组事件（数组 + 数量）**"，
与 A7C2 的 boot future 同构；字符串存在说明该模板实例在 A7CR 二进制里，
但**本次未把它的 vtable 槽和调用者连起来**（见 3.2 的失败记录）。

### 3.2 未连起来的原因（负面证据，照实记）

1. `adrp` 到 `0x4c0f000` / `0x4c15000` 页的交叉引用很多（各 20+ 组），但这些页是**字符串池**，
   引用它们的是各处的 `__FILE__`/函数名日志，不是 `run_i` 的唯一 vtable 引用 —— 无法据此挑出 step。
2. `sequence_boot::run_i` 与实际调用者的连接必须走**虚表 + typeinfo**（`0x4c14c08`），
   本次没完成 `typeinfo → vtable → slot → caller` 链。
3. 已抽到的近邻线索（未验证，**不可当结论**）：
   `0x3059338` `adrp x19,0x4c15000` / `0x3059344 add x19,x19,#0x480`
   → 指向 `0x4c15480` = `adf_set_volume_i` 名串，说明 `0x30593xx` 属于
   `sequence_boot.cpp` 翻译单元内某函数；**该函数是否 `run_i` 未证实**。

### 3.3 队列 id 与检查字段：unknown，原因

未定位 step 函数 ⇒ 未取到它 `receive` 的队列 id 与 `ldr w?,[x?,#off]` 字段比较。
本次**没有**给出任何猜测地址。A7C2 的 `0x2003/0x8201` 是 A7C2 自己的命令号，
按 A7CR 已证的"布局独立重排"（`.text` 同偏移 4 KiB 块相同率 0.05%），不可平移。

## 4. 拍摄主界面 screen id

### 4.1 `0x308` 的语义（可确认）

`0x1decfa4` 的 assert 分支把 `0x308` 这条 kind 直接落到 `scr0039_boot_presenter::...`，
即 **`0x308` = `scr0039_boot`（启动屏）**，与任务书线索一致。它不是拍摄主屏。

### 4.2 候选 id 与依据

| 候选 | 依据 | 等级 |
| --- | --- | --- |
| `0x308` (776) | presenter 工厂 assert 串落在 `scr0039_boot_presenter`；`create_screen(0x308)` 即启动屏 | 实测 |
| `0x1cf` (463) | `0x36ec7f4 mov w0,#0x1cf` 作为**参数**传给 `0x36ec800 bl osal_create_waitable_thread@plt` 所在函数；该函数同时用 `0x58db370` 起的 24 槽 `0x4c03a..`（`sequence_set_release_lock_dummy_*`）表 + `0x58db4b0` 作分发表 | 实测（语义 unknown） |
| `0x5d4` | `0x36ec7e8 adrp x0,0x36ec000 / add #0x5d4` = 指向自身代码的线程入口常量 | 实测（非 screen id） |

全文件 `mov w?, #0x308` 共 **23** 处、`movz` 0 处，分散在 `0x16a7178 … 0x2d4d260`；
本次**未**逐点区分"参数 vs 比较 vs 结构偏移"，因此 **拍摄主界面 id 未证实，记 unknown**。
可执行的下一条命令（留作后续）：

```bash
grep -nE "mov\s+w[0-9]+, #0x308" runtime/analysis/tmpdir/appfw.dis   # 23 处
# 逐点回溯：取 bl create_screen 的虚表跳板（blr x8）前的 w1/w5，而不是 0x308 字面量
```

理由：A7CR 的屏 id 是**运行时参数**（`0x1dece54 str w5,[x19,#8]`），
主屏 id 更可能出现在 **controller `open_screen(cur,next,prev)` 的 w 寄存器装填**处，
而不是 `create_screen` 邻近的立即数。

## 5. 与任务书线索的差异（必须知悉）

1. **`create_screen` 没有直接 `bl` 调用者**；`0x1decf64` 是 `blr x8` 的返回地址，
   其所在函数 `0x1dece20` 是 `create_presenter_prop`（presenter 工厂），不是 `run_i`。
2. **分发表基址不是 `0x58dbf28`**：GOT `0x5b9d240` → `0x58dbf18`；
   `0x58dbf28/0x30/0x38` 分别是 `0x17cdb00 / 0x17cdbb4 / 0x17cdbe0`。
3. **既有 `analysis/appfw-decompile/corpus` 不是 A7CR 语料**：
   `analysis/evidence/appFw.so` SHA-256 `2ea02f7e…` ≠ A7CR `6848096a…`，
   同 VA 字节不同（`0x17cdbe0` 起分别为 `fd7bb0a9…` 与 `d65e2e91…`）。
   该语料的反编译文本**不能**用于 A7CR 的函数体判读，仅可用于"同名函数存在性"参考。

## 6. 未完成 / 下一步（明确未验证）

| 项 | 状态 | 下一步 |
| --- | --- | --- |
| `sequence_boot::run_i` 的 A7CR VA | unknown | 由 `typeinfo 0x4c14c08` → vtable(`.data.rel.ro`) → 读 `sequence_boot::run`(`0x4c1510e`) 的槽 → 找 `run` 里调 `run_i` 的 `blr` |
| step 等待的队列 id | unknown | 定位 `run_i` 后取 `receive`/`await_i` 的第 1 实参（事件 id 数组基址）+ 表内容 |
| 检查字段 | unknown | 同上的 `ldr w?,[x?,#imm]` + `cmp` 窗口 |
| promise/future 满足者 | unknown | 追 `await_i(const uint32_t*, uint32_t)` 的 `uint32_t*` 元素由谁写（`str` 到该表） |
| 拍摄主屏 id | unknown | 读 `presenter_controller_manager::open_screen` 等价物三个 `ds_screen_id` 实参的装填点 |

## 7. 复现（只读）

```bash
cd final/a7cr-qemu
F=runtime/analysis/menu-root/usr/lib/appFw.so
O=aarch64-linux-gnu-objdump

# 本次使用的全量反汇编（可重建的派生件，413 MB）
$O -d $F > runtime/analysis/tmpdir/appfw.dis

$O -d --start-address=0x17cdbe0 --stop-address=0x17cdcb0 $F   # create_screen 序言
$O -d --start-address=0x1dece20 --stop-address=0x1ded040 $F   # presenter 工厂 + blr x8
$O -d --start-address=0x36ec760 --stop-address=0x36ec830 $F   # 0x1cf / 0x5d4 / 线程创建

grep -cE "bl\s+17cdbe0" runtime/analysis/tmpdir/appfw.dis        # 0
python3 - <<'EOF'                                                # 分发表实测
from elftools.elf.elffile import ELFFile
elf=ELFFile(open('$F','rb'))
for r in elf.get_section_by_name('.rela.dyn').iter_relocations():
    if r['r_info_type']==1027 and 0x58dbf00<=r['r_offset']<=0x58dbf88:
        print(hex(r['r_offset']),'->',hex(r['r_addend']))
EOF
```

## 8. 生成物与资源

| 路径 | 类型 | 处置 |
| --- | --- | --- |
| `runtime/analysis/tmpdir/appfw.dis` | **本次新增**，413,541,392 B 派生反汇编 | 上表命令可 5 s 重建；保留供后续 §6 继续定位，回收条件=本节任务结束时 |
| `runtime/analysis/a7cr-boot-gate.json` | 本次新增，机器可读结论 | 保留 |
| 本报告 | 本次新增 | 保留 |

未修改固件、未修改 `runtime/analysis/*.py`、未写 `/tmp`；
反汇编落到项目内 `runtime/analysis/tmpdir/`（已存在目录）。
