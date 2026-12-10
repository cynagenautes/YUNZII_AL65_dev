// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * Debug only: log every byte that goes between the MCU and the wireless
 * module, to the QMK console.
 *
 * The module protocol is not documented. The firmware only parses the
 * 3-byte status frames (connection, host LEDs, 2.4G suspend) and drops
 * anything else, so this is how to see whether the module sends more,
 * such as an ack or a FIFO-full warning after each report.
 *
 * uart_write(), uart_transmit() and uart_read() are wrapped at link time
 * (see rules.mk), so the vendor code itself is unchanged. Bytes are grouped
 * into frames by the 55 <len> header and printed from the housekeeping task:
 *
 *   <ms> T 55 09 01 00 00 04 00 00 00 00 00    MCU -> module
 *   <ms> R 55 03 01 01 02                      module -> MCU
 *   <ms> T 00 x60                              run of 0x00 (module wakeup)
 *   <ms> E <flags>                             UART receive errors
 *   <ms> D <n>                                 log records dropped
 *
 * <ms> is timer_read() when the first byte of the frame was written or
 * read. Received bytes are timed when the firmware reads them, which can be
 * later than when they arrived: in wireless mode it reads one byte per main
 * loop pass, and none while a report send is waiting.
 *
 * Watch it with QMK Toolbox or hid_listen, with the USB cable plugged in
 * while the mode switch is on BT or 2.4G.
 */

#include "quantum.h"
#include "uart.h"
#include "print.h"
#include "usb_main.h"
#include "smart_ble.h"

extern enum kb_mode_t kb_mode;
extern bool           wireless_connected;

#define SNIFF_STATUS_MS 5000
#define SNIFF_FRAME_BYTES 24
#define SNIFF_RECORDS 64
#define SNIFF_IDLE_MS 2
#define SNIFF_PRINT_INTERVAL_MS 4

enum { SNIFF_TX, SNIFF_RX, SNIFF_DIRS };

typedef struct {
    uint16_t time;
    uint16_t count; /* bytes in the frame, may exceed what is stored */
    char     tag;   /* 'T', 'R', 'E' or 'D' */
    uint8_t  data[SNIFF_FRAME_BYTES];
} sniff_record_t;

typedef struct {
    sniff_record_t rec;
    uint16_t       last;
} sniff_line_t;

static sniff_record_t records[SNIFF_RECORDS];
static uint8_t        rec_head, rec_tail;
static uint16_t       rec_dropped;
static sniff_line_t   lines[SNIFF_DIRS];
static uint32_t       tx_bytes, rx_bytes;

static void push_record(const sniff_record_t *rec) {
    uint8_t next = (rec_head + 1) % SNIFF_RECORDS;
    if (next == rec_tail) {
        rec_dropped++;
        return;
    }
    records[rec_head] = *rec;
    rec_head          = next;
}

static void commit_line(uint8_t dir) {
    if (lines[dir].rec.count == 0) {
        return;
    }
    push_record(&lines[dir].rec);
    lines[dir].rec.count = 0;
}

static bool line_is_zero_run(const sniff_line_t *line) {
    return line->rec.count > 0 && line->rec.data[0] == 0x00;
}

static bool line_is_complete_frame(const sniff_line_t *line) {
    return line->rec.data[0] == 0x55 && line->rec.count >= 2 && line->rec.count == line->rec.data[1] + 2;
}

static void sniff_byte(uint8_t dir, uint8_t c) {
    sniff_line_t *line = &lines[dir];

    if (dir == SNIFF_TX) {
        tx_bytes++;
    } else {
        rx_bytes++;
    }

    /* A new header, or the end of a run of zeros, starts a new frame. */
    if (line->rec.count > 0 && ((c == 0x55 && line->rec.data[0] != 0x55) || (line_is_zero_run(line) && c != 0x00))) {
        commit_line(dir);
    }
    /* Keep both directions in order: a reply closes what was sent. */
    if (dir == SNIFF_RX) {
        commit_line(SNIFF_TX);
    }

    if (line->rec.count == 0) {
        line->rec.time = timer_read();
        line->rec.tag  = dir == SNIFF_TX ? 'T' : 'R';
    }
    if (line->rec.count < SNIFF_FRAME_BYTES) {
        line->rec.data[line->rec.count] = c;
    }
    line->rec.count++;
    line->last = timer_read();

    if (line_is_complete_frame(line)) {
        commit_line(dir);
    }
}

void __real_uart_write(uint8_t data);
void __real_uart_transmit(const uint8_t *data, uint16_t length);
uint8_t __real_uart_read(void);

