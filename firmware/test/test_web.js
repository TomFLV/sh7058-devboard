// Offline test of web/index.html: loads the page script in a minimal fake DOM and exercises the control-port
// logic (one command per line, disconnect, resynchronisation) and the dump plausibility checks.
// Run: node test/test_web.js
const fs = require("fs"), vm = require("vm"), path = require("path");
const html = fs.readFileSync(path.join(__dirname, "..", "web", "index.html"), "utf8");
const src = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)].map(m => m[1]).join("\n");
const els = {};
const el = () => ({ style: {}, className: "", textContent: "", innerHTML: "", value: "", files: [], childNodes: [], disabled: false,
  hidden: false, dataset: {}, classList: { toggle() { return false; }, add() {}, remove() {} },
  appendChild() {}, removeChild() {}, addEventListener() {}, scrollTop: 0, scrollHeight: 0, checked: false });
const sandbox = {
  document: { getElementById: id => els[id] || (els[id] = el()), createElement: el, createTextNode: t => ({ textContent: t }),
              querySelectorAll: () => [], querySelector: () => null, body: el(), head: el() },
  location: { search: "" }, URLSearchParams,
  navigator: {}, performance, setTimeout, setInterval: () => 0, clearInterval: () => {}, console, TextEncoder, TextDecoder,
  crypto: globalThis.crypto, prompt: () => null, alert: () => {}, URL, Blob,
};
sandbox.window = sandbox;
vm.createContext(sandbox);
vm.runInContext(src + "\n;globalThis.__t = { ctl, assess, deadAddressLines, esc, readiness, ready };", sandbox);
const { ctl, assess, deadAddressLines, esc, readiness, ready } = sandbox.__t;
let fails = 0;
const check = (c, what) => { if (!c) { console.log("FAIL " + what); fails++; } };

// --- dump checks
const rnd = (() => { let s = 12345; return () => (s = (s * 1103515245 + 12345) >>> 0) >>> 24; })();
const real = Uint8Array.from({ length: 4096 }, rnd);
check(deadAddressLines(real).length === 0, "random image has no dead address line");
const rep = new Uint8Array(4096); rep.set(real.subarray(0, 2048)); rep.set(real.subarray(0, 2048), 2048);
check(JSON.stringify(deadAddressLines(rep)) === "[11]", "A11 dead when halves repeat");
const a3 = Uint8Array.from({ length: 4096 }, (_, i) => real[i & ~8]);
check(JSON.stringify(deadAddressLines(a3)) === "[3]", "A3 stuck");
check(assess(rep).some(r => r.includes("A11")), "assess reports the address line");
check(assess(real).length === 0, "real image passes");
check(assess(new Uint8Array(4096).fill(0xFF)).length === 1, "blank image: one reason, no address-line noise");
check(esc('<img src=x onerror="a()">&\'') === "&lt;img src=x onerror=&quot;a()&quot;&gt;&amp;&#39;", "esc");

// --- readiness lists: what the buttons follow
const st = o => Object.assign({ mode: "PROM", bits: "0011", latched: "0011", fwe: "0", clk: "6000000", ready_in_ms: "0" }, o);
check(ready("dump", st({})) && !ready("write", st({})) && !ready("debug", st({})), "PROM + FWE low: dump only");
check(!ready("dump", st({ fwe: "1", bits: "1011", latched: "1011" })) && ready("write", st({ fwe: "1", bits: "1011", latched: "1011" })), "PROM + FWE high: write only");
check(!ready("dump", st({ clk: "10000000" })) && !ready("dump", st({ latched: "0110" })) && !ready("dump", st({ ready_in_ms: "300" })), "dump needs 6 MHz, a latched mode and a settled reset");
check(!ready("dump", null) && !ready("write", null) && !ready("debug", null) && readiness("dump", null).length === 6, "nothing is ready when disconnected");
check(ready("debug", st({ mode: "RUN", bits: "0110", latched: "0110", clk: "10000000" })) && !ready("debug", st({ mode: "RUN", bits: "0110", latched: "0110", clk: "0" })), "debug needs a CPU mode and a running clock");
check(!ready("dump", st({ bits: "????", latched: "????" })), "unreadable switches are never ready");

// --- control port
(async () => {
  const sent = [];
  ctl.writer = { write: async b => { sent.push(new TextDecoder().decode(b)); } };
  ctl.dirty = false;
  let p = ctl.cmd("ver", null, true);
  await new Promise(r => setTimeout(r, 10));
  check(sent.length === 1 && sent[0] === "ver\n", "command sent");
  ctl.onLine("OK shdev");
  check((await p).final === "OK shdev", "reply resolves the command");

  // a control character is refused before anything is written
  let err = null;
  try { await ctl.cmd("ver\nerase user", null, true); } catch (e) { err = e; }
  check(err && sent.length === 1, "multi-line command refused, nothing sent");

  // disconnect mid-command: the promise rejects and the queue keeps working
  p = ctl.cmd("read user 0 20", () => {}, true);
  await new Promise(r => setTimeout(r, 10));
  ctl.fail(new Error("control port disconnected"));
  err = null;
  try { await p; } catch (e) { err = e; }
  check(err && /disconnected/.test(err.message) && ctl.dirty && ctl.pending === null, "pending command rejected on disconnect");

  // late output of the abandoned command is discarded, not taken as the next reply
  ctl.onLine("D 00000000 ff");
  ctl.onLine("OK n=20 crc32=0");
  const t0 = performance.now();
  p = ctl.cmd("status", null, true);
  await new Promise(r => setTimeout(r, 50));
  check(sent.length === 2, "next command waits for the line to go quiet");
  await new Promise(r => setTimeout(r, 700));
  check(sent.length === 3 && sent[2] === "status\n" && !ctl.dirty, "then it is sent");
  ctl.onLine("OK mode=RUN");
  check((await p).final === "OK mode=RUN" && performance.now() - t0 >= 450, "and gets its own reply");

  console.log(fails ? fails + " FAILED" : "all web tests passed");
  process.exit(fails ? 1 : 0);
})();
