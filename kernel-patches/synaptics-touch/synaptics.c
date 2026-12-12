/*
 * A Synaptics touch screen on SPI (the S3910 on this phone), as a source of touches for /dev/hakios-touch
 * (sys/board/input.h). Which serial engine, clocks, pins and supplies is the board's touch { }.
 * Only with boot-arg touchscreen=1; touchscreen=-1 only looks: the clocks', pins' and straps' state as the
 * firmware left them, in the log, and nothing powered, configured or sent.
 *
 * The protocol is Synaptics' "TCM2", as their Linux driver speaks it (synaptics_tcm_core.c, _spi.c, _touch.c):
 *
 *   host -> chip   {cmd, length low, length high, payload...}          (no marker: the first byte is the command)
 *   chip -> host   {0xa5, code, length low, length high, payload..., 0x5a}
 *
 * A code of 0x11 is a touch report, 0x10 an identification; 0x00 to 0x0f is the answer to a command (0x01 is OK).
 * The bus is SPI mode 3 (clock idle high, data taken on the second edge): the vendor driver sets SPI_MODE_3 for
 * every transfer, and the device tree says nothing, so it is set here after the engine is configured.
 *
 * The layout of a touch report is not fixed: the chip is asked for it (CMD_GET_TOUCH_REPORT_CONFIG, 0x25) and the
 * answer is a sequence of byte codes -- a foreach over the objects in the report, each object's index, class,
 * x and y at a width in bits -- that touch_parse_report() of the vendor driver interprets. report_parse() below
 * walks that same sequence, bit by bit, so a device that reports a different layout still works.
 *
 * Between the bus and the protocol there is no Linux here: the serial engine ("GENI") is set up and polled by
 * hand (board/geni_spi.h), the chip's supplies are voted for through RPMh, and a thread of the driver's own looks
 * at the interrupt line and reads what the chip has. No interrupt is used.
 *
 * Boot arguments: touchscreen=1 (0: nothing; -1: read only what the firmware left), touch_spi_hz=N (the bus's
 * rate, 4 MHz unless asked otherwise), touch_poll_us=N (how often the line is looked at, 8000),
 * touch_flip=1|2 (mirror x or y -- for a panel mounted the other way), touch_lat=1 (a line per report read, for
 * tools/latency.py).
 *
 * Register layouts: Linux drivers/spi/spi-geni-qcom.c, drivers/soc/qcom/{qcom-geni-se,rpmh-rsc,cmd-db}.c,
 * drivers/clk/qcom/gcc-sm8450.c, drivers/pinctrl/qcom/pinctrl-sm8450.c, and Synaptics' synaptics_tcm_*.c.
 */
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/board/input.h>
#include <sys/systm.h>

extern void hakios_tl(const char *format, ...) __printflike(1, 2);

static vm_offset_t tlmm, gcc, se, rsc, cmd_db;

#include "kernel.h"
#include "board.h"
#include "mmio.h"
#include "time.h"

/*
 * What the driver says goes to the loader's log as it is said, and to the kernel's: a touch screen that does not
 * answer is looked for while the phone runs.
 */
#include "log.h"
#define printf hakios_say

static bool leaving;
static bool busy;               /* the poll thread is reading the chip: the run's end waits for it, a little */
static bool looking_only;       /* touchscreen=-1: read what the firmware left, power nothing */

static void
synaptics_wait_us(uint32_t us)
{
	if (__atomic_load_n(&leaving, __ATOMIC_SEQ_CST)) {
		spin_us(us);
	} else {
		sleep_us(us);
	}
}

/* ---- pins (TLMM) ------------------------------------------------------------------------------- */

#define TLMM_PHYS               (hakios_board()->pins.tlmm)     /* the SoC file's pins { } */
#define HAKIOS_TLMM             tlmm
#include "tlmm.h"

/* the pin's interrupt detector (Linux pinctrl-msm.c): an edge is latched whether or not the interrupt goes anywhere */
#define GPIO_INTR_CFG(n)        (tlmm + 0x1000UL * (n) + 8)
#define GPIO_INTR_STATUS(n)     (tlmm + 0x1000UL * (n) + 0xc)
#define INTR_ENABLE             (1u << 0)
#define INTR_POLARITY           (1u << 1)
#define INTR_DETECTION(v)       ((uint32_t)(v) << 2)    /* 2 with POLARITY: the falling edge */
#define INTR_DETECTION_MASK     (3u << 2)
#define INTR_RAW_STATUS_EN      (1u << 4)

/* Which pins, which serial engine and which of its clocks: the board file's touch { } (board/board.h). */
#define WIRED                   (&hakios_board()->touch)
#define PIN_MISO                ((unsigned)WIRED->data_in)
#define PIN_MOSI                ((unsigned)WIRED->data_out)
#define PIN_CLK                 ((unsigned)WIRED->clock)
#define PIN_CS                  ((unsigned)WIRED->chip_select)
#define PIN_INT                 ((unsigned)WIRED->interrupt)    /* low = the chip has a report */
#define PIN_RESET               ((unsigned)WIRED->reset)        /* low = in reset */
#define PIN_ANALOG_ENABLE       ((int)WIRED->analog_enable)     /* >= 0: the pin that switches its supply on */
#define PIN_FUNCTION_SPI        1       /* the serial engine's function on its pins */

/* ---- the supplies (RPMh) ------------------------------------------------------------------------ */

#define CMD_DB_PHYS             (hakios_board()->rpmh.cmd_db)           /* the SoC file's rpmh { } */
#define CMD_DB_SIZE             (hakios_board()->rpmh.cmd_db_size)
#define RSC_PHYS                (hakios_board()->rpmh.rsc)
#define RSC_SIZE                0x10000UL
#define TCS(reg)                (rsc + hakios_board()->rpmh.tcs_offset + (reg))
#define sleep_us synaptics_wait_us
#include "rpmh.h"
#undef sleep_us

