# Synaptics S3910（TCM2）触摸驱动：进度与缺口

## 已经确定的

来自 Synaptics 官方 Linux 驱动（`synaptics_tcm_core.h`，OnePlus 7T 内核树）：

```
MESSAGE_HEADER_SIZE 4
MESSAGE_MARKER      0xA5
MESSAGE_PADDING     0x5A
REPORT_TOUCH        0x11
CMD_IDENTIFY        0x02
CMD_RESET           0x04
CMD_ENABLE_REPORT   0x05
CMD_DISABLE_REPORT  0x06
CMD_GET_APPLICATION_INFO 0x20
```

来自本机设备树：

| 项 | 值 |
|---|---|
| SPI 引擎 | `0x990000` |
| IRQ / RESET | GPIO 21 / 20 |
| 坐标 | 1080 × 2412 |
| 固件 | `FW_S3910_BOE.img`（已随根镜像进入设备） |

## TCM2 帧格式（已从官方 Linux 驱动确认）

主机 → 芯片（命令）：

```
buf[0]     = 命令码（CMD_*）
buf[1..2]  = 载荷长度，小端
buf[3..]   = 载荷
```

芯片 → 主机（消息）：

```
buf[0]     = 0xA5   (MESSAGE_MARKER)
buf[1]     = 报告/状态码（REPORT_TOUCH = 0x11）
buf[2..3]  = 载荷长度，小端
buf[4..]   = 载荷
buf[末]    = 0x5A   (MESSAGE_PADDING)
```

初始化顺序：

1. `CMD_IDENTIFY (0x02)` 确认芯片
2. `CMD_GET_APPLICATION_INFO (0x20)` 版本
3. `CMD_GET_TOUCH_REPORT_CONFIG (0x25)` 取报告布局
4. `CMD_ENABLE_REPORT (0x05)` 打开 0x11 报告

**触摸报告是配置驱动的**：0x25 返回的是一段字节码（`TOUCH_OBJECT_N_X_POSITION` 等），
解析器要按它逐位取字段。官方 `synaptics_tcm_touch.c` 的 `touch_parse_report()`
是这个解析器的参考实现（约 300 行）。

## 还缺的关键细节

**TCM2 的 SPI 消息帧格式**。头 4 字节的具体排布（marker、长度、命令码各占哪几位）
在 `synaptics_tcm_core.c` 的 `syna_tcm_write_message()` / `tcm_build_message()` 里，
这份源码在几次网络抓取中都没能完整下载（raw.githubusercontent 超时）。

没有这段，写出来的读报告函数无法保证正确——不能靠猜。

## 补上之后的工作

1. `syna_tcm_write_message()` 对应的裸机实现（4 字节头 + 载荷 + 0x5A 填充）
2. 读消息：长度取自响应头，取出 `REPORT_TOUCH (0x11)` 载荷
3. 触摸报告解析：按 `SET_TOUCH_REPORT_CONFIG` 的默认布局，或先用
   `CMD_GET_TOUCH_REPORT_CONFIG (0x25)` 读回配置
4. 与 HakiOS 的输入框架对接：参考 `drivers/board/goodix.c` 的
   `touch_report`/`hakios_input_report` 调用方式
5. Kconfig：`CONFIG_TOUCH_SYNAPTICS`，在 `drivers/board/drivers.c` 里按 feature
   `touch-synaptics` 分派

## 依赖

显示必须先工作：没有画面无法验证坐标与手势。

## 接线清单（照 goodix.c 搬）

| 需要的东西 | 在哪 | 怎么用 |
|---|---|---|
| SPI 引擎初始化 | `drivers/board/geni_spi.h` 的 `geni_spi_init(hz)` | `#define GENI_SPI_NAME "synaptics"` 后 include，`synaptics.c` 的 `geni_spi_init` 调用它 |
| 一次传输 | 同文件 `geni_transfer(tx, rx, len)` | `tcm_cmd()` / `tcm_read()` 里的 `geni_spi_xfer` 换成它 |
| 时钟开启 | `goodix.c` 的 `clocks_on()`（约 241 行） | 整段复制，把 `printf("goodix: ...")` 改成 `synaptics:` |
| 上电与复位 | `goodix.c` 的 `power_on()`（约 1266 行） | 保留 GPIO 拉低/拉高与延时，删掉 Goodix 专属的 `avdd`/`vendor-pin` 逻辑 |
| 下电 | `power_down()`（约 1283 行） | 同上，按厂商顺序回退 |
| 轮询线程 | `goodix.c` 的 `touch_thread`（约 1460 行附近） | 换成 `synaptics_touch_poll()` |
| 输入上报 | `drivers/board/input.h` | 确认 `hakios_input_report()` 的签名后再填 `synaptics_touch_poll()` 末尾的 TODO |
| Kconfig | `drivers/board/Kconfig` | 加 `CONFIG_TOUCH_SYNAPTICS` |
| 分派 | `drivers/board/drivers.c` 约 55 行 | 仿 `HAKIOS_HAS_TOUCH_GOODIX` 加 `HAKIOS_HAS_TOUCH_SYNAPTICS` |
| 板级 | `board.dts` 的 `touch {}` | 用本目录的 `board-touch.dtsi`，`clocks/votes` 待 `qupclocks.py` 配厂商 gcc 源生成 |

搬完先只验证：**引擎能初始化、能读到 `0xA5` 标记的 identify 响应**。
这一步过了再谈报告解析和输入上报，否则调试会混在一起。
