# 关键证据入口

本次正式验收：[原厂主界面、MENU、DOWN选中项移动](ui/verified.json)。

| 图片 | 内容 |
| --- | --- |
| [shooting.png](ui/shooting.png) | 真实原位图：NO CARD、J-FINE 26M、AF-S 等拍摄控件 |
| [menu.png](ui/menu.png) | MENU 打开的原厂菜单 |
| [menu-down.png](ui/menu-down.png) | DOWN 后橙色选框下移、顶部标题改变 |

同目录的 `*-rgba.png` 保存透明度；显示预览只合成黑色背景。原 PNG 被独立反解，还原为完整614400B RGBA4444后，与原位图逐字节相等。公开摘要绑定各图和原像素完整SHA256。

来源：`runtime/analysis/menu-runs/ui-trace-20261209-011030/`（正式 `./start.sh ui`）。完整原日志、配置、原始像素、返回码及失败记录仅保留本机，不随公开提交分发。

旧的内核启动控制台截图和 `boot-ready.seconds` 是早期引导证据；不能替代上述真实UI与输入验收。printk时间与墙钟存在偏差，启动耗时使用墙钟记录。