#define VRM_VOLTAGE             0               /* a regulator's registers, from its address: millivolts */
#define VRM_ENABLE              4
#define VRM_MODE                8
#define VRM_MODE_LDO_HPM        7

#include "cmd_db.h"

static uint32_t
rpmh_address(const char *name)
{
	const struct cmd_db_header *db = (const struct cmd_db_header *)cmd_db;

	if (db == NULL) {
		printf("synaptics: the command database is not mapped\n");
		return 0;
	}
	if (!hakios_cmd_db_valid(db)) {
		printf("synaptics: no command database (magic %02x %02x %02x %02x)\n", db->magic[0], db->magic[1], db->magic[2],
		    db->magic[3]);
		return 0;
	}
	return hakios_cmd_db_address(db, CMD_DB_SIZE, name);
}

/* Up to three register writes to RPMh, waited for (board/rpmh.h); NULL, or what went wrong, said. */
static const char *
rpmh_write(const uint32_t *address, const uint32_t *data, unsigned count)
{
	const char *problem;
	bool locked = !__atomic_load_n(&leaving, __ATOMIC_SEQ_CST);

	if (locked) {
		hakios_rpmh_lock();
	}
	problem = hakios_rpmh_send_rsc(rsc, hakios_board()->rpmh.tcs_offset, address, data, count);
	if (locked) {
		hakios_rpmh_unlock();
	}
	if (problem != NULL) {
		printf("synaptics: RPMh: %s\n", problem);
	}
	return problem;
}

static uint32_t io_supply, analog_supply;       /* the regulators' RPMh addresses, once asked for */
static bool io_voted, analog_voted;             /* ... and their requests sent */

/*
 * A supply on: 1.8 V for the chip's I/O and core, 2.8 V for its analog part, from the regulators the board names
 * (touch { } io-supply and analog-supply, by their RPMh names). The 1.8 V one must come up; the 2.8 V one may be
 * left on by the loader, and a board that does not name it keeps it as it found it.
 */
static bool
supply_on(const char *name, uint32_t millivolts, uint32_t *address_out, bool *voted_out)
{
	uint32_t base = rpmh_address(name);
	uint32_t address[3] = { base + VRM_VOLTAGE, base + VRM_ENABLE, base + VRM_MODE };
	uint32_t data[3] = { millivolts, 1, VRM_MODE_LDO_HPM };
	const char *problem;

	/* addresses of regulators ("VRM") have 4 in bits 19:16; anything else is not what we are looking for */
	if (base == 0 || (base >> 16 & 0xf) != 4) {
		printf("synaptics: RPMh: no regulator \"%s\" (address %#x)\n", name, base);
		return false;
	}
	*address_out = base;
	problem = rpmh_write(address, data, 3);
	/* (a request without an answer was triggered all the same and may be in force: withdrawn like one that was answered) */
	*voted_out = problem == NULL || strcmp(problem, RPMH_SAYS_NO_ANSWER) == 0;
	if (problem != NULL) {
		return false;
	}
	printf("synaptics: supply \"%s\" on (%u mV)\n", name, millivolts);
	return true;
}

static void
supply_off(uint32_t *address, bool *voted)
{
	uint32_t reg, off = 0;

	if (!*voted) {
		return;
	}
	reg = *address + VRM_ENABLE;
	if (rpmh_write(&reg, &off, 1) == NULL) {
		*voted = false;
	}
}

/* ---- clocks (GCC) -------------------------------------------------------------------------------- */

#define GCC_PHYS                (hakios_board()->clocks.gcc)
#define GCC_SIZE                0x100000UL
#define GCC_VOTE                (gcc + WIRED->vote_register)
#define VOTE_QUP_CORE_2X        (1u << WIRED->vote[0])
#define VOTE_QUP_CORE           (1u << WIRED->vote[1])
#define VOTE_QUP_M_AHB          (1u << WIRED->vote[2])
#define VOTE_QUP_S_AHB          (1u << WIRED->vote[3])
#define VOTE_SE                 (1u << WIRED->vote[4])
#define GCC_QUP_M_AHB_CBCR      (gcc + WIRED->m_ahb_clock)
#define GCC_QUP_S_AHB_CBCR      (gcc + WIRED->s_ahb_clock)
#define GCC_SE_CBCR             (gcc + WIRED->se_clock)
#define GCC_SE_CMD              (gcc + WIRED->se_clock + 0x04)
#define GCC_SE_CFG              (gcc + WIRED->se_clock + 0x08)
#define GCC_SE_DFSR             (gcc + WIRED->se_clock + 0x18)
#define GCC_SE_PERF_CFG(l)      (gcc + WIRED->se_clock + 0x20 + 4 * (l))
#define GCC_SE_PERF_M(l)        (gcc + WIRED->se_clock + 0x60 + 4 * (l))
#define GCC_SE_PERF_N(l)        (gcc + WIRED->se_clock + 0xa0 + 4 * (l))
#define CLOCK_OFF               (1u << 31)
#define XO_HZ                   19200000

static uint32_t se_source_hz, se_clock_select;
static uint32_t votes_added;    /* the votes clocks_on() found not taken: given back when the chip is powered down */

#define GENI_SPI_NAME           "synaptics"
#include "geni_spi.h"

/* (which transfer the protocol uses: the engine's, or a model's in the host's test) */
static bool (*spi_transfer)(const uint8_t *tx, uint8_t *rx, uint32_t length) = geni_transfer;

static bool
ahb_clock_ready(uint32_t status)
{
	return !(status & CLOCK_OFF) || (status & (1u << 1));
}

