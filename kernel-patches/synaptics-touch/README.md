# Synaptics S3910（TCM2）触摸驱动：进度

> 2026-12-12 更新：协议已从 Synaptics 官方 Linux 驱动源码确认，驱动已写完并接入 HakiOS，
> 主机测试通过。**尚未上机。**

## 一、协议（已确认，不再靠猜）

来源：Synaptics 官方 TCM2 驱动，取自 AOSPA 的小米 sm6225 内核镜像
`drivers/input/touchscreen/synaptics_tcm/`（`synaptics_tcm_core.c`、`_spi.c`、`_touch.c`）。

### 帧格式

```
主机 → 芯片   {命令, 长度低, 长度高, 载荷...}            第一字节就是命令，没有 marker
芯片 → 主机   {0xA5, 代码, 长度低, 长度高, 载荷..., 0x5A}
```

关键点（之前 README 里缺的那段，`tcm_build_message()` / `syna_tcm_write_message()`）：

- 写：`buf[0] = command`，`buf[1..2] = 载荷长度，小端`，`buf[3..] = 载荷`。**没有前导 marker**。
- 读：先读 4 字节头，校验 `0xA5`，按 `le16(头[2..3])` 读载荷，最后读 1 字节 `0x5A`；
  任何一项不符都不能当消息用（官方会重试一次）。
- 代码：`0x11` 触摸报告，`0x10` 识别报告，`0x00..0x0F` 是对命令的应答（`0x01` = OK）。
- **SPI 模式 3**（CPOL=1，CPHA=1）。官方 `syna_tcm_spi_read/write` 每次传输都设 `SPI_MODE_3`，
  设备树里没有 `spi-cpol/cpha`。HakiOS 的 `geni_spi.h` 默认配成模式 0，驱动里初始化后单独改。

### 命令

| 命令 | 值 | 用途 |
|---|---|---|
| `CMD_IDENTIFY` | 0x02 | 版本、模式、型号字符串（`mode == 0x01` 才是应用固件） |
| `CMD_ENABLE_REPORT` | 0x05 | 载荷 `{0x11, 1}` |
| `CMD_GET_APPLICATION_INFO` | 0x20 | 应用信息 74 字节：`max_x`@32、`max_y`@34、`max_objects`@36 |
| `CMD_GET_TOUCH_REPORT_CONFIG` | 0x25 | 报告布局字节码 |

注意：官方这份源码里**没有**发 `CMD_ENABLE_REPORT` 的路径（识别后芯片就自己上报）。驱动仍然发一次，
不认就记日志继续——两种固件行为都能走。

### 报告布局

`0x25` 返回的是布局字节码，不是固定结构。`synaptics_tcm_touch.c` 的 `touch_parse_report()` 逐条解释：
`TOUCH_FOREACH_ACTIVE_OBJECT` / `TOUCH_FOREACH_OBJECT` 循环，`TOUCH_OBJECT_N_INDEX` 取对象号，
`CLASSIFICATION` / `X_POSITION` / `Y_POSITION` 各带一个位宽字节，`TOUCH_NUM_OF_ACTIVE_OBJECTS` 控制
循环次数，`TOUCH_PAD_TO_NEXT_BYTE` 对齐。驱动里的 `report_parse()` 是同一套语义的移植。

芯片不回答布局时，回退到 `board/synaptics_report.h` 记录的参考布局（10 个对象 × 5 字节：
index 4 位 + class 4 位 + x 16 位 + y 16 位），用同样的字节码写出来交给解析器。

## 二、已经写进 HakiOS 的

| 文件 | 改动 |
|---|---|
| `drivers/board/synaptics.c` | 新驱动，约 1150 行：GENI SPI、RPMh 供电、GPIO、TCM2 协议、布局解析、上报、轮询线程、收尾下电 |
| `drivers/board/Kconfig` | `CONFIG_TOUCH_SYNAPTICS`（默认 y，select GENI/TLMM/RPMH） |
| `drivers/board/board.h` | `HAKIOS_HAS_TOUCH_SYNAPTICS = 1u << 23` |
| `drivers/board/drivers.c` | 按特性分派到 `hakios_synaptics_init()` |
| `include/board/input.h`（及 userland 副本） | `hakios_synaptics_init()` / `_quiesce()` |
| `arch/arm64/kernel/loader_return.c` | 运行结束调 `hakios_synaptics_quiesce()` |
| `tools/boards.py` | `touch-synaptics` 特性、所需字段、启动参数 |
| `arch/arm64/boot/dts/pgp110/board.dts` | `features = "touch-synaptics"` 和完整的 `touch { }` |
| `workbench/touch_synaptics_test.c` | 主机测试，6 个场景 |

