/* Host unit tests for the hardware-free parts: MODE_SENSE decoder, CRC32, protocol parser and arm state.
 * Build: see run_tests.sh. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "modesense.h"
#include "proto.h"
#include "crc32.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* ---------- mock board ---------- */
static char outbuf[64][400];
static int nout;
static void out(const char *s) { if (nout < 64) strcpy(outbuf[nout++], s); }
static const char *last(void) { return nout ? outbuf[nout - 1] : ""; }
static uint32_t now = 1000;
static int called_erase, called_prog, prog_addr;
static int m_status(out_fn o) { o("OK mode=PROM"); return 0; }
static int m_clk(const char *s) { return strcmp(s, "auto") && strcmp(s, "10m") && strcmp(s, "6m") && strcmp(s, "off") ? E_ARGS : 0; }
static int m_reset(uint32_t ms) { return 0; }
static int m_read(int mat, uint32_t a, uint32_t n, out_fn o, uint32_t *crc) {
    uint8_t b[256];
    for (uint32_t i = 0; i < n && i < 256; i++) b[i] = (uint8_t)(a + i);
    *crc = crc32_update(0, b, n < 256 ? n : 256);
    o("D 00000000 00");
    return 0;
}
static int m_erase(int mat) { called_erase++; return 0; }
static int m_prog(int mat, uint32_t a, const uint8_t *p) { called_prog++; prog_addr = (int)a; return p[0] == 0xAA && p[127] == 0x55 ? 0 : E_ARGS; }
static int m_fstatus(uint8_t *c) { *c = 0x80; return 0; }
static int m_aud_reset(void) { return 0; }
static int m_aud_read(int sz, uint32_t a, uint32_t *v) { *v = 0x12345678u & (sz == 4 ? 0xFFFFFFFFu : (1u << (8 * sz)) - 1); return 0; }
static int m_aud_write(int sz, uint32_t a, uint32_t v) { return 0; }
static int m_idcode(uint32_t *id) { *id = 0x001D200F; return 0; }
static int m_shift(bool ir, int nb, const uint8_t *in, uint8_t *o) { for (int i = 0; i < (nb + 7) / 8; i++) o[i] = (uint8_t)~in[i]; return 0; }
static int m_baud(uint32_t b) { return 0; }
static uint32_t m_now(void) { return now; }
static const proto_ops OPS = {m_status, m_clk, m_reset, m_read, m_erase, m_prog, m_fstatus, m_aud_reset,
                              m_aud_read, m_aud_write, m_idcode, m_shift, m_baud, m_now};
static void cmd(const char *s) { nout = 0; proto_line(s, out); }

#define U(x) (1 + (x) * (2.0 * rand() / RAND_MAX - 1))
/* Simulate the MODE_SENSE node; returns worst |err| among accepted reads, counts wrong and unknown decodes. */
static int sim(double leak_max, int trials, int *wrong, int *unknown) {
    const double R[4] = {806e3, 402e3, 200e3, 100e3}, HI[4] = {0, 10e3, 10e3, 0}, LO[4] = {10e3, 0, 0, 10e3};
    int worst = 0;
    for (int t = 0; t < trials; t++) {
        int bits = t % 16;
        double num = 0, den = 0;
        for (int i = 0; i < 4; i++) {
            int hi = bits >> i & 1;
            double g = 1.0 / (R[i] * U(0.01) + (hi ? HI[i] : LO[i]) * U(0.05));
            den += g;
            if (hi) num += g;
        }
        double v = 3.3 * num / den;
        v += leak_max * (2.0 * rand() / RAND_MAX - 1) / den;          /* leakage into the Thevenin resistance */
        v += 3.3 * 0.002 * (2.0 * rand() / RAND_MAX - 1);              /* sample-cap charge sharing, +-0.2 % FS */
        int code = (int)lround(4095.0 * v / 3.3) + (rand() % 21) - 10;
        if (code < 0) code = 0;
        if (code > 4095) code = 4095;
        mode_reading r = modesense_decode((uint16_t)code);
        if (r.bits < 0) { (*unknown)++; continue; }
        if (r.bits != bits) (*wrong)++;
        if (r.err > worst) worst = r.err;
    }
    return worst;
}

