/* WebAssembly driver: runs the firmware's main() in the page (Asyncify lets its endless loop sleep and return to
 * the browser), and exposes the simulated world to web/index.html. Build with sim/build_wasm.sh. */
#include <emscripten.h>
#include "sim.h"

EM_JS(void, js_line, (const char *s), { if (Module.onLine) Module.onLine(UTF8ToString(s)); });

static int halted;                     /* set when the page replaces this instance (power cycle) */

void sim_platform_sleep_ms(double ms) {
    emscripten_sleep(ms < 0 ? 0 : (unsigned)ms);
    while (halted) emscripten_sleep(3600000);
}
void sim_platform_yield(void) {}
static void on_line(const char *s) { js_line(s); }

/* Never returns: call it without awaiting. Everything else below may be called while it sleeps. */
EMSCRIPTEN_KEEPALIVE void sim_boot(int switches) {
    sim_set_realtime(true);
    sim_on_line(on_line);
    sim_set_switches(switches);
    sim_power_on();
    fw_main();
}
EMSCRIPTEN_KEEPALIVE void w_halt(void) { halted = 1; }
EMSCRIPTEN_KEEPALIVE void w_send(const char *line) { sim_host_send(line); }
EMSCRIPTEN_KEEPALIVE void w_attach(int on) { sim_host_attach(on); }
EMSCRIPTEN_KEEPALIVE void w_switches(int bits) { sim_set_switches(bits); }
EMSCRIPTEN_KEEPALIVE void w_fault(int kind, int index, int on) { sim_set_fault(kind, index, on); }
EMSCRIPTEN_KEEPALIVE void w_slowdown(double factor) { sim_set_bus_slowdown(factor); }
EMSCRIPTEN_KEEPALIVE void w_button(void) { sim_press_reset_button(); }
EMSCRIPTEN_KEEPALIVE const char *w_state(void) { return sim_state_json(); }
EMSCRIPTEN_KEEPALIVE const char *w_wave(unsigned since, int max) { return sim_wave_json(since, max); }
EMSCRIPTEN_KEEPALIVE unsigned char *w_flash(int mat) { return sim_flash(mat); }
