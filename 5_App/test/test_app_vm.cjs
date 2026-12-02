/* Tests of the bench page's transport (emount-bench.html) in a Node VM, without a browser or a board: the DOM, the
 * serial port and the clock are simulated. Each block pins one expected behaviour of the transport, the
 * resynchronisation, the log and the frame decoding; then the recording of a lens (CAPTURE, PROTOCOL.md § 3.2): the
 * dump, the wizard, its file.
 * Usage: node test_app_vm.cjs <directory of the lens traces> <7_Docs/RECORDING.md>
 * Run by 5_App/run.sh, which passes the two arguments. */
const fs = require('fs'), vm = require('vm'), path = require('path'), assert = require('assert');
if (process.argv.length !== 4) { console.error('usage: node test_app_vm.cjs <directory of the lens traces> <7_Docs/RECORDING.md>'); process.exit(2); }
const traces = process.argv[2], recordingDoc = process.argv[3];
const html = fs.readFileSync(path.join(__dirname, '..', 'emount-bench.html'), 'utf8');
const source = html.match(/<script>([\s\S]*?)<\/script>/)[1];
/* The page speaks French or English (the browser's language, else the choice kept). This suite tests the transport,
   not the translation (test_app.js covers it): the language is set to French through navigator.language, without
   localStorage (the page works without it), and the expected texts are the French ones. Only the log.timeout block
   also plays English (setup('en-US')): a command's deadline is shown in the language's number format.
   clock: a simulated clock ({ now: <ms> }) for the page's Date and timers, moved by advance(); without it, the real Date
   and timers fired by hand (expire, fireSleeps). */
const fakeDate = clock => class extends Date { constructor(...a) { super(...(a.length ? a : [clock.now])); } static now() { return clock.now; } };
function setup(language = 'fr-FR', clock = null) {
  let id = 0; const timers = new Map(), elements = new Map();
  const el = () => ({ textContent: '', value: '', checked: true, disabled: false, hidden: false, style: {}, classList: { add() {}, remove() {} }, addEventListener() {}, querySelector() { return el(); }, appendChild() {}, removeChild() {}, childElementCount: 0, click() {}, innerHTML: '' });
  const c = vm.createContext({ console, TextEncoder, TextDecoder, Date: clock ? fakeDate(clock) : Date, Blob, URL, navigator: { language }, confirm: () => true, Map, Set, Promise,
    document: { documentElement: { lang: '' }, getElementById(k) { if (!elements.has(k)) elements.set(k, el()); return elements.get(k); }, createElement: el, querySelectorAll: () => [], addEventListener() {} },
    setTimeout(fn, ms) { timers.set(++id, { fn, ms, due: clock ? clock.now + ms : undefined }); return id; }, clearTimeout(i) { timers.delete(i); }, setInterval() { return ++id; }, clearInterval() {} });
  vm.runInContext(source, c); return { c, timers, elements, clock, run: s => vm.runInContext(s, c) };
}
/* the simulated clock moves by ms, firing on the way each timer that falls due, in order */
async function advance(s, ms) {
  const end = s.clock.now + ms;
  for (;;) {
    const t = [...s.timers.entries()].filter(([k, v]) => v.due <= end).sort((a, b) => a[1].due - b[1].due)[0];
    if (!t) break;
    s.clock.now = Math.max(s.clock.now, t[1].due); s.timers.delete(t[0]); t[1].fn(); await flush();
  }
  s.clock.now = end; await flush();
}
async function flush() { for (let i = 0; i < 12; i++) await Promise.resolve(); }
function expire(s) { const t = [...s.timers.entries()].find(([k, v]) => v.ms === 3000 || v.ms === 800); assert(t, 'a timeout armed'); s.timers.delete(t[0]); t[1].fn(); }
/* fires the short timers (sleeps) until none is left, without touching the command timeouts */
async function fireSleeps(s) { for (let n = 0; n < 50; n++) { const t = [...s.timers.entries()].find(([k, v]) => v.ms < 800); if (!t) break; s.timers.delete(t[0]); t[1].fn(); await flush(); } }
const wait = ms => new Promise(r => global.setTimeout(r, ms));
/* a promise of the transport, or undefined after 50 ms: a test never hangs (node would exit with 0, without a verdict) */
const got = p => Promise.race([p, wait(50)]);
/* after a timeout, the transport sends `v` before the next command; this answers it with the board's version (1.3),
   then lets the required silence pass */