static bool
clocks_on(void)
{
	const uint32_t group = VOTE_QUP_CORE_2X | VOTE_QUP_CORE | VOTE_QUP_M_AHB | VOTE_QUP_S_AHB;

	votes_added |= group & ~rd(GCC_VOTE);
	wr(GCC_VOTE, rd(GCC_VOTE) | group);
	if (rd(GCC_SE_DFSR) & 1) {
		for (uint32_t level = 0; level < 8; level++) {
			uint32_t hz = rcg_rate(rd(GCC_SE_PERF_CFG(level)), rd(GCC_SE_PERF_M(level)),
			    rd(GCC_SE_PERF_N(level)));

			if (hz >= 4000000 && (se_source_hz == 0 || hz < se_source_hz)) {
				se_source_hz = hz;
				se_clock_select = level;
			}
		}
		if (se_source_hz == 0) {
			printf("synaptics: no usable preset clock rate\n");
			return false;
		}
	} else {
		wr(GCC_SE_CFG, (rd(GCC_SE_CFG) & ~0x371fu) | 1);
		wr(GCC_SE_CMD, rd(GCC_SE_CMD) | 1);
		for (int i = 0; i < 500 && (rd(GCC_SE_CMD) & 1); i++) {
			sleep_us(10);
		}
		if (rd(GCC_SE_CMD) & 1) {
			printf("synaptics: the serial engine's clock does not take its configuration (%#x)\n", rd(GCC_SE_CMD));
			return false;
		}
		se_source_hz = XO_HZ;
		se_clock_select = 0;
	}
	votes_added |= VOTE_SE & ~rd(GCC_VOTE);
	wr(GCC_VOTE, rd(GCC_VOTE) | VOTE_SE);
	for (int i = 0; i < 1000; i++) {
		if (ahb_clock_ready(rd(GCC_QUP_M_AHB_CBCR)) && ahb_clock_ready(rd(GCC_QUP_S_AHB_CBCR)) &&
		    !(rd(GCC_SE_CBCR) & CLOCK_OFF)) {
			return true;
		}
		sleep_us(10);
	}
	printf("synaptics: clocks stay off: %#x %#x %#x\n", rd(GCC_QUP_M_AHB_CBCR), rd(GCC_QUP_S_AHB_CBCR),
	    rd(GCC_SE_CBCR));
	return false;
}

/* ---- SPI through the serial engine (GENI) ---------------------------------------------------------- */

#define SE_PHYS                 ((vm_offset_t)WIRED->serial_engine)
#define SE_SIZE                 0x4000UL

/* the chip talks SPI mode 3 (its vendor driver sets SPI_MODE_3 on every transfer) */
static void
spi_mode_3(void)
{
	wr(SPI_CPOL, 1);
	wr(SPI_CPHA, 1);
}

/* ---- TCM2: messages ------------------------------------------------------------------------------ */

#define TCM_MARKER              0xa5u
#define TCM_PADDING             0x5au

#define TCM_RPT_IDENTIFY        0x10u
#define TCM_RPT_TOUCH           0x11u

#define TCM_STATUS_IDLE         0x00u
#define TCM_STATUS_OK           0x01u
#define TCM_STATUS_BUSY         0x02u
#define TCM_STATUS_CONTINUED    0x03u
#define TCM_STATUS_ERROR        0x0fu

#define CMD_IDENTIFY            0x02u
#define CMD_ENABLE_REPORT       0x05u
#define CMD_GET_APP_INFO        0x20u
#define CMD_GET_RPT_CONFIG      0x25u

#define TCM_MAX_PAYLOAD         320
#define TCM_MAX_OBJECTS         10
#define TCM_MAX_CONFIG          128

static uint8_t tx[TCM_MAX_PAYLOAD + 3];
static uint8_t rx[TCM_MAX_PAYLOAD + 5];         /* header, payload, padding */
static uint8_t report_cfg[TCM_MAX_CONFIG];
static uint32_t report_cfg_len;
static uint32_t max_objects = TCM_MAX_OBJECTS;
static uint32_t max_x, max_y;
static uint32_t flip;           /* boot-arg touch_flip: 1 = mirror left-right, 2 = mirror top-bottom */

static uint16_t
le16(const uint8_t *p)
{
	return (uint16_t)(p[0] | p[1] << 8);
}

/* A command out: the header is the command, then the payload's length, then the payload. */
static bool
tcm_write(uint8_t command, const uint8_t *payload, uint32_t length)
{
	if (length > TCM_MAX_PAYLOAD) {
		return false;
	}
	tx[0] = command;
	tx[1] = (uint8_t)length;
	tx[2] = (uint8_t)(length >> 8);
	for (uint32_t i = 0; i < length; i++) {
		tx[3 + i] = payload[i];
	}
	if (!spi_transfer(tx, NULL, 3 + length)) {
		return false;
	}
	/* (the chip has to have taken the write before it is read: its answer is not waiting yet) */
	synaptics_wait_us(200);
	return true;
}

/*
 * One message in, if the chip has one: its code and payload length. rc: 1 a message, 0 nothing there (the header
 * read all ones or all zeros: no report yet), -1 a message that did not come through whole.
 */
static int
tcm_read_message(uint32_t *code, uint32_t *length)
{
	uint32_t n;

	if (!spi_transfer(NULL, rx, 4)) {
		return -1;
	}
	if (rx[0] != TCM_MARKER) {
		return 0;
	}
	n = (uint32_t)rx[2] | (uint32_t)rx[3] << 8;
	if (n > TCM_MAX_PAYLOAD) {
		return -1;
	}
	if (!spi_transfer(NULL, rx + 4, n + 1)) {      /* the payload and the padding byte after it */
		return -1;
	}
	if (rx[4 + n] != TCM_PADDING) {
		return -1;
	}
	*code = rx[1];
	*length = n;
	return 1;
}

