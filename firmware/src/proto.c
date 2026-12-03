#include "proto.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static const proto_ops *O;
enum { ARM_NONE = 0, ARM_ANY = 1, ARM_PROG = 2 };
static int arm_state, arm_mat;
static uint32_t armed_at;

#define USER_MAT_SIZE 0x100000u
#define BOOT_MAT_SIZE 0x2000u

const char *proto_err_text(int e) {
    switch (e) {
    case E_ARGS: return "bad arguments";
    case E_MODE: return "refused: switches are not in the required mode";
    case E_NOTARMED: return "refused: not armed (send: arm " ARM_TOKEN ")";
    case E_CLOCK: return "refused: RP_CLK is not what this needs (6 MHz for programmer mode, running for AUD/JTAG)";
    case E_TIMEOUT: return "timeout";
    case E_FLASH: return "flash reported abnormal end";
    case E_AUD: return "AUD no response";
    case E_RANGE: return "address/length out of range";
    case E_BUSERR: return "AUD bus error";
    case E_BUSY: return "busy: SH7058 reset not yet released/settled (MAX811 up to 560 ms), retry";
    case E_LATCH: return "refused: mode not latched by a firmware reset (none since boot, or switches changed): send reset";
    case E_FLOAT: return "refused: data bus not driven (floating) - SH7058 not answering in programmer mode";
    default: return "unknown command";
    }
}

void proto_init(const proto_ops *ops) { O = ops; arm_state = ARM_NONE; }
void proto_disarm(void) { arm_state = ARM_NONE; }

/* Expiry clears the state, so an old arm can never come back when the millisecond counter wraps. */
void proto_poll(void) {
    if (arm_state != ARM_NONE && (O->now_ms() - armed_at) >= ARM_WINDOW_MS) arm_state = ARM_NONE;
}
int proto_arm_state(void) { proto_poll(); return arm_state; }
bool proto_armed(void) { return proto_arm_state() == ARM_ANY; }
bool proto_take_arm(void) {
    if (!proto_armed()) return false;
    arm_state = ARM_NONE;
    return true;
}

/* prog: the general arm becomes a prog-only window for this MAT; later pages only extend that window. */
static bool prog_authorised(int mat) {
    proto_poll();
    if (arm_state == ARM_ANY) { arm_state = ARM_PROG; arm_mat = mat; }
    else if (!(arm_state == ARM_PROG && arm_mat == mat)) return false;
    armed_at = O->now_ms();
    return true;
}

int jtag_ir_code(int nbits, const uint8_t *in) {
    int c = 0;
    for (int i = 0; i < 4; i++) {                 /* TS0 = bit nbits-4 ... TS3 = bit nbits-1 (LSB first) */
        int b = nbits - 4 + i;
        c |= ((in[b / 8] >> (b % 8)) & 1) << i;
    }
    return c;
}

bool jtag_ir_safe(int code) { return code == JTAG_IR_IDCODE || code == JTAG_IR_BYPASS || code == JTAG_IR_SAMPLE; }

bool parse_hex_u32(const char *s, uint32_t *v) {
    if (!s || !*s) return false;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    if (!*s || strlen(s) > 8) return false;
    uint32_t r = 0;
    for (; *s; s++) {
        int d;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'f') d = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'F') d = *s - 'A' + 10;
        else return false;
        r = r << 4 | (uint32_t)d;
    }
    *v = r;
    return true;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int parse_hex_bytes(const char *s, uint8_t *buf, int max) {
    int n = (int)strlen(s);
    if (n % 2 || n / 2 > max) return -1;
    for (int i = 0; i < n / 2; i++) {
        int h = hexval(s[2 * i]), l = hexval(s[2 * i + 1]);
        if (h < 0 || l < 0) return -1;
        buf[i] = (uint8_t)(h << 4 | l);
    }
    return n / 2;
}

static int mat_of(const char *s) {
    if (!s) return -1;
    if (!strcmp(s, "user")) return 0;
    if (!strcmp(s, "boot")) return 1;
    return -1;
}

static int size_of(const char *s) {
    if (!s || s[1]) return -1;
    return s[0] == 'b' ? 1 : s[0] == 'w' ? 2 : s[0] == 'l' ? 4 : -1;
}

static void reply(out_fn out, int rc, const char *okmsg) {
    char b[160];
    if (rc == 0) snprintf(b, sizeof b, "OK%s%s", okmsg && *okmsg ? " " : "", okmsg ? okmsg : "");
    else snprintf(b, sizeof b, "ERR %d %s", -rc, proto_err_text(rc));
    out(b);
}

