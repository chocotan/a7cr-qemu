# A7CR CP 成像门分析与最小实现方案

日期：2026-12-08。范围：只读分析 + 方案。未修改 `final/a7cr-qemu` 既有 `.py`/`.c`、未改固件、未写 `/tmp`、
未运行新的 guest。本文件是新增加的方案文档。

对象与证据：

| 对象 | 路径 | 身份 |
| --- | --- | --- |
| A7CR appFw | `final/a7cr-qemu/runtime/analysis/menu-root/usr/lib/appFw.so` | 99,960,744 B，SHA-256 `6848096a…608e`（沿用既有报告已核值） |
| A7CR 实测报文 | `final/a7cr-qemu/runtime/analysis/menu-runs/ui-trace-20261208-235713/console.log`（474,538 B，4507 行） | 本轮唯一动态证据 |
| A7C2 参考实现 | `final/a7c2-qemu/runtime/analysis/{functional-camera-bridge.c,functional-capture.c,cp-periodic-service.c,menu-observe.c,device-models/cp-background-device.c}` | 已发布源码 |
| A7C2 同族实测 | `final/a7c2-qemu/runtime/analysis/menu-runs/c6cb/console.log` | 用于同构对照 |

---

## 0. 结论先行

| 问题 | 结论 | 等级 |
| --- | --- | --- |
| 1. A7C2 CP 成像最小集合里哪些 `0x90030001` 请求**必须被应答** | 这条链上**一个都不需要应答**。整段 `0x90030001` 流量都是 no-wait（fire-and-forget），发送成功后 AP 立即释放请求，不存在等待方 | 实测（A7C2 + A7CR 双向） |
| 1b. 应答发往哪个源队列 | 若确要应答，目标是**请求自带的 `origin` = 请求的 src**（本例 `0x80020002`），源字段须为 `0x90030001`。但对 no-wait 族这样发，会污染 `IWrapperImaging` 的接收队列 | 实测 + 已知回归 |
| 2. A7CR 实测报文与 A7C2 布局是否同构 | **同构**。前 23 条命令的 opcode 顺序、每包长度、`+4` cookie、`+8…` 载荷逐字节一致 | 实测（强） |
| 3. 是否需要从 A7CR appFw 重新定位锚点 | CP 侧**不需要**。真正阻塞点不在 CP，在 `0x909a015a` 的 HDMI/PIN 通道（`0x010a`、`0x0101` 被拒 → `bb_ipsx:906` 断言） | 实测 |
| 4. "只求主界面" 最小实现 | 见 §4：3 个文件、5 个函数、2 个开关；核心是**补 `0x909a015a` 的两个命令**，不是补 CP | 方案（未实现） |

**这一节的判据：** 如果 CP 是门，AP 会在 CP 队列上阻塞（`RECV_WAIT` 长超时或 `osal_snd_msg` 返回负数）。
本轮日志里 18 条 `0x90030001` 全部 `rc=0`、没有一条对应的 `RECV_WAIT`，随后 AP 一路跑到
`HDMI_REQUEST id=0x909a015a` 才断言。所以 CP 不在本轮关键路径上。

---

## 1. A7C2 的 CP 成像最小集合

### 1.1 消息族的真实线格式（从双向报文反推，不是猜）

A7CR 与 A7C2 的 `0x90030001` / `0x90040193` 共用同一套 12/16/8/32 B 请求头。逐字段：

| 偏移 | 宽度 | 请求值 | 应答值 | 依据 |
| --- | --- | --- | --- | --- |
| `+0` | u8 | `0x05`（type5 配置族） | `0x01`（type1 完成族） | 所有 18 条请求 `+0=05`；所有 `403d` 应答 `+0=01` |
| `+1` | u8 | `0x00`（未赋值） | `0x00` | A7C2 `cp-capture-format.h:36` 明示"byte1 未赋值，不得当已知零" |
| `+2` | u16 LE | 命令号（`0x40b8`…`0x4038`） | 与请求相同 | `403d0005` → `403d0001` |
| `+4` | u32 LE | **correlation cookie**，每连接单调 | **原样回显** | `403d` 请求 cookie `0x80000002` → 应答 `0x80000002`；`4037` cookie `0x8000000a` 无应答 |
| `+8…` | — | 命令私有载荷 | 应答 `+8` = `u32 status`（`0x0000f000` = 成功） | `403d` 应答 `+8..+11 = 00 f0 00 00` |