/*
 * A command's answer: the write, then messages in until one is a status (a touch report or an identification that
 * arrives meanwhile is skipped). rc: 0 the answer is in *code, *length and rx+4; -1 no answer.
 */
static int
tcm_command(uint8_t command, const uint8_t *payload, uint32_t length, uint32_t *code, uint32_t *plen)
{
	if (!tcm_write(command, payload, length)) {
		return -1;
	}
	for (int attempt = 0; attempt < 40; attempt++) {
		uint32_t c, n;
		int rc = tcm_read_message(&c, &n);

		if (rc < 0) {
			return -1;      /* (a frame that came through wrong: nothing this answer's) */
		}
		if (rc == 0) {
			synaptics_wait_us(2000);
			continue;
		}
		if (c >= TCM_RPT_IDENTIFY) {
			continue;       /* a report, not the answer */
		}
		if (c == TCM_STATUS_OK || c == TCM_STATUS_IDLE || c == TCM_STATUS_BUSY || c == TCM_STATUS_ERROR) {
			*code = c;
			*plen = n;
			return 0;
		}
		return -1;
	}
	return -1;
}

/* ---- TCM2: the report's layout ------------------------------------------------------------------- */

/* the byte codes of a report's layout (Synaptics' enum touch_report_code) */
enum {
	TOUCH_END = 0,
	TOUCH_FOREACH_ACTIVE_OBJECT,
	TOUCH_FOREACH_OBJECT,
	TOUCH_FOREACH_END,
	TOUCH_PAD_TO_NEXT_BYTE,
	TOUCH_TIMESTAMP,
	TOUCH_OBJECT_N_INDEX,
	TOUCH_OBJECT_N_CLASSIFICATION,
	TOUCH_OBJECT_N_X_POSITION,
	TOUCH_OBJECT_N_Y_POSITION,
	TOUCH_OBJECT_N_Z,
	TOUCH_OBJECT_N_X_WIDTH,
	TOUCH_OBJECT_N_Y_WIDTH,
	TOUCH_OBJECT_N_TX_POSITION_TIXELS,
	TOUCH_OBJECT_N_RX_POSITION_TIXELS,
	TOUCH_0D_BUTTONS_STATE,
	TOUCH_GESTURE_DOUBLE_TAP,
	TOUCH_FRAME_RATE,
	TOUCH_POWER_IM,
	TOUCH_CID_IM,
	TOUCH_RAIL_IM,
	TOUCH_CID_VARIANCE_IM,
	TOUCH_NSM_FREQUENCY,
	TOUCH_NSM_STATE,
	TOUCH_NUM_OF_ACTIVE_OBJECTS,
	TOUCH_NUM_OF_CPU_CYCLES_USED_SINCE_LAST_FRAME,
};

#define TOUCH_STATUS_FINGER      1
#define TOUCH_STATUS_GLOVED      2

struct object {
	uint32_t status, x, y, w, h;
};

static struct object objects[TCM_MAX_OBJECTS];
static uint32_t object_count;

/* a field of the report, little end first, `bits' wide, starting at bit `offset' (0 is the first bit of the first byte) */
static uint32_t
bits_get(const uint8_t *data, uint32_t length, uint32_t offset, uint32_t bits)
{
	uint32_t value = 0;

	if (bits > 32 || (offset + bits + 7) / 8 > length) {
		return 0;
	}
	for (uint32_t i = 0; i < bits; i++) {
		uint32_t bit = offset + i;

		value |= (uint32_t)((data[bit >> 3] >> (bit & 7)) & 1u) << i;
	}
	return value;
}

/*
 * The chip's report, read through the layout the chip gave (report_cfg): a foreach over the objects, and each
 * object's fields at their widths. The same walk as the vendor driver's touch_parse_report(), with the same
 * handling of the two loops (over the active objects, and over all of them) and of the object count.
 */
static void
report_parse(const uint8_t *data, uint32_t length)
{
	uint32_t idx = 0, offset = 0, obj = 0, next = 0, objects_seen = 0;
	uint32_t active_objects = 0;
	bool active_only = false, have_active_count = false;
	unsigned steps = 0;
	static uint32_t end_of_foreach;

	object_count = 0;
	for (uint32_t i = 0; i < TCM_MAX_OBJECTS; i++) {
		objects[i].status = 0;
		objects[i].x = objects[i].y = objects[i].w = objects[i].h = 0;
	}
	if (report_cfg_len == 0) {
		return;
	}
	while (idx < report_cfg_len) {
		uint8_t code = report_cfg[idx++];
		uint32_t bits, value;

		/* (a layout that reads no bits would loop for ever on its foreach's end, as the vendor driver's would) */
		if (++steps > 4096) {
			goto done;
		}
		if (code == TOUCH_END) {
			goto done;
		}
		switch (code) {
		case TOUCH_FOREACH_ACTIVE_OBJECT:
			obj = 0;
			next = idx;
			active_only = true;
			break;
		case TOUCH_FOREACH_OBJECT:
			obj = 0;
			next = idx;
			active_only = false;
			break;
		case TOUCH_FOREACH_END:
			end_of_foreach = idx;
			if (active_only) {
				if (have_active_count) {
					objects_seen++;
					if (objects_seen < active_objects) {
						idx = next;
					}
				} else if (offset < length * 8) {
					idx = next;
				}
			} else {
				obj++;
				if (obj < max_objects) {
					idx = next;
				}
			}
			break;
		case TOUCH_PAD_TO_NEXT_BYTE:
			offset = (offset + 7u) & ~7u;
			break;
		default:
			if (idx >= report_cfg_len) {
				goto done;
			}
			bits = report_cfg[idx++];
			value = bits_get(data, length, offset, bits);
			offset += bits;
			switch (code) {
			case TOUCH_OBJECT_N_INDEX:
				obj = value;
				break;
			case TOUCH_OBJECT_N_CLASSIFICATION:
				if (obj < TCM_MAX_OBJECTS) {
					objects[obj].status = value;
				}
				break;
			case TOUCH_OBJECT_N_X_POSITION:
				if (obj < TCM_MAX_OBJECTS) {
					objects[obj].x = value;
				}
				break;
			case TOUCH_OBJECT_N_Y_POSITION:
				if (obj < TCM_MAX_OBJECTS) {
					objects[obj].y = value;
				}
				break;
			case TOUCH_OBJECT_N_Z:
				if (obj < TCM_MAX_OBJECTS) {
					objects[obj].w = value;
				}
				break;
			case TOUCH_OBJECT_N_X_WIDTH:
				if (obj < TCM_MAX_OBJECTS) {
					objects[obj].w = value;
				}
				break;
			case TOUCH_OBJECT_N_Y_WIDTH:
				if (obj < TCM_MAX_OBJECTS) {
					objects[obj].h = value;
				}
				break;
			case TOUCH_NUM_OF_ACTIVE_OBJECTS:
				active_objects = value;
				have_active_count = true;
				if (value == 0) {
					idx = end_of_foreach;
				}
				break;
			default:
				break;  /* timestamps, widths, the images' counts: read and not used */
			}
			break;
		}
	}
done:
	object_count = max_objects;
}

