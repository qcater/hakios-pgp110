/*
 * Synaptics S3910 / TCM2 touch controller for HakiOS (bare metal, no Linux SPI/input).
 *
 * 结构照着 drivers/board/goodix.c：同样的 GENI SPI 引擎、同样的 GPIO 与轮询线程。
 * 协议取自 Synaptics 官方 Linux 驱动（synaptics_tcm_core.c / _touch.c）：
 *
 *   主机→芯片: {cmd, len_lo, len_hi, payload...}
 *   芯片→主机: {0xA5, code, len_lo, len_hi, payload..., 0x5A}
 *
 * 状态：未在真机验证。需要 HakiOS 的 geni_spi.h / gpio.h / 输入上报接口 &
 *       Kconfig 与 drivers.c 的分派一起接上才能编译。
 */

#include <stdbool.h>
#include <stdint.h>
#include "board/board.h"
#include "board/input.h"

/* ---- 与官方驱动一致的常量 -------------------------------------------------- */

#define TCM_MARKER        0xA5u
#define TCM_PADDING       0x5Au
#define TCM_RPT_TOUCH     0x11u

#define CMD_IDENTIFY      0x02u
#define CMD_ENABLE_REPORT 0x05u
#define CMD_GET_APP_INFO  0x20u
#define CMD_GET_RPT_CONFIG 0x25u

/* 报告字节码操作码（官方 enum touch_report_code） */
enum {
	TOUCH_END = 0, TOUCH_FOREACH_ACTIVE_OBJECT, TOUCH_FOREACH_OBJECT,
	TOUCH_FOREACH_END, TOUCH_PAD_TO_NEXT_BYTE, TOUCH_TIMESTAMP,
	TOUCH_OBJECT_N_INDEX, TOUCH_OBJECT_N_CLASSIFICATION,
	TOUCH_OBJECT_N_X_POSITION, TOUCH_OBJECT_N_Y_POSITION,
	TOUCH_OBJECT_N_Z, TOUCH_OBJECT_N_X_WIDTH, TOUCH_OBJECT_N_Y_WIDTH,
	TOUCH_OBJECT_N_TX_POSITION_TIXELS, TOUCH_OBJECT_N_RX_POSITION_TIXELS,
	TOUCH_0D_BUTTONS_STATE, TOUCH_GESTURE_DOUBLE_TAP, TOUCH_FRAME_RATE,
	TOUCH_POWER_IM, TOUCH_CID_IM, TOUCH_RAIL_IM, TOUCH_CID_VARIANCE_IM,
	TOUCH_NSM_FREQUENCY, TOUCH_NSM_STATE, TOUCH_NUM_OF_ACTIVE_OBJECTS,
	TOUCH_NUM_OF_CPU_CYCLES_USED_SINCE_LAST_FRAME,
};

#define TCM_MAX_PAYLOAD 256
#define TCM_MAX_OBJECTS 10

static uint8_t tx[TCM_MAX_PAYLOAD + 4];
static uint8_t rx[TCM_MAX_PAYLOAD + 4];
static uint8_t cfg[512];
static uint32_t cfg_len;
static uint32_t max_x, max_y;

/* 由 geni_spi.h 提供：engine 起停与收发 */
extern bool geni_spi_init(uint32_t base, uint32_t hz);
extern bool geni_spi_xfer(const uint8_t *tx, uint8_t *rx, uint32_t n);

static bool
tcm_cmd(uint8_t cmd, const uint8_t *payload, uint32_t len)
{
	if (len > TCM_MAX_PAYLOAD) {
		return false;
	}
	tx[0] = cmd;
	tx[1] = (uint8_t)len;
	tx[2] = (uint8_t)(len >> 8);
	for (uint32_t i = 0; i < len; i++) {
		tx[3 + i] = payload[i];
	}
	return geni_spi_xfer(tx, 0, 3 + len);
}

/* 读一条消息；返回报告码，载荷放在 rx+4，长度写进 *plen */
static int
tcm_read(uint32_t *plen)
{
	if (!geni_spi_xfer(0, rx, 4)) {
		return -1;
	}
	if (rx[0] != TCM_MARKER) {
		return -1;
	}
	uint32_t n = (uint32_t)rx[2] | ((uint32_t)rx[3] << 8);

	if (n > TCM_MAX_PAYLOAD) {
		return -1;
	}
	if (!geni_spi_xfer(0, rx + 4, n + 1)) {   /* 载荷 + 0x5A 填充 */
		return -1;
	}
	if (rx[4 + n] != TCM_PADDING) {
		return -1;
	}
	*plen = n;
	return rx[1];
}

