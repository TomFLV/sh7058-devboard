/* End-to-end test: the unmodified firmware (main.c, board.c, prom.c, aud.c, clk.c, proto.c ...) runs against the
 * simulated board and SH7058 in ../sim, and this file plays the PC. The firmware runs as a coroutine: it gets
 * the CPU while the test waits for a reply and hands it back from its USB yield point. Linux/glibc (ucontext).
 * Build: see run_tests.sh. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include "sim.h"
#include "crc32.h"
#include "proto.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s   [last: %s]\n", __FILE__, __LINE__, #c, final); fails++; } } while (0)

static ucontext_t test_ctx, fw_ctx;
static char fw_stack[1 << 20];
static bool waiting, got_final;
static char final[512];
static uint8_t *cap;                   /* capture buffer for D lines */
static uint32_t cap_n, cap_max;
static long yields_left;               /* stop waiting after this many firmware yields (-1 = no limit) */

void sim_platform_sleep_ms(double ms) { (void)ms; }
void sim_platform_yield(void) {
    if (waiting && (got_final || (yields_left >= 0 && yields_left-- == 0))) swapcontext(&fw_ctx, &test_ctx);
}
static void fw_entry(void) { fw_main(); }

static void on_line(const char *s) {
    if (!strncmp(s, "D ", 2)) {
        const char *h = strchr(s + 2, ' ');
        for (h = h ? h + 1 : ""; h[0] && h[1] && cap && cap_n < cap_max; h += 2) {
            unsigned v;
            sscanf(h, "%2x", &v);
            cap[cap_n++] = (uint8_t)v;
        }
    } else if (!strncmp(s, "OK", 2) || !strncmp(s, "ERR", 3)) {
        snprintf(final, sizeof final, "%s", s);
        got_final = true;
    }
}

static void run_fw(long max_yields) {  /* give the firmware the CPU until a reply arrives or the budget ends */
    waiting = true;
    yields_left = max_yields;
    swapcontext(&test_ctx, &fw_ctx);
    waiting = false;
}
static void idle_ms(int ms) { got_final = false; run_fw(ms); }        /* an idle firmware yield = 1 ms */

/* Send one command and return its final line. ERR 11 (SH7058 still leaving reset) is retried, as the hosts do. */
static const char *cmd(const char *line) {
    for (int tries = 0; tries < 40; tries++) {
        got_final = false;
        final[0] = 0;
        cap_n = 0;
        sim_host_send(line);
        run_fw(-1);
        if (strncmp(final, "ERR 11", 6)) break;
        idle_ms(100);
    }
    return final;
}
static bool ok(const char *line) { return !strncmp(cmd(line), "OK", 2); }
static bool err(const char *line, int code) { char e[16]; snprintf(e, sizeof e, "ERR %d ", code); return !strncmp(cmd(line), e, strlen(e)); }
static void set_mode(int bits) { sim_set_switches(bits); CHECK(ok("reset")); }
static void arm(void) { CHECK(ok("arm " ARM_TOKEN)); }
static bool bus_released(void) {       /* A0-A19 and D0-D7 are inputs again */
    unsigned long long dir = 0;
    const char *p = strstr(sim_state_json(), "\"dir\":\"");
    if (p) sscanf(p + 7, "%llx", &dir);
    return (dir & 0xFFFFFFFull) == 0;
}

static uint8_t buf[SIM_USER_MAT], golden[SIM_USER_MAT];

