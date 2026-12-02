/* Host unit tests for the hardware-free parts: MODE_SENSE decoder, CRC32, protocol parser.
 * Build: cc -I../src -DSHDEV_FW_VERSION='"test"' test_host.c ../src/{modesense,proto,crc32}.c -lm */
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

int main(void) {
    /* ---- MODE_SENSE: ideal codes, separation, decode with resistor tolerance + ADC noise ---- */
    /* physical model: 1 % sense resistors, 5 % strap resistors, +-10 counts ADC noise */
    const double R[4] = {806e3, 402e3, 200e3, 100e3}, HI[4] = {0, 10e3, 10e3, 0}, LO[4] = {10e3, 0, 0, 10e3};
    int minsep = 99999;
    for (int a = 0; a < 16; a++)
        for (int b = a + 1; b < 16; b++) {
            int d = abs((int)modesense_expected(a) - (int)modesense_expected(b));
            if (d < minsep) minsep = d;
        }
    printf("mode_sense: min code separation %d counts (tolerance %d)\n", minsep, MODESENSE_TOL);
    CHECK(minsep > 2 * MODESENSE_TOL);
    CHECK(modesense_expected(0) == 0 && modesense_expected(15) > 4000);
    srand(1);
    int worst = 0;
#define U(x) (1 + (x) * (2.0 * rand() / RAND_MAX - 1))
    for (int trial = 0; trial < 50000; trial++) {
        int bits = trial % 16;
        double num = 0, den = 0;
        for (int i = 0; i < 4; i++) {
            int hi = bits >> i & 1;
            double g = 1.0 / (R[i] * U(0.01) + (hi ? HI[i] : LO[i]) * U(0.05));
            den += g;
            if (hi) num += g;
        }
        int code = (int)lround(4095.0 * num / den) + (rand() % 21) - 10;
        if (code < 0) code = 0;
        if (code > 4095) code = 4095;
        mode_reading r = modesense_decode((uint16_t)code);
        if (r.err > worst) worst = r.err;
        CHECK(r.bits == bits);
        if (r.bits != bits) break;
    }
    printf("mode_sense: worst-case decode error %d counts over 50000 trials\n", worst);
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
    now += ARM_WINDOW_MS + 1;
    cmd(pg); CHECK(!strncmp(last(), "ERR 3", 5) && called_prog == 1);               /* arm expired */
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
    cmd("baud 115200"); CHECK(!strcmp(last(), "OK"));
    cmd("baud 12"); CHECK(!strncmp(last(), "ERR 1", 5));
    char longl[PROTO_MAXLINE + 10];
    memset(longl, 'a', sizeof longl - 1); longl[sizeof longl - 1] = 0;
    cmd(longl); CHECK(!strncmp(last(), "ERR 1", 5));

    printf(fails ? "%d FAILED\n" : "all host tests passed\n", fails);
    return fails != 0;
}