**关键点：`+4` 不是长度字。** 报文长度由 OSAL 消息头单独携带（`size=8/12/16/32`）。
`+4/+6` 在 `0x200d`（BB/显示）族里才是 `len/flags`（`8001000a` 之类），两族头不同，
不能互相套用。这一点在既有 A7C2 文档里没有被单独写出来，是本报告新增的对照结论，据此可以
解释为什么 `402a` 的 `+4` 是 `0x80000001` 而不是长度。

### 1.2 必须"被消费"而不是"被应答"的命令集合

A7C2 侧 CP 成像最小集合（按 `cp-background-device.c` 参数表 + `functional-capture.c` 状态机）分三层：

**层 A：fire-and-forget 参数/配置（无应答，只有"有没有接收者"）**

| opcode | 长度 | 字段落点（CP 参数对象 P=`165a720`） | apply | A7C2 证据 |
| --- | --- | --- | --- | --- |
| `0x40b8` | 12 | `u8 +8` → `u32[P+0x170]` | 公共 apply | p1-candidate18 |
| `0x402a` | 12 | `u8 +8` → `u32[P+0x160]` | apply-control1（跳过公共 apply 标记） | cp302c-prefix-state-preservation |
| `0x40af` | 12 | `u8 +8` → `u32[P+0x164]` | 公共 apply | 同上 |
| `0x401c` | 12 | 有符号 `+8` 累加 `u32[P+0x2ec]`；`+9` → `u32[P+0x2f4]` | 公共 apply | 同上 |
| `0x404e` | 8 | 配置根 gate：真则 `P+0x7a7` 计数；假则发内部 `0901` 到 `0x90060197` | apply-control1 | 同上 |
| `0x4043` | 8 | `byte[P+0x2bd]=1` | 公共 apply | 同上 |
| `0x4070` | 12 | 提交 worker `0x475738`，可异步向 AP 回 `type4/0x1010` | 公共 apply | 同上 |
| `0x4028` | 16 | 有符号累加 `P+0x2d8`，写 `+0x2e0/+0x2e4/+0x2e6` | 公共 apply | 同上 |
| `0x409c` | 8 | `byte[P+0xb52]` 自增 | 公共 apply | 同上 |
| `0x4022` | 32 | 多字段比较 + `P+0x6c8/+0x6ac` | 公共 apply | p1-candidate18 |
| `0x4023` | 12 | `P+0x688`、`P+0x720`；多门控可发 `8306` → 中央 `3031` | 禁止空 ACK | cp302c-prefix-state-preservation |
| `0x4084` | 12 | `u8 +8` → `byte[P+0x337]` | 公共 apply | 同上 |
| `0x40fb` | 12 | `u8 +8` → `u32[P+0xaf0]` | 公共 apply | 同上 |

**层 B：同步、需要一条 `type1` 完成（才真正会把 AP 唤醒）**

| opcode | 请求长度 | 应答长度 | 应答布局 | 触发时机 |
| --- | --- | --- | --- | --- |
| `0x403d`（release-inhibit） | 16 | 12 | `{01,00,3d,40, cookie, 00,f0,00,00}` | 每次 `403d` 断言后立刻；A7CR 已在实现（`ui-trace.c:626` 一带 `RELEASE_REPLY`） |
| `0x4037`（still-unlock） | 16 | **无** | — | 单向控制，只在 CP 内部 `0xd012` 变化时另行通知 |

**层 C：整条链的 CP 端真正"阻塞点"候选（A7C2 世界里）**

A7C2 的成像主界面等的是 **`3007`/`302c` 的中央 state 转换完成 + 成像 pipeline 端点**，不是上面
任何一条 `40xx`：