int main(void) {
    sim_set_realtime(false);
    sim_set_bus_slowdown(0);
    sim_on_line(on_line);
    sim_set_switches(0x3);                         /* programmer mode, FWE low */
    sim_power_on();
    sim_host_attach(true);
    getcontext(&fw_ctx);
    fw_ctx.uc_stack.ss_sp = fw_stack;
    fw_ctx.uc_stack.ss_size = sizeof fw_stack;
    fw_ctx.uc_link = NULL;
    makecontext(&fw_ctx, fw_entry, 0);
    cap = buf; cap_max = sizeof buf;
    memcpy(golden, sim_flash(0), SIM_USER_MAT);

    /* ---- boot in programmer mode: status, then a full 1 MB dump through prom.c, byte for byte ---- */
    CHECK(!strncmp(cmd("ver"), "OK shdev", 8));
    CHECK(strstr(cmd("status"), "mode=PROM") && strstr(final, "fwe=0") && strstr(final, "clk=6000000") && strstr(final, "latched=0011"));
    CHECK(ok("read user 0 100000"));
    CHECK(cap_n == SIM_USER_MAT && !memcmp(buf, golden, SIM_USER_MAT));
    { char want[40]; snprintf(want, sizeof want, "crc32=%08lx", (unsigned long)crc32_update(0, golden, SIM_USER_MAT)); CHECK(strstr(final, want)); }
    CHECK(bus_released());
    CHECK(ok("read boot 0 2000") && cap_n == SIM_BOOT_MAT && !memcmp(buf, sim_flash(1), SIM_BOOT_MAT));
    CHECK(ok("read user ffff0 10") && cap_n == 16 && !memcmp(buf, golden + 0xFFFF0, 16));
    CHECK(err("read user ffff0 11", 8));
    CHECK(ok("fstatus"));

    /* ---- flash is protected with FWE low: nothing reaches the chip ---- */
    arm();
    CHECK(err("erase user", 2) && !memcmp(sim_flash(0), golden, SIM_USER_MAT));
    { char pg[300] = "prog user 0 "; for (int i = 0; i < 128; i++) strcat(pg, "00");
      arm(); CHECK(err(pg, 2) && !memcmp(sim_flash(0), golden, SIM_USER_MAT)); }

    /* ---- an open address ball: the dump repeats (the hosts' dead-address-line check is for this) ---- */
    sim_set_fault(SIM_FAULT_ADDR_OPEN, 19, true);
    CHECK(ok("read user 80000 40") && cap_n == 64 && !memcmp(buf, golden, 64));
    sim_set_fault(SIM_FAULT_ADDR_OPEN, 19, false);

    /* ---- an open data ball, and no +5V: the floating-bus check refuses, the bus is released ---- */
    sim_set_fault(SIM_FAULT_DATA_OPEN, 3, true);
    CHECK(err("read user 0 100", 13) && bus_released());
    sim_set_fault(SIM_FAULT_DATA_OPEN, 3, false);
    CHECK(ok("read user 0 100"));
    sim_set_fault(SIM_FAULT_NO_5V, 0, true);
    CHECK(err("read user 0 100", 13) && bus_released());
    sim_set_fault(SIM_FAULT_NO_5V, 0, false);
    CHECK(ok("reset") && ok("read user 0 100") && !memcmp(buf, golden, 0x100));

    /* ---- switches moved without a reset: refused until the mode is latched again ---- */
    sim_set_switches(0x6);
    idle_ms(5);
    CHECK(err("read user 0 100", 12) || err("read user 0 100", 2));
    sim_set_switches(0x3);
    idle_ms(1200);                                  /* auto clock notices and re-latches by itself */
    CHECK(ok("read user 0 100"));

    /* ---- the PC stops reading in the middle of a dump: the firmware gives up and releases the bus ---- */
    got_final = false; final[0] = 0; cap_n = 0;
    sim_host_send("read user 0 100000");
    run_fw(200);                                    /* partway through */
    CHECK(cap_n > 0 && cap_n < SIM_USER_MAT && !bus_released());
    sim_set_fault(SIM_FAULT_HOST_STALL, 0, true);
    run_fw(4000);                                   /* > 2 s of nothing accepted */
    CHECK(bus_released());
    sim_set_fault(SIM_FAULT_HOST_STALL, 0, false);
    CHECK(strstr(cmd("status"), "mode=PROM"));      /* and it answers the next command */

    /* ---- writing: FWE high, armed. Erase, program one page, read it back with FWE low ---- */
    set_mode(0xB);
    CHECK(strstr(cmd("status"), "fwe=1"));
    CHECK(err("read user 0 100", 2));               /* reads are refused while the flash is writable */
    CHECK(err("erase user", 3) && !memcmp(sim_flash(0), golden, SIM_USER_MAT));     /* not armed */
    arm();
    CHECK(ok("erase user"));
    { int ff = 1; for (int i = 0; i < SIM_USER_MAT; i++) if (sim_flash(0)[i] != 0xFF) { ff = 0; break; } CHECK(ff); }
    CHECK(err("erase boot", 3));                    /* the arm was used up */
    { char pg[300] = "prog user 1000 "; for (int i = 0; i < 128; i++) sprintf(pg + strlen(pg), "%02x", i ^ 0x5A);
      CHECK(err(pg, 3));
      arm(); CHECK(ok(pg)); CHECK(ok(pg)); }        /* second page rides the prog-only window */
    CHECK(err("erase boot", 3));                    /* ...which erase cannot use */
    set_mode(0x3);
    CHECK(ok("read user 1000 80") && cap_n == 128);
    { int same = 1; for (int i = 0; i < 128; i++) if (buf[i] != (uint8_t)(i ^ 0x5A)) same = 0; CHECK(same); }
    CHECK(ok("read user 0 40") && buf[0] == 0xFF && buf[63] == 0xFF);
    memcpy(sim_flash(0), golden, SIM_USER_MAT);     /* put the image back for the debug tests */

    /* ---- run mode: AUD RAM monitor and JTAG ---- */
    set_mode(0x6);
    CHECK(strstr(cmd("status"), "mode=RUN") && strstr(final, "clk=10000000"));
    CHECK(err("read user 0 100", 2));
    CHECK(!strcmp(cmd("aud read l 0"), "OK 00008d0e"));              /* reset vector, big-endian */
    CHECK(!strcmp(cmd("aud read w 4"), "OK ffff") && !strcmp(cmd("aud read b 7"), "OK 00"));
    CHECK(ok("aud write l ffff8000 12345678") && !strcmp(cmd("aud read l ffff8000"), "OK 12345678"));
    CHECK(!strcmp(cmd("aud read b ffff8001"), "OK 34") && !strcmp(cmd("aud read w ffff8002"), "OK 5678"));
    CHECK(err("aud read l 200000", 10));                             /* outside flash/RAM: bus error */
    CHECK(err("aud read l 1", 1));                                   /* misaligned */
    CHECK(ok("aud reset"));
    CHECK(!strcmp(cmd("jtag idcode"), "OK 001d200f"));
    CHECK(err("jtag shift ir 4 03", 3));                             /* HIGHZ: needs an arm */
    CHECK(ok("jtag shift ir 4 0e") && !strcmp(cmd("jtag shift dr 32 00000000"), "OK 0f201d00"));

    /* ---- FWE high with the CPU running (mode 6): resets and pokes are guarded ---- */
    sim_set_switches(0xE);
    idle_ms(1200);
    CHECK(strstr(cmd("status"), "reset_risky=1"));
    CHECK(err("reset", 3) && err("clk 10m", 3));
    arm();
    CHECK(ok("reset"));
    CHECK(strstr(cmd("status"), "mode=UPRG") && strstr(final, "latched=1110"));
    CHECK(ok("aud read l ffff8000"));
    CHECK(err("aud write l ffff8000 0", 3));
    arm();
    CHECK(ok("aud write l ffff8000 0") && err("aud write l ffff8000 1", 3));        /* one arm, one write */

    /* ---- board RESET button: the firmware cannot see it, but the latched mode is still right ---- */
    sim_set_switches(0x6);
    arm();
    CHECK(ok("reset"));
    sim_press_reset_button();
    idle_ms(700);
    CHECK(!strcmp(cmd("jtag idcode"), "OK 001d200f"));

    printf(fails ? "%d FAILED\n" : "all simulator tests passed\n", fails);
    return fails != 0;
}
