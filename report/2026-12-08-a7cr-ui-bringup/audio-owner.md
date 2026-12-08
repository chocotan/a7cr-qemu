# A7CR 启动声音 owner 移植

## 结论与范围

已修复 A7CR 启动声音配置的 host 模型：采用 A7CR 原生命令，加载自身 67,072 字节 `SysSound.bin`，保留独立的 `0x41d000000/0x20000` backing 与完整内容、零尾及切片边界校验。两组 host 验收通过；AArch64 owner、音效共享库和 pin-adapter 编译通过。**本子任务未运行 VM，未证明 guest 已消费这些回复，也未证明主界面/菜单已经启动。**

本次授权范围：只读本地固件；只修改 `system-sound-owner.c/.h`、`audio-device.c`、`test-a7cr-audio.c` 和 `pin-adapter.c` 的音频分支，以及本报告与复现脚本。不修改 ui-trace、run-ui-trace、OSD、输入、成像状态；不下载、不操作真机、不 commit/push。父会话和另一任务的并行改动保持原样。报告 `flavor = null`，本节是本子任务 scope；整体入口见 [README.md](README.md)。

## 原资源与数据边界

| 项目 | 核定值 |
| --- | --- |
| 原源文件 | `runtime/analysis/menu-root/cp/SysSound.bin` |
| A7CR 长度 | 67,072 字节（`0x10600`） |
| A7CR 完整 SHA-256 | `62964bd70c85e55c083fdc848d53b0ec71da05c3eac69a5e4fe62312ed7fdfca` |
| A7CR 完整 FNV-1a64 | `ad5b8f10236ae2c6` |
| 独立物理 backing | `0x41d000000`，容量 `0x20000` / 131,072 字节 |
| AP 返回 phys64 | `0x81d000000`，响应偏移 `+16` |
| 模型 CPU offset | `0x1d000000` |
| 全部零尾 | 64,000 字节，区间 `[67072,131072)` |
| 完整 backing 预期 SHA-256 | `4d06579f7a8851e4f1c82982c968a0eb6aeeba5ddd718ad87b5f301307bc2e34` |
| 原厂索引 | `usr/share/avsystemsound/beeplist.txt`，SHA-256 `ab9f40e6459a07779d40a76a228d68798df4b460d1c62901fb091c583392246d` |

`cp/SysSound.bin` 与原厂 `usr/share/avsystemsound/SysSound.bin` 逐字节相同。原厂索引有 22 条带数字 offset/size 的记录，合计 18 个唯一范围；逐条都落在原文件内，且等于对应原厂独立 `.bin` 的全部字节。最大结束地址恰为 `0x10600`。例如 `KA` 是 `[0,0x80)`，`KASHA` 是 `[0x540,0xa80)`，最后 `MOVIE_SELFTIMER_3SEC` 是 `[0xeb00,0x10600)`。完整每条长度、偏移、FNV、SHA 保存在 `runtime/analysis/audio-owner-check/source-proof.json`，未把原资源复制进报告目录。

`SysSound.bin` 从偏移 0 即为声音数据，不能把首 128 字节当作全局容器头而跳过；原厂首条 128 字节资源也必须原样保留。此移植只更新 owner 头中的资源长度和指纹，consumer 的源内范围及 `+0x40` 余量检查沿用现有实现，不替换或伪造原厂资源表。零长度注册沿用同族语义，不冒充一段声音数据。

对照：A7M4 原资源为 77,504 字节，SHA-256 `dae3d18d37b85a22398573f04090a4a95a97052380f4b2b4402a374516399dfb`；A7C2 为 66,368 字节，SHA-256 `5d94c660c48afde364fbb936105abdaf5c35f8bf8fc0bfd6945cd12146f6824a`。A7CR/A7C2 `libObj.so` 都为 2,997,608 字节，完整 SHA-256 同为 `c0897d72a40bf0a161fa7f89e9a34eef4d19e0506c7817a5c11a6f53897cdbbc`。A7CR `appFw.so` SHA-256 为 `6848096ac8c0c736dd084ee813215c2937c055908c36660cf274ba7249db608e`；其 wire 仍由本机原指令另行确认，没有仅凭 `libObj` 相同推导命令。

