# A7CR QEMU 运行时（ILCE-7CR 2.01）

在 Linux 上用隔离 QEMU 启动 Sony A7CR 原厂内核和原厂应用，进入**拍摄主界面、打开 MENU 并导航菜单**。实现参考 [A7M4](https://github.com/chocotan/a7m4-qemu) 的小型 UI 启动链，复用 A7C2 已有的原位图消费者和 GUI 状态存储；不引入完整成像模拟。

**已实际验证：** 原厂拍摄控件显示、ENTER 关闭触摸教学、MENU 打开原厂菜单、DOWN 改变选中项。下图来自 guest 的原始位图；黑底预览只做透明度合成，没有主机绘制的文字或控件。

拍摄主界面：

![A7CR 原厂拍摄主界面](validation/evidence/ui/shooting.png)

MENU 打开后的原厂菜单：

![A7CR 原厂菜单](validation/evidence/ui/menu.png)

按 DOWN 后，橙色选框从第一行移到第二行，顶部标题由快门速度变为格式：

![原厂菜单 DOWN 导航](validation/evidence/ui/menu-down.png)

[原始透明 PNG 与内容验收收据](validation/evidence/ui/verified.json) · [实现与复现报告](report/2026-12-08-a7cr-ui-bringup/README.md)

## 快速启动

需要 Linux x86_64、Python 3.12+、`debugfs`、`cpio`、`cc`、`clang`/`lld`、AArch64 交叉头文件（`/usr/aarch64-linux-gnu/include`）。建议至少 32 GiB 内存。导入所需 fwtool/PyCryptodomex 已随源码保留，重建 QEMU 另需下述开发依赖。

仓库**不提供 Sony 固件**。放好自己的 **ILCE-7CR 2.01 ALLLANG `BODYDATA.DATA`**（也支持通过 `--bodydata` 指定文件）：

```bash
./start.sh prepare --check
./start.sh prepare
./start.sh status

# 首次使用，按 SOURCES.md 准备固定版本 QEMU 归档后离线构建
./build-qemu.sh

# 进入主界面、打开 MENU、向下导航，保存原厂界面截图
./start.sh ui
```

`ui` 默认运行 40 秒。按原厂输入路径自动执行 `ENTER@15 → MENU@22 → DOWN@27`：先关闭首次启动的触摸教学，再打开菜单并移动选框。语言保留固件 Backup 原值，本次样本默认为日语。

输出位置由 `RUN` / `EVIDENCE` 打印，通常为：

```text
runtime/analysis/menu-runs/ui-trace-<时间戳>/
├── console.log        # 本机完整原始日志，不入库
├── config.json        # 固件、源码及本轮配置摘要
├── frame-*.png        # 每秒采样的原厂完整 OSD 表面
├── frame-*.bin        # 对应 614400 字节 RGBA4444 原像素，不入库
├── frames.json        # 时间、物理地址和完整 SHA256
└── evidence.json      # 原建屏、解压、绘制、帧消费及异常统计
```

可调整本轮按键计划（秒数相对本轮应用启动；只通过原厂消息队列发送事件）：

```bash
./start.sh ui --seconds 40 --keys 'ENTER@15,MENU@22,DOWN@27'
# 只查看拍摄主界面
./start.sh ui --seconds 30 --keys 'ENTER@15'
```

支持 `MENU/ENTER/UP/DOWN/LEFT/RIGHT` 或已知数值键码。各轮使用独立可写根文件系统，退出后设置不持久化。`ui` 导出原位图 PNG；默认 QEMU ramfb 没有接原厂显示通路，QEMU 自带窗口的占位提示不能当作 UI。

只验证内核或研究最小应用启动时仍可使用：

```bash
./start.sh shell --command 'uname -a'
./start.sh app --seconds 35
```

## 已验证的范围

| 项目 | 实际结果 |
| --- | --- |
| 固件身份 | `model=0x20030013`，2.01，region 0，`CXD90057_k8`；原始包只读 |
| 原厂内核 | `4.9.337-scel+ #1 SMP PREEMPT Sat Oct 11 04:23:13 JST 2025` |
| 原厂系统 | `nflasha7` 根文件系统、`nflasha15` `/usr`、FAT `/system` 和 `/cp` |
| 原应用 | 21 个启动模块、`bootin.elf → im.elf → appFw.so` |
| 原 UI | 拍摄控件、触摸教学、MENU、DOWN 选框移动均有实际原位图证据 |
| 验收运行 | 8 次原建屏进入/返回；44 次原资源解压、0 失败；380 次 GPE COPY |
| 帧消费 | 持原位图读锁、持久化并完整读回后才回复；已观察到序号 1024，消费者失败 0 |
| 稳定性 | 验收窗口内无原应用异常/内核崩溃标志；11 条有限元数据连接，连接故障 0 |

内核引导到 shell 曾测得约 4.2 秒墙钟；原厂 printk 时基与墙钟有明显偏差，不能直接用日志方括号时间估计启动耗时。

**未实现或未验收：** CMOS 取景、镜头/AF、拍照录像、完整 CP/PCIe、虚拟 SD、任意菜单设置的保存及全部菜单功能。取景黑色，部分依赖成像状态的菜单数值为空。能打开、导航菜单不代表这些硬件功能通过。

## 构建与目录

`build-qemu.sh` 使用固定 QEMU 11.1.2 归档、项目补丁和 dtc，在断网 `bwrap` 环境构建。所需 GTK3、SDL2、pixman、glib、libseccomp 开发包及固定 SHA 见 [SOURCES.md](SOURCES.md)。本次运行复用了与 A7M4 字节相同的已构建 QEMU；未把重建检查记为实际完整构建通过。

```text
start.sh / build-qemu.sh       启动、导入与离线构建入口
runtime/analysis/a7cr_*.py     最小启动器
runtime/analysis/experimental/ 原 UI 服务、原像素消费者与键事件工具
source/                       QEMU 补丁、dtc、许可、Sony OSS 下载清单
report/                       启动与 UI 实现证据
validation/evidence/ui/        公开截图及小型验收收据
runtime/storage.json          本机材料与占用账本
```

Sony OSS 下载按用户要求已停止在 22/41 包，已下载包含内核源码；运行不依赖下载全部源码。仅本机隔离运行，不连接真机、不直通物理磁盘或真实 SD、不刷写固件。原包、设置、镜像和原始运行日志不进入公开提交。

第三方许可见 [THIRD-PARTY.md](THIRD-PARTY.md)。
