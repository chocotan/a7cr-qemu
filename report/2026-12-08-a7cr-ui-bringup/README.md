# A7CR 原厂主界面与菜单：实现及验收

**目标已达成：** A7CR 2.01 原厂拍摄主界面可见，原输入事件打开 MENU，DOWN 改变菜单选中项。范围限 UI，不含 CMOS、镜头、拍照录像或完整 CP。

## 最终证据

使用正式入口 `./start.sh ui` 的本机运行：
`runtime/analysis/menu-runs/ui-trace-20261209-011030/`。

| Evidence | Finding | Path / 验收结果 |
| --- | --- | --- |
| `frame-016.bin/png` | 原厂拍摄控件，`NO CARD / J-FINE 26M / AF-S` | [主界面](../../validation/evidence/ui/shooting.png) |
| `INPUT_RECEIVED` 的 MENU press/release，后续原建屏 `0x346 → 0x2ca` | 原 AppFw 消费输入后打开菜单 | [MENU](../../validation/evidence/ui/menu.png) |
| DOWN press/release；`frame-022` 与 `frame-027` 原像素不同，橙色选框首行→第二行，标题快门速度→格式 | 菜单导航实际生效 | [DOWN 后](../../validation/evidence/ui/menu-down.png) |
| 44 次原资源解压成功、0 失败，380 次原 GPE COPY；无 guest 异常 | 内容由原资源及原绘图调用生成 | 原完整日志留在该运行目录，不公开原始输出 |
| 原位图租约消费并持久化读回，ACK 已观察到 1024，失败 0 | 帧等待通过实际消费者解除 | 11 条有限连接，故障 0 |
| 声效与 CAPID、固件身份均有 QMP 完整读回匹配 | 启动配置有实际 backing | 不把它等同于物理 CP 或声音输出 |

[公开内容收据](../../validation/evidence/ui/verified.json)绑定所选 PNG、614400B 原 RGBA4444 位图 SHA256、采样时间/物理地址及原始构建目录。`export-evidence.py` 独立用 Pillow 反解 PNG，再逐像素还原为原 RGBA4444，完整内容相等；黑底预览只合成背景，不补文字或控件。

## 真正阻塞及最小修复

1. **OSD ABI 沿用了 A7M4 值。** A7CR 的 `libObj.so` 与 A7C2 相同，manager=`0x2ebde0`、实例 vptr=`0x26d210`、AddRef=`0x100d28`。适配器此前还把现有 `a7m4_raster_trylock/unlock` 错当作改名后的导出。修正地址和真实导出，保留严格身份、锁、原像素读回和消费后 ACK。
2. **音效协议代际映射错误。** A7CR 原生 `327/8→28B` 是能力查询，旧映射把它当成 `329/40` 表注册；同时需要原生 `330/10→12B` 音量和 `33f/8→24B` 地址。声效源本机为67072B，FNV/SHA与M4不同，改用A7CR原资源及原厂索引。该修复让原启动 future 自然完成。
3. **主界面之后 GUI 状态消息耗尽池。** 原 AppFw 在 `0x1795768` 向 `0x9088076b` 发送内联模型，但原 CP 不在。消息未消费，主线程最终卡在 `osal_valloc_msg_wait`，MENU 无法被读取。直接复用 A7C2 的 `gui-model-wire/store`：严格解析内联结构，保存并读回真实状态，再释放原消息，不发送业务 ACK。该模型是显式软件状态存储，不是原 CP 订阅/渲染实现。
4. **旧输入结论有误。** 正确 App32 队列/source都是 `0x5503e0`；`0x7ae0xx` 是动态回调工作线程，给它发送同源消息会让它退出。正式路径恢复正确SID，按原32B布局发送，release的 `prev_status=1`。直接App32输入采用A7C2已验证的 `from_type=0`、50ms按下/释放。

当前成功路径**没有启用**通用 BB 回声、伪造 sequence/BB ready 事件、直接调用切屏函数或完整成像状态机。早期报告所说“必须移植多日规模CP成像nonce/FNV协议才能进菜单”没有原 wire 证据，本轮线程栈与实际结果已经否定该判断。

## 复现

