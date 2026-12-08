# A7CR 原厂 UI：主界面与菜单的移植进度

目标：在 `final/a7cr-qemu` 里让 A7CR 2.01 原厂应用进入拍摄主界面并能打开菜单。
路线沿用 A7M4 已验证的 ui-trace 观察器 + 服务模型，并按 **A7C2** 的 libObj 结论补
A7CR 自己的 ABI（两者 `libObj.so` 字节相同）。

## 已确认的 A7CR 事实

| 项 | A7CR 2.01 值 | 证据 |
| --- | --- | --- |
| appFw | `/usr/lib/appFw.so`，99,960,744 B，SHA `6848096a…` | 与 A7M4/A7C2 均不同，需独立定位 |
| 唯一具名导出 | `Application_System_Init` = `0x17969f8` | `nm -D --defined-only` |
| view 分发表 slot0 | `appFw+0x58dbf38` → `0x17cdbe0` | `.rela.dyn` R_AARCH64_RELATIVE；guest 内 `SCREEN_ARMED` 值校验通过 |
| `AppConfig.so` 比较串 | `appFw+0x370cdb0`（VA=文件偏移） | 控制台 `UI_TRACE CONFIG config=AppConfig.so` |
| `libObj.so` | 与 **A7C2 字节相同**（`c0897d72…`，2,997,608 B） | 直接复用 A7C2 已核 ABI |
| `libupdaterufp.so` / `libbackup.so` / `libosal_uipc.so` / `libgpe.so` | 与 A7C2 或 A7M4 相同 | 见表 |
| 按键消息 | 32 字节 `{key,sub,status,ex,from}` → 队列 `0x5503e0`，源同队列 | A7C2 `inject-key.c`；`InfraInput::RecvThread` 在 libObj `0xd031c` |
| 键码 | MENU `0x1ab`、ENTER `0x1ac`、UP `0x3`、DOWN `0x30` | A7C2 `menu_live.KEY_DEFINITIONS`（verified） |

## 已跑通的原厂服务（本机 VM 实测）

- CAPID 存储：`1000 → 1001 → action1 → 1002 → 1003`，`initialized=1`，表头
  `1024,1023,1023,1023,0`，QMP 回读 20480 B。
- SA 地址转换：`930101/B850` 请求被原 MPR 消费并回复。
- UPM 开机信息：`--seed-power` 生成虚拟 loader record 后原 UPM 返回 BIS=1。
- 更新会话：空会话 `cmd4` 关闭 rc=0。
- 固件身份：虚拟身份 FAT 读回摘要匹配（`identity_readback_verified=true`）。
- 原厂应用启动到 stella（`Created HeapAllocator`），原线程进入
  `SeqQueueCommon` 冷启动序列。

## A7CR 与 A7M4 的协议差异（实测）

1. HDMI 冷启动配置命令：A7CR 发 **`200d/0x32f`**（10 B，`flags=0x8001`，
   长度字 10，枚举 0/1），A7M4 发 `200d/0x32d`。模型和分发器都按结构校验后
   接受两种命令，回复命令号对应 `0x132d/0x132f`。
2. `taskset` 不在 A7CR busybox 里：旧启动脚本 `/bin/busybox taskset 1 …` 导致
   应用从未启动；改为直接运行 `bootin.elf`。
3. 首设跳过：A7M4 的 `seed-setup-complete` 字段（`0x2cf0014`、`0x1070140`、
   `0x2cf1701`）在 A7CR 上第 3 个字段尺寸/枚举不符（`SETUP_SEED_REJECT`），
   需要 A7CR 自己的字段表或改用按键走完首设。

## 当前阻塞

原线程在拿到显示信息（`200d/16a` → `116a200d 80010012 01e00280…`，面板 640×480）
之后的下一次无等待发送处断言：`infra_wrapper_bb_ipsx_sp_pp_branch.cpp:949
send_no_wait_i`。`osal_snd_msg` / `osal_snd_sync_direct` / `osal_stat_msgq` 上都没有
失败日志，说明不是“队列无人接收”，而是发送前的前置校验失败。

已排除/已修的问题：

1. **harness 自身链接缺失**：`ui-trace.so` 曾引用 `prop_13d_reply` 但构建源列表
   没有 `hdmi-format-service.c`，guest 报 `symbol lookup error` 后 `im.elf` 直接退出。
   已加入构建列表（`run-ui-trace.py`），这也是之前几轮“只建 0x308 就停”的真实原因之一。
