# A7CR OSD 原帧消费者 ABI 核对

本轮只修订 `runtime/analysis/experimental/{headless-osd.c,headless-osd.h,osd-adapter.c,test-headless-osd.c}`。ABI 修订来自只读原固件反汇编与 ELF 重定位；host 身份/租约负例及完整读回/ACK 顺序两组自检均通过，OSD 两文件 AArch64 编译链接通过。主会话另提供 `004435` 运行已实际消费并持久化 seq1 原帧、随后 ACK 的核收；本 worker 没有运行 VM，不据此声称主界面或菜单已经显示。

## 输入及证据

`runtime/analysis/menu-root/usr/lib/libObj.so` 是 ELF64 little-endian AArch64 DYN，2,997,608 B。

| 输入 | 完整 SHA256 |
| --- | --- |
| A7CR `libObj.so` | `c0897d72a40bf0a161fa7f89e9a34eef4d19e0506c7817a5c11a6f53897cdbbc` |
| A7C2 `libObj.so` | `c0897d72a40bf0a161fa7f89e9a34eef4d19e0506c7817a5c11a6f53897cdbbc` |
| A7M4 `libObj.so` | `0d4957f95e73b3ab643ef584c53f37de71098d3e353de15d3088651710ca2ba6` |

本机证据及修改前恢复副本位于 `runtime/tmp/osd-abi-worker/`，入口 `inspect.sh`，脚本先写入、读回审查，再执行。保存完整 `nm -DC`、`readelf -hSW/-rW` 和有界 `aarch64-linux-gnu-objdump` 输出；不将原始固件或批量原始输出复制进报告。`libobj-symbols.txt` 同时记录导入及导出：所用导出为 GRM bitmap/screen API，信号量依赖导入 `osal_wai_sem_tmo` / `osal_sig_sem`，物理映射依赖 `mmap` / `munmap`。未使用 IDA；本机提供所需 binutils，按任务指定工具执行。

## 已确认 ABI

下表地址均相对于本次 `libObj.so` 的加载基址，结构偏移相对于对象。

| 对象/API | 确认值 | 原始代码/重定位证据及用途 |
| --- | --- | --- |
| manager 单例槽 | `0x2ebde0` | `f8040` 经 GOT `27da30` 解引用；该槽的 RELATIVE addend 为 `2ebde0` |
| manager→fb | `+0x08` | `f82e0` 载入 `[x0,#8]` 后转 `f89ec` |
| on bitmap | `fb+0x68`→槽→bitmap | `f89ec` 两次载入；`GRM_screenGetOnBitmap@f8e94` 调用 `f8040`→`f82e0` |
| off bitmap | `fb+0x70`→槽→bitmap | `f89e0`；`f87b8..f87d0` 初始化两槽为 `fb+0x20/fb+0x40`，`f8a54` 交换 |
| 当前几何/格式 | `fb+0x08/+0x0a` uint16 宽高，`fb+0x0c` uint32 格式 | `f88c0` update 将 desired 字段复制到当前字段；保留 640×480、format=1 限制 |
| 槽内身份/物理地址 | `on+0x10` uint32 ID、`on+0x18` uint64 physical | `f89f8` 载入 ID；`f86c0` 初始化地址及 ID，物理 API另行核对一致 |
| fb 排他信号量 | `fb+0x98` uint32 ID | `f8a04` 对 `fb+0x90` 调 `102798`；后者从参数 `+8` 读取 OSAL semaphore ID；`1027d8` 同位 signal |
| bitmap 实例 vptr | `0x26d210` | 构造函数 `f66d4` 的 `f671c..f672c` 读取 GOT `27cbc0`，加 `0x10` 写入 `[this]`；RELATIVE `27cbc0→26d200`；`26d210` 首项 `f5eec` 为析构函数 |
| bitmap typeinfo（非 vptr） | `0x26d1e8` | ABS64 指向 `__si_class_type_info`，`26d208→26d1e8` 为 vtable RTTI 前缀；不可用于实例身份校验 |
| AddRef 非具名包装入口 | `0x100d28` | 调 `f4298`→vptr+168；RELATIVE `26d2b8→f60a0`；后者在 bitmap+0x28 增加引用计数；包装尾部经 `100888` 作 GRM 状态转换 |
| ReadLock / ReadUnlock | `0x100cd8` / `0x100cec` | 具名导出；分别调 `f41a0`→vptr+136（`26d298→f6594`）、`f41d8`→vptr+144（`26d2a0→f6324`）；read 在 bitmap+0x2c 增计数，unlock 减计数并 broadcast |
| Release | `0x100d3c` | 具名导出，调 `f42dc`→vptr+200（`f4898` 空处理）再 vptr+176（`26d2c0→f6d48` 引用释放） |
| PhysicalAddress | `0x100cb0` | 具名导出，调 `f4118`→vptr+96；RELATIVE `26d270→f5e84`；后者把 `[bitmap+8]` 指向数据的 `+0x28` 以 64-bit 输出 |
| RowPixelCount | `0x100eac` | 具名导出，调 `f478c`，输出 short 行像素数 |
| Size | `0x100c3c` | 具名导出，调 `f4034`，输出 64-bit 字节数 |
| gpe-min raster 锁导出 | `a7m4_raster_trylock` / `a7m4_raster_unlock` | 当前 `gpe-min/gpe-min.c:40` 导出这两个名字，共用 fill/blit writer 的 `raster_mutex`；保留已有名字，适配器改为解析实际符号 |