/* ---- touches to the system ------------------------------------------------------------------------ */

static struct {
	uint32_t polls, reports, touches, bad, last_x, last_y;
} seen;

static struct {
	bool down, seen;
	uint32_t x, y;
} contact[TCM_MAX_OBJECTS];

#define READS_FAILED_MOST       32
#define SILENT_MOST_US          250000

static uint64_t
micros_now(void)
{
	uint64_t ns;

	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / 1000;
}

static uint64_t believed_at;

static void
contacts_release(void)
{
	for (uint32_t id = 0; id < TCM_MAX_OBJECTS; id++) {
		if (contact[id].down) {
			contact[id].down = false;
			hakios_touch_post(HAKIOS_TOUCH_UP, id, contact[id].x, contact[id].y);
		}
	}
}

/* One report's objects become touch-downs, moves and lifts, each finger by its number. */
static void
report_post(void)
{
	static unsigned shown;

	believed_at = micros_now();
	for (uint32_t i = 0; i < max_objects && i < TCM_MAX_OBJECTS; i++) {
		contact[i].seen = false;
	}
	for (uint32_t i = 0; i < max_objects && i < TCM_MAX_OBJECTS; i++) {
		struct object *o = &objects[i];
		uint32_t x, y;

		if (o->status != TOUCH_STATUS_FINGER && o->status != TOUCH_STATUS_GLOVED) {
			continue;
		}
		if (shown < 40) {
			shown++;
			printf("synaptics: finger %u at %u, %u (of %u x %u)\n", i, o->x, o->y, max_x, max_y);
		}
		seen.touches++;
		seen.last_x = o->x;
		seen.last_y = o->y;
		x = o->x >= max_x ? 65535 : o->x * 65535 / max_x;
		y = o->y >= max_y ? 65535 : o->y * 65535 / max_y;
		if (flip & 1) {
			x = 65535 - x;
		}
		if (flip & 2) {
			y = 65535 - y;
		}
		contact[i].seen = true;
		if (!contact[i].down) {
			hakios_touch_post(HAKIOS_TOUCH_DOWN, i, x, y);
		} else if (contact[i].x != x || contact[i].y != y) {
			hakios_touch_post(HAKIOS_TOUCH_MOVE, i, x, y);
		}
		contact[i].down = true;
		contact[i].x = x;
		contact[i].y = y;
	}
	for (uint32_t i = 0; i < max_objects && i < TCM_MAX_OBJECTS; i++) {
		if (contact[i].down && !contact[i].seen) {
			contact[i].down = false;
			hakios_touch_post(HAKIOS_TOUCH_UP, i, contact[i].x, contact[i].y);
		}
	}
}

static bool contacts_down(void)
{
	for (uint32_t i = 0; i < TCM_MAX_OBJECTS; i++) {
		if (contact[i].down) {
			return true;
		}
	}
	return false;
}

/* ---- bringing the chip up ------------------------------------------------------------------------- */

static void
touch_reset(void)
{
	gpio_set(PIN_RESET, false);
	sleep_ms(2);
	gpio_set(PIN_RESET, true);
	sleep_ms(100);          /* its firmware has to have started: send it nothing before */
}

static bool
chip_identify(bool verbose)
{
	uint32_t code, length;
	char part[17];

	if (tcm_command(CMD_IDENTIFY, NULL, 0, &code, &length) != 0) {
		return false;
	}
	if (code != TCM_STATUS_OK || length < 2) {
		if (verbose) {
			printf("synaptics: identify: code %#x, %u bytes\n", code, length);
		}
		return false;
	}
	for (int i = 0; i < 16; i++) {
		char c = (char)rx[4 + 2 + i];

		part[i] = c >= ' ' && c < 0x7f ? c : '.';
	}
	part[16] = 0;
	if (verbose) {
		printf("synaptics: identify: version %#x, mode %#x, part \"%s\", build %02x%02x%02x%02x, writes of %u bytes\n",
		    rx[4], rx[5], part, rx[4 + 18], rx[4 + 19], rx[4 + 20], rx[4 + 21], le16(&rx[4 + 22]));
	}
	return true;
}