2. **序列事件投递时机**：A7C2 在整条冷启动链之后才投递 `0x2003/0x8201`，并且
   **每个队列只投一次**；把事件投到应用正在等回复的队列会被当成回复内容，
   直接导致 `bb_ipsx:906/949` 断言。现只保留“显示信息回复后向 BB dispather 投一次”。
3. **A7C2 的绝对偏移不可搬**：`appFw+0x910fa1c`（CP dispatcher）、`+0x910fa20`、
   `+0x910f9fc` 等都是 A7C2 专用；A7CR 的 `appFw+0x58dbf38 → 0x17cdbe0` 已单独实测。
4. **`0x1decf64` 不是 create_screen 调用点**：它是 `blr x8` 的返回地址，所在函数
   `0x1dece20` 是 presenter 工厂；全文件没有 `bl 0x17cdbe0`（create_screen 只经
   虚表分发）。见 [boot-gate-appfw.md](boot-gate-appfw.md)。

## 下一步（按价值排序）

1. 定位 `send_no_wait_i` 的前置校验字段：A7CR `bb_ipsx:949` 附近的反汇编，
   或 hook `osal_snd_sync_direct` 之外的实际发送路径。
2. 补 `200d/147`（plane 表，680B 请求）与 `200d/14e`（ignore，无回复）之后，
   再投递一次 `0x2003/0x8201` 看是否进入拍摄屏。
3. `0x308` 只是启动屏（`scr0039_boot`）；拍摄主屏 id 仍需从 `open_screen(cur,next,prev)`
   的寄存器实参取，不能按立即数猜。


### 已排除：CP 时间服务不是本轮断言的原因

`libInfraOptionInstall` 会向 `0x90280964`（Darwin CP 时间服务）同步请求，QEMU 没有该
SID，`ui-trace.so` 按 A7M4/A7C2 已验证做法**如实返回 -1020**，让固件走自己的
`read_from_backup` 退化路径（A7C2 注释：报真实错误才会让 option installer 到
`ready=1`，否则线程永久停在 `osal_rcv_msg_tmo(-1)`，最终拖垮
`sequence_boot::run_i`）。日志里 `SND_RESULT_NONZERO … id=0x90280964 rc=-1020`
就是这条良性路径，不是缺陷。

### 本轮唯一可复现的失败点

`bb_ipsx:949 send_no_wait_i` 断言发生在 `200d/16a` 显示信息回复之后；`osal_snd_msg`
的包装日志（`SND_RESULT_NONZERO`）显示该断言**不对应任何返回非零的发送**，说明它
检查的是发送前的前置条件（例如目标队列 owner/描述符），下一次迭代应从
`send_no_wait_i` 的反汇编取该条件的字段。

## 发布

本包已发布到 <https://github.com/chocotan/a7cr-qemu>（公开仓库，`master`）。
发布内容不含 Sony 固件、解密镜像、rootfs/cpio、QEMU 构建产物或运行日志。


### 0x200d 子命令的代际差异（ge）

| 命令 | A7M4 观察值 | A7CR 2.01 实测 | 处理 |
| --- | --- | --- | --- |
| `200d/0x32f` | 0x32d | 0x32f（10B，flags 0x8001，枚举 0/1） | 两种都接受，回复 `132f` 且 +10 带 `0x58` 音频域标记（A7C2 已验证布局） |
| `200d/0x159` | in[8] ∈ {0,1} | **in[8] = 7**（10B，flags 0x8001） | 按 3-bit OSD 使能掩码接受（A7M4 的 0/1 语义 + 实测 7），其余字段仍严格校验 |
| `200d/0x16a` | 18B 显示几何 | 同（面板 640×480） | `display_info_reply` 18B 回复 |
| `200d/0x14e` | 忽略回复 | 同 | 消费不回复 |

`200d/0x159` 被拒时 `send_no_wait_i` 直接断言（`bb_ipsx:949`）；该 s end 的
rc=-1024 由 `ui-trace.so` 的 `SND_RESULT_NONZERO` 全量记录抓到，是定位该门的
直接证据。


### 未建模的 BB 请求与虚拟应答（2026-12-08 深夜）