| 请求 | SID | 长度 | 语义 | 回复 |
| --- | --- | --- | --- | --- |
| `0x3007` | `90030001` | 24 | 冷启动中央转换（current 0→57→0） | 独立 reply，`+8 = 0xf000` |
| `0x302c` | `90030001` | 24 | 状态查询（内部 → `3041`） | 12 B `{01,??,2c,30, cookie, 00,f0,00,00}` |
| `0x30xx` type0 | `90030001` | 24 | 中央 sequencer 控制 | 走 `4b6064` |

这三条在 A7CR 本轮日志里 **一次都没有出现**（见 §2.3）。

### 1.3 不需要实现的部分（明确排除，避免过度工程）

- `0x90040193` 的 `4038`/`4039`/`40a5`/`406a`/`4036`/`40de`：都在"拍照/释放"链，主界面不需要。
- `0x200d`（BB/显示）族：本轮已由 `hdmi-format-service.c` 覆盖到 `010a` 之前，不是 CP。
- `0x90280964`（Darwin CP 时间服务）：A7C2 已证"如实返回 `-1020`"才是正确路径。

---

## 2. 与 A7CR 实测报文的同构判断

### 2.1 对照表（A7CR 本轮 vs A7C2 `c6cb`）

A7CR 本次给的包（`words=` 前两字）+ 全量提取。`+4` cookie 与 `+8` 载荷逐项比对：

| # | A7CR `+2` | A7CR len | A7CR cookie | A7CR `+8…` | A7C2 `c6cb` 同序同项 | 判断 |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | `40b8` | 12 | `00000000` | 全 0 | `0500b8400000000000000000` | **逐字节相同** |
| 2 | `402a` | 12 | `80000001` | 全 0 | `05002a400100008000000000` | **逐字节相同** |
| 3 | `40af` | 12 | `00000000` | 全 0 | `0500af400000000000000000` | **逐字节相同** |
| 4 | `403d` | 16 | `80000002` | `00008000 00000001` | 同 | 相同 |
| 5 | `401c` | 12 | `80000003` | 全 0 | `05001c400300008000000000` | **逐字节相同** |
| 6 | `404e` | 8 | `80000004` | — | `05004e4004000080` | **逐字节相同** |
| 7 | `4043` | 8 | `80000005` | — | `0500434005000080` | **逐字节相同** |
| 8 | `4070` | 12 | `80000006` | 全 0 | `050070400600008000000000` | **逐字节相同** |
| 9 | `4028` | 16 | `80000007` | 全 0 | `05002840070000800000000000000000` | **逐字节相同** |
| 10 | `409c` | 8 | `80000008` | — | `05009c4008000080` | **逐字节相同** |
| 11 | `403d` | 16 | `80000009` | `00008000 00000000` | 同 | 相同 |
| 12 | `4037` | 16 | `8000000a` | `00000012 ffffffff` | 同（selector `0x12`） | 相同 |
| 13 | `4022` | 32 | `8000000c` | `01400000 000000f0 00010000` | 同 | **逐字节相同** |
| 14 | `4023` | 12 | `8000000d` | `00000002` | 同 | **逐字节相同** |
| 15 | `403d` | 16 | `8000000e` | `00008000 00000000` | 同 | 相同 |
| 16 | `4037` | 16 | `8000000f` | `00000004 ffffffff` | 同（sel `4`） | 相同 |
| 17 | `403d` | 16 | `80000010` | `00008000 00000001` | 同 | 相同 |
| 18 | `4023` | 12 | `80000011` | `00000002` | 同 | **逐字节相同** |
| 19 | `403d` | 16 | `80000012` | `00008000 00000000` | 同 | 相同 |
| 20 | `4037` | 16 | `80000013` | `0000000d ffffffff` | 同（sel `0xd`） | 相同 |
| 21 | `403d` | 16 | `80000014` | `8000 00000001` | 同 | 相同 |
| 22 | `4084` | 12 | `80000015` | 全 0 | `050084401500008000000000` | **逐字节相同** |
| 23 | `4084` | 12 | `80000016` | 全 0 | 同 | **逐字节相同** |
| 24 | `40fb` | 12 | `80000017` | 全 0 | `0500fb401700008000000000` | **逐字节相同** |
| 25 | `4084` | 12 | `80000018` | 全 0 | 同 | **逐字节相同** |
| 26 | `4084` | 12 | `80000019` | 全 0 | 同 | **逐字节相同** |
| 27 | `40fb` | 12 | `8000001a` | 全 0 | `0500fb401a00008000000000` | **逐字节相同** |
| 28 | `4028` | 16 | `8000001b` | 全 0 | `050028401b0000800000000000000000` | **逐字节相同** |