async function answerSync(s) { s.run("onLine('1.3')"); await wait(110); await fireSleeps(s); await flush(); }
let fails = 0; const check = (c, m) => { console.log((c ? '  ok   ' : '  FAIL ') + m); if (!c) fails++; };
(async () => {
  { /* a reply that arrives during the write itself is received: the wait is set up before the write */
    const s = setup(); s.run("writer={write:async()=>onLine('1.3')}");
    check(await s.run("ask('v',true)") === '1.3', 'immediate reply received (wait set up before the write)'); }
  { /* one request in flight at a time: the second goes out only once the first is served, and each gets its own reply */
    const s = setup(); s.run("globalThis.sent=[]; writer={write:async b=>sent.push(new TextDecoder().decode(b))}");
    const a = s.run("ask('f',true)"), b = s.run("ask('e',true)"); await flush();
    check(s.run('sent.length') === 1, 'two requests: only one in flight');
    s.run("onLine('123')"); check(await a === '123', 'f served'); await flush();
    check(s.run('sent.length') === 2, 'e goes out after f'); s.run("onLine('n')"); check(await b === 'n', 'e served'); }
  { /* f times out, and its late reply "16384" is never taken for the reply to e: after a timeout the transport
       resynchronises (`v` -> 1.3, then silence) before e goes out. */
    const s = setup(); s.run("globalThis.sent=[]; writer={write:async b=>sent.push(new TextDecoder().decode(b))}"); const a = s.run("ask('f',true)"); await flush(); expire(s); check(await a === null, 'timeout of f -> null');
    const b = s.run("ask('e',true)"); await flush();
    check(s.run('sent.length') === 2 && s.run('sent[1]') === 'v\n', 'after a timeout, a resynchronisation `v` goes out before e');
    s.run("onLine('16384')"); await flush();
    check(s.run("waiter!==null&&waiter.cmd==='v'"), 'the late 16384 is ignored (invalid form for v), the resynchronisation still waits');
    await answerSync(s);
    check(s.run('sent.length') === 3 && s.run('sent[2]') === 'e\n', '1.3 received then silence -> e goes out');
    s.run("onLine('n')"); check(await b === 'n', 'then the real reply n reaches e'); }
  { /* two gotos of the same reply form: f20000 expires, and its late "ok" never serves f21000 */
    const s = setup(); s.run("globalThis.sent=[]; writer={write:async b=>sent.push(new TextDecoder().decode(b))}"); const a = s.run("ask('f20000',true)"); await flush(); expire(s); check(await a === null, 'f20000 expires');
    const b = s.run("ask('f21000',true)"); await flush(); s.run("onLine('ok')"); await flush();
    check(s.run("waiter!==null&&waiter.cmd==='v'") && s.run("sent.indexOf('f21000\\n')") === -1, 'the late ok of f20000 is ignored, f21000 has not gone out yet');
    await answerSync(s);
    check(s.run("sent[sent.length-1]") === 'f21000\n', 'f21000 goes out after the resynchronisation');
    s.run("onLine('ok')"); check(await b === 'ok', 'and receives ITS ok'); }
  { /* a board mute during the resynchronisation: a command never goes out on an unsynchronised channel, where it could
       receive the late reply of another command. e returns null without going out, the queue is not blocked, and the
       resynchronisation is retried before the next command. */
    const s = setup(); s.run("globalThis.sent=[]; writer={write:async b=>sent.push(new TextDecoder().decode(b))}"); const a = s.run("ask('f',true)"); await flush(); expire(s); await a;
    const b = s.run("ask('e',true)"); await flush(); expire(s); await flush(); expire(s); await flush(); expire(s); await flush();
    check(s.run("sent.filter(x=>x==='v\\n').length") === 3 && s.run("sent.indexOf('e\\n')") === -1, '3 `v` without reply -> e does not go out (' + s.run("sent.join('|')").replace(/\n/g, '') + ')');
    check(await got(b) === null, 'e not sent -> null, the queue is not blocked');
    const c = s.run("ask('f',true)"); await flush();
    check(s.run("sent.filter(x=>x==='v\\n').length") === 4 && s.run("sent[sent.length-1]") === 'v\n', 'the next command (f) retries the resynchronisation before going out');
    await answerSync(s);
    check(s.run("sent[sent.length-1]") === 'f\n', 'resynchronised, f goes out');
    s.run("onLine('16384')"); check(await got(c) === '16384', 'and receives its reply'); }
  { /* the write of f fails after its deadline: its failure never clears the wait of the next command (the `v` of the
       resynchronisation), whose deadline would then find nothing and leave the pump suspended. */
    const s = setup(); s.run("globalThis.sent=[]; globalThis.rej=null; writer={write:b=>{ const c=new TextDecoder().decode(b); sent.push(c); return c==='f\\n'?new Promise((r,j)=>{ rej=j; }):Promise.resolve(); }}");
    const a = s.run("ask('f',true)"); await flush(); expire(s); check(await got(a) === null, 'f expires, its write still in progress');
    const b = s.run("ask('e',true)"); await flush();
    check(s.run("waiter!==null&&waiter.cmd==='v'"), 'the resynchronisation v waits for its reply');
    s.run("rej(new Error('ecriture bloquee'))"); await flush();
    check(s.run("waiter!==null&&waiter.cmd==='v'"), 'the failed write of f does not clear the wait of v');
    await answerSync(s);
    check(s.run("sent[sent.length-1]") === 'e\n', 'the pump goes on: e goes out');
    s.run("onLine('n')"); check(await got(b) === 'n', 'and receives its reply'); }
  { /* under a sustained log (LOG ON/ALL), the "*" lines do not hold the resynchronisation silence open, and no cap
       sends the command without its silence: PROTOCOL.md § 6, `v`, then 100 ms without a reply line. */
    const s = setup(); s.run("globalThis.sent=[]; writer={write:async b=>sent.push(new TextDecoder().decode(b))}");
    const a = s.run("ask('f',true)"); await flush(); expire(s); await a;
    const b = s.run("ask('e',true)"); await flush();
    s.run("onLine('1.3')"); await flush();
    const logLine = () => s.run("onLine('* lens pos=5')");
    logLine(); await fireSleeps(s);                                         /* 50 waits fire, far less than 100 real ms after 1.3 */
    check(s.run("sent[sent.length-1]") === 'v\n', 'less than 100 ms after 1.3, e has not gone out (no cap that overrides the silence)');
    for (let n = 0; n < 25 && s.run("sent[sent.length-1]") !== 'e\n'; n++) { logLine(); await wait(20); await fireSleeps(s); } /* a log at about 50 lines/s, no reply, 500 ms at most */
    check(s.run("sent[sent.length-1]") === 'e\n', 'under a sustained log, e goes out after 100 ms without a reply line');
    s.run("onLine('n')"); check(await Promise.race([b, wait(50)]) === 'n', 'and receives its reply'); }
  { /* `q` has a reply form: a line that arrives during its wait and does not match it (a late "16384" of f, for
       instance) is not taken for its reply */
    const s = setup(); s.run("globalThis.sent=[]; writer={write:async b=>sent.push(new TextDecoder().decode(b))}");
    const q = s.run("ask('q',true)"); await flush();
    s.run("onLine('16384')"); await flush();
    check(s.run("waiter!==null&&waiter.cmd==='q'"), 'a line out of form (16384) is not the reply to q');
    s.run("onLine('er busy boot')"); check(await Promise.race([q, wait(50)]) === 'er busy boot', 'q receives its PROTOCOL.md reply (er busy boot)'); }
  { /* "Stop" does not wait behind the requests of the poll's queue: q goes ahead of them, waits for the request in
       flight, and after a deadline respects the resynchronisation (PROTOCOL.md § 6) before going out. */
    const s = setup(); s.run("globalThis.sent=[]; writer={write:async b=>sent.push(new TextDecoder().decode(b))}");
    const f = s.run("ask('f',true)"), e = s.run("ask('e',true)"), t = s.run("ask('t',true)"); await flush();
    const q = s.run("ask('q',true)"); await flush();
    check(s.run('sent.join()') === 'f\n', 'q waits for the request in flight (only one in flight)');
    s.run("onLine('16384')"); check(await got(f) === '16384', 'f receives its reply'); await flush();
    check(s.run('sent[sent.length-1]') === 'q\n', 'q goes out before e and t, already waiting');
    s.run("onLine('ok')"); check(await got(q) === 'ok', 'q receives its ok'); await flush();
    check(s.run('sent[sent.length-1]') === 'e\n', 'then the queue resumes in order (e)');
    s.run("onLine('n')"); await got(e); await flush(); s.run("onLine('ext=1')"); check(await got(t) === 'ext=1', 'then t');
    /* after a deadline: h expires, and q arrives during the resynchronisation of a poll already waiting */
    const h = s.run("ask('h',true)"); await flush(); expire(s); await got(h);
    const f2 = s.run("ask('f',true)"); await flush();
    check(s.run('sent[sent.length-1]') === 'v\n', 'after the deadline of h, resynchronisation v');
    const q2 = s.run("ask('q',true)"); await flush();
    s.run("onLine('ok')"); await flush();                                   /* the late ok of h */
    check(s.run("waiter!==null&&waiter.cmd==='v'") && s.run('sent[sent.length-1]') === 'v\n', 'the late ok of h is not taken, q has not gone out');
    await answerSync(s);
    check(s.run('sent[sent.length-1]') === 'q\n', '1.3 then silence: q goes out, before the waiting f');
    s.run("onLine('ok')"); check(await got(q2) === 'ok', 'q receives ITS ok'); await flush();
    check(s.run('sent[sent.length-1]') === 'f\n', 'then f');
    s.run("onLine('16384')"); check(await got(f2) === '16384', 'f served'); }
  { /* q withdraws the waiting moves from the queue (their promise returns null), not the rest: a move queued before q
       never goes out right after it and restarts the motor. */
    const s = setup(); s.run("globalThis.sent=[]; writer={write:async b=>sent.push(new TextDecoder().decode(b))}");
    const f = s.run("ask('f',true)"), m1 = s.run("ask('f20000',true)"), m2 = s.run("ask('f+100',true)"), m3 = s.run("ask('jg',true)"), e = s.run("ask('e',true)"); await flush();
    const q = s.run("ask('q',true)"); await flush();
    check(await got(m1) === null && await got(m2) === null && await got(m3) === null, 'q: the waiting f20000, f+100 and jg return null');
    s.run("onLine('16384')"); check(await got(f) === '16384', 'the request in flight (f) receives its reply'); await flush();
    check(s.run('sent[sent.length-1]') === 'q\n', 'q goes out');
    s.run("onLine('ok')"); check(await got(q) === 'ok', 'q receives its ok'); await flush();
    check(s.run('sent[sent.length-1]') === 'e\n', 'then e, which is not a move');
    s.run("onLine('n')"); check(await got(e) === 'n', 'e served');
    check(!s.run("sent.some(c=>/^(f20000|f\\+100|jg)\\n$/.test(c))"), 'no withdrawn move has gone out (' + s.run("sent.join('|')").replace(/\n/g, '') + ')'); }
  { /* facing a mute board, the page neither calls itself connected nor starts the poll: 4 deadlines of `v` (12 s: v,
       then the resynchronisation's 3 v; the second `v` does not go out on an unsynchronised channel), the mute-board
       line (log.mute) in the log, disconnection; then reconnection. */
    const s = setup(); const txt = k => s.elements.get(k) ? s.elements.get(k).textContent : undefined;
    const port = replyTo => { s.c.replyTo = replyTo; s.run("globalThis.sent=[]; globalThis.rel=null; navigator.serial={requestPort:async()=>({open:async()=>{},close:async()=>{},writable:{getWriter:()=>({write:async b=>{ const c=new TextDecoder().decode(b); sent.push(c); const r=replyTo[c]; if(r) Promise.resolve().then(()=>onLine(r)); },releaseLock(){}})},readable:{getReader:()=>({read:()=>new Promise(r=>{rel=r;}),cancel:async()=>{ if(rel) rel({done:true}); },releaseLock(){}})}})}"); };
    port({});
    const c = s.run('connect()'); await flush(); await flush();
    check(txt('connTxt') !== 'connecté', 'until `v` has replied, the page does not call itself connected');
    for (let n = 0; n < 4; n++) { await fireSleeps(s); expire(s); await flush(); await flush(); }
    await got(c);
    check(s.run("lines.some(l=>l.includes('carte muette'))") && txt('connTxt') === 'déconnecté' && s.elements.get('btnConnect').disabled === false, '4 deadlines of v (12 s) -> « carte muette », disconnection, Connect button given back');
    check(s.run("sent.every(x=>x==='v\\n')") && s.run('sent.length') === 4, 'nothing but 4 `v` has gone out (neither t nor poll) (' + s.run('sent.length') + ')');
    port({ 'v\n': '1.3', 'DEBUG\n': 'ok reset=brownout dropped=0 move_rc=-', 'LOG ON\n': 'ok log=1 all=0', 't\n': 'ext=1 present=0 boot_state=off busy=- power_off=1 last_op=-:ok mf=- oss=-' });
    const c2 = s.run('connect()'); await flush(); await flush(); await got(c2);
    check(txt('connTxt') === 'connecté' && s.run("sent.join('')") === 'v\nDEBUG\nLOG ON\nt\n', 'reconnection to a board that replies: v, DEBUG, LOG ON, t, connected, without delay');
    /* `v` is the board's version, the restart cause comes from DEBUG, the state from `t` (ext, power_off) */
    check(s.run("lines.some(l=>l.endsWith('[app] carte : firmware 1.3'))"), 'v read as the version of the board firmware');
    check(txt('s_board') === 'fw 1.3 · reset brownout · boot off', 'the board line: v, reset from DEBUG, boot_state from t (« ' + txt('s_board') + ' »)');
    check(txt('s_caps') === 'lot étendu (ext=1)' && txt('s_power') === 'alims coupées (p0) : p1 ou b pour rétablir', 'ext read instead of caps, power_off'); }
  { /* Opening the port can restart the board: the lines of the ESP32-C3 ROM (its ordinary start-up) and non-ASCII
       bytes arrive after the first `v` is sent, while its reply is awaited. The page holds the property without extra
       code: a line out of the form of `v` (expectFor, `<major>.<minor>`) is never taken for its reply, and a lost `v`
       goes through the resynchronisation. Played through the page's connect() and readLoop(), raw bytes: 1) the ROM,
       then the reply; 2) the ROM, whose last line, unterminated, sticks to the reply: `v` expires, and the
       resynchronisation recovers. In both cases the connection succeeds.
       Where the lines come from (the same ones are in ../tool_station/test_tool_station.py):
       - `ESP-ROM:esp32c3-api1-20210207`: captured on the board, received by the page at port opening; no capture of
         this repository holds it. The capture 7_Docs/E-Mount/traces/sony-2.txt (its first line, described in
         7_Docs/E-Mount/traces.md § 2.3) shows the same phenomenon on the ESP32-S3 bench board: its ROM line, received as
         an unexpected reply to `v`;
       - `rst:0x15 (USB_UART_CHIP_RESET),boot:0xc (SPI_FAST_FLASH_BOOT)`: the form `rst:0xNN (REASON),boot:0xNN (MODE)`
         of the line that follows the ROM header, and SPI_FAST_FLASH_BOOT, the normal start-up from flash: esptool
         v4.8.1, docs/en/advanced-topics/boot-mode-selection.rst, § Boot Mode Message; 0x15 = USB_UART_CHIP_RESET, the
         restart through USB: ESP-IDF v5.3.2, components/esp_rom/include/esp32c3/rom/rtc.h (RESET_REASON).
         [ASSUMED] the strapping value 0xc: chosen, no source gives it (the page does not read the line);
       - `SPIWP:0xee`, `mode:DIO, clock div:1`: esptool, same page, § Software Bootloader Header Info;
       - `load:0x…,len:0x…`, `entry 0x…`: the form of the same page, § Software Bootloader Load Segments. [ASSUMED] the
         addresses and the lengths: invented, those of the bootloader of this build are not recorded;
       - [ASSUMED] the non-ASCII bytes (00 FF FE 1B): invented, no source gives them (the noise of a line that
         restarts). */
    const ROM = ['ESP-ROM:esp32c3-api1-20210207\r\n', 'rst:0x15 (USB_UART_CHIP_RESET),boot:0xc (SPI_FAST_FLASH_BOOT)\r\n',
                 'SPIWP:0xee\r\n', 'mode:DIO, clock div:1\r\n', 'load:0x3fcd5820,len:0x1714\r\n', 'load:0x403cc710,len:0x968\r\n',
                 'load:0x403ce710,len:0x2f9c\r\n', 'entry 0x403cc71a\r\n'];
    const board = (s, glued) => {
      s.c.ROM = ROM; s.c.glued = glued;
      s.run("globalThis.sent=[]; globalThis.chunks=[]; globalThis.wake=null; globalThis.nv=0;"
        + "globalThis.push=b=>{ chunks.push(typeof b==='string'?new TextEncoder().encode(b):b); if(wake){ const w=wake; wake=null; w(); } };"
        + "globalThis.replyTo=c=>{ if(c==='v\\n'&&nv++===0){ ROM.forEach(push); push(new Uint8Array([0x00,0xFF,0xFE,0x1B,0x0D,0x0A])); push(glued?'entry 0x40':''); push('1.3\\n'); }"
        + "  else if(c==='v\\n') push('1.3\\n'); else if(c==='DEBUG\\n') push('ok reset=usb dropped=0 move_rc=-\\n'); else if(c==='LOG ON\\n') push('ok log=1 all=0\\n');"
        + "  else if(c==='t\\n') push('ext=1 present=0 boot_state=off busy=- power_off=0 last_op=-:ok mf=- oss=-\\n'); };"
        + "navigator.serial={requestPort:async()=>({open:async()=>{},close:async()=>{},"
        + "writable:{getWriter:()=>({write:async b=>{ const c=new TextDecoder().decode(b); sent.push(c); replyTo(c); },releaseLock(){}})},"
        + "readable:{getReader:()=>({read:async()=>{ while(!chunks.length) await new Promise(r=>{wake=r;}); return {value:chunks.shift(),done:false}; },"
        + "cancel:async()=>{ if(wake) wake(); },releaseLock(){}})}})}");
    };
    { const s = setup(); const txt = k => s.elements.get(k) ? s.elements.get(k).textContent : undefined;
      board(s, false);
      const c = s.run('connect()'); for (let n = 0; n < 20; n++) await flush(); await got(c);
      check(txt('connTxt') === 'connecté' && s.run("sent.join('')") === 'v\nDEBUG\nLOG ON\nt\n',
            'R5: the ROM then 1.3 while waiting for v: connected, v, DEBUG, LOG ON, t (' + s.run("sent.join('|')").replace(/\n/g, '') + ')');
      check(s.run("lines.filter(l=>l.includes('(réponse inattendue à « v », ignorée)')).length") === 9 && s.run('L.ver') === '1.3'
            && s.run("lines.some(l=>l.endsWith('[app] carte : firmware 1.3'))") && txt('s_board').startsWith('fw 1.3 · reset usb'),
            'R5: the 8 ROM lines and the non-ASCII bytes ignored, none taken for a reply; the version read is 1.3'); }
    { const s = setup(); const txt = k => s.elements.get(k) ? s.elements.get(k).textContent : undefined;
      board(s, true);
      const c = s.run('connect()'); for (let n = 0; n < 20; n++) await flush();
      check(txt('connTxt') !== 'connecté' && s.run("waiter!==null&&waiter.cmd==='v'"), 'R5: « entry 0x401.3 », out of form, is not the reply to v; v waits');
      expire(s); for (let n = 0; n < 20; n++) await flush();
      await wait(110); await fireSleeps(s); for (let n = 0; n < 20; n++) await flush(); await got(c);
      check(txt('connTxt') === 'connecté' && s.run("sent.join('')") === 'v\nv\nv\nDEBUG\nLOG ON\nt\n' && s.run('L.ver') === '1.3'
            && s.run("lines.filter(l=>l.includes('(réponse inattendue à « v », ignorée)')).length") === 10,
            'R5: v expires, the resynchronisation (v) then the second v succeed: connected (' + s.run("sent.join('|')").replace(/\n/g, '') + ')'); }
  }
  { /* log.timeout: a command expires, after 3 s (a letter) or 0.8 s (Moonlite, its fallback); the line shown carries
       the deadline in the language's number format (toLocaleString(loc())). Exact expected text, written by hand, FR
       then EN: "3" in both, "0,8" in FR, "0.8" in EN. The line read is the one the page adds to the log (the
       innerHTML of its element, without the timestamp). */
    const CASES = [['fr-FR', 'i', '(pas de réponse en 3 s)'], ['fr-FR', ':GP#', '(pas de réponse en 0,8 s)'],
                 ['en-US', 'i', '(no reply in 3 s)'], ['en-US', ':GP#', '(no reply in 0.8 s)']];
    for (const [language, cmd, want] of CASES) {
      const s = setup(language); const shown = [];
      s.elements.get('log').appendChild = d => shown.push(d);
      s.run("writer={write:async()=>{}}"); const a = s.run('ask(' + JSON.stringify(cmd) + ',false)'); await flush();
      expire(s); const r = await got(a);
      const last = shown.length ? shown[shown.length - 1] : null;
      const text = last ? last.innerHTML.replace(/^<span class="t">[^<]*<\/span>/, '') : '';
      check(r === null && last && last.className === 'l err' && text === want,
            'log.timeout, ' + language + ', ' + cmd + ' expires: « ' + want + ' » shown (« ' + text + ' »)');
    }
  }
  { /* the Connect button (btnConnect) is disabled from the click, before requestPort and open: two clicks never open
       two ports */
    const s = setup(); s.run("globalThis.asked=0; navigator.serial={requestPort:async()=>{ asked++; return {open:()=>new Promise(()=>{}),close:async()=>{}}; }}");
    s.run('connect()'); check(s.elements.get('btnConnect').disabled === true, 'Connect disabled from the click');
    s.run('connect()'); await flush();
    check(s.run('asked') === 1, 'two clicks during the opening: only one port requested (' + s.run('asked') + ')'); }
  { /* a disconnection during the connection's refreshAll: connect does not start the poll (startPoll) */
    const s = setup();
    s.run("globalThis.sent=[]; navigator.serial={requestPort:async()=>({open:async()=>{},close:async()=>{},writable:{getWriter:()=>({write:async b=>{ const c=new TextDecoder().decode(b); sent.push(c); const r={'v\\n':'1.3','DEBUG\\n':'ok reset=poweron dropped=0 move_rc=-','LOG ON\\n':'ok log=1 all=0'}[c]; if(r) Promise.resolve().then(()=>onLine(r)); },releaseLock(){}})},readable:{getReader:()=>({read:()=>new Promise(()=>{}),cancel:async()=>{},releaseLock(){}})}})}");
    const c = s.run('connect()'); for (let n = 0; n < 4; n++) await flush();
    check(s.run("sent[sent.length-1]") === 't\n', 'connect is at refreshAll (t waiting)');
    await s.run('disconnect()'); await got(c);
    check(s.run('pollTimer') === null, 'disconnected during refreshAll: the poll is not started'); }
  { /* a poll callback of the old connection stops at the disconnection (pollSlow, busyPoll): it asks nothing more and
       touches nothing shown */
    const s = setup(); s.run("globalThis.ticks=[]; setInterval=fn=>{ ticks.push(fn); return ticks.length; }");
    s.run("globalThis.asked=[]; globalThis.sent=[]; writer={write:async b=>sent.push(new TextDecoder().decode(b)),releaseLock(){}}; port={close:async()=>{}}; L.present=true; L.ready=true; slowTick=4; startPoll(); const real=ask; ask=(c,q)=>{ asked.push(c); return real(c,q); }");
    const tick = s.run('ticks[0]()'); await flush();
    check(s.run("sent.join('')") === 'f\n', 'the poll of the first connection reads f');
    await s.run('disconnect()'); await got(tick); await flush();
    check(s.run("asked.join()") === 'f', 'after the disconnection, the callback of the old connection asks nothing more (' + s.run("asked.join()") + ')');
    check(s.elements.get('s_state').textContent === '—', 'nor touches the state shown (« ' + s.elements.get('s_state').textContent + ' »)'); }
  { /* a disconnection during a request -> the request returns null, and the reconnection can send */
    const s = setup(); s.run("writer={write:async()=>{},releaseLock(){}}; port={close:async()=>{}}"); let done = null; s.run("ask('f',true)").then(v => done = v); await flush();
    await s.run('disconnect()'); await flush(); check(done === null, 'disconnection: the pending request returns null');
    s.run("globalThis.sent=[]; writer={write:async b=>sent.push(b)}; port={}; ask('v',true)"); await flush();
    check(s.run('sent.length') === 1, 'after reconnection, the new request goes out'); }
  { /* e in error -> the movement is unknown (null), not "stopped" */
    const s = setup(); s.run("writer={write:async()=>onLine('er link lens')}; L.present=true; L.ready=true; L.moving=true");
    await s.run('pollFast()'); check(s.run('L.moving') === null, 'e in error -> moving = null (unknown), not false'); }
  { /* t says the lens is absent: the limits are cleared, never kept from the lens seen before */
    const s = setup(); s.run("L.present=true;L.ext=true;L.min=100;L.max=500;globalThis.replies=['ext=1 present=0'];ask=async()=>replies.shift();");
    await s.run('refreshAll()'); check(s.run('L.present') === false && s.run('L.min') === null, 'lens absent: limits cleared'); }
  { /* a '#' in a non-Moonlite line blocks nothing; a 2-byte GV reply is delivered, and so is a GP reply without LF */
    const s = setup(); s.run("connGen=1; port={}; globalThis.stream=[new TextEncoder().encode('* note #1\\nok\\n')]; reader={read:async()=>stream.length?{value:stream.shift(),done:false}:{done:true},cancel:async()=>{},releaseLock(){}}; globalThis.answer=null; waiter={cmd:'x',gen:1,expect:null,moon:false,resolve:l=>answer=l,cancel(){}}; port=null");
    await s.run('readLoop(1)'); check(s.run('answer') === 'ok', 'line with # then reply: the reply is delivered');
    const s2 = setup(); s2.run("connGen=1; globalThis.stream=[new TextEncoder().encode('10')]; reader={read:async()=>stream.length?{value:stream.shift(),done:false}:{done:true},cancel:async()=>{},releaseLock(){}}; globalThis.answer=null; waiter={cmd:':GV#',gen:1,expect:null,moon:true,moonFixed:2,resolve:l=>answer=l,cancel(){}}; port=null");
    await s2.run('readLoop(1)'); check(s2.run('answer') === '10', ':GV# -> the 2 bytes « 10 » are delivered without terminator');
    const s3 = setup(); s3.run("connGen=1; globalThis.stream=[new TextEncoder().encode('4E20#')]; reader={read:async()=>stream.length?{value:stream.shift(),done:false}:{done:true},cancel:async()=>{},releaseLock(){}}; globalThis.answer=null; waiter={cmd:':GP#',gen:1,expect:null,moon:true,moonFixed:0,resolve:l=>answer=l,cancel(){}}; port=null");
    await s3.run('readLoop(1)'); check(s3.run('answer') === '4E20#', ':GP# -> « 4E20# » without LF is delivered'); }
  { /* a 97-byte 0x05 (FE 24-105) decodes, and its fragments reassemble. 97 is the layout read, not a lens table */
    const s = setup();
    const payload = new Array(97).fill(0); payload[0] = 0x05; payload[25] = 0xF0; payload[26] = 0x00; payload[27] = 0xF0; payload[28] = 0x00; /* offsets 24-27 after the type */
    const len = 5 + 97 + 3; const bytes = [0xF0, len & 255, len >> 8, 1, 7, ...payload, 0, 0, 0x55];
    let ck = 0; for (let i = 1; i < len - 3; i++) ck = (ck + bytes[i]) & 0xFFFF; bytes[len - 3] = ck & 255; bytes[len - 2] = ck >> 8;
    s.c.bytes = bytes;
    const f = s.run("decodeFrame(bytes,'L2B')");
    check(f && !f.err && f.table === 'samyang' && f.msgs.length === 1 && f.msgs[0].fields && f.msgs[0].fields.focal_mm === '24.0', '0x05 of 97 bytes: laid out by the layout read, focal length decoded');
    const hexs = bytes.map(b => b.toString(16).padStart(2, '0').toUpperCase());
    const l1 = '* rx 1000 +0/' + len + ' ' + hexs.slice(0, 64).join(' '), l2 = '* rx 1000 +64/' + len + ' ' + hexs.slice(64).join(' ');
    s.c.l1 = l1; s.c.l2 = l2;
    s.run("addLine('rx', l1)"); check(s.run('frags.size') === 1, 'first fragment held waiting');
    s.run("addLine('rx', l2)"); check(s.run('frags.size') === 0, 'second fragment: frame reassembled and decoded'); }
  { /* the generation changes during the wait of read(): the bytes of the old read are never delivered */
    const s = setup(); s.run("connGen=1; port={}; globalThis.answer=null; waiter={cmd:'f',gen:1,expect:null,moon:false,resolve:l=>answer=l,cancel(){}}; globalThis.rel=null; reader={read:()=>new Promise(r=>{rel=r;}),cancel:async()=>{},releaseLock(){}}; port=null");
    const loop = s.run('readLoop(1)'); await flush();
    s.run("connGen=2; waiter={cmd:'e',gen:2,expect:null,moon:false,resolve:l=>answer='NEW:'+l,cancel(){}}"); /* a reconnection during the read */
    s.run("rel({value:new TextEncoder().encode('16384\\n'),done:false})"); await loop;
    check(s.run('answer') === null, 'bytes read after a generation change -> never delivered to the new wait'); }
  { /* LOG ON during :GV#: "* rx …" then "10" -> the event is logged, the reply is "10"; the same for :GP#, with
       the "*" split between two reads */
    const s = setup(); s.run("connGen=1; globalThis.stream=[new TextEncoder().encode('* rx 1000 F0 08 00 01 02 10 00 13 00 55\\n1'), new TextEncoder().encode('0')]; reader={read:async()=>stream.length?{value:stream.shift(),done:false}:{done:true},cancel:async()=>{},releaseLock(){}}; globalThis.answer=null; waiter={cmd:':GV#',gen:1,expect:null,moon:true,moonFixed:2,resolve:l=>answer=l,cancel(){}}; port=null");
    await s.run('readLoop(1)'); check(s.run('answer') === '10', ':GV# with an event in front, in two pieces -> « 10 »');
    const s2 = setup(); s2.run("connGen=1; globalThis.stream=[new TextEncoder().encode('*'), new TextEncoder().encode(' lens pos=5\\n4E20#')]; reader={read:async()=>stream.length?{value:stream.shift(),done:false}:{done:true},cancel:async()=>{},releaseLock(){}}; globalThis.answer=null; waiter={cmd:':GP#',gen:1,expect:null,moon:true,moonFixed:0,resolve:l=>answer=l,cancel(){}}; port=null");
    await s2.run('readLoop(1)'); check(s2.run('answer') === '4E20#', ':GP# with a « * » prefix split between two reads -> « 4E20# »'); }
  { /* :GP# expires (0.8 s), and its late reply "4000#" has no line end: it never sticks to the next line. The
       resynchronisation receives 1.3, not "4000#1.3", out of form, which would make `v` expire; a "* …" line that
       follows is logged as is, not lost the same way. */
    const feed = (s, pieces) => { s.c.pieces = pieces; s.run("connGen=1; globalThis.stream=pieces.map(x=>new TextEncoder().encode(x)); reader={read:async()=>stream.length?{value:stream.shift(),done:false}:{done:true},cancel:async()=>{},releaseLock(){}}; globalThis.answer=null; waiter={cmd:'v',gen:1,expect:expectFor('v'),moon:false,resolve:l=>answer=l,cancel(){}}; port=null"); return s.run('readLoop(1)'); };
    const s = setup(); await feed(s, ['4000#1.3\n']);
    check(s.run('answer') === '1.3', 'late « 4000# » then « 1.3 »: the resynchronisation receives 1.3');
    const s2 = setup(); await feed(s2, ['4000#', '* lens pos=5\n', '1.3\n']);
    check(s2.run("lines.some(l=>l.slice(l.indexOf(' ')+1)==='* lens pos=5')") && s2.run('answer') === '1.3', 'late « 4000# » then a « * » line: the line is logged as is'); }
  { /* Moonlite commands without reply: sent without a wait (no false timeout) */
    const s = setup(); s.run("globalThis.sent=[]; writer={write:async b=>sent.push(new TextDecoder().decode(b))}");
    const r = s.run("ask(':SN 0BB8#',true)"); await flush();
    check(await r === '' && s.run('waiter===null') && s.run('sent[0]') === ':SN 0BB8#', ':SN# goes out without wait or timeout'); }
  { /* last_op=…:er:"reason with spaces" is read whole; a value wholly in quotes is read without its quotes */
    const s = setup(); s.c.line = 'ext=1 present=1 boot_state=fault busy=- power_off=0 last_op=boot:er:"pas de telemetrie 0x06 stable" mf=- oss=- q="a b"';
    const o = s.run('parseKV(line)');
    check(o.last_op === 'boot:er:"pas de telemetrie 0x06 stable"' && o.q === 'a b' && o.boot_state === 'fault' && o.oss === '-', 'reason with spaces read whole, quoted value without the quotes'); }
  { /* the page expects from `t` only the fields it serves, and reads the rest by its letter: the identity by i, the
       limits by r, the aperture range by a, the mark by j, the role of the ring in t (ring=); it never sends u. */
    const s = setup(); const txt = k => s.elements.get(k) ? s.elements.get(k).textContent : undefined;
    s.run("globalThis.sent=[]; L.ver='1.3'; L.reset='poweron'; globalThis.replies={t:'ext=1 present=1 boot_state=ready busy=- power_off=0 last_op=boot:ok mf=1 oss=0 ring=focus',i:'SAMYANG AF 135mm F1.8',n:'er nocap',w:'er nocap',j:'16340',r:'13878-30733',a:'1.8-22',o:'1.8',l:'er nocap focal',d:'-',f:'20000',e:'n'}; ask=async c=>{ sent.push(c); return replies[c]; };");
    await s.run('refreshAll(false)');
    check(txt('s_id') === 'SAMYANG AF 135mm F1.8' && s.run('L.mark') === 16340 && s.run('L.min') === 13878 && s.run('L.max') === 30733,
          'identity by i, mark by j, limits by r');
    check(txt('s_t').endsWith(' ring=focus') && txt('s_board') === 'fw 1.3 · reset poweron · boot ready · dernière op. boot:ok' && txt('s_state') === '· prêt',
          'role of the ring read in t (« ' + txt('s_t') + ' »); board line (« ' + txt('s_board') + ' »)');
    check(!s.run("sent.some(c=>/^(u.*|m.*|cm)$/.test(c))"), 'neither u…, nor m…, nor cm in the reading of the state');
    /* n, w, l (er nocap) and d (always -) are not served: the page does not poll them */
    check(!s.run("sent.some(c=>/^[nwld]$/.test(c))"), 'neither n, nor w, nor l, nor d in the reading of the state (' + s.run("sent.join(' ')") + ')');
    check(s.run("sent.filter(c=>c==='t').length") === 2 && !s.run("sent.some(c=>/^[A-Z]/.test(c))"), 't read by refreshAll and pollSlow, no lab command in the poll');
    s.run("replies.r='er link limits'; replies.j='-'"); await s.run('pollSlow()');
    check(s.run('L.min') === null && s.run('L.mark') === null && s.run("lines.some(l=>l.endsWith('[app] bornes inconnues (er link limits)'))"), 'lost limits and mark read by r and j, at the poll'); }
  /* what the page shows: a scripted state, `ask` replaced by the replies of `replies` (PROTOCOL.md § 2, § 5) */
  const scripted = () => {
    const s = setup(); const txt = k => s.elements.get(k) ? s.elements.get(k).textContent : undefined;
    s.run("globalThis.sent=[]; L.ver='1.3'; globalThis.replies={t:'ext=1 present=1 boot_state=ready busy=- power_off=0 last_op=boot:ok mf=- oss=- ring=-',i:'SAMYANG AF 135mm F1.8',j:'16340',r:'13878-30733',a:'1.8-22',o:'2.8',f:'20000',e:'n',g:'ok'}; ask=async c=>{ sent.push(c); return replies[c]; };");
    return { s, txt };
  };
  { /* t carries boot_state=fault: the status says the fault with its reason, never "ready", and nothing is read from
       the lens (no limits, no position, no fast poll); out of fault, everything is read again */
    const { s, txt } = scripted();
    s.run("replies.t='ext=1 present=1 boot_state=fault busy=- power_off=0 last_op=boot:er:\"lost\" mf=- oss=- ring=-'; replies.f='er fault'; replies.r='er fault'");
    await s.run('refreshAll(true)');
    check(txt('s_state') === '· FAULT : lost', 'fault: the status says it, with its reason (« ' + txt('s_state') + ' »)');
    check(s.run('L.min') === null && s.run('L.pos') === null && txt('s_focus') === '—', 'fault: neither limits nor position');
    s.run('sent.length=0'); await s.run('pollFast()');
    check(s.run('sent.length') === 0, 'fault: the fast poll reads neither f nor e');
    s.run("replies.t='ext=1 present=1 boot_state=ready busy=- power_off=0 last_op=boot:ok mf=- oss=- ring=-'; replies.f='20000'; replies.r='13878-30733'"); await s.run('pollSlow()');
    check(txt('s_state') === '· prêt' && s.run('L.min') === 13878 && s.run('L.pos') === 20000, 'out of fault (b): read again, ready (« ' + txt('s_state') + ' »)'); }
  { /* the page never announces "ready" from the lens being present alone, during the start-up, or with an `i` in
       error. Outside ready, nothing is read from the lens; at ready with `i` in error (the board left ready between `t`
       and `i`): neither ready nor announcement, and the next `t` reads again; then one announcement, with the name. */
    const { s, txt } = scripted();
    s.run("replies.t='ext=1 present=1 boot_state=restoring busy=boot power_off=0 last_op=boot:ok mf=- oss=- ring=-'; replies.i='er busy boot'; replies.r='er busy boot'");
    await s.run('refreshAll()');
    check(txt('s_state') === '· occupé : restoring' && s.run("sent.join(' ')") === 't' && s.run('L.min') === null,
          'restoring: the state of the board, nothing read from the lens (« ' + txt('s_state') + ' », ' + s.run("sent.join(' ')") + ')');
    /* while `i` fails, the status line does not keep the previous step (state.busy, "busy: restoring"): from this `t`
       on, it says what the board returns and what the page lacks, in both languages, never "ready" alone */
    s.run("replies.t='ext=1 present=1 boot_state=ready busy=- power_off=0 last_op=boot:ok mf=- oss=- ring=-'"); await s.run('pollSlow()');
    check(txt('s_state') === '· prête, identité non lue' && !s.run("lines.some(l=>/\\[app\\] prêt/.test(l))") && !s.run('lensReady()'),
          'ready, i in error: ready, identity not read, no announcement, motion inactive (« ' + txt('s_state') + ' »)');
    s.run("setLang('en')"); const en = txt('s_state'); s.run("setLang('fr')");
    check(en === '· ready, identity not read', 'ready, i in error, in EN (« ' + en + ' »)');
    s.run("replies.i=null"); await s.run('pollSlow()');
    check(txt('s_state') === '· prête, identité non lue' && !s.run("lines.some(l=>/\\[app\\] prêt/.test(l))") && !s.run('lensReady()'),
          'ready, i without reply at the next t: still ready, identity not read, no announcement (« ' + txt('s_state') + ' »)');
    s.run("replies.i='SAMYANG AF 135mm F1.8'; replies.r='13878-30733'"); await s.run('pollSlow()');
    check(txt('s_state') === '· prêt' && s.run("lines.filter(l=>l.endsWith('[app] prêt : SAMYANG AF 135mm F1.8')).length") === 1 && s.run('L.min') === 13878,
          'the next t reads again: ready, announced once with the name, the limits (« ' + txt('s_state') + ' »)');
    await s.run('pollSlow()');
    check(s.run("lines.filter(l=>l.includes('[app] prêt')).length") === 1, 'ready that lasts: no other announcement'); }
  { /* a move that ends in STALLED is reported. At the end of a move the page started (e back to n), the page reads g
       and reports any reply other than ok, in the log and in the Focus panel; it never reads DEBUG for it. */
    const { s, txt } = scripted();
    await s.run('refreshAll(false)');
    s.run("replies['f+100']='ok'; replies.e='y'"); await s.run("$('btnFp100').onclick()"); await s.run('pollFast()');
    check(!s.run("sent.includes('g')"), 'moving (e=y): g is not read');
    s.run("replies.e='n'; replies.g='stall'"); await s.run('pollFast()');
    check(s.run("sent.filter(c=>c==='g').length") === 1 && !s.run("sent.includes('DEBUG')"), 'e back to n: g read once, not DEBUG');
    check(s.run("lines.some(l=>/\\[app\\] .*déplacement.*stall/.test(l))") && /stall/.test(txt('s_move')), 'stall reported in the log and in the Focus panel (« ' + txt('s_move') + ' »)');
    await s.run('pollFast()'); check(s.run("sent.filter(c=>c==='g').length") === 1, 'g is read only at the end of the move of the page');
    /* the unconfirmed stop comes later (PROTOCOL.md § 3: three 0x1C, 4.5 s): the page reads g again at 1 Hz, for a few
       seconds */
    s.run("replies.g='unconfirmed'"); await s.run('pollSlow()');
    check(/unconfirmed/.test(txt('s_move')) && s.run("lines.some(l=>/\\[app\\] .*unconfirmed/.test(l))"), 'stall then unconfirmed: reported (« ' + txt('s_move') + ' »)');
    /* a move that arrives: nothing to report, the panel is cleared */
    s.run("replies.jg='ok'; replies.e='n'; replies.g='ok'"); const n = s.run('lines.length'); await s.run("$('btnMarkGo').onclick()"); await s.run('pollFast()');
    check(s.run("sent.filter(c=>c==='g').length") === 3 && txt('s_move') === '' && !s.run("lines.slice(" + n + ").some(l=>/\\[app\\] .*déplacement/.test(l))"), 'jg arrives (g=ok): nothing reported, the panel cleared');
    /* a refused move is not followed */
    s.run("replies['f-10']='er range limits'"); await s.run("$('btnFm10').onclick()"); await s.run('pollFast()');
    check(s.run("sent.filter(c=>c==='g').length") === 3, 'a refused move: g is not read'); }
  { /* lens removed, limits unknown, o in error: the mark, the aperture and the sliders keep no old value, and ±⅓ never
       computes from a stale aperture */
    const { s, txt } = scripted();
    await s.run('refreshAll(false)');
    check(s.run('L.fnum') === 2.8 && s.run('L.mark') === 16340 && txt('s_fnum') === 'f/2.8', 'starting state: f/2.8, mark 16340');
    s.run("replies.o='er nocap ap'"); await s.run('pollSlow()');
    check(s.run('L.fnum') === null && txt('s_fnum') === 'f/—' && txt('irisRangeVal') === 'f/—', 'o in error: aperture unknown, « f/— » (« ' + txt('irisRangeVal') + ' »)');
    s.run('sent.length=0'); await s.run("$('btnIp').onclick()"); await s.run("$('btnIm').onclick()");
    check(!s.run("sent.some(c=>/^a/.test(c))"), '±⅓ without aperture read: nothing is sent (' + s.run("sent.join(' ')") + ')');
    s.run("replies.o='2.8'; replies.r='er link limits'"); await s.run('pollSlow()');
    check(s.run('L.min') === null && s.elements.get('scMark').style.display === 'none', 'limits unknown: the mark is no longer placed on the slider');
    s.run("replies.r='13878-30733'; replies.a='er nocap ap'"); await s.run('refreshAll(false)');
    check(s.run('L.fmin') === null && txt('s_irange') === '—', 'range unknown (a): « — »');
    s.run('sent.length=0'); await s.run("$('btnIopen').onclick()");
    check(!s.run("sent.some(c=>/^a/.test(c))"), 'wide open without range read: nothing is sent (' + s.run("sent.join(' ')") + ')');
    s.run("replies.a='1.8-22'"); await s.run('refreshAll(false)');
    s.run("replies.t='ext=1 present=0 boot_state=off busy=- power_off=0 last_op=boot:ok mf=- oss=- ring=-'"); await s.run('pollSlow()');
    check(s.run('L.mark') === null && s.run('L.fnum') === null && s.run('L.fmin') === null && s.run('L.pos') === null, 'lens removed: mark, aperture, range, position forgotten');
    check(txt('s_fnum') === 'f/—' && txt('focusRangeVal') === '—' && txt('irisRangeVal') === 'f/—' && txt('s_irange') === '—' && txt('s_focus') === '—' && s.elements.get('scMark').style.display === 'none',
          'lens removed: « — » everywhere (' + ['s_fnum', 'focusRangeVal', 'irisRangeVal', 's_irange', 's_focus'].map(txt).join(' | ') + ')'); }
  { /* `z` (PROTOCOL.md § 2): read at each pollSlow, lens or not; the temperature, the humidity and the threshold shown
       as the board returns them (FR here); neither the two-value form without threshold nor an error is read */
    const { s, txt } = scripted(); const air = () => ['k_cond', 's_temp', 's_rh', 's_cond'].map(txt).join(' | ');
    s.run("replies.t='ext=1 present=0 boot_state=off busy=- power_off=0 last_op=boot:ok mf=- oss=- ring=-'; replies.z='21.37 48.02 9.91'");
    await s.run('pollSlow()');
    check(s.run("sent[0]") === 'z' && air() === 'point de rosée | 21,37 °C | 48,02 %HR | 9,91 °C', 'without lens: z read and shown (« ' + air() + ' »)');
    s.run("replies.z='-23.12 3.81 -50.60'"); await s.run('pollSlow()');
    check(air() === 'point de givre | -23,12 °C | 3,81 %HR | -50,60 °C', 'a negative threshold: frost point (« ' + air() + ' »)');
    s.run("replies.z='0.25 100.00 0.00'"); await s.run('pollSlow()');
    check(air() === 'point de rosée | 0,25 °C | 100,00 %HR | 0,00 °C', 'a zero threshold: dew point (« ' + air() + ' »)');
    s.run("replies.z='-0.50 0.00 -'"); await s.run('pollSlow()');
    check(air() === 'point de rosée ou de givre | -0,50 °C | 0,00 %HR | —', 'the threshold undefined: « — » (« ' + air() + ' »)');
    for (const z of ['-', '21.37 48.02', 'er nocap']) {
      s.run("replies.z='21.37 48.02 9.91'"); await s.run('pollSlow()'); s.c.z = z; s.run('replies.z=z'); await s.run('pollSlow()');
      check(air() === 'point de rosée ou de givre | — | — | —', '« ' + z + ' »: « — » everywhere (« ' + air() + ' »)');
    }
    s.run("replies.z='21.37 48.02 9.91'"); await s.run('pollSlow()'); await s.run('disconnect()');
    check(air() === 'point de rosée ou de givre | — | — | —', 'disconnected: « — » everywhere (« ' + air() + ' »)'); }
  { /* at the disconnection, a drag in progress (pointerdown without change) is ended */
    const s = setup(); s.run("writer={write:async()=>{},releaseLock(){}}; port={close:async()=>{}}; focusDragging=true; irisDragging=true");
    await s.run('disconnect()');
    check(s.run('focusDragging') === false && s.run('irisDragging') === false, 'disconnection: no drag in progress any more (focus, aperture)'); }
  { /* stopsFor adds fmax as well as fmin, and the slider over the whole scale offers each stop of FSTOPS. FSTOPS is compared
       with the firmware's scale by t_page of test_host (4_Firmware/sim/test/test_host.c). */
    const s = setup();
    check(s.run("FSTOPS.length>0&&stopsFor(FSTOPS[0],FSTOPS[FSTOPS.length-1]).join()===FSTOPS.join()"), 'the slider over the whole scale offers every stop of FSTOPS (' + s.run('stopsFor(FSTOPS[0],FSTOPS[FSTOPS.length-1]).join()') + ')');
    check(s.run('stopsFor(2,45).join()') === '2,2.2,2.5,2.8,3.2,3.5,4,4.5,5,5.6,6.3,7.1,8,9,10,11,13,14,16,18,20,22,25,29,32,36,40,45', 'f/2-45: the slider reaches f/45 (' + s.run('stopsFor(2,45).join()') + ')');
    check(s.run('stopsFor(1.8,23).join()') === '1.8,2,2.2,2.5,2.8,3.2,3.5,4,4.5,5,5.6,6.3,7.1,8,9,10,11,13,14,16,18,20,22,23', 'f/1.8-23 (off stop): fmax added last (' + s.run('stopsFor(1.8,23).join()') + ')');
    check(s.run('stopsFor(1.8,22).join()') === '1.8,2,2.2,2.5,2.8,3.2,3.5,4,4.5,5,5.6,6.3,7.1,8,9,10,11,13,14,16,18,20,22', 'f/1.8-22: unchanged'); }
  { /* a range reduced to one value (min = max, a single stop): the placement of the marks never divides by zero */
    const s = setup();
    s.run("globalThis.made=[]; document.createElement=()=>{ const e={style:{},textContent:''}; made.push(e); return e; }");
    s.run('L.min=1000; L.max=1000; L.mark=1000; L.fmin=2.8; L.fmax=2.8; applyLimits()');
    const left = s.elements.get('scMark').style.left;
    check(/^\d+(\.\d+)?%$/.test(left), 'limits 1000-1000, mark 1000: finite CSS position (« ' + left + ' »)');
    check(s.run('STOPS.join()') === '2.8' && s.run('made.length') > 0 && s.run("made.every(e=>/^\\d+(\\.\\d+)?%$/.test(e.style.left))"),
          'range f/2.8-2.8, a single stop: ticks at a finite position (' + s.run("made.map(e=>e.style.left).join(' ')") + ')'); }
  { /* LAYOUT is kept up to date whether the decoding is shown or not: a 0x0A seen with the box unchecked makes the page forget the
       layout, so the decoding turned back on never lays a frame out with a stale layout. Frames: the 97-byte 0x05 of the
       135 (sy135-2026-09-20-dump05.txt, line 5) and the board's 0x0A (sy135-2026-09-20-full.txt, line 38), read in
       place; a 109-byte 0x05 (the layout before any 0x0A) written by hand. */
    const s = setup();
    const tr = f => fs.readFileSync(path.join(traces, f), 'utf8').split('\n');
    s.c.l05 = '* rx 1000 ' + tr('sy135-2026-09-20-dump05.txt')[4].trim();
    s.c.l0a = tr('sy135-2026-09-20-full.txt')[37].replace(/^.*?(\* tx )/, '$1').trim();
    const p = new Array(109).fill(0); p[0] = 0x05; const f109 = [0xF0, 117, 0, 1, 7, ...p, 0, 0, 0x55]; let ck = 0; for (let i = 1; i < 114; i++) ck = (ck + f109[i]) & 0xFFFF; f109[114] = ck & 255; f109[115] = ck >> 8;
    const hx = f109.map(x => x.toString(16).padStart(2, '0').toUpperCase());
    s.c.l109a = '* rx 3000 +0/117#4 ' + hx.slice(0, 64).join(' '); s.c.l109b = '* rx 3000 +64/117#4 ' + hx.slice(64).join(' ');
    s.run("addLine('rx', l05)"); check(s.run('LAYOUT[5]') === 97, 'the 0x05 of the 135 sets the layout (97)');
    s.run("$('fFrames').checked=false"); s.run("addLine('tx', l0a)"); s.run("$('fFrames').checked=true");
    check(s.run('LAYOUT[5]') === undefined, 'a 0x0A seen with the box unchecked forgets the layout');
    s.run("addLine('rx', l109a)"); s.run("addLine('rx', l109b)");
    check(/05:status-main/.test(s.run('lastEl.innerHTML')) && !/non pavé/.test(s.run('lastEl.innerHTML')), 'decoding turned back on: the 0x05 of 109 bytes laid out from a correct layout'); }
  { /* LAYOUT, REFS and the fragments do not survive a disconnection: the next connection never decodes against them */
    const s = setup(); s.run("writer={write:async()=>{},releaseLock(){}}; port={close:async()=>{}}");
    s.c.l = '* tx 70000 F0 1D 00 01 10 03 C2 2E 00 B2 11 B2 11 1C 00 00 06 00 00 02 00 02 01 00 00 00 CE 02 55'; s.run("addLine('tx', l)");
    s.c.l = '* rx 70001 +0/105#9 F0 69 00 01 07 05'; s.run("addLine('rx', l)");
    s.run('LAYOUT[5]=97');
    check(s.run('REFS.size') === 1 && s.run('frags.size') === 1, 'a LOG ALL reference and a fragment in progress');
    await s.run('disconnect()');
    check(s.run('REFS.size') === 0 && s.run('frags.size') === 0 && s.run('Object.keys(LAYOUT).length') === 0, 'disconnection: references, fragments and layout forgotten');
    s.c.l = '* tx 70017 ~03 s12'; s.run("addLine('tx', l)");
    check(/référence inconnue/.test(s.run('lastEl.innerHTML')), 'after reconnection, a difference is not rebuilt against a reference of the previous connection'); }
  { /* the URL of the export (a Blob of the whole log) is released after the download */
    const s = setup();
    s.run("globalThis.made=[]; globalThis.revoked=[]; globalThis.clicked=0; URL={createObjectURL:()=>'blob:export-1', revokeObjectURL:u=>revoked.push(u)}; document.createElement=()=>{ const e={style:{},click(){ clicked++; }}; made.push(e); return e; }");
    s.run("addLine('ev','une ligne')"); s.run("$('btnExport').onclick()");
    check(s.run('clicked') === 1 && s.run('made[made.length-1].href') === 'blob:export-1', 'Export: a link to the Blob, clicked');
    await fireSleeps(s);
    check(s.run('revoked.join()') === 'blob:export-1', 'after the download, the URL is released (revokeObjectURL)'); }
  { /* two frames of the same direction, size and millisecond, the first missing a piece, the second whole: told apart by
       their number, never mixed */
    const s = setup();
    const mk = seq => { const payload = new Array(97).fill(0); payload[0] = 0x05; payload[25] = 0xF0; payload[27] = 0xF0; const len = 105; const b = [0xF0, len & 255, len >> 8, 1, seq, ...payload, 0, 0, 0x55]; let ck = 0; for (let i = 1; i < len - 3; i++) ck = (ck + b[i]) & 0xFFFF; b[len - 3] = ck & 255; b[len - 2] = ck >> 8; return b; };
    const hx = b => b.map(x => x.toString(16).padStart(2, '0').toUpperCase());
    const A = hx(mk(1)), B = hx(mk(2));
    s.c.a1 = '* rx 1000 +0/105#7 ' + A.slice(0, 64).join(' ');           /* the +64 of frame 7 is lost */
    s.c.b1 = '* rx 1000 +0/105#8 ' + B.slice(0, 64).join(' '); s.c.b2 = '* rx 1000 +64/105#8 ' + B.slice(64).join(' ');
    s.run("addLine('rx', a1)"); s.run("addLine('rx', b1)"); check(s.run('frags.size') === 2, 'two frames told apart by their number (#7, #8), not mixed');
    s.run("addLine('rx', b2)"); check(s.run('frags.size') === 1 && s.run("[...frags.keys()][0]") === 'rx:#7', 'frame 8 is reassembled (seq=2), frame 7 stays incomplete');
    /* a firmware without #id: a new +0 replaces the incomplete assembly instead of completing it */
    s.run('frags.clear()');
    s.c.l1 = '* rx 2000 +0/105 ' + A.slice(0, 64).join(' '); s.c.l2 = '* rx 2000 +0/105 ' + B.slice(0, 64).join(' '); s.c.l3 = '* rx 2000 +64/105 ' + B.slice(64).join(' ');
    s.run("addLine('rx', l1)"); s.run("addLine('rx', l2)");
    check(s.run('frags.size') === 1 && s.run("[...frags.values()][0].bytes[4]") === 2, 'a new start replaces the incomplete assembly (seq of the second)');
    s.run("addLine('rx', l3)"); check(s.run('frags.size') === 0, 'the second frame completes correctly'); }
  { /* the 0x05 of a 135 in the stream (97 bytes, after the board's 0x0A) is laid out, not marked "table sony": its
       length is not a constant (109, the one before any 0x0A). Real frames of the lens traces (argument), read in
       place; the 0x0A is the board's (sy135-2026-09-20-full.txt, line 38). */
    const s = setup();
    const tr = f => fs.readFileSync(path.join(traces, f), 'utf8').split('\n');
    const toBytes = l => l.trim().split(/\s+/).map(x => parseInt(x, 16));
    const d05 = tr('sy135-2026-09-20-dump05.txt'), full = tr('sy135-2026-09-20-full.txt');
    s.c.f05 = toBytes(d05[4]); s.c.f06 = toBytes(d05[10]);
    s.c.f0a = toBytes(full[37].replace(/^.*\* tx \d+ /, ''));
    const a = s.run("decodeFrame(f05,'L2B')");
    check(a && a.ckOk && a.table === 'samyang' && a.msgs.length === 1 && a.msgs[0].type === 5 && a.msgs[0].payload.length === 96, '0x05 of the 135 in the stream (dump05:5, 97 bytes) laid out, not « table sony »');
    const b = s.run("decodeFrame(f06,'L2B')");
    check(b && b.ckOk && b.table === 'samyang' && b.msgs.length === 1 && b.msgs[0].fields.position === 14623, '0x06 of the 135 (dump05:11, 40 bytes) laid out, position 14623');
    /* the 0x06 followed by a 1D acknowledgement (7_Docs/E-Mount/protocol.md § 7.6.1): the acknowledgement stays a
       message, it does not lengthen the 0x06 */
    const ack = s.c.f06.slice(0, -3).concat([0x1D, 0x00]); ack[1] = ack.length + 3; let ck = 0; for (let i = 1; i < ack.length; i++) ck = (ck + ack[i]) & 0xFFFF; s.c.fack = ack.concat([ck & 255, ck >> 8, 0x55]);
    const c = s.run("decodeFrame(fack,'L2B')");
    check(c && c.ckOk && c.table === 'samyang' && c.msgs.map(m => m.type).join() === '6,29', '0x06 + ack 1D 00 -> two messages, 06 then 1D');
    /* the layout follows the 0x0A: after a 0x0A seen, a 109-byte 0x05 (the length before any 0x0A) is laid out too */
    s.run("decodeFrame(f0a,'B2L')");
    const p = new Array(109).fill(0); p[0] = 0x05; const f109 = [0xF0, 117, 0, 1, 7, ...p, 0, 0, 0x55]; ck = 0; for (let i = 1; i < 114; i++) ck = (ck + f109[i]) & 0xFFFF; f109[114] = ck & 255; f109[115] = ck >> 8; s.c.f109 = f109;
    const d = s.run("decodeFrame(f109,'L2B')");
    check(d && d.ckOk && d.table === 'samyang' && d.msgs.length === 1 && d.msgs[0].payload.length === 108, 'after a 0x0A, a 0x05 of 109 bytes laid out (the length is not a constant)'); }
  { /* the decoded log names a message only by a role a source establishes: 0x1B and 0x02 by their role, 0x1F, whose role
       is not established, by its number */
    const s = setup();
    check(s.run('NAMES[0x1B]') === 'iris-move', '0x1B moves the iris on the 135 (§ 1.8), no longer « focus-by-distance »');
    check(s.run('NAMES[0x02]') === 'refus', '0x02 = refus (Tamron § 3.1), no longer « status2 »');
    check(s.run('NAMES[0x1F]') === 'msg1F', '0x1F without an established role = msg1F, no longer « af-hunt »'); }
  { /* a real 0x07 of the FE 24-105 G: LensType2 = 32805 -> its ExifTool name in the log */
    const s = setup(); s.c.b = [0xF0,0x2B,0x00,0x02,0x00,0x07,0x01,0x07,0x60,0x01,0x00,0x03,0x01,0x17,0xA0,0x25,0x80,0,0,0,0,0x60,0x92,0x86,0x5E,0,0,0,0,0,0,0,0x42,0x0D,0x03,0,0,0,0,0,0x25,0x04,0x55];
    const f = s.run("decodeFrame(b,'L2B')");
    check(f && f.ckOk && f.msgs[0].fields && f.msgs[0].fields.lens_id === 32805 && f.msgs[0].fields.name === 'Sony FE 24-105mm F4 G OSS' && f.msgs[0].fields.fw === '3.01', '0x07 of the 24-105: lens_id=32805, « Sony FE 24-105mm F4 G OSS », fw 3.01'); }
  { /* the firmware's LOG ALL, a whole frame then its differences (the extract of `t_all_form` in
       4_Firmware/sim/test/test_journal.c, frames of the Sony capture); the expected sums computed by hand from the
       capture's (CE 02 with 10). */
    const s = setup();
    const bytes = l => l.split(' ').map(x => parseInt(x, 16));
    const ref = () => s.run("REFS.get('tx:3')&&REFS.get('tx:3').bytes.map(x=>x.toString(16).padStart(2,'0').toUpperCase()).join(' ')");
    s.c.l = '* tx 70000 F0 1D 00 01 10 03 C2 2E 00 B2 11 B2 11 1C 00 00 06 00 00 02 00 02 01 00 00 00 CE 02 55'; s.run("addLine('tx', l)");
    check(ref() === 'F0 1D 00 01 10 03 C2 2E 00 B2 11 B2 11 1C 00 00 06 00 00 02 00 02 01 00 00 00 CE 02 55', 'the whole line is the reference of the 0x03 sent');
    s.c.l = '* tx 70017 ~03 s12'; s.run("addLine('tx', l)");
    check(ref() === 'F0 1D 00 01 12 03 C2 2E 00 B2 11 B2 11 1C 00 00 06 00 00 02 00 02 01 00 00 00 D0 02 55', '~03 s12 -> number 12, sum D0 02');
    s.c.l = '* tx 70034 ~03'; s.run("addLine('tx', l)");
    check(ref() === 'F0 1D 00 01 14 03 C2 2E 00 B2 11 B2 11 1C 00 00 06 00 00 02 00 02 01 00 00 00 D2 02 55', '~03 alone -> the step of 2, number 14');
    s.c.l = '* tx 70051 ~03 11=10'; s.run("addLine('tx', l)");
    check(ref() === 'F0 1D 00 01 16 03 C2 2E 00 B2 11 B2 11 1C 00 00 06 10 00 02 00 02 01 00 00 00 E4 02 55', '11=10 -> byte 17 of the frame, number 16, sum E4 02');
    check(/seq=22/.test(s.run('lastEl.innerHTML')) && /03:body-control/.test(s.run('lastEl.innerHTML')), 'the rebuilt frame is decoded like a whole line');
    s.c.l = '* lost 1'; s.run("addLine('ev', l)"); s.c.l = '* tx 70068 ~03'; s.run("addLine('tx', l)");
    check(/référence inconnue/.test(s.run('lastEl.innerHTML')) && s.run("REFS.size") === 0, 'after * lost, a difference without reference is not rebuilt');
    s.c.l = '* rx 70100 ~05 60=01'; s.run("addLine('rx', l)");
    check(/référence inconnue/.test(s.run('lastEl.innerHTML')), 'a difference of a type never seen whole: unknown, without exception'); }
  { /* the frame-decoding box (fFrames) unchecked then checked again under LOG ALL: the references are followed
       regardless, and a difference is never rebuilt against a stale reference (sums computed by hand, CE 02 with 10). */
    const s = setup();
    const ref = () => s.run("REFS.get('tx:3')&&REFS.get('tx:3').bytes.map(x=>x.toString(16).padStart(2,'0').toUpperCase()).join(' ')");
    s.c.l = '* tx 70000 F0 1D 00 01 10 03 C2 2E 00 B2 11 B2 11 1C 00 00 06 00 00 02 00 02 01 00 00 00 CE 02 55'; s.run("addLine('tx', l)");
    s.run("$('fFrames').checked=false");
    s.c.l = '* tx 70017 ~03 s12'; s.run("addLine('tx', l)");
    s.c.l = '* tx 70034 ~03 11=10'; s.run("addLine('tx', l)");
    check(s.run('lastEl.innerHTML').indexOf('dec') < 0, 'unchecked, nothing decoded is shown');
    s.run("$('fFrames').checked=true");
    s.c.l = '* tx 70051 ~03'; s.run("addLine('tx', l)");
    check(ref() === 'F0 1D 00 01 16 03 C2 2E 00 B2 11 B2 11 1C 00 00 06 10 00 02 00 02 01 00 00 00 E4 02 55' && /seq=22/.test(s.run('lastEl.innerHTML')),
          'checked again, the next difference rebuilt against the previous frame (number 16, offset 11 at 10, sum E4 02)');
    /* a frame in pieces (the 97-byte 0x05 of the 135) with the box unchecked: reassembled regardless, its reference
       followed */
    const p = new Array(97).fill(0); p[0] = 0x05; const fr = [0xF0, 105, 0, 1, 7, ...p, 0, 0, 0x55]; let ck = 0; for (let i = 1; i < 102; i++) ck = (ck + fr[i]) & 0xFFFF; fr[102] = ck & 255; fr[103] = ck >> 8;
    const hx = fr.map(x => x.toString(16).padStart(2, '0').toUpperCase());
    s.run("$('fFrames').checked=false");
    s.c.l = '* rx 70060 +0/105#9 ' + hx.slice(0, 64).join(' '); s.run("addLine('rx', l)");
    s.c.l = '* rx 70060 +64/105#9 ' + hx.slice(64).join(' '); s.run("addLine('rx', l)");
    s.run("$('fFrames').checked=true");
    s.c.l = '* rx 70077 ~05 60=01'; s.run("addLine('rx', l)");
    check(s.run("REFS.get('rx:5').bytes[66]") === 1 && s.run("REFS.get('rx:5').bytes[4]") === 7 && /move=1/.test(s.run('lastEl.innerHTML')),
          'a 0x05 in pieces while the box is unchecked serves as reference afterwards (offset 60 -> byte 66, move=1)'); }
  /* ───── Recording a lens: CAPTURE (PROTOCOL.md § 3.2) ─────
     A fake board behind connect(), its lens ready (PROTOCOL.md § 2, § 5): each line the page sends is answered from
     `answers`, else from READY (a string, sent with its \n; or a function, which pushes what it wants: a dump in pieces,
     or nothing). The bytes reach the page's readLoop as a port gives them. startPoll's interval is kept in `ticks`, never
     run by itself. The dumps are built from the lines the board serves (its head and end counted from them, as the board
     does); what the page must make of them is written by hand. */
  const READY = { v: '1.3', DEBUG: 'ok reset=poweron dropped=3 move_rc=- refused=0 pair_late=2 pair_late_us=2310 nvs=ok heap_free=61200 heap_min=57344', 'LOG ON': 'ok log=1 all=0',
    t: 'ext=1 present=1 boot_state=ready busy=- power_off=0 last_op=boot:ok mf=- oss=- ring=-', i: 'SAMYANG AF 135mm F1.8', j: '-',
    r: '13878-30733', a: '1.8-22', z: '21.37 48.02 9.91', o: '1.8', f: '20000', e: 'n' };
  const board = (s, answers) => {
    s.run("globalThis.sent=[]; globalThis.chunks=[]; globalThis.wake=null; globalThis.ticks=[]; setInterval=fn=>{ ticks.push(fn); return ticks.length; };"
      + "globalThis.push=b=>{ chunks.push(new TextEncoder().encode(b)); if(wake){ const w=wake; wake=null; w(); } };"
      + "navigator.serial={requestPort:async()=>({open:async()=>{},close:async()=>{},"
      + "writable:{getWriter:()=>({write:async b=>{ const c=new TextDecoder().decode(b); sent.push(c); onCmd(c.replace(/\\n$/,'')); },releaseLock(){}})},"
      + "readable:{getReader:()=>({read:async()=>{ while(!chunks.length) await new Promise(r=>{wake=r;}); return {value:chunks.shift(),done:false}; },cancel:async()=>{},releaseLock(){}})}})}");
    s.c.onCmd = c => { const a = c in answers ? answers[c] : READY[c]; if (typeof a === 'function') a(); else if (a !== undefined) s.c.push(a + '\n'); };
  };
  const within = (p, ms = 2000) => Promise.race([p, wait(ms)]);
  const bytesOf = ls => ls.reduce((n, l) => n + l.length + 1, 0);
  const dumpOf = (ls, full = 0) => 'ok capture lines=' + ls.length + ' bytes=' + bytesOf(ls) + ' full=' + full + '\n' + ls.map(l => l + '\n').join('') + 'capture end lines=' + ls.length + '\n';
  const pieces = (s, str, n = 97) => { for (let k = 0; k < str.length; k += n) s.c.push(str.slice(k, k + n)); };
  /* n recorded lines in the forms of LOG ALL (a whole frame, its differences), t from t0 */
  const lensLines = (n, t0) => Array.from({ length: n }, (_, k) => k === 0 ? '* tx ' + t0 + ' F0 1D 00 01 10 03 C2 2E 00 B2 11 B2 11 1C 00 00 06 00 00 02 00 02 01 00 00 00 CE 02 55'
    : k % 2 ? '* tx ' + (t0 + 17 * k) + ' ~03' : '* tx ' + (t0 + 17 * k) + ' ~03 11=' + (k & 255).toString(16).padStart(2, '0').toUpperCase());
  const ui = s => ({ txt: k => (s.elements.get(k) || {}).textContent, val: k => (s.elements.get(k) || {}).value });
  const madeBy = s => s.run("globalThis.made=[]; { const ce=document.createElement; document.createElement=t=>{ const e=ce(t); made.push(e); return e; }; }");
  /* a click: a disabled button fires nothing, as in a browser */
  const press = (s, id) => s.elements.get(id).disabled ? undefined : s.elements.get(id).onclick();
  { /* at connection, LOG ON goes out by itself, after v and DEBUG; the DEBUG line is shown as read, then read again on
       demand */
    const s = setup(); const { txt } = ui(s); const answers = {}; board(s, answers);
    await within(s.run('connect()'));
    check(s.run("sent.slice(0,4).join('|')") === 'v\n|DEBUG\n|LOG ON\n|t\n', 'connection: LOG ON goes out by itself, after v and DEBUG (' + s.run("sent.join('|')").replace(/\n/g, '') + ')');
    check(txt('s_debug') === 'ok reset=poweron dropped=3 move_rc=- refused=0 pair_late=2 pair_late_us=2310 nvs=ok heap_free=61200 heap_min=57344',
          'the DEBUG line of the connection shown as is, heap_free, heap_min, dropped and pair_late included (« ' + txt('s_debug') + ' »)');
    answers.DEBUG = 'ok reset=poweron dropped=9 move_rc=ok refused=0 pair_late=4 pair_late_us=2950 nvs=ok heap_free=60000 heap_min=55000';
    await within(s.run("$('btnDebug').onclick()"));
    check(s.run("sent.filter(c=>c==='DEBUG\\n').length") === 2 && txt('s_debug') === 'ok reset=poweron dropped=9 move_rc=ok refused=0 pair_late=4 pair_late_us=2950 nvs=ok heap_free=60000 heap_min=55000',
          'Read DEBUG again: read again and shown (« ' + txt('s_debug') + ' »)'); }
  { /* renderCap alone keeps a wizard command from running out of turn: the commands do not test CAP. In each state, the
       controls left active, written by hand: none while a command is in flight, only Stop during a recording, Stop never
       outside one, Download only with a step. */
    const s = setup(); madeBy(s);
    const step = "{name:'x',stop:'ok lines=0 bytes=0',dump:{lines:[],full:false,n:0,b:0,bytes:0,end:'capture end lines=0'}}";
    const active = (busy, state, steps) => {
      s.run('made.length=0; CAP.busy=' + busy + "; CAP.state='" + state + "'; CAP.steps=[" + steps + ']; renderCap()');
      const on = ['btnCapStart', 'btnCapStop', 'btnCapNext', 'capName', 'btnCapSave'].filter(k => !s.elements.get(k).disabled);
      return on.concat(s.run("made.filter(e=>e.textContent==='Refaire'&&!e.disabled).map(()=>'redo')")).join(' ');
    };
    for (const [busy, state, steps, want] of [
      [false, 'idle', '', 'btnCapStart btnCapNext capName'],
      [false, 'idle', step, 'btnCapStart btnCapNext capName btnCapSave redo'],
      [false, 'rec', '', 'btnCapStop'],
      [false, 'rec', step, 'btnCapStop'],
      [true, 'idle', '', ''],
      [true, 'idle', step, ''],
      [true, 'rec', '', ''],
      [true, 'rec', step, ''],
    ]) {
      const got_ = active(busy, state, steps);
      check(got_ === want, 'wizard, busy=' + busy + ' state=' + state + ' steps=' + (steps ? 1 : 0) + ': active « ' + got_ + ' »');
    } }
  { /* the first step proposed is the start-up, lens unmounted; it can be skipped; then the names proposed, then
       numbered */
    const s = setup(); const { txt, val } = ui(s);
    check(val('capName') === "démarrage, objectif monté pendant l'enregistrement"
          && txt('capHint') === "Première étape, le démarrage : objectif démonté, lancez l'étape, montez l'objectif, attendez « prêt », puis arrêtez-la. Objectif déjà monté : passez à l'étape suivante.",
          'first step proposed: the start-up, lens unmounted (« ' + val('capName') + ' »)');
    s.run('capNext()');
    check(val('capName') === 'au repos, commutateurs tels quels' && txt('capHint') === "Lancez l'étape, faites le geste qu'elle nomme, puis arrêtez-la : la carte en tient environ 20 s.",
          'the start-up skipped: the next step proposed (« ' + val('capName') + ' »)');
    const seen = []; for (let k = 0; k < 4; k++) { s.run('capNext()'); seen.push(val('capName')); }
    check(seen.join(' | ') === "chaque commutateur basculé, un par un | bague tournée dans un sens puis dans l'autre | chaque bouton appuyé, un par un | étape 6",
          'the names proposed, then numbered (' + seen.join(' | ') + ')'); }
  { /* two steps through the transport, the first renamed by the user (300 lines), the second
       full (400 lines); the package checked line by line; the issue URL; then the first step redone in place */
    const clock = { now: Date.UTC(2026, 9, 29, 21, 30, 0, 123) }; const s = setup('fr-FR', clock); const { txt, val } = ui(s);
    const step1 = lensLines(300, 5000), step2 = lensLines(400, 40000), b1 = bytesOf(step1), b2 = bytesOf(step2);
    const answers = { 'CAPTURE START': 'ok size=114688', 'CAPTURE STOP': 'ok lines=300 bytes=' + b1, 'CAPTURE DUMP': () => pieces(s, dumpOf(step1)) };
    board(s, answers); await within(s.run('connect()')); madeBy(s);
    let n = s.run('sent.length');
    s.elements.get('capName').value = 'démarrage du 135';
    await within(s.run('capStart()'));
    check(s.run('sent.slice(' + n + ").join('|')") === 'CAPTURE START\n' && s.run('CAP.state') === 'rec' && txt('capMsg') === "Enregistrement en cours : « démarrage du 135 ». Arrêtez l'étape une fois le geste fait.",
          'started: CAPTURE START, the recording in progress (« ' + txt('capMsg') + ' »)');
    n = s.run('sent.length'); await within(s.run('capStop()'));
    check(s.run('sent.slice(' + n + ").join('|')") === 'CAPTURE STOP\n|CAPTURE DUMP\n', 'closed: CAPTURE STOP then CAPTURE DUMP');
    check(s.run('CAP.steps.length') === 1 && s.run('JSON.stringify(CAP.steps[0].dump.lines)') === JSON.stringify(step1) && txt('capMsg') === 'Étape « démarrage du 135 » enregistrée : 300 lignes.',
          'the 300 lines of the dump kept whole, in order (« ' + txt('capMsg') + ' »)');
    check(!s.run("lines.some(l=>/ ~03/.test(l))") && s.run('REFS.size') === 0, 'no line of the dump in the log, no reference of the live decoding');
    check(val('capName') === 'au repos, commutateurs tels quels', 'the next step proposed (« ' + val('capName') + ' »)');
    answers['CAPTURE STOP'] = 'er range full'; answers['CAPTURE DUMP'] = () => pieces(s, dumpOf(step2, 1));
    await within(s.run('capStart()')); await within(s.run('capStop()'));
    check(s.run('CAP.steps.length') === 2 && s.run('JSON.stringify(CAP.steps[1].dump.lines)') === JSON.stringify(step2)
          && txt('capMsg') === "Étape « au repos, commutateurs tels quels » enregistrée, mais arrêtée pleine : la mémoire de la carte s'est remplie (400 lignes gardées). Refaites-la plus courte si le geste n'y est pas en entier."
          && s.run("made.some(e=>e.textContent==='400 lignes · arrêtée pleine')"),
          'a full step (er range full, full=1): dumped, kept, called full (« ' + txt('capMsg') + ' »)');
    clock.now += 60000;
    answers.DEBUG = 'ok reset=poweron dropped=41 move_rc=- refused=0 pair_late=2 pair_late_us=2310 nvs=ok heap_free=60100 heap_min=56900';
    s.run("globalThis.saved=[]; URL={createObjectURL:b=>{ saved.push(b); return 'blob:rec'; },revokeObjectURL(){}}");
    n = s.run('sent.length'); await within(s.run('capSave()'));
    check(s.run('sent.slice(' + n + ").join('|')") === 'i\n|DEBUG\n' && s.run('saved.length') === 1, 'Download: i and DEBUG read again, a single file');
    const file = s.run('saved.length') ? await s.c.saved[0].text() : '';
    const want = ['# emount-bench lens recording', '# format: 7_Docs/RECORDING.md (https://github.com/zUrp-Astronomics/basilisk)', '# date: 2026-10-29T21:31:00.123Z',
      '# v: 1.3', '# i: SAMYANG AF 135mm F1.8', '# DEBUG: ok reset=poweron dropped=41 move_rc=- refused=0 pair_late=2 pair_late_us=2310 nvs=ok heap_free=60100 heap_min=56900',
      '# DEBUG at connection: ok reset=poweron dropped=3 move_rc=- refused=0 pair_late=2 pair_late_us=2310 nvs=ok heap_free=61200 heap_min=57344', '# steps: 2',
      '', '=== step 1: démarrage du 135', '# CAPTURE STOP: ok lines=300 bytes=' + b1, '# CAPTURE DUMP: ok capture lines=300 bytes=' + b1 + ' full=0', '# received: lines=300 bytes=' + b1,
      ...step1, '# end: capture end lines=300',
      '', '=== step 2: au repos, commutateurs tels quels', '# CAPTURE STOP: er range full', '# CAPTURE DUMP: ok capture lines=400 bytes=' + b2 + ' full=1', '# received: lines=400 bytes=' + b2,
      ...step2, '# end: capture end lines=400', ''];
    const got_ = file.split('\n'), bad = want.findIndex((l, k) => got_[k] !== l);
    check(bad < 0 && got_.length === want.length, 'the file, line by line (' + want.length + ' lines; ' + (bad < 0 ? got_.length + ' received' : 'line ' + (bad + 1) + ': « ' + got_[bad] + ' » instead of « ' + want[bad] + ' »') + ')');
    const a = s.run("made.find(e=>e.download)") || {};
    check(a.download === 'emount-bench-recording-2026-10-29T21-31-00-123Z.txt' && a.href === 'blob:rec', 'a single .txt file (« ' + a.download + ' »)');
    /* the format document exists, the file names it, and it documents every header key the file carries */
    const doc = fs.existsSync(recordingDoc) ? fs.readFileSync(recordingDoc, 'utf8') : '';
    const keys = want.filter(l => l.startsWith('# ') && l.includes(':')).map(l => l.slice(0, l.indexOf(':') + 1)).filter((k, i, all) => all.indexOf(k) === i);
    const undocumented = keys.concat(['=== step']).filter(k => !doc.includes('`' + k));
    check(doc && path.resolve(recordingDoc).endsWith(path.join('7_Docs', 'RECORDING.md')) && got_[1].includes('7_Docs/RECORDING.md') && undocumented.length === 0,
          'the format is documented (7_Docs/RECORDING.md), the file cites it, and every header key is in it (missing: ' + undocumented.join(' ') + ')');
    /* the prefilled issue offered, firmware and identity filled in, and the page says to drop the file in it */
    check(s.elements.get('capIssue').hidden === false && s.elements.get('capIssue').href === 'https://github.com/zUrp-Astronomics/basilisk/issues/new?template=new-lens.yml&firmware=1.3&identity=SAMYANG%20AF%20135mm%20F1.8'
          && txt('capMsg') === "Fichier « emount-bench-recording-2026-10-29T21-31-00-123Z.txt » téléchargé. Ouvrez l'issue GitHub et glissez-y ce fichier (champ « Trace file / Fichier de trace »).",
          'the prefilled issue offered, the page says to drop the file in (« ' + s.elements.get('capIssue').href + ' »)');
    /* the first step redone in place, the second kept, the next name unchanged */
    const step1b = lensLines(250, 90000); answers['CAPTURE STOP'] = 'ok lines=250 bytes=' + bytesOf(step1b); answers['CAPTURE DUMP'] = () => pieces(s, dumpOf(step1b));
    s.run('capRedo(0)');
    check(val('capName') === 'démarrage du 135' && txt('capMsg') === 'Refaire l\'étape 1 : lancez-la, elle remplacera « démarrage du 135 ».', 'Redo step 1: its name taken again');
    await within(s.run('capStart()')); await within(s.run('capStop()'));
    check(s.run('CAP.steps.length') === 2 && s.run('JSON.stringify(CAP.steps[0].dump.lines)') === JSON.stringify(step1b) && s.run('CAP.steps[0].name') === 'démarrage du 135'
          && s.run('JSON.stringify(CAP.steps[1].dump.lines)') === JSON.stringify(step2) && val('capName') === 'chaque commutateur basculé, un par un',
          'step 1 redone in its place, step 2 kept, the package is not started over'); }
  { /* a dump whose lines differ from its head is reported, not ignored; the step is kept and marked.
       Lines of 19 characters, 20 bytes with their \n: 5 announced (100 bytes), 4 received (80). */
    const s = setup(); const { txt } = ui(s);
    const five = ['* tx 0000001000 ~03', '* tx 0000001017 ~03', '* tx 0000001034 ~03', '* tx 0000001051 ~03', '* tx 0000001068 ~03'];
    board(s, { 'CAPTURE START': 'ok size=114688', 'CAPTURE STOP': 'ok lines=5 bytes=100',
               'CAPTURE DUMP': () => s.c.push('ok capture lines=5 bytes=100 full=0\n' + five.slice(0, 4).map(l => l + '\n').join('') + 'capture end lines=5\n') });
    await within(s.run('connect()')); madeBy(s);
    await within(s.run('capStart()')); await within(s.run('capStop()'));
    check(s.run('CAP.steps.length') === 1 && !s.run('capWhole(CAP.steps[0].dump)')
          && txt('capMsg') === "Étape « démarrage, objectif monté pendant l'enregistrement » incomplète : 4 lignes reçues sur 5 annoncées, 80 octets sur 100. Refaites l'étape."
          && s.elements.get('capMsg').style.color === 'var(--bad)' && s.run("made.some(e=>e.textContent==='4 lignes · incomplète')"),
          'a gap from the announced count: reported, the step marked incomplete (« ' + txt('capMsg') + ' »)'); }
  { /* a firmware without CAPTURE (an older one answers `er nocap`): the wizard does not start, and says why */
    const s = setup(); const { txt } = ui(s);
    board(s, { 'CAPTURE START': 'er nocap' }); await within(s.run('connect()'));
    const n = s.run('sent.length'); await within(s.run('capStart()')); await within(press(s, 'btnCapStop'));
    check(s.run('CAP.state') === 'idle' && s.run('sent.slice(' + n + ").join('|')") === 'CAPTURE START\n'
          && txt('capMsg') === "Le firmware de la carte est trop ancien pour enregistrer (CAPTURE START : « er nocap ») : mettez-le à jour.",
          'firmware without CAPTURE: the wizard does not start, the page says so (« ' + txt('capMsg') + ' »)'); }
  { /* a recording left running on the board (the page reloaded during a step): CAPTURE START refuses it (er busy
       capture), the page stops it and starts anew */
    const s = setup(); let starts = 0;
    board(s, { 'CAPTURE START': () => s.c.push(starts++ ? 'ok size=114688\n' : 'er busy capture\n'), 'CAPTURE STOP': 'ok lines=12 bytes=600' });
    await within(s.run('connect()'));
    const n = s.run('sent.length'); await within(s.run('capStart()'));
    check(s.run('sent.slice(' + n + ").join('|')") === 'CAPTURE START\n|CAPTURE STOP\n|CAPTURE START\n' && s.run('CAP.state') === 'rec',
          'a recording left running: stopped, then a new one started (' + s.run('sent.slice(' + n + ").join('|')").replace(/\n/g, '') + ')'); }
  { /* a full dump (114688 bytes: 1792 lines of 64 bytes) served over 11.5 s of the simulated clock, in
       pieces of 600 bytes every 60 ms, while a poll waits behind it: received whole, no command expired, no resync, and
       the poll goes on after it */
    const clock = { now: 1000000 }; const s = setup('fr-FR', clock);
    const big = Array.from({ length: 1792 }, (_, k) => ('* rx ' + (100000 + k) + ' ~05 60=' + (k & 255).toString(16).padStart(2, '0').toUpperCase() + ' 62=').padEnd(63, '0'));
    board(s, { 'CAPTURE DUMP': () => {} }); await within(s.run('connect()'));
    const p = s.run("ask('CAPTURE DUMP')"); await flush();
    const n = s.run('sent.length'), t0 = clock.now, stream = dumpOf(big, 1);
    const tick = s.run('ticks[0]()'); await flush();
    let quiet = true;
    for (let k = 0; k < stream.length; k += 600) { s.c.push(stream.slice(k, k + 600)); await flush(); await flush(); await advance(s, 60); if (k + 600 < stream.length && s.run('sent.length') !== n) quiet = false; }
    const d = await within(p);
    check(bytesOf(big) === 114688 && clock.now - t0 >= 10000 && d && d.lines && d.lines.length === 1792 && d.bytes === 114688 && JSON.stringify(d.lines) === JSON.stringify(big),
          'a dump of 114688 bytes served in ' + ((clock.now - t0) / 1000) + ' s: received whole (' + (d && d.lines ? d.lines.length + ' lines, ' + d.bytes + ' bytes' : String(d)) + ')');
    check(quiet && !s.run("lines.some(l=>l.includes('pas de réponse'))") && !s.run('needSync') && !s.run("sent.slice(" + n + ").includes('v\\n')"),
          'during it, nothing goes out; no deadline, no resynchronisation');
    await within(tick);
    check(s.run('sent.slice(' + n + ").join('|')") === 'f\n|e\n' && s.run('L.pos') === 20000, 'then the polling resumes: f, e (' + s.run('sent.slice(' + n + ").join('|')").replace(/\n/g, '') + ')'); }
  { /* the silence guard of a dump: 3 s without a line after its head (the link dead mid-dump), the dump returns null and
       the channel is to be resynchronised; the rest of the dump, arriving later, is taken in and dropped (never a journal
       line), and the resync `v`, answered after the end (PROTOCOL.md § 3.2), lets the next command go */
    const clock = { now: 2000000 }; const s = setup('fr-FR', clock);
    const ls = lensLines(30, 7000), stream = dumpOf(ls), cut = stream.indexOf(ls[10]);
    const answers = { 'CAPTURE DUMP': () => {} }; board(s, answers); await within(s.run('connect()'));
    const p = s.run("ask('CAPTURE DUMP')"); await flush();
    s.c.push(stream.slice(0, cut)); await flush(); await flush();
    await advance(s, 2900);
    check(s.run('waiter!==null&&waiter.multi'), '2.9 s without a line: the dump still waits');
    await advance(s, 200);
    check(await within(p) === null && s.run('needSync') && s.run("lines.some(l=>l.endsWith('(pas de réponse en 3 s)'))"), '3 s without a line after the head: null, channel to resynchronise');
    answers.v = () => {};
    const f = s.run("ask('f',true)"); await flush();
    check(s.run('sent[sent.length-1]') === 'v\n', 'the next command waits for the resynchronisation (v)');
    s.c.push(stream.slice(cut) + '1.3\n'); await flush(); await flush();
    await advance(s, 150);
    check(await within(f) === '20000' && !s.run("lines.some(l=>/ ~03/.test(l))") && !s.run("lines.some(l=>l.includes('capture end'))"),
          'the rest of the dump taken in and dropped, out of the log; v replies after its end, f goes out and receives its reply'); }
  /* What the page takes from the port is bounded where it enters: the port is whichever the user chose, not always the
     board. `rx` plays the bytes through readLoop, in pieces of n characters, a reply awaited for `cmd`. Lengths and
     expected texts written by hand. */
  const rx = async (s, stream, n, cmd = 'f') => {
    s.c.pieces = []; for (let k = 0; k < stream.length; k += n) s.c.pieces.push(stream.slice(k, k + n)); s.c.cmd = cmd;
    s.run("connGen=1; globalThis.stream=pieces.map(x=>new TextEncoder().encode(x)); reader={read:async()=>stream.length?{value:stream.shift(),done:false}:{done:true},cancel:async()=>{},releaseLock(){}}; globalThis.answer=null; waiter={cmd,gen:1,expect:expectFor(cmd),moon:false,resolve:l=>answer=l,cancel(){}}; port=null");
    await s.run('readLoop(1)');
  };
  const logged = s => s.run("lines.map(l=>l.slice(l.indexOf(' ')+1))");
  const OVERRUN_FR = "[app] plus de 4096 octets sans fin de ligne : réception jetée jusqu'à la prochaine fin de ligne";
  const OVERRUN_EN = '[app] more than 4096 bytes without a line end: reception dropped up to the next line end';
  for (const n of [97, 255, 4096, 1e6]) { /* the same result however the port cuts the bytes */
    /* 4097 bytes without a line end: the run is dropped through its line end, said once, and the next line is served */
    { const s = setup(); await rx(s, 'X'.repeat(4097) + '\n16384\n', n);
      check(s.run('answer') === '16384' && JSON.stringify(logged(s)) === JSON.stringify([OVERRUN_FR]),
            'pieces of ' + n + ': 4097 bytes without a line end dropped, said once, the next line served (' + s.run('answer') + ', ' + logged(s).length + ' line(s))'); }
    /* 4096 is the last length held: such a line is delivered whole */
    { const s = setup(); const line = 'ext=1 '.padEnd(4096, 'x'); await rx(s, line + '\n', n, 't');
      check(s.run('answer') === line && logged(s).length === 0, 'pieces of ' + n + ': a line of 4096 bytes delivered whole, nothing said'); }
    /* the longest real reply (BSK_HOST_REPLY_MAX, 1536 bytes) */
    { const s = setup(); const line = 'ext=1 '.padEnd(1536, 'x'); await rx(s, line + '\n', n, 't');
      check(s.run('answer') === line && logged(s).length === 0, 'pieces of ' + n + ': a reply of 1536 bytes delivered whole'); }
  }
  { /* a stream that never ends a line: the page holds at most the bound plus what one read brings, and says it once;
       buf is read where the page searches it for a line end */
    const s = setup();
    s.run("globalThis.held=0; { const io=String.prototype.indexOf; String.prototype.indexOf=function(...a){ held=Math.max(held,this.length); return io.apply(this,a); }; }");
    await rx(s, 'X'.repeat(1 << 20) + 'tail\n16384\n', 255);
    check(s.run('held') <= 4096 + 255 && s.run('held') > 4096, '1 MB without a line end, in reads of 255 bytes: at most 4351 characters held (' + s.run('held') + ')');
    check(s.run('answer') === '16384' && JSON.stringify(logged(s)) === JSON.stringify([OVERRUN_FR]), 'one run, however long, is said once, and the line after it served (' + logged(s).length + ' line(s))'); }
  { /* the tail of a run is part of it, never a reply; each run is its own event */
    const s = setup(); await rx(s, 'X'.repeat(5000) + 'XX16384\n' + 'X'.repeat(5000) + '\n20000\n', 4097);
    check(s.run('answer') === '20000' && logged(s).filter(l => l === OVERRUN_FR).length === 2 && logged(s).length === 2,
          'the tail of a run is not taken for the reply; two runs, two lines (' + logged(s).length + ')'); }
  { /* the text exists in English */
    const s = setup('en-US'); await rx(s, 'X'.repeat(4097) + '\n', 255);
    check(JSON.stringify(logged(s)) === JSON.stringify([OVERRUN_EN]), 'the same line in EN (« ' + logged(s).join('|') + ' »)'); }
  { /* the bound is on a run without a line end, not on what is queued: during a Moonlite wait, without a '#', whole lines
       wait behind a late reply until the deadline, then each is served. 60 journal lines of 100 bytes behind « ok ». */
    const s = setup(); const j = Array.from({ length: 60 }, (_, k) => ('* lens pos=' + k + ' ').padEnd(100, 'x') + '\n').join('');
    s.c.parts = ['ok\n' + j, 'ok\n']; s.c.cmd = ':GP#';
    s.run("connGen=1; globalThis.answer=null; globalThis.stream=parts.map(x=>new TextEncoder().encode(x)); reader={read:async()=>{ if(stream.length===1) waiter=null; return stream.length?{value:stream.shift(),done:false}:{done:true}; },cancel:async()=>{},releaseLock(){}}; waiter={cmd,gen:1,expect:null,moon:true,moonFixed:0,resolve:l=>answer=l,cancel(){}}; port=null");
    await s.run('readLoop(1)');
    check(!logged(s).includes(OVERRUN_FR) && logged(s).filter(l => l.startsWith('* lens pos=')).length === 60, '6000 bytes of whole lines behind a Moonlite wait: all kept, nothing dropped'); }
  { /* a line past the bound in a dump is dropped like any other: the caller finds the dump short and reports it. The
       longest real dump line, 319 bytes (BSK_JOURNAL_LINE), and a line of 1536 pass whole. */
    const s = setup(); const a = '* rx 1 ~05'.padEnd(319, ' '), b = '* rx 2 ~05'.padEnd(1536, ' ');
    const answers = { 'CAPTURE DUMP': () => pieces(s, dumpOf([a, b]), 97) }; board(s, answers); await within(s.run('connect()'));
    const d = await within(s.run("ask('CAPTURE DUMP')"));
    check(d && JSON.stringify(d.lines) === JSON.stringify([a, b]) && d.bytes === 319 + 1 + 1536 + 1 && !s.run("lines.some(l=>l.includes('octets sans fin'))"), 'dump lines of 319 and 1536 bytes kept whole');
    s.c.d = d; check(s.run('capWhole(d)'), 'and the dump is whole');
    const big = '* rx 3 ~05'.padEnd(4097, ' '); answers['CAPTURE DUMP'] = () => pieces(s, dumpOf([a, big]), 97);
    const e = await within(s.run("ask('CAPTURE DUMP')"));
    s.c.d = e; check(e && JSON.stringify(e.lines) === JSON.stringify([a]) && !s.run('capWhole(d)') && s.run("lines.filter(l=>l.endsWith(" + JSON.stringify(OVERRUN_FR) + ")).length") === 1,
                     'a dump line of 4097 bytes dropped, said once, the dump reported short'); }
  { /* A piece that announces more than a frame can hold (16 bits, the firmware's marker) allocates nothing at that size
       and stays plain text. new Array is watched, and answers empty past the bound, so that the suite still finishes. */
    const watched = () => { const s = setup(); s.run("globalThis.asked=[]; { const A=Array; Array=new Proxy(A,{construct(t,a){ asked.push(a[0]); return new t(...(a[0]>65535?[0]:a)); }}); }"); return s; };
    const shown = s => s.run('lastEl.innerHTML').replace(/^<span class="t">[^<]*<\/span>/, '');
    for (const l of ['* rx 1 +0/4000000000#1 AA', '* rx 1 +0/65536#1 AA', '* tx 1 +0/65536#1 AA', '* rx 1 +0/65536 AA', '* rx 1 +64/4000000000#1 AA']) {
      const s = watched(); s.c.l = l; s.run("addLine('rx', l)");
      check(s.run('asked.length') === 0 && s.run('frags.size') === 0 && shown(s) === l, '« ' + l + ' »: no array of that size, no assembly, plain text (asked: ' + s.run('asked.join()') + ', « ' + shown(s) + ' »)');
    }
    /* 65535 is a frame like any other: its assembly is held, its pieces shown, and it reassembles and decodes */
    const s = watched();
    const fr = new Array(65535).fill(0); fr[0] = 0xF0; fr[1] = 0xFF; fr[2] = 0xFF; fr[3] = 1; fr[4] = 7; fr[65534] = 0x55;
    const hx = fr.map(x => x.toString(16).padStart(2, '0').toUpperCase());
    s.c.l = '* rx 1 +0/65535#1 ' + hx.slice(0, 64).join(' '); s.run("addLine('rx', l)");
    check(s.run('asked.join()') === '65535' && s.run('frags.size') === 1 && s.run("frags.get('rx:#1').bytes.length") === 65535 && /fragment 0\/65535 \(64 octets reçus\)/.test(shown(s)),
          '65535 announced: the assembly held, the piece shown (« ' + shown(s).slice(-60) + ' »)');
    for (let off = 64; off < 65535; off += 64) { s.c.l = '* rx 1 +' + off + '/65535#1 ' + hx.slice(off, off + 64).join(' '); s.run("addLine('rx', l)"); }
    check(s.run('frags.size') === 0 && /len=65535/.test(shown(s)), '65535 announced: reassembled and decoded (« ' + shown(s).slice(-60).replace(/\s+/g, ' ') + ' »)'); }
  { /* the issue URL, values encoded for a URL, `&` and spaces included; written by hand */
    const s = setup();
    check(s.run("issueUrl('1.3','Sony FE 24-105mm F4 G OSS & co')") === 'https://github.com/zUrp-Astronomics/basilisk/issues/new?template=new-lens.yml&firmware=1.3&identity=Sony%20FE%2024-105mm%20F4%20G%20OSS%20%26%20co',
          'issue URL: firmware and identity encoded (« ' + s.run("issueUrl('1.3','Sony FE 24-105mm F4 G OSS & co')") + ' »)');
    check(s.run("issueUrl('1.3',null)") === 'https://github.com/zUrp-Astronomics/basilisk/issues/new?template=new-lens.yml&firmware=1.3', 'identity unknown (i in error): no identity field'); }
  console.log(fails + ' failure(s)');
  process.exit(fails ? 1 : 0);
})().catch(e => { console.error(e); process.exit(1); });