## 原生 wire 与完成读取

直接读取 A7CR `appFw.so` 得到：

| 原厂 wrapper | 请求及响应 | 完成读取 |
| --- | --- | --- |
| `0x34ea96c` | `200d/0327`，8 → 28 字节，目标 `0x92840747` | `0x34ea9c4` 起读响应 `+12` 能力域 |
| `0x34eb0b0` | `200d/0330`，10 → 12 字节，wire volume 在 `+8` | `0x34eb154` 读响应 `+8` 状态，经 `0x34e3984` 转换 |
| `0x34ec544` | `200d/0329`，40 → 12 字节 | `0x34ec59c` 构造 phys64、size、kind/priority/regist；`0x34ec5fc` 读完成状态 |
| `0x34ec61c` | `200d/032c`，10 → 12 字节，分 kind 音量 | `0x34ec67c` 读完成状态 |
| `0x34ec694` | `200d/033f`，8 → 24 字节，目标 `0x92840747` | `0x34ec6ec` 读响应 `+8` 状态，`0x34ec6f8` 读响应 `+16` 64 位地址 |

原先照搬的 M4/FX30 映射把 `0327` 改成 `0329`，错误要求 40 字节，因此拒绝真实 8 字节能力查询；也没有识别 A7CR `0330/033f`。现已优先处理 `0327/0329/032a/032c/0330/033f` 原生命令，保留不冲突的既有 `0325/0328/032e/033d` 别名；`0327` 不再作为表注册别名，`032a` 不再作为分 kind 音量别名。回复保留请求对应的 wire ID，状态仍是 `0x580000 | service_status`。`pin-adapter.c` 仅扩充音频识别列表，其他 pin 逻辑无改动。

`0327` 能力 owner 独立于声音数据 owner；缺声音 backing 时能力缓存仍可给出 inputless 真实模型状态。`033f/0329` 必须成功读回数据 owner，否则返回 `-1021`，不发占位地址或成功完成。`032b` 播放请求明确拒绝。此处没有任何成像 state。

父会话另提供 native ptrace 栈：Pool3 → `34ea9c4`、Pool1 → `34eb154`、Pool2 → `34ec6ec`，分别对应上述能力、总音量及地址查询。该运行证据由父会话持有；本子任务没有修改其日志或把 host 测试记作 guest 完成。

旧注释中的 `0x35bb46c` 等地址实际落在命令解释器，不能作为这些 wire producer 的证据。本实现没有引用 host functional-camera-bridge nonce/FNV 协议；这里的 FNV 是沿用 owner 的本地内容指纹，**不是 Sony CP wire 字段**，也不主张 CP nonce 是启动必需项。

## Owner 合同与 A7M4 路径复用

A7M4 `runtime/analysis/experimental/run-ui-trace.py` 在应用前编译并运行独立 sound owner；其 consumer 从 `/dev/mem` 以只读方式映射原资源，并独立验证源与全部零尾；终态通过 QMP 导出 `0x41d000000/0x20000` 后与源加零尾逐字节比对。A7CR 继续复用此数据 owner 生命周期与地址合同。

owner 要求精确一条 `memrsv=0x00020000@0x41d000000:uc`，源必须是精确长度且完整 FNV 正确；只有内容与完整零尾读回成功后才原子发布 `/log/qemu/system-sound-owner.json`。consumer 独立核对 canonical metadata、源、只读映射及每个注册切片边界，失败路径保留。新增编译期断言要求原源加 `0x40` 余量不超过 reservation。元数据中的 SHA 是本次离线完整 SHA 核定后的身份常量；运行时沿用完整 FNV + 全部字节/零尾读回，未新增运行时 SHA-256 算法或外部依赖。

父会话接线应使 sound owner 在原应用之前实际运行，保持本轮 cmdline/DTB reservation 校验，并核对成功日志；本任务不修改 `run-ui-trace.py`。最终验收仍需独立导出真实 guest backing、核对本报告整区 SHA，并关联原始请求、完成及 waiter free。