C2 `headless_osd_capture` 的对应实现实际函数名为 `hosd_capture_frame`，C2 `menu-observe.c:start_headless_osd` 使用相同 manager/vptr/API 地址。本轮以 A7CR 自己的只读库复核，未仅凭 C2 代码或旧报告接受地址。

## 修订及消费边界

旧 `2d0580/254630/fc498/fc448/fc420` 来自 M4 ABI。现在 header 统一记录本库偏移，两处 manager 读取及 vptr 校验共用同一值；适配器对具名 ReadLock/Unlock、Release、Physical、Row、Size 均校验解析地址，错误库或插桩 API fail closed。

队列独占 claim、已加载 LIRO 检查、精确裸报文白名单、帧 ID/几何/格式/物理地址边界、FB90→AddRef→ReadLock→raster 锁及反序释放均保留。另修复成功 ReadLock 却返回空 bits 时的读租约泄漏：仍拒绝该帧，但必须调用 ReadUnlock（`f6594` 的成功路径已增加 reader 计数，空指针不表示未加锁）。始终先取得原 bitmap 像素、写 snapshot、fsync、完整 pread 比对，成功后才发 0x6003/0x6005；0x1005 仍重新读取原像素，不把上帧像素当新帧。

## 验证结果

| 检查组 | 结果 | 判据/收据 |
| --- | --- | --- |
| host 原帧 ABI/身份/租约 | PASS | 13 个场景：正确 manager/vptr；一次 busy 后三个锁各重试成功；on/off 交换；typeinfo/M4 vptr 拒绝；错误 ID、非互补槽、格式、物理范围拒绝；physical/row/size 不匹配拒绝；空 bits 拒绝并释放 reader。成功时在 raster unlock 回调里逐字节比较原始 614400 B |
| host snapshot/ACK | PASS | 0x1003/0x1005 每次重捕新像素；完整 639458 B 文件读回、EOF、FNV、全像素校验；mock send 回调内再次读回确认持久化已完成；捕获失败保留前帧且不 ACK |
| OSD host 语法和 AArch64 两文件链接 | PASS | `-Wall -Wextra -Werror`；链接原 guest libc/dl/pthread；产物 `osd-abi-aarch64.so` 为 ELF64 AArch64 DYN，没有执行 guest 代码 |
| gpe-min 实际导出 | PASS | 单独交叉构建，`nm -D --defined-only` 得到 `a7m4_raster_trylock@11224`、`a7m4_raster_unlock@11230`；原 gpe-min 有 5 个已有 unused-global warning，未改该文件 |
| 指定四文件 diff | PASS | `git diff --check` 无错误；A7CR 原 libObj SHA 复核未变 |

host 检查组数为 2，本 worker 串行执行；不冒充两线程独立验收。完整收据：`runtime/tmp/osd-abi-worker/check3.{stdout,stderr,rc}`，rc=0。第一次及第二次运行 rc=134，原因是测试误认为几何返回值不符就会短路后续 API 查询；实际代码先查询三项后统一比较。已修正测试期望，原失败收据 `check.*`、`check2.*` 和对应二进制均保留，没有改写旧失败状态。

