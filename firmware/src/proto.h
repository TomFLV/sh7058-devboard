/* Line protocol on CDC0 (see PROTOCOL.md). Hardware-free: the board supplies proto_ops, so the
 * parser and argument checks also run in the host unit test. */
#ifndef PROTO_H
#define PROTO_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define PROTO_MAXLINE 320
#define ARM_TOKEN "I-ACCEPT-FLASH-WRITE"
#define ARM_WINDOW_MS 30000u

typedef void (*out_fn)(const char *s);          /* writes one response line (no newline) */

typedef struct {
    /* every hook returns 0 on success or a negative error code (proto_err_text) */
    int (*status)(out_fn out);
    int (*clk)(const char *sel);                 /* "auto" "10m" "6m" "off" */
    int (*reset)(uint32_t ms);
    int (*read)(int mat, uint32_t addr, uint32_t len, out_fn out, uint32_t *crc);
    int (*erase)(int mat);
    int (*prog)(int mat, uint32_t addr, const uint8_t page[128]);
    int (*fstatus)(uint8_t *code);
    int (*aud_reset)(void);
    int (*aud_read)(int size, uint32_t addr, uint32_t *val);
    int (*aud_write)(int size, uint32_t addr, uint32_t val);
    int (*jtag_idcode)(uint32_t *id);
    int (*jtag_shift)(bool ir, int nbits, const uint8_t *in, uint8_t *outb);
    int (*baud)(uint32_t baud);
    uint32_t (*now_ms)(void);
} proto_ops;

enum { E_ARGS = -1, E_MODE = -2, E_NOTARMED = -3, E_CLOCK = -4, E_TIMEOUT = -5, E_FLASH = -6,
       E_AUD = -7, E_RANGE = -8, E_UNKNOWN = -9, E_BUSERR = -10, E_BUSY = -11, E_LATCH = -12,
       E_FLOAT = -13 };

/* H-UDI instruction (TS3..TS0, Table 19.4) = the LAST four bits shifted into IR. Without arm only these: */
#define JTAG_IR_IDCODE 0xE
#define JTAG_IR_BYPASS 0xF
#define JTAG_IR_SAMPLE 0x4
int jtag_ir_code(int nbits, const uint8_t *in);     /* instruction a raw IR shift would load */
bool jtag_ir_safe(int code);

const char *proto_err_text(int e);
void proto_init(const proto_ops *ops);
void proto_line(const char *line, out_fn out); /* handle one complete command line */
/* Arm: `arm <token>` grants ONE dangerous action within ARM_WINDOW_MS. erase, a risky reset/clk, an AUD write
 * with FWE high and an unsafe JTAG IR load each take it (single use). The first `prog` page turns it into a
 * prog-only window for that MAT, extended by each successful page; nothing else can use that window. */
bool proto_armed(void);                        /* an unused general arm is pending */
bool proto_take_arm(void);                     /* consume the pending general arm; false if there is none */
int  proto_arm_state(void);                    /* 0 none, 1 general arm pending, 2 prog-only window open */
void proto_disarm(void);
void proto_poll(void);                         /* call regularly: expires the arm even if nobody asks */

/* helpers (exported for tests) */
bool parse_hex_u32(const char *s, uint32_t *v);
int parse_hex_bytes(const char *s, uint8_t *buf, int max);   /* returns byte count or -1 */
#endif
