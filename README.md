# A7CR QEMU（ILCE-7CR 2.01）

在本机隔离 QEMU 中启动 Sony ILCE-7CR 原厂系统：原厂内核、原厂根文件系统、
原厂 `bootin.elf → im.elf`，并提供一个可继续开发的 UI 观察/服务模型 harness。
实现参考本项目的 A7M4、A7C2 运行时。

**当前状态（2026-12-08）：原厂应用已完成冷启动服务链并建出第一个原厂界面
（`create_screen(0x308)`，A7C2 同 id 为 `scr0039_boot` 启动屏），GPE 光栅实际
收到 640×480 全屏清屏并 Flush；**拍摄主界面与菜单仍未达成**——原线程在显示信息
(`200d/16a`) 之后的下一次发送处断言（`bb_ipsx:949 send_no_wait_i`），缺的模型
尚未定位。已确认的地址、协议差异、失败证据与复现命令见
[UI 进度报告](report/2026-12-08-a7cr-ui-bringup/README.md)。
这是一个可继续开发的移植基线，不是“A7CR 已完整模拟”的声明。

## 已实际验证

| 项 | 证据 |
| --- | --- |
| 官方包身份 | `model=0x20030013`、2.01、region 0、ALLLANG、crypter `CXD90057_k8`、SHA-256 `6f0e088e…` |
| 原内核 | `4.9.337-scel+ #1 SMP PREEMPT Sat Oct 11 04:23:13 JST 2025`，从 `/system/vmlinux.bin` 启动 |
| 根文件系统 | `nflasha7` ext2 `/`、`nflasha15` ext2 `/usr`、`nflasha3` FAT `/system`、`nflasha8` FAT `/cp` |
| 冷启动耗时 | QEMU → `A7CR_GUEST_READY` = **4.2 s 墙钟**（guest printk 时基快约 24×，不能当墙钟用） |
| shell | `uname -a`、`ls /system`、`cat /proc/cmdline` 返回 rc=0 |
| 原厂模块 | `insmod_drv1/2` 里的 21 个最小模块全部 `rc=0` |
| 原厂应用 | `bootin.elf → im.elf`，stella `HeapAllocator`、`mpMemoryHeap/mpTextHeap`、GRM `FixedAreaTop` |
| 原厂建屏 | `CREATE_SCREEN_ENTER/RETURN`，id `0x308`，`GPE_MIN FILL 0x43b5a8100 614400B` + `FLUSH` |
| 服务模型 | CAPID 存储（`initialized=1`，表头 `1024,1023,1023,1023,0`）、SA 地址 `B850`、UPM BIS=1、空更新会话关闭、身份 FAT 读回、HDMI 参数/照片/显示信息/属性完成 |
| 未完成 | 拍摄主界面、菜单、取景/CMOS、拍照录像、按键在真实主界面上的交互、完整 CP/PCIe、虚拟 SD |

## 复现

需要 Linux x86_64、Python 3.12+、`debugfs`、`cpio`、`clang`/`lld`（harness 交叉编译），
重建 QEMU 还需要 GTK3/SDL2/pixman/glib/libseccomp 开发包；建议 32 GiB 以上内存。
源码与 dtc 见 [SOURCES.md](SOURCES.md)；本仓库不提供 Sony 固件。

```bash
# 1. 放好自己的 ILCE-7CR 2.01 ALLLANG BODYDATA.DATA（本目录或 --bodydata 指定）
./start.sh prepare --check
./start.sh prepare
./start.sh status

# 2. 板级 QEMU：复用同版本构建产物，或按需离线重建
./build-qemu.sh

# 3. 最小启动
./start.sh shell --command 'uname -a'
./start.sh app --seconds 60

# 4. 原厂 UI harness（服务模型 + 建屏观察 + 按键注入 + 逐帧采样）
TMPDIR=$PWD/runtime/tmp python3 runtime/analysis/experimental/run-ui-trace.py \
  --seed-power --seq-event --bb-ready --hdmi-observer --updater-close \
  --capid-storage --sa-address --dmm-storage --firmware-identity \
  --display-model --keys '0x1ab@500' --frame-every 4 --seconds 60
```

harness 会把控制台、`evidence.json`、`bitmap-*.bin/png`（原厂 GPE 表面）、
`frame-*.png`（运行期采样）留在 `runtime/analysis/menu-runs/ui-trace-<时间戳>/`。

## 目录

```text
final/a7cr-qemu/
├── start.sh                     # prepare/shell/app/status
├── build-qemu.sh                # 离线构建板级 QEMU
├── source/                      # QEMU 补丁、dtc、许可、Sony OSS 清单/摘要
├── runtime/analysis/
│   ├── a7cr_import.py           # BODYDATA → 根文件系统 + cpio
│   ├── a7cr_qemu.py             # 固定地址 DTB / 内核 / initrd 启动器
│   ├── a7cr_session.py          # 原厂 initrc 最小模块集 + bootin
│   ├── a7cr_cli.py              # 命令行入口
│   ├── experimental/            # UI harness：服务模型、观察器、按键注入
│   └── qemu-virt-board/         # 固定地址 virt DTB
├── report/
│   ├── 2026-12-08-a7cr-qemu-bringup/   # 最小启动报告
│   └── 2026-12-08-a7cr-ui-bringup/     # UI 进度、A7CR 地址与协议差异
├── validation/evidence/         # 少量关键证据副本
└── runtime/storage.json         # 本 kit 大文件账本
```

## 边界

- 仅本机隔离 QEMU：不连接真机、不直通真实 SD/物理磁盘、不写任何固件。
- 原始 `BODYDATA.DATA`、解密缓存、解包树、组装 rootfs/cpio 与运行目录都在
  `.gitignore` 内；本仓库不包含 Sony 固件、私有设置或镜像。
- 没有 CMOS 画面、没有虚拟 SD 成片，也没有“与原厂 ASIC 等价”的结论。