复现入口（从 `final/a7cr-qemu/` 运行）：

```sh
TMPDIR="$PWD/runtime/tmp" sh runtime/tmp/osd-abi-worker/check.sh
```

仅跑可提交的 host 自检源码：

```sh
TMPDIR="$PWD/runtime/tmp" cc -Wall -Wextra -Werror \
  runtime/analysis/experimental/test-headless-osd.c \
  -o runtime/tmp/osd-abi-worker/osd-host-review
TMPDIR="$PWD/runtime/tmp" runtime/tmp/osd-abi-worker/osd-host-review
```

## Evidence → Finding → Path

授权与范围：当前委派指令限定上述四源码及本报告，原固件只读，禁 VM/设备写入/下载/提交；没有新增独立 case 目录。

- **E-identity**：`libobj-sha256.txt`、`libobj-elf.txt`、`libobj-symbols.txt`，复现 `sha256sum` / `readelf -hSW` / `nm -DC`（具体输入及完整 hash 见上文）。
- **E-abi**：`libobj-framebuffer.txt`、`libobj-bitmap-api.txt`、`libobj-relocations.txt`，复现范围及命令保存在 `inspect.sh`，证据 hash 见 `storage.json`。
- **E-host**：`check3.stdout/stderr/rc` 及 `check.sh`，完整 hash 见 `storage.json`。
- **F-abi**（n/a_re，high，fixed）：E-identity/E-abi 证明原代码混用 M4 manager/vptr/API；修改两消费者读取点、header 和适配器。
- **F-lease**（n/a_re，high，fixed）：E-abi/E-host 证明 native ReadLock 成功即持有 reader，空 bits 必须拒帧并解锁；对应 `headless-osd.c:hosd_capture_frame`。
- **P-capture**（callflow）：原 getOn → FB90 → 帧/实例身份 → AddRef → ReadLock → 实际 gpe mutex → physical/row/size 一致性 → 原像素复制 → 反序释放 → snapshot/fsync/完整读回 → ACK。

时间线：先保存四文件原值和 ELF 证据；首批 ABI 与报告落盘；补 host 负例及空 bits 收尾修复；保留两次自检预期错误的失败收据；第三次全部通过；主会话随后提供 `004435` 的动态核收。

## 动态核收及剩余边界

主会话提供的 `004435` 运行核收：已使用本次首批 ABI，出现 `A7CR_OSD_OWNER_STARTED mgr=2ebde0 bitmap_vptr=26d210`、raster 非 NULL、seq1 `OSD_HEADLESS_PERSISTED` 随后 ACK、无异常。本 worker 未独立重读该运行的原始日志，此项标为**主会话已核收**，与本 worker 的 host/静态证据分开记账。

- **已确认（本 worker）**：上述 ELF、manager/getOn、构造 vptr、布局、semaphore word、GRM API、实际构建导出和 host 负例。
- **未执行（本 worker）**：VM、真实主界面/菜单显示、设备写入、commit/push、下载；未修改 `ui-trace.c` / `run-ui-trace.py`，保留其它执行者的已有修改。
- **剩余验收**：真实主界面/菜单内容及生产者所有写入路径的完整互斥覆盖，不由 seq1 成功替代。CP nonce 必要性本轮没有证据，不作前置条件。

## 恢复与材料收尾

本任务不删除任何历史运行目录或原始失败日志。修改前四文件在 `runtime/tmp/osd-abi-worker/before/`，完整 SHA 已读回保存于 `before-sha256.txt`。主会话若需要回退，仅在核对未出现后续改动后逐文件恢复本任务的修改前副本；不整体回退其它文件。

本任务材料与完整文件摘要记入 `runtime/tmp/osd-abi-worker/storage.json`，下一消费者为主会话集成审查/复现，回收条件为对应证据已归档且不再需要失败复现。成功 host 测试的合成 snapshot 已自行 unlink，未对其已释放块做单独计量，不把逻辑长度当实占回收量；没有其它主动回收。首次自检失败由 systemd-coredump 额外保留 `/var/lib/systemd/coredump/core.osd-host-selfte.1000.9ffa5a3544514d78a3f521758c0e9b72.2590640.1796748505000000.zst`（23,081 B、实占 28,672 B），归系统管理，保留给主会话按需复核；没有触碰其它 core。后续检查 recipe 设置 `ulimit -c 0`。