/* The chip's own idea of the panel and how many fingers it reports, and the layout of its reports. */
static bool
chip_configure(bool verbose)
{
	uint32_t code = 0xffff, length = 0, version, status, objects;
	uint8_t enable[2] = { TCM_RPT_TOUCH, 1 };

	if (tcm_command(CMD_GET_APP_INFO, NULL, 0, &code, &length) != 0 || code != TCM_STATUS_OK || length < 38) {
		if (verbose) {
			printf("synaptics: application info: code %#x, %u bytes\n", code, length);
		}
		return false;
	}
	version = le16(&rx[4]);
	status = le16(&rx[4 + 2]);
	objects = le16(&rx[4 + 36]);
	if (status != 0) {
		printf("synaptics: the application is not running (status %#x)\n", status);
		return false;
	}
	if (verbose) {
		printf("synaptics: application %u.%u: %u x %u, %u objects, %u bytes of report layout\n", version >> 8,
		    version & 0xff, le16(&rx[4 + 32]), le16(&rx[4 + 34]), objects, le16(&rx[4 + 12]));
	}
	/* (the board's coordinates are the panel's; the chip's say what it counts to) */
	if (objects >= 1 && objects <= TCM_MAX_OBJECTS) {
		max_objects = objects;
	}

	if (tcm_command(CMD_GET_RPT_CONFIG, NULL, 0, &code, &length) != 0 || code != TCM_STATUS_OK || length == 0) {
		/*
		 * The chip did not say. The layout the reference driver for this family configures is ten objects of
		 * five bytes each -- four bits of index and four of class, then x and y of sixteen bits
		 * (board/synaptics_report.h) -- and the same layout is written here as the chip's own byte codes, for
		 * report_parse() to walk.
		 */
		static const uint8_t fixed[] = {
			TOUCH_FOREACH_OBJECT,
			TOUCH_OBJECT_N_INDEX, 4, TOUCH_OBJECT_N_CLASSIFICATION, 4,
			TOUCH_OBJECT_N_X_POSITION, 16, TOUCH_OBJECT_N_Y_POSITION, 16,
			TOUCH_FOREACH_END, TOUCH_END,
		};

		printf("synaptics: the chip did not give its report layout (code %#x, %u bytes): assuming the ten objects"
		    " of five bytes the reference driver configures\n", code, length);
		for (uint32_t i = 0; i < sizeof(fixed); i++) {
			report_cfg[i] = fixed[i];
		}
		report_cfg_len = sizeof(fixed);
	} else {
		if (length > TCM_MAX_CONFIG) {
			length = TCM_MAX_CONFIG;
		}
		for (uint32_t i = 0; i < length; i++) {
			report_cfg[i] = rx[4 + i];
		}
		report_cfg_len = length;
	}
	if (verbose) {
		printf("synaptics: report layout: %u bytes:", report_cfg_len);
		for (uint32_t i = 0; i < report_cfg_len && i < 24; i++) {
			printf(" %02x", report_cfg[i]);
		}
		printf("\n");
	}

	/* (this driver's vendor sources never send it, the chip reporting after identify; asked for anyway, and a
	 * refusal is not fatal: the chip that reports by itself is the same chip) */
	if (tcm_command(CMD_ENABLE_REPORT, enable, sizeof(enable), &code, &length) == 0 && code == TCM_STATUS_OK) {
		if (verbose) {
			printf("synaptics: touch reports on\n");
		}
	} else if (verbose) {
		printf("synaptics: the chip did not acknowledge enabling reports (%#x): going on, it may report by itself\n",
		    code);
	}
	return true;
}

static bool
chip_probe(bool verbose)
{
	touch_reset();
	if (!chip_identify(verbose)) {
		return false;
	}
	return chip_configure(verbose);
}

/* ---- power ----------------------------------------------------------------------------------------- */

static bool reset_driven, int_pulled, supply_pin_driven, bus_taken;

static bool
power_on(void)
{
	gpio_output(PIN_RESET, false, PULL_UP, 8);      /* in reset, with its supply off below */
	reset_driven = true;
	if (!supply_on(WIRED->io_supply, 1800, &io_supply, &io_voted)) {
		return false;
	}
	if (WIRED->analog_supply != NULL && !supply_on(WIRED->analog_supply, 2800, &analog_supply, &analog_voted)) {
		printf("synaptics: its 2.8 V supply did not come up: going on without it\n");
	}
	gpio_configure(PIN_INT, 0, PULL_UP, 8, false);
	int_pulled = true;
	if (PIN_ANALOG_ENABLE >= 0) {
		gpio_output((unsigned)PIN_ANALOG_ENABLE, true, PULL_NONE, 2);
		supply_pin_driven = true;
	}
	sleep_ms(5);
	gpio_set(PIN_RESET, true);              /* out of reset: the firmware starts */
	sleep_ms(20);
	return true;
}

static void
power_down(void)
{
	if (bus_taken && io_voted) {
		gpio_output(PIN_CS, true, PULL_NONE, 2);        /* (also the end of a transfer that was cut off) */
	}
	if (reset_driven) {
		gpio_output(PIN_RESET, false, PULL_NONE, 2);
		reset_driven = false;
	}
	if (supply_pin_driven) {
		gpio_output((unsigned)PIN_ANALOG_ENABLE, false, PULL_NONE, 2);
		supply_pin_driven = false;
	}
	if (int_pulled) {
		gpio_configure(PIN_INT, 0, PULL_NONE, 2, false);
		int_pulled = false;
	}
	if (votes_added != 0) {
		wr(GCC_VOTE, rd(GCC_VOTE) & ~votes_added);
		votes_added = 0;
	}
	supply_off(&analog_supply, &analog_voted);
	supply_off(&io_supply, &io_voted);
	if (bus_taken && !io_voted) {
		gpio_configure(PIN_CS, 0, PULL_NONE, 2, false);
		gpio_configure(PIN_CLK, 0, PULL_NONE, 2, false);
		gpio_configure(PIN_MOSI, 0, PULL_NONE, 2, false);
		gpio_configure(PIN_MISO, 0, PULL_NONE, 2, false);
		bus_taken = false;
	}
}