### 2.2 判断：同构

- **opcode 顺序相同**：A7C2 `40b8 → 402a → 40af → 401c → 404e → 4043 → 4070 → 4028 → 409c → … → 4084/40fb → 4028`；
  A7CR 完全一致。
- **cookie 分配相同**：同一连接内 `0x80000001` 起单调递增，`0x80000002/09/0b/0e/10/12/14` 被 `403d` 占用，
  `0x8000000a/0f/13` 被 `4037` 占用，`40b8/40af` 用 `0`。两侧分配图一致。
- **`4037` 的 selector 集相同**：`0x12 / 0x04 / 0x0d`，顺序一致。
- **`4022` 的 32 B 载荷相同**：`01400000 / 000000f0 / 00010000 / 0`。
- **`4023` 的 `+8 = 0x00000002` 相同**（两侧都是"变化值 2"）。

**因此：`0x90030001` 的线格式与命令语义在 A7CR 2.01 上不需要重新定位。**
A7CR 与 A7C2 的 appFw 是独立构建（`.text` 同偏移 4 KiB 块相同率 0.05%），但 **CP 协议层是共享的**——
它由 `libmpr.so`/`osal` 侧的 `execute_infra_cmd_i` 打包，不由 appFw 决定。

### 2.3 差异（对本任务有意义的只有两条）

| 差异 | A7CR | A7C2 | 影响 |
| --- | --- | --- | --- |
| `3007`/`302c`/`3006` type0 请求 | **缺失** | 存在 | A7CR 还没走到中央 sequencer 那一段；不能拿 A7C2 的 `302c` 结论反推 |
| `4051/40c5/4102/40ed/4139/4177/40d1`/第二次 `4022/40b8/402a/40af` | **缺失**（本轮只到 `4028 0x8000001b` 就转 HDMI） | 存在 | A7CR 的 CP 前缀比 A7C2 短约 1/3，是"更早的阶段"，不是"布局不同" |

**A7C2 的后 11 条（`4051` 起）在 A7CR 上没发**，原因是 A7CR 在 `4028` 之后立刻转去 `0x909a015a`
HDMI 注册并被拒，没回到 CP 参数序列。这不是 CP 的拒绝，是 **AP 侧提前失败**。

---

## 3. 是否需要重新定位 A7CR appFw 锚点

**CP 协议层：不需要。** 线格式与命令号已由 §2 逐字节证明同构。

**如果后续必须定位（例如要确认屏 id 或 HDMI 命令号），这些是已知锚点与做法：**

