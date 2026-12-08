# 第三方组件

| 组件 | 许可 | 用途 | 是否随包分发 |
| --- | --- | --- | --- |
| QEMU 11.1.2 | GPL-2.0 | 模拟器本体；源码按 [SOURCES.md](SOURCES.md) 自备 | 否（`runtime/sources/` 构建产物不入库） |
| dtc / libfdt | GPL-2.0 / BSD-2-Clause | DTB 编译与运行时改写 | 是（`source/dtc/`，保留许可） |
| A7M4 CXD90057 板级 QEMU 补丁 | GPL-2.0（本项目） | UART/GIC 别名、Sony 定时器、目录卡 | 是（`source/*.patch`） |
| fwtool（Sony-PMCA-RE） | MIT | DAT/FDAT 解析与 FAT 读取 | 是（`runtime/analysis/vendor/fwtool*/`） |
| PyCryptodomex | Apache-2.0 / BSD-2-Clause | FDAT AES 解密 | 是（`runtime/analysis/vendor/host-python/`） |
| Sony ILCE-7CR Ver.2.01 开源包 | 各包自带 GPL/LGPL 等 | 官方源码留存与事实核对 | 否（本机 `source/upstream/`） |
| Sony ILCE-7CR 更新包 `BODYDATA.DATA` | Sony 专有 | 运行所需原厂系统 | 否 |

本包不包含 Sony 固件、字体、私有设置或虚拟磁盘镜像。Sony 开源包的完整清单、
SHA-256 和官方页面快照见 [SOURCES.md](SOURCES.md)。
