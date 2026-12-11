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