修掉 `200d/0x159` 之后，原线程继续向 `0x92840747` 发一批本模型未覆盖的
`200d` 请求（实测：`0x142`、`0x15a`、`0x145`(24B)、`0x165`、`0x33f`、`0x330`），
每个都从自己的 `0x81cf61xx` 源队列等完成；QEMU 里没有接收者（内核
`No snd_msg registered` 直接丢弃且返回 0，所以不会断言，只是永久阻塞）。

处理：对这些未建模请求做 **显式标记、默认关闭的虚拟完成**（`--bb-echo` /
`BB_ECHO_REPLY_VIRTUAL`）：
回 12B `{200d, cmd|0x1000, 12, flags, status=0}`，并在报告里明确它不是硬件行为、
只是让原线程的等待返回的替代输出。A7C2 对同类阻塞用的是同一个思路（虚拟
pipeline endpoint + 回声）。

实测：打开回声后原线程会继续推进，但随后在 `bb_ipsx:906` 的
`send_and_wait_cmp_i` 里对**回复内容**做校验并断言（`ASSERT_FRAME 0x34e5c60`），
所以通用回声只能当诊断手段，不能作为默认模型——下一步需要按命令逐个实现
CP 侧的应答。

同时修掉两个 harness 自身缺陷：

1. `ui-trace.so` 的 `prop_13d_reply` 未参与链接 → `im.elf` 报 `symbol lookup error`
   直接退出；`hdmi-format-service.c` 已加入构建源列表。
2. `create_screen` 蹦床在应用重新读取/复制分发表后会自我递归
   （实测 87182 次 `CREATE_SCREEN_ENTER`）；现在保存原始函数指针，检测到
   “create_next == 自己的包装” 时改调原始实现并记 `CREATE_RECURSION_GUARD`。


### 剩余阻塞的规模评估（2026-12-09 凌晨）

原线程向 CP 成像队列 `0x90030001` 发的 12B 报文与 A7C2 的
`FCAM_STARTUP_CONTROL_CMD_SETTINGS` 完全同形（`source=0x80020002`、
`destination=0x90030001`、12 B、首两个字节即 command），24B 的同理对应
`CMD_MODE`。A7C2 对这类请求的应答不是小 ack，而是一份带
**config 代际、VDF 前后代际、config40 FNV、实例 nonce** 的状态结构
（`functional-camera-bridge.c: startup_control_reply_valid`），并依赖
`functional-camera-bridge/capture/face-*` 整套状态机。

结论：**通用回声一定被拒**（实测在 `bb_ipsx:906` 断言），要过去必须按
A7CR 自己的字段重定位并移植这套 CP 状态机，属多日量级的移植，不是一次
参数微调。已完成的部分（启动链、建屏、显示服务、按键通道、探针）是它的前置。


### 输入通道与首设字段（2026-12-09 凌晨实测）

- A7CR 的按键不是走 A7C2 的 `0x5503e0`：`I-InputEvent` 三个线程分别在
  **`0x7ae090 / 0x7ae092 / 0x7ae094`** 上 `osal_rcv_msg_tmo`，且日志里能看到它们
  真实收到 32B 事件。`inject-key` 已支持指定队列（`A7CR_KEY_QUEUE`，app 模式只要求
  `src==queue`），实测 `KEY_INJECT_APP id=0x7ae094 size=32 words=000001ab,... rc=0`。
- 在 `create_screen(0x308)` 返回时由 `ui-trace.so` 内部直接发 MENU（press+release），
  不再依赖 guest `sleep`（时基失真）或主机写串口（guest 不回显）。
- 期间修掉两个 harness 缺陷：
  1. 应用会在建屏后重写 `environ`，`getenv` 必须**在加载时（constructor）缓存**；
  2. `strtoul` 被主机 glibc 头重定向到 `__isoc23_strtoul`，guest glibc 2.25 没有该符号
     → `im.elf` 在注入点直接 `symbol lookup error` 退出；改为本地十六进制解析。
- A7CR 首设字段（`probe-setup-fields` 只读实测）：`0x02cf0014` size=1 值 1、
  `0x01070140` size=1 值 1、`0x2cf1701` 不可读（A7M4 的触摸引导字段在 A7CR 上不存在）。
  `seed-setup-complete` 已改为“存在才写、缺失跳过”，写入 0/0 并读回成功
  （`SETUP_COMPLETED_READBACK_OK`）；A7M4 的验收条件（0x355 出现、0x12e 不出现）
  不适用于 A7CR，运行器只记录 `SETUP_BYPASS_UNPROVEN`。

