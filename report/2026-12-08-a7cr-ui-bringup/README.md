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

## 复现

```bash
cd final/a7cr-qemu
TMPDIR=$PWD/runtime/tmp python3 runtime/analysis/experimental/run-ui-trace.py \
  --seed-power --hdmi-observer --updater-close --capid-storage \
  --sa-address --dmm-storage --firmware-identity --seconds 60
# 菜单：--keys '0x1ab@30'
```