```bash
./start.sh prepare --bodydata /path/to/BODYDATA.DATA
# 按 SOURCES.md 准备 QEMU 源码并构建；本机已有匹配产物可复用
./build-qemu.sh
./start.sh ui --bodydata /path/to/BODYDATA.DATA
```

默认40秒，`ENTER@15,MENU@22,DOWN@27`。两条首设请求字节经原 Backup API 写入0并读回，`Backup_save=0`，只影响当轮VM。**不猜写 A7M4 的触摸教学 ID**：A7CR 教学页 `0x1e6` 由原 ENTER 正常关闭。语言保留包的原值。

正式屏序列：`308 → 347 → 343 → 1e6 → 343 → 0 → 346 → 2ca`。`0x343` 为拍摄基础视图，`0` 关闭覆盖层后可见拍摄控件；`0x346/0x2ca` 为本次菜单视图，不用M4的 `0x355` 条件验收CR。

## 源码与检查

- 主入口：`runtime/analysis/a7cr_cli.py:cmd_ui`。
- 服务/观察：`runtime/analysis/experimental/ui-trace.c`，未修改固件文件。
- [OSD ABI 核对及host负例](osd-abi.md)、[音效owner与完整数据校验](audio-owner.md)。
- 复用的GUI消费者先有现成 C2 host回归，本轮同源回归通过；App32布局和失败归还、两字段Backup读回/回滚均检查通过。
- 正式 `start.sh ui` 复验通过，PNG完整内容反解通过。无重复运行未变重型测试。

## 边界与恢复

- 未模拟成像；取景黑色，依赖成像状态的菜单数值可能为空；未验收所有设置项、保存、拍照录像。
- QEMU自带ramfb未接原厂LCD，本次直接导出原厂位图PNG；不把控制台占位当UI。
- 原包及基线rootfs保持只读；每轮独立root/cpio在正常QMP退出后清理，保留原stdout、返回码和关键输入输出。重跑即可恢复初始设置。
- 公开提交只有源码、许可、截图、小型内容摘要；原固件、Backup、镜像、批量日志和私有分析材料保留本机，见 `.gitignore` / `runtime/storage.json`。

## 独立验收与收尾

最终验收计 **2组、2个工作线程**，组2复核沿用原线程，不另算一组。

| 组 | 独立核收 | 结果 |
| --- | --- | --- |
| 1：功能证据 | Pillow完整反解3个原RGBA PNG并比对原.bin/SHA；黑底预览逐像素一致；ENTER/MENU/DOWN完整收发和选框/标题变化；15对OSD先持久化后ACK | PASS |
| 2：源码与公开清单 | 原音效/OSD/GUI所有权、按键ABI、源码白名单及README链接/范围 | 初次发现P2，修复并由原线程复核PASS |

P2为末尾 `GUI_MODEL_FAILED` 没有影响运行器退出状态。现已将其写进事实摘要，并在显示模型启用时失败退出；保持已收消息的原所有权语义。定向自检从AST执行生产counter/guard，正常日志通过，末尾readback/release失败拒绝，禁用模型不误拒绝。原011030没有该错误，不回填旧运行收据，也未为此重跑未变的完整VM。5项现有host检查通过，shell语法及暂存空白检查通过。

稳定性表述限已检查的原应用异常/崩溃标志；内核启动阶段存在cpuset WARN，不宣称整份日志无警告。RIGHT、成像、设置保存及全部菜单项未计入通过。

收尾保留原成功/失败输出、源码恢复点及系统管理的唯一host失败core。曾中断的导入暂存树和两个空QMP目录已做逐项完整SHA/设备/inode清单、保留FDAT副本完整SHA比对，并复用现有全量只读引用扫描器检查进程、maps/fd/cwd/exe/root、挂载命名空间、loop和Unix socket。即使用root只读扫描仍有`/proc`权限拒绝，因此**未执行本轮回收**，约1.98GB候选保留为blocked，等待能核清引用的owner/admin；不需要为正常UI使用清掉它。完整实占、可用空间、新公开文件实占及下一消费者在本机`runtime/storage.json`。任务起始没有逐文件实占基线，新增总量明确标为未知，不拿文件系统净变化替代。