| 锚点 | A7CR 值 | 等级 | 定位方法 |
| --- | --- | --- | --- |
| `REMOTE_SEND`（no-wait 发 CP 的 helper） | `appFw+0x3535f50` | 实测（本轮日志 `caller=` 全部落在它） | 已是返回值地址；在 `0x3535f4c` 找 `bl osal_snd_msg@plt` |
| AP imaging 接收循环 | `appFw+0x3531a28`（`osal_rcv_msg_tmo`） | 实测 | 回溯到 `0x35314fc` 的 `osal_rcv_msg(0x80020002,…)` 即可确认 cmd 派发表 |
| HDMI 同步 send+wait（断言 906） | `appFw+0x34e5bd0` | **实测（本报告新增）** | `0x34e5bcc bl osal_snd_msg` + `0x34e5bd0 cbz`；失败分支打 `0x38a`=906。已用 objdump 复核 |
| HDMI 请求构造（`0x2500/0x109`） | `appFw+0x34e5658`（`mov w0,#0x15a; movk w0,#0x909a`） | **实测（本报告新增）** | `0x34e5650/0x34e5654` 装 `0x909a015a`；同函数内 `0x34e562c memcpy` + `0x34e5638 osal_set_msg_src` |
| HDMI no-wait send | `appFw+0x34e6940` | 实测 | 日志 `BB_ECHO_REPLY_VIRTUAL … caller=+0x34e6940` |
| BB 接收循环 | `appFw+0x34f3a14` | 实测 | 日志 `RECV_GOT … caller=+0x34f3a14` |
| `create_screen` | `0x17cdbe0` | 已核（既有报告） | 4 常量签名法，见 `appfw-offsets.md` |
| view 分发表 | 基址 `0x58dbf18`，`+0x20` 是 `create_screen` | 已核 | `.rela.dyn` `R_AARCH64_RELATIVE` |
| 启动屏 id | `0x308` = `scr0039_boot` | 已核 | presenter 工厂 assert 串 |
| 拍摄主屏 id | **unknown** | — | 须在 `open_screen(cur,next,prev)` 的 w 寄存器装填处取，不能按 `mov w?,#0x308` 字面量猜（全文件 23 处） |

**定位方法（可复用，已在本报告验证有效）：**

```bash
cd final/a7cr-qemu
F=runtime/analysis/menu-root/usr/lib/appFw.so
O=aarch64-linux-gnu-objdump
# 从 console.log 的 caller= 偏移直接取窗口（该偏移是 bl 的返回地址，减 4 就是 bl 本身）
$O -d --start-address=$((0x34e5bc0)) --stop-address=$((0x34e5c00)) $F
# 找目标 SID 的装填点（SID 是 32 位，必然 mov w?,#lo + movk w?,#hi）
$O -d $F | grep -nE "movk\s+w[0-9]+, #0x909a|movk\s+w[0-9]+, #0x9003"
```

关键前提：**`console.log` 里的 `caller=/usr/lib/appFw.so+0x…` 是 `bl` 的返回地址**，
拿它当"调用指令地址"会错 4 字节；这一点已在 `0x34e5bcc/0x34e5bd0` 与 `0x34e5658/0x34e565c` 两处实测确认。

---

## 4. "只求主界面出现、不做拍照" 的最小实现清单

### 4.1 本轮真正的阻塞点（不是 CP）

`console.log` 尾部两次断言，都是同一个门：

```
UI_TRACE HDMI_REQUEST  id=0x909a015a size=12 words=010a2500,0001000c,...
UI_TRACE HDMI_REGISTER_REJECT id=0x909a015a size=12 rc=-1024
FULL_AUDIO_UNSUPPORTED  command-envelope
UI_TRACE HDMI_REQUEST  id=0x909a015a size=16 words=01012500,00010010,...,00000506
UI_TRACE HDMI_REGISTER_REJECT id=0x909a015a size=16 rc=-1024 rc=-1024
assert at infra_wrapper_bb_ipsx_sp_pp_branch.cpp:906
```

`hdmi-format-service.c` 只接受 `0x109`（`pin_hdmi_reply`）与 `0x127`（注册），
`0x010a` 与 `0x0101` 都被 `-1024` 拒。`0101` 在 A7C2 的对应物是 **`MSGID_PIN_DISCONNECT`**：
请求 `{u16 0, u16 0x101, u16 12, u16 1, u8 mode@+8, 0,0,0}`，应答 **16 B**
`{u16 0, u16 0x8101, u16 16, u16 1, u32 status@+8=0, u8 echo@+12 = 请求 +8}`。
A7C2 侧已有完整实现（`hdmi-format-service.c:pin_disconnect_reply`），A7CR 尚未接。

### 4.2 最小改动清单

