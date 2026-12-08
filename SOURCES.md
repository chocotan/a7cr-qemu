# 源码与下载清单

## 1. QEMU 11.1.2（板级补丁基线）

| 文件 | 值 |
| --- | --- |
| 归档 | `source/vendor/qemu-11.1.2.tar.xz` |
| 大小 | 141,815,216 字节 |
| SHA-256 | `731b5681e4bb18be313231579b8efd0296c5b015fa36dc533874b639ba838016` |
| 官方地址 | <https://download.qemu.org/qemu-11.1.2.tar.xz> |

`build-qemu.sh` 先按 `source/manifest.json` 校验归档摘要和 `source/dtc/` 的逐个
文件摘要，再应用 `source/qemu-sony-native.patch`、`source/qemu-directory-sd.patch`、
`source/qemu-sony-usb.patch`，在 `bwrap --unshare-net` 内构建
`qemu-system-aarch64`、`libfdt.so.1` 和 `dtc`，不下载任何东西。

三个补丁与 A7M4 包逐字节相同（同 CXD90057 板级需求），来源是 A7M4 运行时的
CXD90057 板级实验，不是 Sony 发布物。

构建产物落在 `runtime/sources/qemu-11.1.2/build-sony-ui/` 与
`runtime/sources/qemu-tools/`，不入库。本包当前复用的是 A7M4 包同版本构建的
`qemu-system-aarch64`（SHA-256 `f8ac2b30…709695`，与 A7M4 包内文件一致），
未重新构建。

## 2. Sony 官方开源源码（ILCE-7CR Ver.2.01）

页面快照：[`source/notice.html`](source/notice.html)（Sony 使用声明），
下载页 <https://oss.sony.net/Products/Linux/DI/ILCE-7CR_Ver201.html>，
发布目录 `https://prodgpl.blob.core.windows.net/download/DI/20251111_ILCE-7CR_Ver.2.01/`。

源码包放在 `source/upstream/`（本机，不入库）。当前是**部分下载**：按用户要求
在 22/41 个包（171,125,063 字节）时停止。已落盘部分逐个记在
`source/upstream/SHA256SUMS`，完整抓取/校验状态（含未下载清单）在
`source/sony-oss-20251111.json`。

继续下载（已存在且大小匹配的包会跳过）：

```bash
./start.sh prepare --check >/dev/null   # 不必要，仅确认环境
TMPDIR=$PWD/runtime/tmp python3 tools/fetch-sony-oss.py
```

已下载：`linux-kernel.tar.gz`（109,977,662 B，内核 4.9.337-scel+ 源码）、
`elpspacc.tar.gz`、gstreamer 相关三个包、`libimobiledevice/libplist/libusbmuxd`、
`qrencode`、`RTMP-Dump`、`SRT` 以及 busybox/coreutils/dhcp/dhcpcd/dosfstools/
e2fsprogs/gawk 的 src.rpm。未下载的主要是 gcc-gplv3-libs、glibc、glib、hostname、
iperf、iptables、libnl、libusb、pam、procps-ng、soundtouch、util-linux、usbmuxd。

`linux-kernel.tar.gz` 是内核源码，用于核对内核行为；运行时
不消费它，启动用的是更新包里的 `/system/vmlinux.bin`。

清单（41 个包，当前已下载 22 个）：

```text
elpspacc.tar.gz
gst-plugins-base-1.18.6.tar.xz
gstreamer-1.18.6.tar.xz
GStreamer-gst-plugins-bad-1.18.6.tar.gz
libimobiledevice.tar.gz
libplist.tar.gz
libusbmuxd.tar.gz
linux-kernel.tar.gz
qrencode.tar.gz
RTMP-Dump-v2.4.tar.gz
SRT.tar.gz
usbmuxd.tar.gz
sony-target-dev-{busybox|coreutils|dhcp|dhcpcd|dosfstools|e2fsprogs|gawk|
gcc-gplv3-libs|glib|glibc|hostname|iperf|iptables|libnl|libusb|libusb-compat|
pam|procps-ng|soundtouch|util-linux}-*.src.rpm
```

`linux-kernel.tar.gz` 是内核源码（4.9.337-scel+），用于核对内核行为；运行时
不消费它，启动用的是更新包里的 `/system/vmlinux.bin`。

## 3. 运行时不下载的东西

原始 `BODYDATA.DATA`、解密后的 FDAT、解包树、组装后的 rootfs/cpio 都是本机
产物，均在 `.gitignore` 内，占用登记在 `runtime/storage.json`。