static void
use_engine_pins(void)
{
	bus_taken = true;
	gpio_configure(PIN_MISO, PIN_FUNCTION_SPI, PULL_NONE, 6, false);
	gpio_configure(PIN_MOSI, PIN_FUNCTION_SPI, PULL_NONE, 6, false);
	gpio_configure(PIN_CLK, PIN_FUNCTION_SPI, PULL_NONE, 6, false);
	gpio_configure(PIN_CS, PIN_FUNCTION_SPI, PULL_NONE, 6, false);
}

static void
show_state(const char *when)
{
	printf("synaptics: %s: votes %#x, clocks %#x %#x %#x, rate cfg %#x dfs %#x; pins cs/clk/mosi/miso cfg %#x %#x %#x %#x,"
	    " reset %#x/%u, int %#x/%u\n", when, rd(GCC_VOTE), rd(GCC_QUP_M_AHB_CBCR), rd(GCC_QUP_S_AHB_CBCR),
	    rd(GCC_SE_CBCR), rd(GCC_SE_CFG), rd(GCC_SE_DFSR), rd(GPIO_CFG(PIN_CS)), rd(GPIO_CFG(PIN_CLK)),
	    rd(GPIO_CFG(PIN_MOSI)), rd(GPIO_CFG(PIN_MISO)), rd(GPIO_CFG(PIN_RESET)), rd(GPIO_IO(PIN_RESET)),
	    rd(GPIO_CFG(PIN_INT)), rd(GPIO_IO(PIN_INT)));
}

static bool
bring_up(void)
{
	const char *problem;

	show_state("as found");
	if (!power_on()) {
		printf("synaptics: its 1.8 V supply is not on: nothing more powered or driven\n");
		return false;
	}
	if (!clocks_on()) {
		return false;
	}
	printf("synaptics: serial engine: firmware %#x, interface %#x, parameters %#x, source clock %u Hz (select %u)\n",
	    rd(GENI_FW_REVISION_RO), rd(GENI_IF_DISABLE_RO), rd(SE_HW_PARAM_0), se_source_hz, se_clock_select);

	uint32_t spi_hz = 4000000;

	PE_parse_boot_argn("touch_spi_hz", &spi_hz, sizeof(spi_hz));
	if (spi_hz < 100000 || spi_hz > 10000000) {
		spi_hz = 4000000;       /* (the device tree gives it 12 MHz; the engine's clock may not go that fast) */
	}
	printf("synaptics: the bus at %u Hz, mode 3\n", spi_hz);
	problem = geni_spi_init(spi_hz);
	if (problem != NULL) {
		printf("synaptics: %s\n", problem);
		return false;
	}
	spi_mode_3();
	spi_transfer = geni_transfer;
	use_engine_pins();
	show_state("powered, on the serial engine");
	if (chip_probe(true)) {
		return true;
	}
	show_state("no answer");
	return false;
}

/* ---- the poll thread ------------------------------------------------------------------------------- */

static void
touch_latch_on(void)
{
	uint32_t cfg = rd(GPIO_INTR_CFG(PIN_INT));

	cfg &= ~(INTR_ENABLE | INTR_DETECTION_MASK);
	cfg |= INTR_DETECTION(2) | INTR_POLARITY | INTR_RAW_STATUS_EN;
	wr(GPIO_INTR_CFG(PIN_INT), cfg);
	wr(GPIO_INTR_STATUS(PIN_INT), 0);
}

/* a report waits: the line low now, or a pulse latched since the last look (taken back here, before the report is read) */
static bool
touch_pending(void)
{
	bool latched = (rd(GPIO_INTR_STATUS(PIN_INT)) & 1) != 0;

	if (latched) {
		wr(GPIO_INTR_STATUS(PIN_INT), 0);
	}
	return latched || !gpio_get(PIN_INT);
}

static unsigned read_failures;

/* A look at the chip: whatever message waits is dispatched. */
static void
synaptics_poll(void)
{
	uint32_t code, length;
	int rc = tcm_read_message(&code, &length);

	seen.polls++;
	if (rc <= 0) {
		if (rc < 0 && ++read_failures == READS_FAILED_MOST) {
			printf("synaptics: %u reads failed one after another: the fingers taken as lifted\n", read_failures);
			contacts_release();
		}
		return;
	}
	read_failures = 0;
	if (code == TCM_RPT_TOUCH) {
		seen.reports++;
		report_parse(rx + 4, length);
		report_post();
	} else if (code == TCM_RPT_IDENTIFY) {
		/* the chip started again (its own watchdog, or a reset): its layout and geometry are asked for anew */
		printf("synaptics: the chip identified itself again: asking for its report layout\n");
		contacts_release();
		chip_configure(false);
	} else if (code > TCM_STATUS_ERROR && code != TCM_RPT_TOUCH) {
		seen.bad++;
	}
	if (contacts_down() && micros_now() - believed_at >= SILENT_MOST_US) {
		if (read_failures == 0) {
			printf("synaptics: no report believed for %u ms with fingers down: the fingers taken as lifted\n",
			    SILENT_MOST_US / 1000);
		}
		contacts_release();
	}
}

/* A look at the chip from the poll thread; false, and nothing read, once the run's end has the chip. */
static bool
chip_look(void)
{
	__atomic_store_n(&busy, true, __ATOMIC_SEQ_CST);
	if (__atomic_load_n(&leaving, __ATOMIC_SEQ_CST)) {
		__atomic_store_n(&busy, false, __ATOMIC_SEQ_CST);
		return false;
	}
	synaptics_poll();
	__atomic_store_n(&busy, false, __ATOMIC_SEQ_CST);
	return true;
}

