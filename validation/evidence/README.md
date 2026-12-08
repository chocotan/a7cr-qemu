# 证据索引

本目录保存本任务的少量关键证据副本；完整的每次运行产物在
`runtime/analysis/menu-runs/`（不入库）。

| 文件 | 来源运行 | 说明 |
| --- | --- | --- |
| `boot-1s-kernel.png` | `app-20261208-225706` 第 1 帧 | 端钟 1 s：内核 initcall 尾部、`Freeing unused kernel memory` |
| `boot-3s-modules-and-app.png` | 同上第 3 帧 | 端钟 3 s：`MOD_OK …=0`、`/dev/uipc`、`/dev/ldec`、`A7CR_SESSION_MODULES_DONE`、`A7CR_SESSION_APP_STARTED` |
| `app-4s-im-elf.png` | 同上第 4 帧 | 端钟 4 s：`im.elf` 自己加载 `xhci_hcd`、`wlanMemoryAllocator`、`dosfsck` |
| `boot-ready.seconds` | `shell-20261208-225628` | `QEMU 启动 → A7CR_GUEST_READY` 的端钟实测：4.2 s |
| `app-console.log` | `app-20261208-224209` | 完整控制台文本；21 模块 rc=0，stella 堆与 GRM `FixedAreaTop`，窗口内无 DABT |
| `app-evidence.json` | 同上 | 该次运行的机器可读摘要 |
| `shell-console.log` | `shell-20261208-224508` | 只启动到 guest shell；`/etc/ld.so.preload` 在 shell 里按设计移除 |

三张 PNG 都是 `--console-vc` 模式下 QEMU 文本控制台的 `screendump`，
内容就是 guest 的 PL011 输出，没有 host 侧合成。

注意：没有 `--console-vc` 时 `screen.png` 只是 QEMU 的
“Guest has not initialized the display (yet).” 占位——最小 profile 没有实现
原厂显示通路，不能用它证明 UI。

控制台里的 `[  xx.xxxx]` 是 guest 时基，比端钟快约 24×（4.2 s 端钟 = 98.9 s printk）。
时间结论一律以 `boot-ready.seconds` 这类端钟测量为准。

## 原厂 UI harness（2026-12-08 夜）

| 文件 | 来源运行 | 说明 |
| --- | --- | --- |
| `ui-boot-screen-console.log` | `ui-trace-20261208-233203`（末 2000 行） | 原厂应用建出 `create_screen(0x308)` 并完成一次 640×480 GPE FILL/FLUSH 的控制台 |
| `ui-boot-screen-evidence.json` | 同上 | 机器可读摘要：`create_screen_enter=1`、`gpe_fill=1`、`original_screen_ids=[776]`、`has_exception=false` |

`0x308` = `scr0039_boot` 启动屏（A7C2 同 id）；该帧是全零清屏，因此
`bitmap-*.png` 为黑色，不是拍摄界面。拍摄主界面与菜单尚未达成，阻塞点见
`report/2026-12-08-a7cr-ui-bringup/README.md`。