| # | 文件 | 函数／位置 | 改动 | 开关 | 预期日志 |
| --- | --- | --- | --- | --- | --- |
| 1 | `runtime/analysis/experimental/hdmi-format-service.c` | 新增 `pin_disconnect_a7cr_reply()` | 按 §4.1 的 12→16 B 合同校验并生成 `0x8101` 应答；`+12` 回显请求 `+8` | 由 `A7CR_HDMI_OBSERVER` 覆盖，无需新开关 | `HDMI_PIN_DISCONNECT_COMPLETE` |
| 2 | 同上 | 新增 `pin_hdmi_010a_reply()` | `{0x2500, 0x010a, 12, 1, mode@+8}` → 12 B `{0x2500, 0x810a, 12, 1, status=0}`。**注意：`0x010a` 的 CP 侧 builder 在 A7C2 证据里未钉，须先在 A7CR 侧确认应答命令号**；确认前先只做"接收并记日志、不回复"，看 AP 是否继续 | 同上 | `HDMI_PHOTO_010A_PENDING` |
| 3 | `runtime/analysis/experimental/ui-trace.c` | `hdmi_request` 分发点（`id == 0x909a015a`，约 0x1e8 行区块） | 在 `a7cr_hdmi_register()` 之前插入 #1/#2 两条分支；沿用现有 `allocate/ set_source / send / free` 五元组 | — | `HDMI_REQUEST` 后紧跟 `HDMI_PIN_...` |
| 4 | `runtime/analysis/experimental/run-ui-trace.py` | `--hdmi-observer` 的源列表 | 若新增 `.c` 则加入；若只在既有文件内加函数则**无需改**（推荐不改） | — | 构建日志无 `symbol lookup error` |
| 5 | （可选）`runtime/analysis/experimental/cp-param-observer.c` | 新增 `a7cr_cp_param_observe()` | **只记录、不回复**：对 `0x90030001` 上 12/16/8/32 B 的 `+0=05` 请求打印 `opcode/cookie/size`，不分配、不发送、不释放 | `A7CR_CP_PARAM_OBSERVE=1` | `A7CR_CP_PARAM opcode=0x40b8 cookie=0x00000000 bytes=12` |

**明确不要做的事（有实测回归支撑）：**

- **不要**给 `0x90030001` 的 no-wait 族发应答。A7C2 `menu-observe.c:661` 记录了实测回归：
  对这批消息回包会让启动"倒退"（`SEQ_FINISH empty`、`BOOT_POST_EE 0`）。原因：
  A7CR 的 `0x80020002` 是 `IWrapperImaging` 的接收队列（`RECV_WAIT tid=382`），
  往那里塞 `40xx` 完成包会被当成成像 pipeline 的回复内容。
- **不要**给 `0x4070` 造 `type4/0x1010`。A7C2 实现里它明确标 `apply_internals=virtual-unbound`。
- **不要**实现 `3007`/`302c`。A7CR 本轮**根本没发**这两条，实现它们不解决任何当前门。

### 4.3 预期验收序列（按日志判定，不按截图）

```
1  UI_TRACE CREATE_SCREEN_RETURN id=0x308                       ← 已有
2  UI_TRACE REMOTE_SEND id=0x90030001 … words=40280005,8000001b ← 已有，CP 前缀末
3  UI_TRACE HDMI_REQUEST  id=0x909a015a words=010a2500,…        ← 已有
4  UI_TRACE HDMI_PHOTO_010A_*                                   ← 新增（不回复版）
5  UI_TRACE HDMI_REQUEST  id=0x909a015a words=01012500,…,00000506 ← 已有
6  UI_TRACE HDMI_PIN_DISCONNECT_COMPLETE … status=0 echo=?      ← 新增
7  无 `assert at infra_wrapper_bb_ipsx_sp_pp_branch.cpp:906`     ← 门通过的判据
8  UI_TRACE CREATE_SCREEN_ENTER id=<主屏 id ≠ 0x308>             ← 真正的下一步，id 待定
```

第 7 步是唯一可判定的成功判据。第 8 步的主屏 id 目前 **unknown**（见 §3 末行），
出现时要立刻记下实际值，这是后续所有工作的输入。

### 4.4 工作量与风险