测试（主机，gcc，UBSan）：

```
framing   命令成帧：{cmd, len, payload}
frames    0xA5 标记、0x5A 填充、空总线、错标记
configure 芯片几何与报告布局从芯片读；应用未启动则拒绝
touches   两指按下、移动、抬起；缩放；布局循环
indexed   无 foreach 的布局靠对象号定手指；镜像
put_away  运行结束的收尾存在
```

同时跑了周边的既有测试（board_test、drivers_kconfig_test、touch_goodix_poll_test、
touch_reports_test、touch_goodix_wiring_test），全部场景通过。

## 三、上机前还要核对的

| 项 | 现状 | 怎么核 |
|---|---|---|
| `io-supply`（1.8 V） | 写成 `"ldo4"`（设备树 `vcc_1v8-supply = pm8450_l4`） | 真机 cmd-db 的资源名，驱动找不到会打印 `no regulator "ldo4"` |
| `analog-supply`（2.8 V） | 写成 `"ldoc3"`（设备树 `vdd_2v8-supply = pm8350c_l3`） | 同上 |
| `clocks` / `vote-register` / `votes` | `<0x27004 0x27008 0x274dc>` / `<0x62008>` / `<9 8 6 7 14>`，取自 Linux `gcc-sm8450.c`（`tools/qupclocks.py gcc-sm8450.c 0 4`） | 厂商 `gcc-sm8450.c` 的同一组 `halt_reg` / `enable_reg` / `enable_mask`，对不上就改这三行 |
| `analog-enable = <97>` | 设备树 `enable1v8_gpio`，实际控制 1.8 V 轨 | 上机看芯片有没有响应 |
| 坐标 | `<1080 2412>`（`touchpanel,display-coords`） | 显示通了才对得上 |

## 四、上机顺序（建议）

1. `touchscreen=-1`：只看引脚状态，确认 reset/中断脚没有被别的东西占着。
2. `touchscreen=1 touch_spi_hz=1000000`：看日志里是否出现
   `synaptics: identify: version ..., part "S3910"`。**看到型号字符串就说明引擎、时钟、供电、
   模式 3 全对**，这是这一阶段唯一要的结论。
3. 有识别再看 `application ... : 1080 x 2412, 10 objects` 和 `report layout: N bytes:` 那行。
4. 报告布局读到了再谈触摸上报；没有画面之前，坐标只能从日志里看。

## 五、依赖

显示仍然排在最前面：没有画面无法验证坐标与手势。但触摸的协议层现在不依赖显示，
`touchscreen=-1/1` 的日志可以独立判断。

## 六、接线清单（已完成，留作参考）

| 需要的东西 | 在哪 | 状态 |
|---|---|---|
| SPI 引擎初始化 | `drivers/board/geni_spi.h` 的 `geni_spi_init(hz)` | 已接，模式 3 单独设 |
| 一次传输 | 同文件 `geni_transfer(tx, rx, len)` | 已接，经 `spi_transfer` 指针便于主机测试 |
| 时钟开启 | 照 `goodix.c` 的 `clocks_on()` | 已搬 |
| 上电与复位 | 照 `goodix.c` 的 `power_on()`，去掉 Goodix 专属逻辑 | 已搬，两路稳压器 + GPIO97 |
| 下电 | 同上 | 已搬 |
| 轮询线程 | 照 `goodix.c` 的 `touch_thread` | 已搬，中断边沿锁存 |
| 输入上报 | `include/board/input.h` 的 `hakios_touch_post()` | 已接，坐标缩放到 65535 |
| Kconfig / 分派 | — | 已加 |
| 板级 | `touch { }` | 已填（两处待核对） |

## 附：源码出处

- 协议源码：`https://raw.githubusercontent.com/AOSPA/android_kernel_xiaomi_sm6225/02ea1cf218580936eca4d1d68db2a843ae8e1678/drivers/input/touchscreen/synaptics_tcm/`
  （`synaptics_tcm_core.c`、`synaptics_tcm_core.h`、`synaptics_tcm_spi.c`、`synaptics_tcm_touch.c`）
- 时钟：Linux 主线 `drivers/clk/qcom/gcc-sm8450.c`
- 本机设备树：`/sys/firmware/fdt` 导出的 `live.dts`（`spi@990000`、`synaptics_tcm@0`）