## 验证结果

两个独立工作线程，**2 组检查**；共 9 个记录命令、3 次 C 自检执行，均返回 0。这里的 `native` 组名指本机普通编译，不代表已运行 guest。

| 检查组 | 内容 | 结果与原始收据 |
| --- | --- | --- |
| native | `-Wall -Wextra -Werror -pthread` C 自检；原调用方两个参数的兼容自检；host pin-adapter 编译；AArch64 owner、音效共享库、pin-adapter 编译 | 7 命令通过，`runtime/analysis/audio-owner-check/native/commands.json`、`00.log` 至 `06.log`、`result.json` |
| sanitized | 相同 C 自检，ASan + UBSan，启用 leak 检查及错误即停止 | 2 命令通过，`runtime/analysis/audio-owner-check/sanitized/commands.json`、`00.log`、`01.log`、`result.json` |

C 自检包含：

- 原 `0327/8` 产生正确 28 字节回复；缺声音 owner 的 `033f` 拒绝；`0330` wire 8 归一化到 level 7；`033f` 的 24 字节回复状态与 `+16` 地址精确读回。
- 真实 `0329` 注册、`032c` 分 kind 音量、`032a` 路由，以及不冲突的旧别名；错误的 `0327/40` 被拒绝。
- 源长短各 1 字节、reservation 容量正负 1、空指针、源末字节 hash 破坏均在写入前拒绝；先填 `0xa5` 的全部目标区保持不变。
- 元数据 SHA 字段破坏拒绝；源末字节、零尾首字节、零尾末字节的读回破坏均拒绝；完整 backing 两端 canary 保持不变。
- 跨源末尾、源后起点、跨 reservation 末尾、基址前 1、`UINT64_MAX` 地址及 `UINT32_MAX` 长度拒绝；刚好到源末尾的合法切片读回通过；零长度注册/注销通过。
- 直接读取原厂索引，用索引的 offset/size/kind/priority 组成 **host 自检请求**，22 次切片注册及逐项音量读回通过。它们不是 guest 实际请求，也没有用于替换 guest 的资源表。
- 既有 DMM 声音副本路径和篡改检测通过；所有已发送请求与 reply 都按所有权释放，live reply 为 0、fault 为 0。

普通和 sanitizer C 程序分别把自身实际写入、验证后的整区导出为 `native/host-backing.bin` 与 `sanitized/host-backing.bin`，Python 再独立逐字节比对源加零尾，并完整 SHA-256 读回。两份均为 `4d06579f7a8851e4f1c82982c968a0eb6aeeba5ddd718ad87b5f301307bc2e34`。这些是 **host 数组导出**，不是 guest 物理内存观察。

`git diff --check` 通过。pin-adapter 前门完成 host/target 编译，未在本子任务执行它的 guest `dlsym` 路径。没有音频输出、成像、录音或整机通过声明。

## 复现与恢复

从 `final/a7cr-qemu/` 执行：

```bash
mkdir -p runtime/analysis/audio-owner-check/tmp
export TMPDIR="$PWD/runtime/analysis/audio-owner-check/tmp"
export PYTHONDONTWRITEBYTECODE=1
python3 report/2026-12-08-a7cr-ui-bringup/audio-owner-inspect.py
python3 report/2026-12-08-a7cr-ui-bringup/audio-owner-validate.py
```

两个脚本都先保存、阅读审查后才执行。inspection 只读本地原厂资源并核对完整 SHA 和全部索引范围；首次运行还保存本次修改前的源码备份。validation 使用项目内 TMPDIR，后续重跑写入新的 `check-<time_ns>/`，不覆盖最初验收收据。任何编译或自检非零都记录原输出与返回码，随后失败退出。

最初 inspection 曾把原厂 CSV 误按 13 列解析而返回 1；核对原头后改为 12 列，再次检查通过。该错误不涉及固件写入，不改变任何旧运行结论。