### 仍然没有可见画面

即便首设字段写入成功、MENU 也真实送进了输入队列，原厂应用在建出 `0x308` 后
仍然只发一次全屏清屏（`GPE_MIN FILL` 614400B 全零）+ `FLUSH`，没有一次
`GPE_MIN COPY`，采样帧全零。说明应用还没进入“绘制界面内容”的阶段，MENU 也就
没有可作用的界面。要跨过去仍是 **CP/显示状态机**（见上节评估），不是输入或首设问题。


### 菜单路径上的逐命令进展（2026-12-09 凌晨续）

MENU 键真实进入输入邮箱后，原线程确实开始走菜单/显示路径（`KEY_INJECT_APP` 后
出现 `DISPLAY_CONSUMED`/`DISPLAY_REPLY` 与新的 `SND_RESULT_NONZERO` 链），
逐步补上的 A7CR 专有命令：

| 命令 | 实测形态 | 处理 |
| --- | --- | --- |
| `200d/0x142`、`200d/0x15a` | 10B，flags 0x8001，值 1 | 按 OSD 使能掩码接受并记录，不回复（同 A7M4 0x141/0x159） |
| `200d/0x165` | 10B，值 2 | 同 A7M4 0x164，回 12B 完成 |
| `200d/0x145` | 24B，payload 含 0x81cf6193 | 同 A7M4 0x144，记录事件/bind，不回复 |
| `2500/0x101`（16B） | `{…,06,05,00,00}`（A7M4 为 `{…,06,00,00,00}`） | hdmi_format 模型放宽 in[13]≤15 |
| `2500/0x101` 发往 `0x909a015a` | 同 A7M4 走 0x92840747 | `0x909a015a` 现在也走 display 模型 |
| 其他 `200d/*` | 未建模 | 默认 **消费不回复**（`BB_DROPPED_VIRTUAL`/`BB_UNHANDLED_VIRTUAL`）：让发送返回成功，避免 `bb_ipsx:906` 断言；代价是等待线程阻塞 |

仍未解决：`200d/0x327`（8B，来自 `SeqThreadPool3`）在 `osal_snd_msg` 上返回
**-1021**，且没有进入 BB 处理器（`BB_ENTER` 里没有它），说明它在到达我们的
BB 分支之前被另一条路径拒绝。断言链为
`0x34e5c60 → 0x34ea9c4 → 0x34c746c → 0x305b0e0 → 0x34b9a50`（菜单/OSD 方向）。
下一步就是在这个链上定位 0x327 的拒绝点（或它的真实目标 SID），然后继续沿
`SND_RESULT_NONZERO` + `ASSERT_FRAME` 两条探针逐个消。

结论：**主界面内容仍未绘制出来**（1 次 FILL 全零、0 次 COPY），因此没有可截的
首设页/主界面/菜单画面。已完成的输入、首设、显示服务与探针是继续推进的前置。


### 音频模型抢占 0x327 → 断言，已修

`200d/0x327`（8B，SeqThreadPool3）在 `osal_snd_msg` 上返回 **-1021** 的直接原因不是
BB 处理器，而是 **音频设备模型把它当成自己的报文**：日志
`AUDIO_DISPATCH id=0x92840747 size=8 rc=-1021`。音频模型按目标 SID 匹配、对不认识的
形状返回 -1021，这个返回值被当成“消息的判决”，于是发送失败 → `bb_ipsx:906` 断言。

修复：音频模型返回 -1021/-1024 时视为“不是我的”，记 `AUDIO_NOT_MINE` 并继续走后续
处理器。修复后该轮 **无断言**（`assert at` 0）、MENU 仍成功送入 `0x7ae094`
（`KEY_INJECT_APP` 2 次），但界面依然只有一次全零清屏、0 次 COPY。

## 复现

```bash
cd final/a7cr-qemu
TMPDIR=$PWD/runtime/tmp python3 runtime/analysis/experimental/run-ui-trace.py \
  --seed-power --hdmi-observer --updater-close --capid-storage \
  --sa-address --dmm-storage --firmware-identity --seconds 60
# 菜单：--keys '0x1ab@30'
```