static void
synaptics_thread(__unused void *parameter, __unused wait_result_t result)
{
	unsigned idle = 0, idle_looks, hot = 0;
	uint32_t poll_us = 8000, fast_us = 4000, latency = 0, reads = 0;
	uint64_t before = 0, reading = 0;

	PE_parse_boot_argn("touch_poll_us", &poll_us, sizeof(poll_us));
	PE_parse_boot_argn("touch_fast_us", &fast_us, sizeof(fast_us));
	PE_parse_boot_argn("touch_lat", &latency, sizeof(latency));
	if (poll_us < 250 || poll_us > 100000) {
		poll_us = 8000;
	}
	if (fast_us < 250 || fast_us > poll_us) {
		fast_us = poll_us;
	}
	idle_looks = 80000 / poll_us;

	tlmm = ml_io_map(TLMM_PHYS, TLMM_SIZE);
	gcc = ml_io_map(GCC_PHYS, GCC_SIZE);
	if (!tlmm || !gcc) {
		printf("synaptics: the pins or the clock controller could not be mapped\n");
		thread_terminate(current_thread());
		return;
	}
	if (looking_only) {
		show_state("as found (touchscreen=-1: looking only)");
		printf("synaptics: touchscreen=-1: reset gpio%u=%u, int gpio%u=%u; nothing powered, configured or sent\n",
		    PIN_RESET, gpio_get(PIN_RESET), PIN_INT, gpio_get(PIN_INT));
		thread_terminate(current_thread());
		return;
	}
	se = ml_io_map(SE_PHYS, SE_SIZE);
	rsc = ml_io_map(RSC_PHYS, RSC_SIZE);
	cmd_db = ml_io_map_wcomb(CMD_DB_PHYS, CMD_DB_SIZE);

	if (!se || !rsc || !cmd_db) {
		printf("synaptics: the serial engine, RPMh or its command database could not be mapped\n");
		thread_terminate(current_thread());
		return;
	}
	if (!bring_up()) {
		printf("synaptics: no touch screen; what was switched on for it is off again\n");
		power_down();
		thread_terminate(current_thread());
		return;
	}
	touch_latch_on();
	printf("synaptics: touch screen ready; the interrupt line and its latched edges looked at every %u us, every %u us "
	    "while a finger moves\n", poll_us, fast_us);

	for (unsigned tick = 1; !__atomic_load_n(&leaving, __ATOMIC_SEQ_CST); tick++) {
		uint64_t looked = micros_now(), read_at;

		if (touch_pending()) {
			idle = 0;
			hot = 100000 / fast_us;
			if (!chip_look()) {
				break;
			}
			read_at = micros_now();
			reads++;
			reading += read_at - looked;
			if (latency) {
				hakios_tl("tl: c before %llu seen %llu read %llu\n", before, looked, read_at);
			}
		} else if (++idle >= idle_looks) {
			idle = 0;
			if (!chip_look()) {
				break;
			}
			reads++;
			reading += micros_now() - looked;
		}
		before = looked;
		if (tick % (60 * (1000000 / poll_us)) == 0 && hot == 0) {
			printf("synaptics: so far %u reports in %u looks (%u bad), %u finger positions, the last at %u, %u; "
			    "interrupt line %s; a report takes %llu us to read; the line looked at every %u us\n",
			    seen.reports, seen.polls, seen.bad, seen.touches, seen.last_x, seen.last_y,
			    gpio_get(PIN_INT) ? "high" : "low", reads ? reading / reads : 0, poll_us);
		}
		if (hot != 0) {
			hot--;
			sleep_us(fast_us);
		} else {
			sleep_us(poll_us);
		}
	}
	thread_terminate(current_thread());
}

/* ---- starting it, and stopping it --------------------------------------------------------------- */

void
hakios_synaptics_quiesce(void)
{
	__atomic_store_n(&leaving, true, __ATOMIC_SEQ_CST);
	if (tlmm == 0 || !(io_voted || analog_voted || supply_pin_driven || int_pulled || bus_taken || votes_added != 0)) {
		return;
	}
	for (unsigned i = 0; i < 100 && __atomic_load_n(&busy, __ATOMIC_SEQ_CST); i++) {
		spin_us(1000);
	}
	power_down();
	printf("synaptics: at the run's end: %u reports in %u looks; the chip held in reset, its supplies %s\n",
	    seen.reports, seen.polls, (io_voted || analog_voted) ? "STILL ASKED FOR" : "off");
}

void
hakios_synaptics_init(void)
{
	int32_t enabled = 0;
	thread_t thread;

	if (!PE_parse_boot_argn("touchscreen", &enabled, sizeof(enabled)) || !enabled) {
		return;
	}
	looking_only = enabled == -1;
	/* (called only on a board that lists "touch-synaptics": bsd/dev/board/drivers.c) */
	if (hakios_board()->pins.tlmm == 0 || hakios_board()->clocks.gcc == 0 || hakios_board()->rpmh.cmd_db == 0) {
		printf("touch: disabled: the SoC file does not say where the pins, the clock controller and RPMh are\n");
		return;
	}
	if (WIRED->serial_engine == 0 || WIRED->io_supply == NULL || WIRED->max_x < 2 || WIRED->max_y < 2) {
		printf("touch: disabled: the board file does not say how the controller is wired (touch { }: serial-engine,"
		    " io-supply, interrupt, reset, coordinates)\n");
		return;
	}
	max_x = WIRED->max_x;
	max_y = WIRED->max_y;
	PE_parse_boot_argn("touch_flip", &flip, sizeof(flip));
	if (kernel_thread_start(synaptics_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	}
}
