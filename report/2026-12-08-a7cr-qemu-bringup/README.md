# ILCE-7CR 2.01 最小 QEMU 启动

本专题记录 `final/a7cr-qemu` 的最小运行时：用原厂 `BODYDATA.DATA` 里的内核、
根文件系统、`/system`、`/cp` 和 setting 种子，在 A7M4 已验证的 CXD90057 `virt`
板级配置上冷启动原厂 Linux 与用户态。目标只是“能启动”，不做相机外观窗口、
按键、CMOS、编码、虚拟 SD 或持久化。

## 1. 包身份（实测）

| 项 | 值 |
| --- | --- |
| 文件 | `BODYDATA.DATA`，1,140,252,120 字节 |
| SHA-256 | `6f0e088e2aea121fcb6fc32bf57b225c68705939a284741d529d477f0ad90128` |
| model / region / version | `0x20030013` / 0 / 2.01 |
| crypter | `CXD90057_k8`（与 A7M4 同一平台族） |
| 解密后 FDAT | 1,134,543,360 字节，`runtime/bodydata-cache/firmware.fdat` |

`realpath`：`./start.sh prepare --check` 只读校验上述身份，不写任何文件。

## 2. 分区与本运行时用到的部分

`0300_partconf/partinf.conf` 与 `0100_config/mount.conf` 描述 30 个 `nflasha`
分区；更新包里实际带镜像的只有 5 个：

| 成员 | 大小 | 用途 | 本运行时 |
| --- | --- | --- | --- |
| `nflasha3` | 32,755,712 | FAT12 `/system`（`vmlinux.bin`、`initrd.img`、`av-cam.bin` 等） | 解包到 guest `/system` |
| `nflasha5` | 267,453,632 | `wbi` 热启动镜像 | 不使用（QEMU 走冷启动） |
| `nflasha7` | 5,222,400 | ext2 根文件系统（busybox、`/sbin/initrc`、`/kmod`） | 解包为 guest `/` |
| `nflasha8` | 25,096,192 | FAT12 `/cp` | 解包到 guest `/cp` |
| `nflasha15` | 770,073,600 | ext2 `/usr`（`bin/`、`lib/`、`kmod/`、`share/` 等） | 合并进 guest `/usr` |

setting/tmp/lens 种子取自 `0800_appli/{setting,tmp,lens}`；`0110_backup` 里
`CX89801_ALLLANG.bin` 作为 `/setting/Backup.bin`。`/setting/updater/dat4`
按原版本服务的 BCD 读取方式写入 2.01（`01 02`）。

## 3. 板级参数

A7CR 的 `/setting/kemco.txt` 与 A7M4 同为 `mem=4G` + 一长串 `memrsv=`，但保留区
不同，关键差异：

```text
memrsv=0x0D600000@0x424000000
memrsv=0xCEA00000@0x431600000:uc     # 到 0x4FE000000
initrd=0x408000000,0x1000000
```

因此本运行时（`a7cr_qemu.py`）：

- `mem=4G` 不转发，DTB 的 `/memory` 声明 `0x400000000` 起 6 GiB；
- 内核装载 `0x400080000`，DTB `0x400002000`；
- ramdisk 放在 `0x500000000`——在所有 `memrsv` 之上，避开那段 3.3 GiB coherent 区；
- `memrsv=` 原样转发（只去掉 `tmonitor.*`），boot initcall 黑名单沿用 CXD90057
  板级已验证列表；
- DTB 仍是 A7M4 的 `virt-packed.dtb` 加同样 5 个 Sony iomap 节点。

## 4. 实测结果