int main(void) {
    /* ---- MODE_SENSE: ideal codes, separation, decode with resistor tolerance + ADC noise ---- */
    /* physical model: 1 % sense resistors, 5 % strap resistors, pin leakage, ADC sample-cap charge sharing,
     * +-10 counts ADC noise (see the error budget in src/modesense.c) */
    int minsep = 99999;
    for (int a = 0; a < 16; a++)
        for (int b = a + 1; b < 16; b++) {
            int d = abs((int)modesense_expected(a) - (int)modesense_expected(b));
            if (d < minsep) minsep = d;
        }
    printf("mode_sense: min code separation %d counts (tolerance %d)\n", minsep, MODESENSE_TOL);
    CHECK(minsep == 218);
    CHECK(modesense_expected(0) == 0 && modesense_expected(15) > 4000);
    srand(1);
    int worst = 0;
    {   int wrong = 0, unknown = 0;
        wrong = 0; worst = sim(0.1e-6, 50000, &wrong, &unknown);
        printf("mode_sense typical (leak <= 0.1 uA): worst %d counts, %d unknown, %d wrong / 50000\n", worst, unknown, wrong);
        CHECK(wrong == 0 && unknown == 0);
        int w2 = 0, u2 = 0, worst2 = sim(1.0e-6, 50000, &w2, &u2);
        printf("mode_sense worst case (leak 1 uA): worst %d counts, %d unknown, %d wrong / 50000\n", worst2, u2, w2);
        CHECK(w2 == 0);                               /* UNKNOWN is allowed at the limits, a wrong mode is not */
        int w3 = 0, u3 = 0;
        sim(1.3e-6, 50000, &w3, &u3);                 /* 30 % over the leakage spec: still never wrong */
        printf("mode_sense margin (leak 1.3 uA): %d unknown, %d wrong / 50000\n", u3, w3);
        CHECK(w3 == 0);
    }
    CHECK(modesense_decode(modesense_expected(0x6)).mode == MODE_RUN);
    CHECK(modesense_decode(modesense_expected(0x3)).mode == MODE_PROM && modesense_decode(modesense_expected(0x3)).fwe == 0);
    CHECK(modesense_decode(modesense_expected(0xB)).mode == MODE_PROM && modesense_decode(modesense_expected(0xB)).fwe == 1);
    CHECK(modesense_decode(modesense_expected(0xE)).mode == MODE_UPRG);
    CHECK(modesense_decode(modesense_expected(0x8)).mode == MODE_UBOOT);
    CHECK(modesense_decode(modesense_expected(0xC)).mode == MODE_BOOT);
    CHECK(modesense_decode(modesense_expected(0x7)).mode == MODE_OTHER);
    uint16_t mid = (modesense_expected(0x3) + modesense_expected(0x4)) / 2;   /* between two codes */
    CHECK(modesense_decode(mid).bits == -1 && modesense_decode(mid).mode == MODE_UNKNOWN);

    /* ---- CRC32 (IEEE) ---- */
    CHECK(crc32_update(0, (const uint8_t *)"123456789", 9) == 0xCBF43926u);
    CHECK(crc32_update(crc32_update(0, (const uint8_t *)"1234", 4), (const uint8_t *)"56789", 5) == 0xCBF43926u);

    /* ---- hex helpers ---- */
    uint32_t v;
    uint8_t b[4];
    CHECK(parse_hex_u32("0x1F", &v) && v == 0x1F);
    CHECK(parse_hex_u32("FFFFF", &v) && v == 0xFFFFF);
    CHECK(!parse_hex_u32("123456789", &v) && !parse_hex_u32("12g", &v) && !parse_hex_u32("", &v));
    CHECK(parse_hex_bytes("a1B2", b, 4) == 2 && b[0] == 0xA1 && b[1] == 0xB2);
    CHECK(parse_hex_bytes("abc", b, 4) == -1 && parse_hex_bytes("0102030405", b, 4) == -1);

    /* ---- protocol ---- */
    proto_init(&OPS);
    cmd("ver"); CHECK(!strncmp(last(), "OK shdev", 8));
    cmd("status"); CHECK(!strcmp(last(), "OK mode=PROM"));
    cmd("bogus"); CHECK(!strncmp(last(), "ERR 9", 5));
    cmd("clk 6m"); CHECK(!strcmp(last(), "OK"));
    cmd("clk 7m"); CHECK(!strncmp(last(), "ERR 1", 5));
    cmd("read user 0 10"); CHECK(nout == 2 && !strncmp(outbuf[0], "D ", 2) && strstr(last(), "OK n=10 crc32="));
    cmd("read user FFFF0 20"); CHECK(!strncmp(last(), "ERR 8", 5));                 /* past 1 MB */
    cmd("read boot 1F00 100"); CHECK(!strncmp(last(), "OK", 2));
    cmd("read boot 1F00 101"); CHECK(!strncmp(last(), "ERR 8", 5));                 /* past 8 KB */
    cmd("read user 0 0"); CHECK(!strncmp(last(), "ERR 1", 5));
    cmd("read rom 0 10"); CHECK(!strncmp(last(), "ERR 1", 5));
    /* destructive ops need the arm token, expire after 30 s, erase is single-shot */
    cmd("erase user"); CHECK(!strncmp(last(), "ERR 3", 5) && called_erase == 0);
    cmd("arm please"); CHECK(!strncmp(last(), "ERR 1", 5));
    cmd("arm " ARM_TOKEN); CHECK(!strncmp(last(), "OK armed", 8));
    cmd("erase user"); CHECK(!strcmp(last(), "OK") && called_erase == 1);
    cmd("erase user"); CHECK(!strncmp(last(), "ERR 3", 5) && called_erase == 1);
    char pg[400] = "prog user 100 ";
    for (int i = 0; i < 128; i++) strcat(pg, i == 0 ? "aa" : i == 127 ? "55" : "ff");
    cmd(pg); CHECK(!strncmp(last(), "ERR 3", 5) && called_prog == 0);
    cmd("arm " ARM_TOKEN);
    cmd(pg); CHECK(!strcmp(last(), "OK") && called_prog == 1 && prog_addr == 0x100);
    char bad[400] = "prog user 101 ";
    strcat(bad, pg + 14);
    cmd(bad); CHECK(!strncmp(last(), "ERR 1", 5));                                 /* not 128-aligned */
    /* the first page turned the arm into a prog-only window for the user MAT: nothing else may use it */
    CHECK(proto_arm_state() == 2 && !proto_armed() && !proto_take_arm());
    cmd("erase user"); CHECK(!strncmp(last(), "ERR 3", 5) && called_erase == 1);
    cmd("jtag shift ir 4 03"); CHECK(!strncmp(last(), "ERR 3", 5));
    { char other[400] = "prog boot 100 "; strcat(other, pg + 14);
      cmd(other); CHECK(!strncmp(last(), "ERR 3", 5) && called_prog == 1); }       /* other MAT: not covered */
    now += ARM_WINDOW_MS - 1;
    cmd(pg); CHECK(!strcmp(last(), "OK") && called_prog == 2);                      /* same MAT: page extends it */
    now += ARM_WINDOW_MS - 1;
    cmd(pg); CHECK(!strcmp(last(), "OK") && called_prog == 3);
    { char fail[400] = "prog user 100 ";                                            /* a failing page ends the run */
      for (int i = 0; i < 128; i++) strcat(fail, "00");
      cmd(fail); CHECK(!strncmp(last(), "ERR 1", 5) && called_prog == 4 && proto_arm_state() == 0); }
    cmd(pg); CHECK(!strncmp(last(), "ERR 3", 5) && called_prog == 4);
    cmd("arm " ARM_TOKEN);
    cmd(pg); CHECK(!strcmp(last(), "OK") && called_prog == 5);
    now += ARM_WINDOW_MS + 1;
    cmd(pg); CHECK(!strncmp(last(), "ERR 3", 5) && called_prog == 5);               /* window expired */
    /* an expired arm stays expired when the millisecond counter wraps back into the window */
    cmd("arm " ARM_TOKEN);
    now += ARM_WINDOW_MS + 1;
    proto_poll();
    now -= ARM_WINDOW_MS + 1;
    cmd("erase user"); CHECK(!strncmp(last(), "ERR 3", 5) && called_erase == 1 && proto_arm_state() == 0);
    cmd("fstatus"); CHECK(!strcmp(last(), "OK 80"));
    cmd("aud read w 1000"); CHECK(!strcmp(last(), "OK 5678"));
    cmd("aud read l FFFF8000"); CHECK(!strcmp(last(), "OK 12345678"));
    cmd("aud read q 0"); CHECK(!strncmp(last(), "ERR 1", 5));
    cmd("aud write b 1000 1ff"); CHECK(!strncmp(last(), "ERR 1", 5));              /* value too wide */
    cmd("aud write b 1000 ff"); CHECK(!strcmp(last(), "OK"));
    cmd("jtag idcode"); CHECK(!strcmp(last(), "OK 001d200f"));
    cmd("jtag shift ir 4 0e"); CHECK(!strcmp(last(), "OK f1"));
    cmd("jtag shift dr 9 0102"); CHECK(!strcmp(last(), "OK fefd"));
    cmd("jtag shift dr 9 01"); CHECK(!strncmp(last(), "ERR 1", 5));
    /* IR allowlist: instruction = last 4 bits shifted in (TS0..TS3) */
    { uint8_t ir[4] = {0xff, 0xff, 0xff, 0xef}; CHECK(jtag_ir_code(32, ir) == JTAG_IR_IDCODE);
      ir[3] = 0x0f; CHECK(jtag_ir_code(32, ir) == 0x0); ir[3] = 0x3f; CHECK(jtag_ir_code(32, ir) == 0x3); }
    CHECK(jtag_ir_safe(0xE) && jtag_ir_safe(0xF) && jtag_ir_safe(0x4));
    CHECK(!jtag_ir_safe(0x0) && !jtag_ir_safe(0x2) && !jtag_ir_safe(0x3) && !jtag_ir_safe(0xA));
    cmd("jtag shift ir 32 ffffffef"); CHECK(!strcmp(last(), "OK 00000010"));     /* IDCODE: allowed */
    cmd("jtag shift ir 32 ffffff0f"); CHECK(!strncmp(last(), "ERR 3", 5));         /* EXTEST: needs arm */
    cmd("jtag shift ir 4 02"); CHECK(!strncmp(last(), "ERR 3", 5));                /* CLAMP */
    cmd("jtag shift ir 4 03"); CHECK(!strncmp(last(), "ERR 3", 5));                /* HIGHZ */
    cmd("jtag shift ir 3 07"); CHECK(!strncmp(last(), "ERR 1", 5));                /* < 4 bits: ambiguous */
    cmd("arm " ARM_TOKEN);
    cmd("jtag shift ir 4 03"); CHECK(!strncmp(last(), "OK", 2));                   /* armed: allowed */
    cmd("jtag shift ir 4 03"); CHECK(!strncmp(last(), "ERR 3", 5));                /* ...once per arm */
    cmd("jtag shift dr 32 00000000"); CHECK(!strncmp(last(), "OK", 2));            /* DR shifts never gated */
    cmd("arm " ARM_TOKEN);
    cmd("jtag shift ir 4 0e"); CHECK(!strncmp(last(), "OK", 2) && proto_arm_state() == 1);   /* safe IR keeps it */
    proto_disarm(); CHECK(proto_arm_state() == 0);
    /* a known command with the wrong argument count is ERR 1, not "unknown command" */
    cmd("reset 1 2"); CHECK(!strncmp(last(), "ERR 1", 5));
    cmd("aud"); CHECK(!strncmp(last(), "ERR 1", 5));
    cmd("jtag"); CHECK(!strncmp(last(), "ERR 1", 5));
    cmd("jtag shift"); CHECK(!strncmp(last(), "ERR 1", 5));
    /* new error texts exist */
    CHECK(strstr(proto_err_text(E_BUSY), "busy") && strstr(proto_err_text(E_LATCH), "reset") &&
          strstr(proto_err_text(E_FLOAT), "floating"));
    cmd("baud 115200"); CHECK(!strcmp(last(), "OK"));
    cmd("baud 12"); CHECK(!strncmp(last(), "ERR 1", 5));
    char longl[PROTO_MAXLINE + 10];
    memset(longl, 'a', sizeof longl - 1); longl[sizeof longl - 1] = 0;
    cmd(longl); CHECK(!strncmp(last(), "ERR 1", 5));

    printf(fails ? "%d FAILED\n" : "all host tests passed\n", fails);
    return fails != 0;
}