void proto_line(const char *line, out_fn out) {
    char buf[PROTO_MAXLINE + 1], *argv[8];
    int argc = 0;
    char msg[96] = "";
    if (strlen(line) > PROTO_MAXLINE) { reply(out, E_ARGS, NULL); return; }
    strcpy(buf, line);
    for (char *t = strtok(buf, " \t\r\n"); t && argc < 8; t = strtok(NULL, " \t\r\n")) argv[argc++] = t;
    if (!argc) return;
    const char *c = argv[0];
    int rc = E_UNKNOWN;
    uint32_t a = 0, n = 0, v = 0;

    if (!strcmp(c, "help")) {
        out("# ver status clk <auto|10m|6m|off> reset [ms] read <user|boot> <addr> <len> arm <token>");
        out("# erase <user|boot> prog <user|boot> <addr> <256hex> fstatus aud <reset|read|write> ...");
        out("# jtag idcode | jtag shift <ir|dr> <nbits> <hex> baud <n>   (CDC1 = dumb UART pass-through)");
        rc = 0;
    } else if (!strcmp(c, "ver")) {
        out("OK shdev " SHDEV_FW_VERSION " sh7058-devboard revD");
        return;
    } else if (!strcmp(c, "status") && argc == 1) {
        rc = O->status(out);
        if (rc == 0) return;
    } else if (!strcmp(c, "clk") && argc == 2) {
        rc = O->clk(argv[1]);
    } else if (!strcmp(c, "reset") && argc <= 2) {
        uint32_t ms = 10;
        if (argc == 2 && (!parse_hex_u32(argv[1], &ms) || ms == 0 || ms > 0x1000)) rc = E_ARGS;
        else rc = O->reset(ms);
    } else if (!strcmp(c, "read") && argc == 4) {
        int mat = mat_of(argv[1]);
        if (mat < 0 || !parse_hex_u32(argv[2], &a) || !parse_hex_u32(argv[3], &n) || n == 0) rc = E_ARGS;
        else if ((uint64_t)a + n > (mat ? BOOT_MAT_SIZE : USER_MAT_SIZE)) rc = E_RANGE;
        else {
            uint32_t crc = 0;
            rc = O->read(mat, a, n, out, &crc);
            snprintf(msg, sizeof msg, "n=%lx crc32=%08lx", (unsigned long)n, (unsigned long)crc);
        }
    } else if (!strcmp(c, "arm") && argc == 2) {
        if (strcmp(argv[1], ARM_TOKEN)) rc = E_ARGS;
        else { arm_state = ARM_ANY; armed_at = O->now_ms(); rc = 0; strcpy(msg, "armed 30 s for one action; a prog run keeps a prog-only window open"); }
    } else if (!strcmp(c, "erase") && argc == 2) {
        int mat = mat_of(argv[1]);
        if (mat < 0) rc = E_ARGS;
        else if (!proto_take_arm()) rc = E_NOTARMED;
        else rc = O->erase(mat);
    } else if (!strcmp(c, "prog") && argc == 4) {
        int mat = mat_of(argv[1]);
        uint8_t page[128];
        if (mat < 0 || !parse_hex_u32(argv[2], &a) || (a & 0x7f) || parse_hex_bytes(argv[3], page, 128) != 128)
            rc = E_ARGS;
        else if ((uint64_t)a + 128 > (mat ? BOOT_MAT_SIZE : USER_MAT_SIZE)) rc = E_RANGE;
        else if (!prog_authorised(mat)) rc = E_NOTARMED;
        else if ((rc = O->prog(mat, a, page))) proto_disarm();   /* a failed page ends the run */
    } else if (!strcmp(c, "fstatus") && argc == 1) {
        uint8_t code = 0;
        rc = O->fstatus(&code);
        snprintf(msg, sizeof msg, "%02x", code);
    } else if (!strcmp(c, "aud") && argc >= 2) {
        int sz = argc >= 3 ? size_of(argv[2]) : -1;
        if (!strcmp(argv[1], "reset") && argc == 2) rc = O->aud_reset();
        else if (!strcmp(argv[1], "read") && argc == 4 && sz > 0 && parse_hex_u32(argv[3], &a)) {
            rc = O->aud_read(sz, a, &v);
            snprintf(msg, sizeof msg, "%0*lx", sz * 2, (unsigned long)v);
        } else if (!strcmp(argv[1], "write") && argc == 5 && sz > 0 && parse_hex_u32(argv[3], &a) &&
                   parse_hex_u32(argv[4], &v) && (sz == 4 || v < (1u << (8 * sz))))
            rc = O->aud_write(sz, a, v);
        else rc = E_ARGS;
    } else if (!strcmp(c, "jtag") && argc >= 2) {
        if (!strcmp(argv[1], "idcode") && argc == 2) {
            rc = O->jtag_idcode(&v);
            snprintf(msg, sizeof msg, "%08lx", (unsigned long)v);
        } else if (!strcmp(argv[1], "shift") && argc == 5 && (!strcmp(argv[2], "ir") || !strcmp(argv[2], "dr"))) {
            uint8_t in[32] = {0}, ob[32] = {0};
            int nb = atoi(argv[3]);
            int nbytes = parse_hex_bytes(argv[4], in, 32);
            bool ir = argv[2][0] == 'i';
            if (nb < 1 || nb > 256 || nbytes != (nb + 7) / 8 || (ir && nb < 4)) rc = E_ARGS;
            else if (ir && !jtag_ir_safe(jtag_ir_code(nb, in)) && !proto_take_arm()) rc = E_NOTARMED;
            else {
                rc = O->jtag_shift(ir, nb, in, ob);
                for (int i = 0; i < nbytes; i++) sprintf(msg + 2 * i, "%02x", ob[i]);
            }
        } else rc = E_ARGS;
    } else if (!strcmp(c, "baud") && argc == 2) {
        n = (uint32_t)strtoul(argv[1], NULL, 10);
        rc = (n < 300 || n > 1000000) ? E_ARGS : O->baud(n);
    } else if (!strcmp(c, "status") || !strcmp(c, "clk") || !strcmp(c, "reset") || !strcmp(c, "read") ||
               !strcmp(c, "arm") || !strcmp(c, "erase") || !strcmp(c, "prog") || !strcmp(c, "fstatus") ||
               !strcmp(c, "aud") || !strcmp(c, "jtag") || !strcmp(c, "baud")) {
        rc = E_ARGS;                              /* known command, wrong argument count */
    }
    reply(out, rc, msg);
}