| 检查 | 结果 | 证据 |
| --- | --- | --- |
| 包身份 | model `0x20030013`、2.01、region 0、`CXD90057_k8` | `./start.sh prepare --check` |
| 导入 | rootfs 1,388 文件，cpio 715,894,272 字节（SHA-256 `37709027…d733106`） | `runtime/analysis/native-assets.json` |
| 内核 | `Linux version 4.9.337-scel+ ... #1 SMP PREEMPT Sat Oct 11 04:23:13 JST 2025` | 控制台首行 |
| shell | 引导到 `A7CR_GUEST_READY`，`uname -a`、`ls /system`、`cat /proc/cmdline` 正常返回（rc=0） | `menu-runs/shell-20261208-223216/`（多命令）与 `shell-20261208-225628/`（`ready.seconds` 4.2 s） |
| 模块 | `insmod_drv1/2` 里的 21 个最小模块全部 `rc=0` | `menu-runs/app-20261208-224209/` |
| 原厂应用 | `bootin.elf` 启动并进入 `im.elf`，stella `HeapAllocator`、`mpMemoryHeap`/`mpTextHeap`、GRM `FixedAreaTop` 出现，运行窗口内无 DABT/panic | 同上，`evidence.json` |
| 应用后续 | 进入 `0x86f` 周期性重试（`No snd_msg registered`），没有 CM 服务时保持运行 | 同上 |
| 失败 1 | `im.elf(UsbBusPower)` 在 `0x0` DABT（缺 CXD90057 USB IC） | `menu-runs/app-20261208-223237/` |
| 失败 2 | 去掉 lib 后，内核线程 `udm_usbcur` 在 `0x0` DABT（`usb_buspwr` 等模块） | `menu-runs/app-20261208-223622/` |

两次失败与 A7M4 在同一平台上的结论一致：移除 `libUsbBusPower.so` 与 7 个
USB 内核模块（`a7cr_import.HARDWARE_ONLY_LIBS/MODULES`），让缺失硬件的
`dlopen`/`insmod` 干净失败，而不是进入 NULL 回调。第三次运行（`app-20261208-224209`，
控制台 SHA-256 `8fa36508…feb4feb`）无 DABT、无 panic，`evidence.json` 记录
`modules_ok=21`、`has_crash_dump=false`、`has_abort_or_fault=false`。

界面截图：这个最小 profile 没有原厂显示通路，ramfb 上只有 QEMU 自己的占位
（“Guest has not initialized the display (yet).”）。要看 guest 自己的输出用
`./start.sh app --console-vc`：把 PL011 接到 QEMU 文本控制台后 `screendump`
能直接截到串口内容（不含 host 侧合成），并且按 1 Hz 采样保留整个启动过程：
`validation/evidence/boot-1s-kernel.png`（内核 initcall 尾）、
`boot-3s-modules-and-app.png`（`MOD_OK`/`A7CR_SESSION_APP_STARTED`）、
`app-4s-im-elf.png`（`im.elf` 自加载 xhci/wlan）。

## 5. 启动耗时（端钟，实测）

| 阶段 | 端钟 | 同期 guest printk 时间 |
| --- | --- | --- |
| QEMU 启动 → `A7CR_GUEST_READY` | **4.2 s** | 98.9 s |
| 21 个模块加载 | < 1 s | 157 s → 163 s |
| `bootin.elf` → stella `HeapAllocator` | < 1 s | 171 s |
| 第 1 秒控制台帧里的位置 | — | 内核 initcall 收尾 |

关键更正：控制台里的 `[  xx.xxxx]` 是 **guest 时基**，比端钟快约 24×
（4.2 s 端钟对应 98.9 s printk）。启动本身不慢，只有 4 s 量级；不要用
printk 时间戳当端钟。时基偏差原因未查：内核用的频率常数与 QEMU virt 的
62.5 MHz 不一致，A7M4 板级配置相同、未在本任务范围内修正。

优化前每条 shell 命令固定多花 4 s，原因是 `/etc/ld.so.preload` 里的
`libMWF.so`/`libObj.so` 在每个新进程重试 `/dev/uipc`；21 个模块一共多花 96 s。
运行时现在在 init 里先移走 preload、只在 `bootin.elf` 启动前恢复（`a7cr_import.INIT_TEMPLATE`
与 `write_session`），shell 与 `insmod` 不再付这笔开销。

## 6. 未完成 / 明确不做

- 取景（CMOS）、拍照/录像、JPEG、镜头、AF、CP/PCIe 全链路；
- 按键注入、QEMU 窗口里的原厂 UI 呈现；
- 虚拟 SD、持久存储、WBI 热启动（本运行时只冷启动）；
- A7CR 与 A7M4 共用板级配置的前提是“同 CXD90057 + 同内核命令行结构”，
  这不等于两个机型在 QEMU 里行为一致；A7CR 独有的 61MP 数据通路未验证。

## 7. 复现

```bash
cd final/a7cr-qemu
./start.sh prepare --check
./start.sh prepare
./start.sh shell --command 'uname -a'
./start.sh app --seconds 240
```

原始包只读；解密缓存、解包树、运行目录均在 `.gitignore` 内，占用见
`runtime/storage.json`。