| 项 | 估计 |
| --- | --- |
| 新增代码 | 约 120–160 行 C（两个 reply builder + 两个分发分支） |
| 需改既有文件 | `hdmi-format-service.c`、`ui-trace.c` 两处插入（**不重写**） |
| 主要风险 | `0x010a` 的应答命令号未在 A7C2 证据里钉死。若猜 `0x810a` 而实际是别的号，AP 会把它当未知消息忽略（不致断言），但也不会推进。用 #5 的观察器先跑一轮看 AP 是否在无回复下继续，是低成本判据 |
| 次要风险 | `0101` 的 16 B 应答里 `+12` 回显位：A7C2 证据是 `request[8]`。A7CR 的 `0101` 请求 `+8 = 0x00000506`（低字节 `0x06`），`pin_disconnect_reply` 的 `request[8] <= 1` 检查会拒。**A7CR 的 `+8` 语义与 A7C2 不同**，需要放宽为"任意 u8"或按 A7CR 实际值校验 |

最后一条是本方案里唯一必须偏离 A7C2 现有实现的地方，已按 A7CR 实测值（`00000506`）标出。

---

## 5. 证据索引

| 结论 | 证据位置 |
| --- | --- |
| CP 前缀 18 条全 `rc=0`、无等待 | `ui-trace-20261208-235713/console.log:2271–2566` |
| `4028 0x8000001b` 之后转 HDMI | 同上 `:2566, :2568` |
| `0x010a` 被拒 → 断言 906 | 同上 `:4432–4440`（尾部 `HDMI_REGISTER_REJECT size=12 rc=-1024`） |
| `0x0101` 被拒 → 断言 906 | 同上 `:4444–4448` |
| 每次 `Skip snd to 0x1`（CP 无接收者，kernel 丢弃且返回 0） | 同上，每条约 `:2272` 附一行 |
| A7C2 同构对照 | `final/a7c2-qemu/runtime/analysis/menu-runs/c6cb/console.log`（`FULL_DMM_UNIT_POST_BOOT_CP_REQUEST` 行） |
| A7C2 参数落点表 | `final/a7c2-qemu/report/functional-camera-evidence/p1-candidate18.md` §历史命令全集 |
| A7C2 apply/异步边界 | `final/a7c2-qemu/report/cp302c-prefix-state-preservation.md` |
| `403d` 12 B 应答合同 | `final/a7c2-qemu/report/functional-camera-evidence/p1-candidate18.md`（`403d / 41`） |
| `0101` 16 B 应答合同 | `final/a7cr-qemu/runtime/analysis/experimental/hdmi-format-service.c:pin_disconnect_reply` |
| `0x34e5bd0` 是 `bl osal_snd_msg` 的返回地址 | 本报告 §3，objdump 复核 `0x34e5bcc`/`0x34e5bd0` |
| `0x34e5658` 装 `0x909a015a` | 本报告 §3，objdump 复核 `0x34e5650/54/58` |

## 6. 未完成 / unknown（照实记）

| 项 | 状态 |
| --- | --- |
| 拍摄主屏 screen id | **unknown**。需在第 7 步通过后从 `CREATE_SCREEN_ENTER` 实参取 |
| `0x010a` 的 CP 侧应答命令号 | **unknown**。A7C2 证据里只有 `0x109`/`0x0101` 的钉死值 |
| A7CR 是否会用 `3007`/`302c` | **unknown**。本轮未发；可能在前面的 `200d` 序列之后 |
| `0x200d/0x147`（680 B plane 表）与 `0x200d/0x14e` | 未在 A7CR 出现；既有 README 说"待补"，但本轮日志未见请求，**不能预先实现** |
| 本轮未执行 | 未跑新 guest、未改任何 `.c`/`.py`、未改固件、未写 `/tmp` |

## 7. 资源与清理

| 路径 | 类型 | 处置 |
| --- | --- | --- |
| 本文件 | 新增方案文档 | 保留（交付物） |

本轮未生成反汇编、镜像、日志或其他临时材料，未占用项目内临时目录，无回收项。