/* ---- 报告字节码解释器（照着官方 touch_parse_report 的语义） ---------------- */

struct touch_object {
	uint32_t status, x, y, z, w, h;
};

static struct touch_object objects[TCM_MAX_OBJECTS];
static uint32_t object_count;

static uint32_t
bits_get(const uint8_t *data, uint32_t bitoff, uint32_t nbits)
{
	uint32_t v = 0;

	for (uint32_t i = 0; i < nbits; i++) {
		uint32_t bit = bitoff + i;
		v |= (uint32_t)((data[bit >> 3] >> (bit & 7)) & 1u) << i;
	}
	return v;
}

static void
parse_report(const uint8_t *data, uint32_t len)
{
	uint32_t i = 0, off = 0, obj = 0;

	object_count = 0;
	while (i < cfg_len) {
		uint8_t code = cfg[i++];
		uint32_t v;

		if (code == TOUCH_END) {
			return;
		}
		if (code == TOUCH_PAD_TO_NEXT_BYTE) {
			off = (off + 7u) & ~7u;
			continue;
		}
		if (code == TOUCH_FOREACH_ACTIVE_OBJECT || code == TOUCH_FOREACH_OBJECT) {
			obj = 0;
			continue;
		}
		if (code == TOUCH_FOREACH_END) {
			obj++;
			i = 0;               /* TODO: 按官方实现的 next 指针回跳 */
			continue;
		}
#define FIELD(OP, DST) \
		if (code == (OP)) { \
			v = bits_get(data, off, cfg[i]); off += cfg[i++]; (DST) = v; continue; \
		}
		FIELD(TOUCH_OBJECT_N_INDEX, v)
		FIELD(TOUCH_OBJECT_N_CLASSIFICATION, objects[obj].status)
		FIELD(TOUCH_OBJECT_N_X_POSITION, objects[obj].x)
		FIELD(TOUCH_OBJECT_N_Y_POSITION, objects[obj].y)
		FIELD(TOUCH_OBJECT_N_Z, objects[obj].z)
		FIELD(TOUCH_OBJECT_N_X_WIDTH, objects[obj].w)
		FIELD(TOUCH_OBJECT_N_Y_WIDTH, objects[obj].h)
#undef FIELD
		i++;   /* 其余操作码：一个长度字节 */
		if (obj + 1 > object_count) {
			object_count = obj + 1;
		}
	}
	(void)len;
}

/* ---- 初始化与轮询 ---------------------------------------------------------- */

bool
synaptics_touch_start(uint32_t serial_engine, uint32_t irq_gpio, uint32_t reset_gpio,
    uint32_t coord_x, uint32_t coord_y)
{
	uint32_t len;
	int code;

	max_x = coord_x;
	max_y = coord_y;

	/* TODO: 打开 GENI 引擎与时钟（goodix.c: clocks_on()/engine_start()） */
	if (!geni_spi_init(serial_engine, 4000000)) {
		return false;
	}
	/* TODO: reset 拉低→拉高→等待，irq 配置为输入 */

	if (!tcm_cmd(CMD_IDENTIFY, 0, 0)) {
		return false;
	}
	code = tcm_read(&len);
	if (code < 0 || len < 2) {
		return false;
	}

	if (!tcm_cmd(CMD_GET_RPT_CONFIG, 0, 0)) {
		return false;
	}
	code = tcm_read(&len);
	if (code < 0 || len == 0 || len > sizeof(cfg)) {
		return false;
	}
	for (uint32_t i = 0; i < len; i++) {
		cfg[i] = rx[4 + i];
	}
	cfg_len = len;

	uint8_t enable = 1;
	if (!tcm_cmd(CMD_ENABLE_REPORT, &enable, 1)) {
		return false;
	}
	return true;
}

void
synaptics_touch_poll(void)
{
	uint32_t len;

	if (tcm_read(&len) != (int)TCM_RPT_TOUCH) {
		return;
	}
	parse_report(rx + 4, len);
	for (uint32_t i = 0; i < object_count && i < TCM_MAX_OBJECTS; i++) {
		struct touch_object *o = &objects[i];

		if (!o->status) {
			continue;
		}
		/* TODO: hakios_input_report(i, o->x, o->y, o->status) —— 具体接口见 input.h */
	}
}