源码恢复点在 `runtime/analysis/audio-owner-check/before/`，相对路径与 `experimental/` 一致，保存了本次修改前六个相关文件（包含未改动的 `sound-table.c`）。恢复时只取本任务五个修改文件，不覆盖父会话其它文件；需要恢复 `pin-adapter.c` 时仅还原音频 hunk，避免以后新增的 pin 改动丢失。当前产物仅为本地可审查修复，没有部署。

## Evidence → Finding → Path

| Evidence | source_ref / repro_command | content_hash 或锚点 |
| --- | --- | --- |
| E-source | `audio-owner-inspect.py`；输出 `runtime/analysis/audio-owner-check/source-proof.json` | 上表源完整 SHA；全部切片摘要及三机型原件身份 |
| E-wire | `runtime/analysis/audio-owner-check/appfw-sound-contract.txt`；`aarch64-linux-gnu-objdump -d --start-address=0x34ec694 --stop-address=0x34ec70c runtime/analysis/menu-root/usr/lib/appFw.so`，其余范围由 inspect 脚本完整记录 | 原 `appFw.so` SHA `6848096a…db608e`；本报告列出的发送与完成读取地址 |
| E-imports | `aarch64-linux-gnu-nm -D -C runtime/analysis/menu-root/usr/lib/appFw.so`，配合 `readelf -d` | 原件 SHA 同 E-wire；导入 `osal_snd_msg/osal_snd_sync_msg/osal_valloc_msg_wait/osal_free_msg`、`fopen/fread/memcpy`、pthread；依赖 libc、libpthread、libdl、libssl.so.3 等，属原传输/文件/内存/同步调用 |
| E-host | `audio-owner-validate.py`；最初结果 `runtime/analysis/audio-owner-check/validation.log` 与两组 `commands.json/result.json` | 两个 host backing 完整 SHA 如上；各命令返回码 0 |
| E-baseline | A7M4 `run-ui-trace.py` 构建 owner、应用前启动、终态 `pmemsave` 与完整源比较路径；A7C2 `system-sound-native-proof.json` | 本次只读对照；不将旧机型运行通过移记给 A7CR |

- **F-resource**：`severity=n/a_re`、`status=validated`、`confidence=high`，证据 E-source。旧 M4 固定长度/hash 与 A7CR 原源不符；位置为 owner 头，已按实值替换。
- **F-wire**：`severity=n/a_re`、`status=validated`、`confidence=high`，证据 E-wire、E-imports、E-host。A7CR 原生命令被旧映射误认；位置为 audio-device switch / pin-adapter 音频分支，已修复并验证 host 回复形状。
- **F-backing**：`severity=n/a_re`、`status=validated`、`confidence=high`，证据 E-source、E-host。host 加载模型实现真实字节、全部零尾和边界 fail-closed；实际 guest backing 仍未验证。
- **P-boot-sound**：`path_type=callflow`。原 `appFw` wrapper 构造请求（E-wire/F-wire）→ pin 音频识别与原生命令 dispatch（E-host/F-wire）→ 独立 source owner / read-only consumer 读回（E-source/E-host/F-backing）→ 回复及 native waiter 所有权合同（E-host）。剩余风险是主会话仍需采集真实 guest 消费与整机 UI/菜单证据。

时间线：先保存确定的资源/原生命令结论；随后只修改五个允许的实现文件；最后执行两个 host 验收组和目标构建，并保存读回摘要。原始失败日志及所有既有运行目录保持不动。

## 生成物与收尾

本任务状态目录为 `runtime/analysis/audio-owner-check/`，账本为同目录 `storage.json`。原始资源、host backing、源码恢复点、构建产物、raw 输出均留在项目受管 runtime 目录；报告目录只放说明与复现源码。**公开提交时不要把整个 `audio-owner-check/` 加入 Git**，其中 host backing 含原厂资源完整字节。

这些小型材料的下一消费者是父会话集成与核收；核收后，只有父会话明确不再需要的自有可重建编译产物可按清理合同处理，原始固件和旧运行目录不属于本任务回收范围。本轮未执行回收，实际回收 0 字节。最终实际分配、保留字节及文件系统可用字节记在 storage 账本；没有创建 VM、socket、租约或后台进程。