void __wrap_uart_write(uint8_t data) {
    sniff_byte(SNIFF_TX, data);
    __real_uart_write(data);
}

void __wrap_uart_transmit(const uint8_t *data, uint16_t length) {
    for (uint16_t i = 0; i < length; i++) {
        sniff_byte(SNIFF_TX, data[i]);
    }
    __real_uart_transmit(data, length);
}

uint8_t __wrap_uart_read(void) {
    uint8_t c = __real_uart_read();
    sniff_byte(SNIFF_RX, c);
    return c;
}

static event_listener_t uart_errors;

static void check_uart_errors(void) {
    static bool registered = false;
    if (!registered) {
        chEvtRegisterMaskWithFlags(chnGetEventSource(&UART_DRIVER), &uart_errors, EVENT_MASK(1), SD_PARITY_ERROR | SD_FRAMING_ERROR | SD_OVERRUN_ERROR | SD_NOISE_ERROR | SD_BREAK_DETECTED | SD_QUEUE_FULL_ERROR);
        registered = true;
        return;
    }

    eventflags_t flags = chEvtGetAndClearFlags(&uart_errors) & (SD_PARITY_ERROR | SD_FRAMING_ERROR | SD_OVERRUN_ERROR | SD_NOISE_ERROR | SD_BREAK_DETECTED | SD_QUEUE_FULL_ERROR);
    if (flags) {
        sniff_record_t rec = {.time = timer_read(), .tag = 'E', .count = 0};
        rec.data[0]        = flags & 0xFF;
        rec.data[1]        = (flags >> 8) & 0xFF;
        push_record(&rec);
    }
}

static void print_record(const sniff_record_t *rec) {
    uprintf("%5u %c", rec->time, rec->tag);
    switch (rec->tag) {
        case 'E':
            uprintf(" %04X", rec->data[0] | (rec->data[1] << 8));
            break;
        case 'D':
            uprintf(" %u", rec->count);
            break;
        default:
            if (rec->data[0] == 0x00) {
                uprintf(" 00 x%u", rec->count);
                break;
            }
            for (uint16_t i = 0; i < rec->count && i < SNIFF_FRAME_BYTES; i++) {
                uprintf(" %02X", rec->data[i]);
            }
            if (rec->count > SNIFF_FRAME_BYTES) {
                uprintf(" ... (%u bytes)", rec->count);
            }
            break;
    }
    uprintf("\n");
}

void housekeeping_task_kb(void) {
    /*
     * Print a status line every few seconds, even with no UART traffic, so
     * a console opened late still shows the build is running, and which
     * mode it is in. In USB mode the module is stopped and stays silent.
     */
    static uint32_t status_timer = 0;
    if (timer_elapsed32(status_timer) >= SNIFF_STATUS_MS) {
        status_timer = timer_read32();
        uprintf("sniff: mode=%s link=%s usb=%s tx=%lu rx=%lu (T = MCU->module, R = module->MCU, E = UART errors, D = dropped)\n", kb_mode == KB_MODE_USB ? "USB" : kb_mode == KB_MODE_BLE ? "BT" : kb_mode == KB_MODE_24G ? "2.4G" : "?", wireless_connected ? "up" : "down", USB_DRIVER.state == USB_ACTIVE ? "active" : USB_DRIVER.state == USB_SUSPENDED ? "suspended" : "other", tx_bytes, rx_bytes);
    }

    check_uart_errors();

    for (uint8_t dir = 0; dir < SNIFF_DIRS; dir++) {
        if (lines[dir].rec.count > 0 && timer_elapsed(lines[dir].last) >= SNIFF_IDLE_MS) {
            commit_line(dir);
        }
    }

    if (rec_dropped && (rec_head + 1) % SNIFF_RECORDS != rec_tail) {
        sniff_record_t rec = {.time = timer_read(), .tag = 'D', .count = rec_dropped};
        rec_dropped        = 0;
        push_record(&rec);
    }

    /*
     * The console sends 32 bytes per USB frame from a 256-byte buffer and
     * drops what does not fit, which cut a line in two in the first test.
     * A line is up to about 80 bytes, so print one every few ms.
     */
    static uint16_t print_timer = 0;
    if (rec_tail != rec_head && timer_elapsed(print_timer) >= SNIFF_PRINT_INTERVAL_MS) {
        print_timer = timer_read();
        print_record(&records[rec_tail]);
        rec_tail = (rec_tail + 1) % SNIFF_RECORDS;
    }
}
