/* The bench page (emount-bench.html) in Chromium, without a board, against a fake Web Serial port that speaks
 * PROTOCOL.md (letters, Moonlite, the upper-case lab commands, CAPTURE). Run by 5_App/run.sh; by hand:
 * node test_app.js. Prerequisites: the `playwright` module (pinned in package.json) and a Chromium under
 * /opt/pw-browsers/chromium-<version>/chrome-linux/chrome or named by CHROMIUM_PATH.
 *
 * It checks the connection, the poll, the panels, a move, an aperture change, an asynchronous start-up (b) and the
 * lens going away, in FR then in EN, the language set by the browser's (the context's locale). Then the recording of
 * a lens (recorder), then what the page shows of what it does not know. Then the language: the dictionary (two languages per key, every key used), the default language,
 * the page without storage, the switch with the connection open, the language remembered on reload, and no interface
 * text outside the dictionary (pseudo-language: every text of the dictionary is marked ⟦…⟧, the page is walked
 * through, and any visible text, title or placeholder that keeps a letter outside the marks is hard-coded). The
 * expected texts of each language are written by hand below, not read from the page. Any pageerror fails the test.
 *
 * The fake port answers `v` as a board version (1.3), `t` with ext=1 first, and `DEBUG`; `i` and `r` by their
 * letter; the mark on `j`, `js`, `jg`, `jx` (read, set, gone to and cleared); `m<n>` is a move; `u…`, `cm`, `m`,
 * `ms`, `mg`, `mx` are unknown to it. The page sends none of these unknown commands, nor h, c, n, w, l, d, DUMP,
 * SNIFF, SDRIVE, which the board does not serve. A start-up (insertion, `b`) and a recovery go through the board's
 * states, one per reading of `t`, and the test waits for the expected state rather than a fixed delay; the page
 * announces ready at boot_state=ready only. `p0`/`p1` drive the power_off field of `t`. `z` gives the board's
 * temperature, humidity and condensation threshold, shown with or without a lens mounted. */
const { chromium } = require('playwright');
const fs = require('fs');
const path = require('path');
const PAGE = path.resolve(__dirname, '..', 'emount-bench.html');

/* The expected texts, per language. near: the near limit, a number in the language's format (narrow space in FR). */
const T = {
  fr: { connect: 'Connecter', connected: 'connecté', caps: 'lot étendu (ext=1)', near: '13 723 (proche)', moveEnd: '[app] fin du déplacement',
        stall: '[app] fin du déplacement : stall', stopped: 'arrêté', busy: '· occupé : ', ready: '· prêt', absent: '· absent (off)',
        fault: '· FAULT : lost', noIdentity: '· prête, identité non lue', announce: '[app] prêt : Samyang AF 135mm f/1.8-22 fw1.05', near13750: '13 750 (proche)', near13760: '13 760 (proche)',
        /* `z`: the board answers 21.37 48.02 9.91, then -3.05 87.50 -4.27, then -0.50 0.00 - (threshold undefined) */
        dew: ['point de rosée', '21,37 °C', '48,02 %HR', '9,91 °C'], frost: ['point de givre', '-3,05 °C', '87,50 %HR', '-4,27 °C'],
        noCond: ['point de rosée ou de givre', '-0,50 °C', '0,00 %HR', '—'] },
  en: { connect: 'Connect', connected: 'connected', caps: 'extended set (ext=1)', near: '13,723 (near)', moveEnd: '[app] end of move',
        stall: '[app] end of move: stall', stopped: 'stopped', busy: '· busy: ', ready: '· ready', absent: '· no lens (off)',
        fault: '· FAULT: lost', noIdentity: '· ready, identity not read', announce: '[app] ready: Samyang AF 135mm f/1.8-22 fw1.05', near13750: '13,750 (near)', near13760: '13,760 (near)',
        dew: ['dew point', '21.37 °C', '48.02 %RH', '9.91 °C'], frost: ['frost point', '-3.05 °C', '87.50 %RH', '-4.27 °C'],
        noCond: ['dew or frost point', '-0.50 °C', '0.00 %RH', '—'] },
};
/* The no-break space of FR digit grouping is U+202F or U+00A0 depending on ICU; the minus sign is U+2212 when ICU gives it. */
const norm = s => String(s).replace(/[  ]/g, ' ').replace(/−/g, '-');

/* ---- the fake board, injected before the page ---- */
function sim() {
  /* The start-up, as the board does it (PROTOCOL.md § 5, § 7; host.c, session.c): on insertion and on `b`, `powering`,
     `identifying`, `homing`, `restoring`, then `ready`; a recovery (S.recover()) goes `recovering`, `powering`,
     `identifying`, `restoring`, then `ready`; `busy=boot` in each. The duration of each state is not the board's: a
     state lasts until the first `t` served at least 400 ms after the `t` that showed it, so one reading of `t` by the
     page (1 Hz) per state, and a test sees each one; S.hold keeps the state while it is true. Outside `ready`,
     `i r a j f o c d` (and `m<n>`, `js` `jg` `jx`) answer `er busy boot` and `e` answers `y`; `q` answers
     `er busy home` in `homing`, stops the return in `restoring` (to `ready`), and answers `ok` elsewhere. The end of a
     start-up sets the limits to `limitsAfter`. S.leaveAtI: the board leaves `ready` between `t` and `i` (a recovery
     starts, S.recover()), once; `i` then answers `er busy boot`. S.fReply, when set: what `f` answers in `ready` (an
     error, or null for no reply at all). S.goneAtF: the lens is removed just before the next `f`, once, so the page
     learns it from `f` (`nc`) and not from a `t` that the 1 Hz reading happens to send first. S.range: what `a` answers
     in `ready`, null for no reply at all; while it is an error, `o` answers `er nocap ap` (PROTOCOL.md § 2, line o). */
  /* DEBUG: the line of PROTOCOL.md § 3 (its margins and heap invented); CAPTURE (§ 3.2): a recording of S.capLines lines,
     made at CAPTURE STOP, its dump served in one reply (head, lines, end) */
  const S = { present: true, pos: 16384, min: 13723, max: 30988, moving: 0, fnum: 1.8, target: null, mark: null, limitsAfter: 13723, g: '-', stallNext: false, fault: false, powerOff: false, z: '21.37 48.02 9.91',
              range: '1.8-22', seq: [], hold: false, shownAt: 0, wasPresent: true, leaveAtI: false, cap: null, capLines: 300,
              debug: 'ok reset=poweron dropped=0 move_rc=- refused=0 evq_drop=0 ev_back=0 ev_back_us=0 tx_wait_us=0 tx_timeout=0 pair_late=0 pair_late_us=0 stack_session=2900 stack_phy=1800 stack_usb_rx=2100 stack_store=1500 stack_journal=1200 fault_motor=0 fault_logic=0 stack_sensor=900 nvs=ok heap_free=58000 heap_min=55000' };
  const BOOT = ['powering', 'identifying', 'homing', 'restoring'], RECOVER = ['recovering', 'powering', 'identifying', 'restoring'];
  S.state = () => !S.present ? 'off' : S.fault ? 'fault' : S.seq.length ? S.seq[0] : 'ready';
  const start = states => { S.seq = states.slice(); S.shownAt = 0; S.moving = 0; S.target = null; };
  const toReady = () => { S.seq = []; S.min = S.limitsAfter; };
  S.recover = () => start(RECOVER);
  window.__sim = S;
  function reply(cmd) {
    const c = cmd[0];
    if (S.present && !S.wasPresent) start(BOOT);  /* an insertion */
    if (cmd === 'f' && S.goneAtF) { S.goneAtF = false; S.present = false; }
    if (!S.present) S.seq = [];
    S.wasPresent = S.present;
    if (cmd.startsWith(':')) { const m = cmd.slice(1, -1); if (m === 'GP') return S.pos.toString(16).toUpperCase().padStart(4, '0') + '#'; if (m === 'GI') return S.moving ? '01#' : '00#'; if (m === 'GV') return '10'; return null; }
    if (/^[A-Z]/.test(cmd)) {
      if (cmd === 'DEBUG') return S.debug;
      if (cmd === 'LOG ON') return 'ok log=1 all=0';
      const bytes = ls => ls.reduce((n, l) => n + l.length + 1, 0);
      if (cmd === 'CAPTURE START') { if (S.cap && S.cap.rec) return 'er busy capture'; S.cap = { rec: true, lines: [] }; return 'ok size=114688'; }
      if (cmd === 'CAPTURE STOP') {
        if (!S.cap) return 'er range empty'; if (!S.cap.rec) return 'er range stopped';
        S.cap.rec = false; S.cap.lines = Array.from({ length: S.capLines }, (_, k) => '* tx ' + (5000 + 17 * k) + ' ~03');
        return 'ok lines=' + S.cap.lines.length + ' bytes=' + bytes(S.cap.lines);
      }
      if (cmd === 'CAPTURE DUMP') {
        if (!S.cap) return 'er range empty'; if (S.cap.rec) return 'er busy capture';
        const ls = S.cap.lines; return 'ok capture lines=' + ls.length + ' bytes=' + bytes(ls) + ' full=0\n' + ls.map(l => l + '\n').join('') + 'capture end lines=' + ls.length;
      }
      return 'er nocap';
    }
    if (c === 'v') return '1.3';
    if (c === 't') {
      if (S.seq.length && !S.hold && S.shownAt && Date.now() - S.shownAt >= 400) { S.seq.shift(); S.shownAt = 0; if (!S.seq.length) toReady(); }
      if (S.seq.length && !S.shownAt) S.shownAt = Date.now();
      return `ext=1 present=${S.present ? 1 : 0} boot_state=${S.state()} busy=${S.seq.length && !S.fault ? 'boot' : '-'} power_off=${S.powerOff ? 1 : 0} last_op=${S.fault ? 'boot:er:"lost"' : 'boot:ok'} mf=- oss=- ring=-`;
    }
    if (c === 'g') return S.g;                     /* the result of the last tracked move (PROTOCOL.md § 2) */
    if (cmd === 'z') return S.z;                   /* the board's sensor, in every state (PROTOCOL.md § 2) */
    if (cmd === 'p0' || cmd === 'p1') { S.powerOff = cmd === 'p0'; return 'ok'; }   /* only power_off of `t` follows */
    if (c === 'q') {                               /* in every state (PROTOCOL.md § 2, line q; host.c) */
      if (S.state() === 'homing') return 'er busy home';
      if (S.state() === 'restoring') { toReady(); return 'ok'; }
      if (S.state() === 'ready' && S.moving) { S.moving = 0; S.target = null; S.g = 'aborted'; }
      return 'ok';
    }
    if (c === 'b') { if (!S.present) return 'er nolens'; S.fault = false; S.limitsAfter = 13700; start(BOOT); return 'ok'; }
    if (!S.present) return 'fread cs'.includes(c) ? 'nc' : 'er nolens';
    if (S.fault) return c === 'e' ? 'n' : 'er fault';   /* PROTOCOL.md § 7: in fault, e = n */
    if (c === 'm' && !/^m\d/.test(cmd)) return 'er nocap'; /* only m<n>, a move like f<n> */
    if (cmd === 'i' && S.leaveAtI && !S.seq.length) { S.leaveAtI = false; S.recover(); }
    if (S.seq.length) {                            /* a start-up or a recovery */
      if (c === 'e') return 'y';
      if (/^([iraofcd]|[fma].+|j[sgx]?)$/.test(cmd)) return 'er busy boot';
    }
    if (cmd === 'c') return 'ok';                  /* in READY, nothing is sent to the lens */
    if (cmd === 'd') return '-';                   /* not served: always - in READY */
    if (c === 'f' || c === 'm') {
      if (cmd.length === 1) return S.fReply !== undefined ? S.fReply : String(S.pos);
      let t = cmd[1] === '+' || cmd[1] === '-' ? S.pos + parseInt(cmd.slice(1), 10) : parseInt(cmd.slice(1), 10);
      if (isNaN(t)) return 'er range 65535';
      S.target = Math.max(S.min, Math.min(S.max, t)); S.moving = 3; return 'ok';
    }
    if (c === 'e') { if (S.moving) { S.moving--; if (!S.moving && S.target !== null) { if (S.stallNext) S.g = 'stall'; else { S.pos = S.target; S.g = 'ok'; } S.stallNext = false; S.target = null; } return 'y'; } return 'n'; }
    if (c === 'r') return `${S.min}-${S.max}`;
    if (c === 'a') { if (cmd.length === 1) return S.range; const v = parseFloat(cmd.slice(1)); S.fnum = cmd[1] === '+' || cmd[1] === '-' ? S.fnum + v : v; return 'ok'; }
    if (c === 'o') return S.range && S.range.startsWith('er') ? 'er nocap ap' : S.fnum.toFixed(1);
    if (c === 'i') return 'Samyang AF 135mm f/1.8-22 fw1.05';
    if (c === 'j') { /* the mark */
      if (cmd === 'j') return S.mark === null ? '-' : String(S.mark);
      if (cmd === 'js') { S.mark = S.pos; return 'ok'; }
      if (cmd === 'jx') { S.mark = null; return 'ok'; }
      if (cmd === 'jg') { if (S.mark === null) return 'er range nomark'; S.target = S.mark; S.moving = 3; return 'ok'; }
      return 'er nocap';
    }
    if (c === 'u') return 'er nocap';
    return 'er nocap cmd';
  }
  /* A reply due after Disconnect (the page has cancelled the read, the stream is closed) is lost, as on a closed port:
     without the try, the enqueue throws in the page. */
  const enc = new TextEncoder(), dec = new TextDecoder();
  let ctrl = null; let inbuf = '';
  const readable = new ReadableStream({ start(c) { ctrl = c; } });
  const writable = new WritableStream({ write(chunk) { inbuf += dec.decode(chunk); let i; while ((i = inbuf.search(/[\n#]/)) >= 0) { const cmd = inbuf.slice(0, i + (inbuf[i] === '#' ? 1 : 0)); inbuf = inbuf.slice(i + 1); if (!cmd || cmd === '#') continue; const r = reply(cmd); window.__sent = (window.__sent || []).concat(cmd); if (r !== null && ctrl) setTimeout(() => { try { ctrl.enqueue(enc.encode(r + (r.endsWith('#') || r === '10' ? '' : '\n'))); } catch (e) {} }, 2); } } });
  const port = { open: async () => {}, close: async () => {}, readable, writable };
  Object.defineProperty(navigator, 'serial', { value: { requestPort: async () => port }, configurable: true });
}

let fails = 0;
const check = (c, m) => { console.log((c ? '  ok   ' : '  FAIL ') + m); if (!c) fails++; };
/* The effect of an action (a click, a command, a change of the fake port's state) is read when the page shows it, not
   after a fixed delay: the page reads f/e at 5 Hz and the rest at 1 Hz, and a move of the fake port takes three `e`;
   on a loaded runner, a fixed delay can end before they are done. `pred` (async, reads the page) is evaluated every
   50 ms until true, for at most `ms`: a false property fails at the deadline, and the suite does not hang. Does not
   throw. checkSoon: the check itself, awaited; its label (a function when it quotes values read) is computed after. */
const sleep = ms => new Promise(r => setTimeout(r, ms));
async function eventually(pred, ms = 10000) {
  const end = Date.now() + ms;
  for (;;) {
    let v = false;
    try { v = await pred(); } catch (e) {}
    if (v || Date.now() >= end) return !!v;
    await sleep(50);
  }
}
const checkSoon = async (pred, what) => { const ok = await eventually(pred); check(ok, typeof what === 'function' ? await what() : what); };
/* "Once" has a negative half, no second line and no second announcement: the first is awaited, then an observation
   window in which a duplicate would appear. 1200 ms cover one round of the slow reading (1 Hz: `t`, and `g` read again
   during the window of a stop), which is where a duplicate would come from. checkOnce: the expected property, awaited,
   then evaluated again in full after the window. */
const settle = page => page.waitForTimeout(1200);   /* negative check (no duplicate): the observation window */
const checkOnce = async (page, pred, what) => { await eventually(pred); await settle(page); check(await pred(), await what()); };
/* Any uncaught JavaScript exception in a page is a failure, even when the functional checks pass: it is printed at once
   and counted at the end (the final process.exit alone sets the exit code; a process.exitCode set here would be
   overwritten). */
const pageErrors = [];
/* A page in a fresh context (empty storage): the browser's language is the context's locale; `init`, extra scripts
   injected after the fake port. */
async function open(browser, locale, ...init) {
  const ctx = await browser.newContext({ locale });
  await ctx.addInitScript(sim);
  for (const f of init) await ctx.addInitScript(f);
  const page = await ctx.newPage();
  page.on('pageerror', e => { console.log('PAGE ERROR', e.message); pageErrors.push(e); });
  await page.goto('file://' + PAGE);
  return { ctx, page };
}

/* The board's sensor as the page shows it: [threshold label, temperature, humidity, threshold], normalised (norm).
   `z` is read at 1 Hz: climateIs waits for the page to show `want`. */
const climate = page => page.evaluate(() => ['k_cond', 's_temp', 's_rh', 's_cond'].map(id => document.getElementById(id).textContent)).then(a => a.map(norm));
const climateIs = (page, want, what) => checkSoon(async () => JSON.stringify(await climate(page)) === JSON.stringify(want),
                                                  async () => what + ' (« ' + (await climate(page)).join(' | ') + ' »)');

/* ---- the page, connection and panels: the same checks in both languages ---- */
async function scenario(browser, lang) {
  console.log('--- page in ' + lang.toUpperCase());
  const X = T[lang];
  const { ctx, page } = await open(browser, lang === 'fr' ? 'fr-FR' : 'en-US');
  check(await page.evaluate(() => document.documentElement.lang) === lang && await page.title() === 'emount-bench',
        '<html lang="' + lang + '">, the title stays emount-bench');
  await page.click('#btnConnect');
  await checkSoon(async () => await page.textContent('#connTxt') === X.connected, 'connection');
  if (fails) { console.log(await page.textContent('#log')); }
  await checkSoon(async () => (await page.textContent('#s_id')).includes('Samyang AF 135mm'), 'identity shown (i)');
  await checkSoon(async () => (await page.textContent('#s_board')).startsWith('fw 1.3 · reset poweron · boot ready'), async () => 'the board, v and DEBUG (« ' + (await page.textContent('#s_board')) + ' »)');
  await checkSoon(async () => await page.textContent('#s_caps') === X.caps, 'ext read instead of caps');
  if (fails) { console.log(await page.textContent('#log')); console.log(await page.evaluate(() => JSON.stringify(window.__sent))); }
  await checkSoon(async () => await page.textContent('#s_focus') === '16384', 'position read by f');
  await checkSoon(async () => norm(await page.textContent('#scMin')) === X.near, async () => 'limits read by r, number in the language format (« ' + (await page.textContent('#scMin')) + ' »)');
  await checkSoon(async () => !(await page.isDisabled('#focusRange')), 'focus slider active (goto + limits)');
  await checkSoon(async () => await page.textContent('#s_fnum') === 'f/1.8', 'current aperture by o');
  await climateIs(page, X.dew, 'z, lens mounted: temperature, humidity, dew point');
  /* What the board does not serve has no control on the page. */
  for (const id of ['btnHome', 'btnCalib', 'btnDump', 'dumpType', 'btnSniffOn', 'btnSniffOff', 'btnSdriveScan', 'btnSdriveStop', 'sdriveState', 's_mods', 's_fw', 's_focal', 's_dist'])
    check(await page.$('#' + id) === null, 'removed from the page: #' + id);
  check(await page.$('button[data-cmd]') === null, 'removed from the page: DUMP and the SDRIVE profile (data-cmd)');
  await page.click('#btnFp100');
  await checkSoon(async () => await page.textContent('#s_focus') === '16484', 'f+100 then poll: position followed');
  await page.fill('#focusTarget', '20000'); await page.click('#btnFgoto');
  await checkSoon(async () => await page.textContent('#s_focus') === '20000', 'go to 20000');
  await page.click('#btnMarkSet');
  await checkSoon(async () => await page.evaluate(() => window.__sim.mark) === 20000 && await page.evaluate(() => document.getElementById('scMark').style.display) === '',
                  '« Marquer » -> js, the mark 20000 read back by j and shown');
  /* The mark left (f+100 arrived), then gone back to by jg. */
  await page.click('#btnFp100'); await eventually(async () => await page.textContent('#s_focus') === '20100');
  const nGo = await page.evaluate(() => window.__sent.length);
  await page.click('#btnMarkGo');
  await checkSoon(async () => await page.textContent('#s_focus') === '20000', '« Aller à la marque » -> jg, back at 20000');
  /* A move of the page that ends stalled (g = stall) is reported in the Focus panel; sMove reads it without waiting
     (null if the element does not exist). "Nothing reported" is read once the page has handled the end of the move:
     its `g` followed by another command (the page's queue is serial, and the next poll is sent only after moveEnd). */
  const sMove = () => page.evaluate(() => { const e = document.getElementById('s_move'); return e ? e.textContent : null; });
  /* The `g` of `jg` is one sent after an `e` that follows `jg` (the `g` of the f+100 can be sent after `jg`, but never
     after an `e` that follows `jg`). */
  await eventually(() => page.evaluate(n => { const s = window.__sent.slice(n), j = s.indexOf('jg'), e = s.indexOf('e', j + 1), i = s.indexOf('g', e + 1);
                                              return j >= 0 && e > j && i > e && i < s.length - 1; }, nGo));
  check(await sMove() === '', 'moves arrived: nothing reported');
  await page.evaluate(() => { window.__sim.stallNext = true; });
  await page.click('#btnFp100');
  await checkSoon(async () => String(await sMove()).includes('stall') && (await page.textContent('#log')).includes(X.stall),
                  async () => 'stalled (g = stall): reported in the Focus panel and in the log (« ' + (await sMove()) + ' »)');
  /* A Stop by the user (q) during a move of the page: g = aborted is a requested stop, not a failure (PROTOCOL.md § 2,
     line q). The log gets one event line and no error line, and the Focus panel says stopped (X.stopped). The Stop is
     sent once the fake port has accepted the move (otherwise q removes the move from the queue). */
  const moveLines = () => page.$$eval('#log .l', (ls, m) => ls.filter(l => l.textContent.includes(m)).map(l => l.className + ' | ' + l.textContent), X.moveEnd);
  const before = (await moveLines()).length;
  await page.click('#btnFp100');
  await page.waitForFunction(() => window.__sim.moving > 0, null, { timeout: 10000 }).catch(() => {});
  await page.click('#btnStop');
  let stopLines = [];
  await checkOnce(page, async () => { stopLines = (await moveLines()).slice(before);
                                      return await page.evaluate(() => window.__sim.g) === 'aborted' && stopLines.length === 1 && /\bev\b/.test(stopLines[0]) && !/\berr\b/.test(stopLines[0]); },
                  () => 'stopped (g = aborted): one event line in the log, no error (' + JSON.stringify(stopLines) + ')');
  await checkSoon(async () => String(await sMove()).includes(X.stopped) && !String(await sMove()).includes('aborted'),
                  async () => 'stopped (g = aborted): the Focus panel says « ' + X.stopped + ' » (« ' + (await sMove()) + ' »)');
  /* An unconfirmed stop (aborted turned into unconfirmed, read again during the window of the stop) is an error. */
  await page.evaluate(() => { window.__sim.g = 'unconfirmed'; });
  let unconf = [];
  await checkOnce(page, async () => { unconf = (await moveLines()).slice(before + 1);
                                      return unconf.length === 1 && /\berr\b/.test(unconf[0]) && unconf[0].includes('unconfirmed') && String(await sMove()).includes('unconfirmed'); },
                  async () => 'aborted then unconfirmed: reported as an error (' + JSON.stringify(unconf) + ', « ' + (await sMove()) + ' »)');
  check(await page.evaluate(() => window.__sent.filter(c => c === 'DEBUG').length) === 1 && await page.evaluate(() => window.__sent.includes('g')),
        'the end is read by g; DEBUG once, at connection only');
  await page.click('#btnIp');
  await checkSoon(async () => (await page.textContent('#s_fnum')).startsWith('f/2'), '+1/3: f/2 reported by o');
  /* A pointerdown without a change (released without moving, or pointercancel) ends the drag: a drag left open would
     stop the slider from following the position. */
  const focusRange = () => page.$eval('#focusRange', e => e.value);
  await page.dispatchEvent('#focusRange', 'pointerdown'); await page.dispatchEvent('#focusRange', 'pointerup');
  await page.evaluate(() => { window.__sim.pos = 21000; });
  await checkSoon(async () => await focusRange() === '21000', async () => 'focus released without moving: the slider follows the position (' + await focusRange() + ')');
  await page.dispatchEvent('#focusRange', 'pointerdown'); await page.dispatchEvent('#focusRange', 'pointercancel');
  await page.evaluate(() => { window.__sim.pos = 21500; });
  await checkSoon(async () => await focusRange() === '21500', async () => 'focus cancelled (pointercancel): the slider follows the position (' + await focusRange() + ')');
  await page.dispatchEvent('#irisRange', 'pointerdown'); await page.dispatchEvent('#irisRange', 'pointerup');
  await page.evaluate(() => { window.__sim.fnum = 4; });
  await checkSoon(async () => await page.textContent('#irisRangeVal') === 'f/4',
                  async () => 'aperture released without moving: the slider follows the reported aperture (« ' + await page.textContent('#irisRangeVal') + ' »)');
  await page.evaluate(() => { window.__sim.pos = 20000; });       /* the position that :GP# reads back below (4E20#) */
  await page.click('#btnReboot');
  /* The fake port goes through the start-up states (powering… restoring), one per reading of `t`: the page shows the
     first, then `ready`, and the limits read again at the end. */
  const stateShown = sel => page.waitForFunction(t => document.getElementById('s_state').textContent === t, sel, { timeout: 10000 }).then(() => true, () => false);
  check(await stateShown(X.busy + 'powering'), 'b: start-up, the board state via t (« ' + X.busy + 'powering »)');
  await page.waitForFunction(r => document.getElementById('s_state').textContent.includes(r) && document.getElementById('scMin').textContent.replace(/\D/g, '') === '13700', X.ready, { timeout: 10000 }).catch(() => {});
  check((await page.textContent('#s_state')).includes(X.ready) && (await page.textContent('#scMin')).replace(/\D/g, '') === '13700', 'end of start-up: limits read again');
  await page.evaluate(() => { window.__sim.present = false; });
  await checkSoon(async () => (await page.textContent('#s_state')).includes(X.absent), 'lens gone: state absent');
  await checkSoon(() => page.isDisabled('#btnFp100'), 'focus buttons disabled without a lens');
  await climateIs(page, X.dew, 'z, no lens: still read and shown');
  await page.evaluate(() => { window.__sim.z = '-3.05 87.50 -4.27'; });
  await climateIs(page, X.frost, 'z, no lens: a negative threshold is a frost point');
  await page.evaluate(() => { window.__sim.z = '-0.50 0.00 -'; });
  await climateIs(page, X.noCond, 'z, no lens: the undefined threshold (-) shows « — »');
  await page.evaluate(() => { window.__sim.z = '-'; });
  await climateIs(page, [X.noCond[0], '—', '—', '—'], 'z, no lens: the unknown measurement (-) shows « — »');
  await page.evaluate(() => { window.__sim.z = '-3.05 87.50 -4.27'; });
  await page.evaluate(() => { window.__sim.present = true; });
  /* An insertion goes through the start-up (the fake port, like the board): ready is shown at its end, not after a
     fixed delay. */
  await page.waitForFunction(r => document.getElementById('s_state').textContent === r, X.ready, { timeout: 10000 }).catch(() => {});
  check((await page.textContent('#s_state')).includes(X.ready), 'lens back');
  await climateIs(page, X.frost, 'z, lens mounted: a frost point');
  await page.evaluate(() => { window.__sim.z = '21.37 48.02 9.91'; });
  /* In fault, the status says so with its reason, and the panels that need a ready lens are inactive. */
  await page.evaluate(() => { window.__sim.fault = true; });
  await checkSoon(async () => await page.textContent('#s_state') === X.fault, async () => 'fault: status and reason (« ' + (await page.textContent('#s_state')) + ' »)');
  await checkSoon(async () => await page.isDisabled('#btnFp100') && await page.isDisabled('#focusRange') && await page.isDisabled('#btnMarkGo') && await page.isDisabled('#irisRange') && await page.isDisabled('#btnIp'),
                  'fault: Focus and Aperture panels inactive');
  await page.evaluate(() => { window.__sim.fault = false; });
  await checkSoon(async () => (await page.textContent('#s_state')).includes(X.ready) && !(await page.isDisabled('#btnFp100')), 'out of fault: ready, panels active');
  await page.fill('#cliIn', ':GP#'); await page.press('#cliIn', 'Enter');
  await checkSoon(async () => /4E20#/.test(await page.textContent('#log')), 'Moonlite :GP# from the command line -> 4E20#');
  const sent = (await page.evaluate(() => window.__sent)) || [];
  const star = sent.filter(c => !/^[a-z:A-Z]/.test(c));
  check(star.length === 0, 'nothing but letters, Moonlite and upper case was sent (' + sent.length + ' commands)');
  const retired = sent.filter(c => /^(u.*|cm|m|ms|mg|mx)$/.test(c));
  check(retired.length === 0 && sent.includes('j') && sent.includes('js') && sent.includes('jg'),
        'no u…, no cm, no m, ms, mg, mx; the mark by j, js, jg (' + retired.join(' ') + ')');
  const dead = sent.filter(c => /^([hcnwld]|DUMP.*|SNIFF.*|SDRIVE.*)$/.test(c));
  check(dead.length === 0, 'no h, c, n, w, l, d, DUMP, SNIFF, SDRIVE: not served by the board (' + dead.join(' ') + ')');
  await ctx.close();
}

/* ---- ready when the board is (boot_state=ready), and not before ----
   The fake port goes through the board's states (sim); the page shows them, announces ready only at `ready`, once,
   with the name `i` returns, and meanwhile offers only Stop among the motion commands. The record: each text of the
   state line (s_state), and each log line with the state of the fake port at the moment the page writes it. */
const MOTION = ['btnFm100', 'btnFm10', 'btnFp10', 'btnFp100', 'btnMarkSet', 'btnMarkGo', 'btnFgoto', 'focusRange', 'focusTarget', 'btnIopen', 'btnIm', 'btnIp', 'irisRange'];
async function startup(browser, lang) {
  console.log('--- « prêt » at boot_state=ready only, in ' + lang.toUpperCase());
  const X = T[lang];
  const { ctx, page } = await open(browser, lang === 'fr' ? 'fr-FR' : 'en-US');
  const stateIs = (want, ms) => page.waitForFunction(w => document.getElementById('s_state').textContent === w, want, { timeout: ms || 12000 }).then(() => true, () => false);
  await page.click('#btnConnect');
  check(await stateIs(X.ready), 'connected, lens ready');
  await page.evaluate(() => {
    window.__rec = [];
    new MutationObserver(() => window.__rec.push({ state: document.getElementById('s_state').textContent }))
      .observe(document.getElementById('s_state'), { childList: true, characterData: true, subtree: true });
    const orig = addLine; addLine = (cls, text) => { window.__rec.push({ log: text, sim: window.__sim.state() }); return orig(cls, text); };
  });
  const record = async () => { const r = await page.evaluate(() => window.__rec.splice(0)); const st = []; for (const e of r) if (e.state !== undefined && e.state !== st[st.length - 1]) st.push(e.state); return { st, logs: r.filter(e => e.log !== undefined) }; };
  const READY_WORD = /prêt|ready/i;
  /* The page writes the ready announcement just after showing `ready`: the record is taken once the announcement is in it. */
  const announced = () => eventually(() => page.evaluate(() => window.__rec.some(e => e.log !== undefined && /^\[app\] (prêt|ready)/.test(e.log))));
  /* The order of the states shown, no ready word before `ready` (state line and log), one announcement, with the name. */
  const arrival = (what, rec, states) => {
    const before = rec.st.slice(0, -1), early = rec.logs.filter(e => e.sim !== 'ready' && READY_WORD.test(e.log)), ann = rec.logs.filter(e => /^\[app\] (prêt|ready)/.test(e.log));
    check(JSON.stringify(rec.st) === JSON.stringify(states.map(s => X.busy + s).concat(X.ready)), what + ': the state shown follows the board (' + JSON.stringify(rec.st) + ')');
    check(!before.some(s => READY_WORD.test(s)) && early.length === 0, what + ': nothing « prêt » / « ready » before ready (' + JSON.stringify(early.map(e => e.sim + ' ' + e.log)) + ')');
    check(ann.length === 1 && ann[0].log === X.announce && ann[0].sim === 'ready', what + ': « prêt » announced once, at ready, with the name from i (' + JSON.stringify(ann) + ')');
  };
  /* An insertion: the page follows the board's start-up states and announces ready once, at ready, with the name and
     the limits read then. */
  await page.evaluate(() => { window.__sim.present = false; });
  check(await stateIs(X.absent), 'lens removed');
  await record();
  await page.evaluate(() => { window.__sim.limitsAfter = 13750; window.__sim.present = true; });
  await stateIs(X.ready, 15000); await announced(); await settle(page);
  arrival('insertion', await record(), ['powering', 'identifying', 'homing', 'restoring']);
  check(norm(await page.textContent('#scMin')) === X.near13750 && await page.textContent('#s_id') === 'Samyang AF 135mm f/1.8-22 fw1.05',
        'insertion: at ready, the name and the limits from r (« ' + norm(await page.textContent('#scMin')) + ' »)');
  /* In each state of a start-up and of a recovery (held, S.hold), the motion commands are inactive and send nothing,
     and Stop is active; the free console sends what is typed in it. */
  const sentSince = n => page.evaluate(n => window.__sent.slice(n), n);
  for (const st of ['powering', 'identifying', 'homing', 'restoring', 'recovering']) {
    await page.evaluate(st => { Object.assign(window.__sim, { seq: [st], hold: true, shownAt: 0 }); }, st);
    check(await stateIs(X.busy + st), st + ': the state shown (« ' + await page.textContent('#s_state') + ' »)');
    const off = await page.evaluate(ids => ids.filter(id => !document.getElementById(id).disabled), MOTION);
    const n = (await page.evaluate(() => window.__sent.length));
    await page.evaluate(ids => ids.forEach(id => document.getElementById(id).click()), MOTION);
    await page.waitForTimeout(400);   /* negative check (no command sent): an observation window */
    const moves = (await sentSince(n)).filter(c => /^(f[+-]?\d+|m\d+|j[sgx]|a.+)$/.test(c));
    check(off.length === 0 && moves.length === 0, st + ': motion commands inactive, none sent (active: ' + off.join(' ') + '; sent: ' + moves.join(' ') + ')');
    check(!(await page.isDisabled('#btnStop')), st + ': Stop active');
    /* Inactive Focus and Aperture controls look alike: a section dimmed on top of its controls would make one panel
       look different from the other. A control's rendering: its opacity multiplied by its ancestors', and its cursor. */
    const look = await page.evaluate(ids => {
      const seen = id => { let o = 1; for (let e = document.getElementById(id); e; e = e.parentElement) o *= +getComputedStyle(e).opacity;
                           return o.toFixed(3) + ' ' + getComputedStyle(document.getElementById(id)).cursor; };
      return { off: ids.map(id => id + ' ' + seen(id)), stop: seen('btnStop') };
    }, MOTION);
    const looks = new Set(look.off.map(s => s.slice(s.indexOf(' ') + 1)));
    check(looks.size === 1 && parseFloat(look.stop) > parseFloat([...looks][0]) && look.stop.endsWith(' pointer'),
          st + ': Focus and Aperture inactive shown alike, Stop visibly active (' + look.off.join(', ') + '; Stop ' + look.stop + ')');
  }
  { const n = (await page.evaluate(() => window.__sent.length));
    await page.fill('#cliIn', 'f+10'); await page.press('#cliIn', 'Enter');
    await checkSoon(async () => (await sentSince(n)).includes('f+10') && (await page.textContent('#log')).includes('er busy boot'), 'free console, outside ready: f+10 sent as is, the board reply shown'); }
  /* Stop in homing (the board refuses: its reply is shown), then in restoring (the board stops the return); the log
     lines are recorded once the expected ones (want) are there. */
  const stop = async (...want) => { const n = await page.evaluate(() => window.__rec.length); await page.$eval('#btnStop', e => e.click());
                                    let logs = [];
                                    await eventually(async () => { logs = (await page.evaluate(n => window.__rec.slice(n), n)).filter(e => e.log !== undefined).map(e => e.log);
                                                                   return want.every(w => logs.includes(w)); });
                                    return logs; };
  await page.evaluate(() => { Object.assign(window.__sim, { seq: ['homing'], hold: true, shownAt: 0 }); });
  check(await stateIs(X.busy + 'homing'), 'homing held');
  let shown = await stop('> q', 'er busy home');
  check(shown.includes('> q') && shown.includes('er busy home'), 'Stop in homing: q sent, the board reply shown (' + JSON.stringify(shown) + ')');
  await page.evaluate(() => { Object.assign(window.__sim, { seq: ['restoring'], hold: true, shownAt: 0 }); });
  check(await stateIs(X.busy + 'restoring'), 'restoring held');
  await record();
  shown = await stop('> q', 'ok');
  check(shown.includes('> q') && shown.includes('ok') && await page.evaluate(() => window.__sim.state()) === 'ready',
        'Stop in restoring: q sent, the return stopped (ready), the reply shown (' + JSON.stringify(shown) + ')');
  await page.evaluate(() => { window.__sim.hold = false; });
  check(await stateIs(X.ready), 'after Stop in restoring: ready');
  await announced(); await settle(page);
  { const ann = (await record()).logs.filter(e => /^\[app\] (prêt|ready)/.test(e.log));
    check(ann.length === 1 && ann[0].log === X.announce, 'after Stop in restoring: « prêt » announced once, with the name (' + JSON.stringify(ann) + ')'); }
  /* In fault, Stop stays active whenever a lens is present. */
  await page.evaluate(() => { window.__sim.fault = true; });
  check(await stateIs(X.fault) && !(await page.isDisabled('#btnStop')) && await page.isDisabled('#btnFp100'), 'fault: Stop active, the rest inactive');
  await page.evaluate(() => { window.__sim.fault = false; });
  check(await stateIs(X.ready), 'out of fault: ready');
  await announced();                                /* its announcement written, outside the record of the recovery */
  /* A recovery: recovering, a new init attempt, the return (restoring), ready; the position and the limits are read
     again. */
  await record();
  await page.evaluate(() => { window.__sim.recover(); window.__sim.pos = 17000; window.__sim.limitsAfter = 13760; });
  await stateIs(X.busy + 'recovering'); await stateIs(X.ready, 15000); await announced(); await settle(page);
  arrival('recovery', await record(), ['recovering', 'powering', 'identifying', 'restoring']);
  check(await page.textContent('#s_focus') === '17000' && norm(await page.textContent('#scMin')) === X.near13760 && !(await page.isDisabled('#btnFp100')),
        'recovery: at ready, the position and the limits read again, the commands active (« ' + await page.textContent('#s_focus') + ' », « ' + norm(await page.textContent('#scMin')) + ' »)');
  /* `t` answers ready, then the board leaves it before `i` (a recovery starts): `i` answers `er busy boot`. The state
     line says so (X.noIdentity); the motion commands, read in the DOM at that instant, are inactive and Stop is active.
     The record is taken when the state line changes (MutationObserver), after the page has handled `i`, before the
     next `t`. The commands are active just before (the recovery above), and the page goes through `restoring` to come
     back to ready. */
  await page.evaluate(([ids, want]) => {
    window.__noId = null;
    new MutationObserver(() => { if (window.__noId === null && document.getElementById('s_state').textContent === want)
      window.__noId = { on: ids.filter(id => !document.getElementById(id).disabled), stop: !document.getElementById('btnStop').disabled, sim: window.__sim.state() }; })
      .observe(document.getElementById('s_state'), { childList: true, characterData: true, subtree: true });
    Object.assign(window.__sim, { seq: ['restoring'], hold: false, shownAt: 0, leaveAtI: true });
  }, [MOTION, X.noIdentity]);
  check(await page.waitForFunction(() => window.__noId !== null, null, { timeout: 12000 }).then(() => true, () => false), 'ready, i in error: « ' + X.noIdentity + ' » shown');
  { const r = await page.evaluate(() => window.__noId) || { on: ['?'], stop: false, sim: '?' };
    check(r.on.length === 0 && r.stop, 'ready, i in error (er busy boot, the board in ' + r.sim + '): the ' + MOTION.length + ' motion commands inactive in the DOM, Stop active (active: ' + r.on.join(' ') + '; Stop ' + (r.stop ? 'active' : 'inactive') + ')'); }
  check(await stateIs(X.ready, 15000) && !(await page.isDisabled('#btnFp100')), 'after the recovery, i read: ready, the commands active');
  await ctx.close();
}

/* ---- recording a lens (CAPTURE, PROTOCOL.md § 3.2), and what the page does by itself at connection ----
   In a browser, against the fake port: LOG ON sent after v and DEBUG, the DEBUG line shown and read again on demand; the
   wizard's first proposal (the start-up), skipped; one step renamed, started, stopped and unloaded (300 lines); the
   package downloaded as one .txt file; the issue link, firmware and identity filled in, opening in a new tab. The file's
   exact content is checked line by line in test_app_vm.cjs; here, that the browser download carries it. */
async function recorder(browser) {
  console.log('--- recording a lens (CAPTURE); LOG ON and DEBUG at connection');
  const { ctx, page } = await open(browser, 'fr-FR');
  const DBG0 = 'ok reset=poweron dropped=0 move_rc=- refused=0 evq_drop=0 ev_back=0 ev_back_us=0 tx_wait_us=0 tx_timeout=0 pair_late=0 pair_late_us=0 stack_session=2900 stack_phy=1800 stack_usb_rx=2100 stack_store=1500 stack_journal=1200 fault_motor=0 fault_logic=0 stack_sensor=900 nvs=ok heap_free=58000 heap_min=55000';
  const DBG1 = 'ok reset=poweron dropped=12 move_rc=ok refused=0 evq_drop=0 ev_back=0 ev_back_us=0 tx_wait_us=0 tx_timeout=0 pair_late=1 pair_late_us=2100 stack_session=2900 stack_phy=1800 stack_usb_rx=2100 stack_store=1500 stack_journal=1200 fault_motor=0 fault_logic=0 stack_sensor=900 nvs=ok heap_free=57000 heap_min=54000';
  await page.click('#btnConnect');
  await checkSoon(async () => await page.textContent('#s_state') === T.fr.ready, 'connected, lens ready');
  const first = await page.evaluate(() => (window.__sent || []).slice(0, 4).join('|'));
  check(first === 'v|DEBUG|LOG ON|t', 'connection: LOG ON sent alone, after v and DEBUG (' + first + ')');
  check(await page.textContent('#s_debug') === DBG0, 'the DEBUG line read at connection shown, heap_free, heap_min, dropped, pair_late included (« ' + await page.textContent('#s_debug') + ' »)');
  await page.evaluate(d => { window.__sim.debug = d; }, DBG1);
  await page.click('#btnDebug');
  await checkSoon(async () => await page.textContent('#s_debug') === DBG1, async () => '« Relire DEBUG »: the new line shown (« ' + await page.textContent('#s_debug') + ' »)');
  check(await page.inputValue('#capName') === "démarrage, objectif monté pendant l'enregistrement", 'first step offered: the start-up, lens unmounted');
  await page.click('#btnCapNext');
  check(await page.inputValue('#capName') === 'au repos, commutateurs tels quels', 'the start-up skipped: the next step offered (« ' + await page.inputValue('#capName') + ' »)');
  await page.fill('#capName', 'au repos & AF');
  await page.click('#btnCapStart');
  await checkSoon(async () => !(await page.isDisabled('#btnCapStop')) && await page.isDisabled('#btnCapStart'), 'step started (CAPTURE START): « Arrêter » active, « Lancer » inactive');
  await page.click('#btnCapStop');
  await checkSoon(async () => (await page.$$('#capList .st')).length === 1 && /^1\. au repos & AF300 lignesRefaire$/.test(await page.textContent('#capList')),
                  async () => 'step stopped and unloaded: listed with its lines (« ' + await page.textContent('#capList') + ' »)');
  check(await page.inputValue('#capName') === 'chaque commutateur basculé, un par un', 'then the next step offered');
  const sent = await page.evaluate(() => window.__sent.filter(c => /^CAPTURE/.test(c)).join('|'));
  check(sent === 'CAPTURE START|CAPTURE STOP|CAPTURE DUMP', 'CAPTURE START, then STOP and DUMP (' + sent + ')');
  const [dl] = await Promise.all([page.waitForEvent('download', { timeout: 10000 }), page.click('#btnCapSave')]);
  const file = fs.readFileSync(await dl.path(), 'utf8').split('\n');
  check(/^emount-bench-recording-\d{4}-\d\d-\d\dT\d\d-\d\d-\d\d-\d{3}Z\.txt$/.test(dl.suggestedFilename()) && file[0] === '# emount-bench lens recording'
        && file[1] === '# format: 7_Docs/RECORDING.md (https://github.com/zUrp-Astronomics/basilisk)' && file[3] === '# v: 1.3' && file[4] === '# i: Samyang AF 135mm f/1.8-22 fw1.05'
        && file[5] === '# DEBUG: ' + DBG1 && file[6] === '# DEBUG at connection: ' + DBG0 && file[9] === '=== step 1: au repos & AF'
        && file.filter(l => l.startsWith('* ')).length === 300 && file[file.length - 2] === '# end: capture end lines=300',
        'one .txt file downloaded, the header and the step (« ' + dl.suggestedFilename() + ' », ' + file.length + ' lines)');
  const issue = await page.$eval('#capIssue', a => ({ href: a.href, target: a.target, shown: !a.hidden }));
  check(issue.shown && issue.target === '_blank' && issue.href === 'https://github.com/zUrp-Astronomics/basilisk/issues/new?template=new-lens.yml&firmware=1.3&identity=Samyang%20AF%20135mm%20f%2F1.8-22%20fw1.05',
        'the « nouvel objectif » issue offered, firmware and identity prefilled, in a new tab (« ' + issue.href + ' »)');
  check((await page.textContent('#capMsg')).includes('glissez-y ce fichier'), 'the page says to drop the file into the issue');
  await ctx.close();
}

/* ---- the position when `f` answers an error (PROTOCOL.md § 2, line f; § 7) ----
   An error is the board saying it does not know the position: the page shows no position, and the slider, which is
   also a control, stays under the user's hand. Only an error does this: a silence and `nc` keep their own paths. */
async function unknownPosition(browser) {
  console.log('--- the position when f answers an error');
  const { ctx, page } = await open(browser, 'fr-FR');
  const txt = id => page.textContent('#' + id);
  const slider = () => page.$eval('#focusRange', e => e.value);
  const pos = () => page.evaluate(() => L.pos);
  const sentSince = n => page.evaluate(n => window.__sent.slice(n), n);
  const nSent = () => page.evaluate(() => window.__sent.length);
  await page.click('#btnConnect');
  await checkSoon(async () => await txt('s_state') === T.fr.ready && await txt('s_focus') === '16384' && await slider() === '16384', 'connected, lens ready, position 16384 read');

  /* The fake lens moves during the error: nothing of it reaches the page. */
  await page.evaluate(() => { window.__sim.fReply = 'er link pos'; window.__sim.pos = 21000; });
  await checkOnce(page, async () => await pos() === null && await txt('s_focus') === '—' && await txt('focusRangeVal') === '—',
                  async () => 'f in error: position unknown, « — » shown (L.pos ' + await pos() + ', « ' + await txt('s_focus') + ' », « ' + await txt('focusRangeVal') + ' »)');
  check(await slider() === '16384' && !(await page.isDisabled('#focusRange')) && await txt('s_state') === T.fr.ready,
        'f in error: the slider stays where it is, active, the lens still ready (' + await slider() + ')');

  /* The end of a drag writes no null position to the slider, which would send it to its minimum. */
  await page.dispatchEvent('#focusRange', 'pointerdown'); await page.dispatchEvent('#focusRange', 'pointerup');
  check(await slider() === '16384' && await txt('focusRangeVal') === '—' && !(await page.evaluate(() => focusDragging)),
        'f in error, released without moving: the slider unchanged, « — » (' + await slider() + ', « ' + await txt('focusRangeVal') + ' »)');
  await page.dispatchEvent('#focusRange', 'pointerdown');
  await page.$eval('#focusRange', e => { e.value = 20000; e.dispatchEvent(new Event('input')); });
  const nDrag = await nSent();
  await eventually(async () => (await sentSince(nDrag)).filter(c => c === 'f').length >= 2);
  check(await txt('focusRangeVal') === '→ 20000', 'f in error during a drag: the dragged value stays shown (« ' + await txt('focusRangeVal') + ' »)');
  await page.dispatchEvent('#focusRange', 'pointercancel');
  check(await slider() === '20000' && await txt('focusRangeVal') === '—' && !(await page.evaluate(() => focusDragging)),
        'f in error, drag cancelled: no position written to the slider, « — » (' + await slider() + ', « ' + await txt('focusRangeVal') + ' »)');

  /* The position comes back, to the display and to the slider. */
  await page.evaluate(() => { delete window.__sim.fReply; });
  await checkSoon(async () => await pos() === 21000 && await txt('s_focus') === '21000' && await slider() === '21000' && await txt('focusRangeVal') === '21000 pas',
                  async () => 'f answers a number again: the position is back (L.pos ' + await pos() + ', « ' + await txt('s_focus') + ' », ' + await slider() + ', « ' + await txt('focusRangeVal') + ' »)');

  /* A silence changes nothing here. The resynchronisation `v` shows the page has handled the expired `f`. */
  const nMute = await nSent();
  await page.evaluate(() => { window.__sim.fReply = null; });
  await checkSoon(async () => (await sentSince(nMute)).includes('v'), 'f without a reply: the deadline passes, the page resynchronises');
  await page.evaluate(() => { delete window.__sim.fReply; });
  check(await pos() === 21000 && await txt('s_focus') === '21000' && await txt('focusRangeVal') === '21000 pas',
        'f without a reply: the position stays (L.pos ' + await pos() + ', « ' + await txt('s_focus') + ' »)');

  /* `nc`: the lens gone, one journal line, and `t` sent at once (refreshAll), before any `e`. */
  const nGone = await nSent();
  await page.evaluate(() => { window.__sim.goneAtF = true; });
  await checkSoon(async () => await txt('s_state') === T.fr.absent && await pos() === null && await txt('s_focus') === '—',
                  async () => 'f answers nc: lens absent, position forgotten (« ' + await txt('s_state') + ' », « ' + await txt('s_focus') + ' »)');
  check(await page.evaluate(() => lines.filter(l => l.endsWith('[app] objectif disparu')).length) === 1, 'f answers nc: one line in the journal');
  { const s = await sentSince(nGone), i = s.lastIndexOf('f');
    check(i >= 0 && s[i + 1] === 't', 'f answers nc: everything read again, starting with t (' + s.slice(i, i + 2).join(' ') + ')'); }
  await ctx.close();
}

/* ---- the scale of the aperture slider: the stops of the range read, and none without a range ----
   A scale left from the previous lens, or never read from any, reads as a range this lens has. The scales expected are
   written by hand: the usual stops between the limits, one label in three, the last one always. */
const SCALE_18_22 = '1.8 2.5 3.5 5 7.1 10 14 20 22', SCALE_28_16 = '2.8 4 5.6 8 11 16';
async function unknownScale(browser) {
  console.log('--- the scale of the aperture slider');
  const { ctx, page } = await open(browser, 'fr-FR');
  const txt = id => page.textContent('#' + id);
  const scale = () => page.$$eval('#irisSlider .stops span', es => es.map(e => e.textContent).join(' '));
  const range = () => page.$eval('#irisRange', e => ({ max: e.max, value: e.value }));
  /* A start-up of the fake port takes one reading of `t` per state, and a lost reply to `a` its 3 s deadline. */
  const soon = async (pred, what) => { const ok = await eventually(pred, 20000); check(ok, await what()); };
  const stateIs = want => soon(async () => await txt('s_state') === want, async () => 'the state shown: « ' + await txt('s_state') + ' »');
  const blank = async () => await scale() === '' && await txt('irisRangeVal') === 'f/—' && await txt('s_irange') === '—';
  const shown = async () => '« ' + await scale() + ' », « ' + await txt('irisRangeVal') + ' », « ' + await txt('s_irange') + ' »';
  const noScale = what => soon(async () => await blank() && await page.isDisabled('#irisRange'), async () => what + ': no stop on the slider, inactive (' + await shown() + ')');
  const hasScale = (what, want, max, val) => soon(async () => await scale() === want && (await range()).max === max && await txt('irisRangeVal') === val && !(await page.isDisabled('#irisRange')),
                                                  async () => what + ' (' + await shown() + ', max ' + (await range()).max + ')');
  check(await blank(), 'before any connection: no stop on the slider (' + await shown() + ')');

  /* A range read: its scale, and the slider sets the aperture named by its stop. */
  await page.click('#btnConnect');
  await stateIs(T.fr.ready);
  await hasScale('range f/1.8-22: its scale, slider active', SCALE_18_22, '22', 'f/1.8');
  check(await txt('s_irange') === 'plage 1.8–22', 'range f/1.8-22: shown (« ' + await txt('s_irange') + ' »)');
  await page.$eval('#irisRange', e => { e.value = 3; e.dispatchEvent(new Event('input')); e.dispatchEvent(new Event('change')); });
  await checkSoon(async () => await page.evaluate(() => window.__sent.includes('a2.5')) && await txt('s_fnum') === 'f/2.5' && await txt('irisRangeVal') === 'f/2.5',
                  async () => 'the slider on its fourth stop: a2.5 sent, f/2.5 reported (« ' + await txt('s_fnum') + ' », « ' + await txt('irisRangeVal') + ' »)');

  /* The lens removed: its scale goes with it. */
  await page.evaluate(() => { window.__sim.present = false; });
  await stateIs(T.fr.absent);
  await noScale('lens removed');

  /* Another lens, which publishes no range: nothing of the previous scale. */
  await page.evaluate(() => { window.__sim.range = 'er nocap ap'; window.__sim.present = true; });
  await stateIs(T.fr.ready);
  await noScale('new lens without a range');
  check(await txt('s_fnum') === 'f/—' && !(await page.isDisabled('#focusRange')), 'new lens without a range: no aperture, the focus active (« ' + await txt('s_fnum') + ' »)');

  /* The reply to `a` lost while `o` answers: the aperture reported is shown, and it names no stop. */
  await page.evaluate(() => { window.__sim.range = null; });
  await page.click('#btnReboot');
  await soon(async () => await page.evaluate(() => window.__sim.state() === 'ready') && await txt('s_state') === T.fr.ready && await txt('s_fnum') === 'f/2.5',
             async () => 'a without a reply, o read: the aperture reported (« ' + await txt('s_state') + ' », « ' + await txt('s_fnum') + ' »)');
  await noScale('a without a reply, o read');

  /* A range read again, another one: its scale, and the slider on the aperture reported. */
  await page.evaluate(() => { window.__sim.range = '2.8-16'; window.__sim.fnum = 4; });
  await page.click('#btnReboot');
  await hasScale('range f/2.8-16: its scale', SCALE_28_16, '15', 'f/4');
  check((await range()).value === '3', 'range f/2.8-16: the slider on f/4, its fourth stop (' + (await range()).value + ')');

  await page.click('#btnDisconnect');
  await noScale('disconnected');
  await ctx.close();
}

/* ---- the dictionary: two languages per key, every key used is in it, every key in it is used ---- */
async function dictionary(browser) {
  console.log('--- the dictionary');
  const html = fs.readFileSync(PAGE, 'utf8');
  const { ctx, page } = await open(browser, 'fr-FR');
  const { langs, texts } = await page.evaluate(() => ({ langs: LANGS, texts: TEXTS }));
  check(langs.join() === 'fr,en', 'two languages, fr and en (' + langs.join() + ')');
  const marks = s => (s.match(/\{\d\}/g) || []).sort().join();
  const bad = Object.entries(texts).filter(([k, v]) => !Array.isArray(v) || v.length !== 2 || v.some(x => typeof x !== 'string' || !x.trim()) || marks(v[0]) !== marks(v[1]));
  check(Object.keys(texts).length > 0 && bad.length === 0, 'each key has its text in both languages, not empty, with the same {n} (' + bad.map(b => b[0]).join(' ') + ')');
  const used = new Set([...html.matchAll(/\btr\('([^']+)'/g), ...html.matchAll(/data-i18n(?:-title|-placeholder)?="([^"]+)"/g)].map(m => m[1]));
  const missing = [...used].filter(k => !(k in texts)), unused = Object.keys(texts).filter(k => !used.has(k));
  check(missing.length === 0, 'every key the page uses is in the dictionary (missing: ' + missing.join(' ') + ')');
  check(unused.length === 0, 'every key of the dictionary is used (unused: ' + unused.join(' ') + ')');
  /* gen_lens_names.py rewrites everything between its markers: the dictionary stays outside them. */
  const b = html.indexOf('/*LENS_NAMES_BEGIN*/'), e = html.indexOf('/*LENS_NAMES_END*/'), d = html.indexOf('const TEXTS=');
  check(b > 0 && e > b && d > 0 && (d < b || d > e), 'the dictionary is outside the markers of gen_lens_names.py');
  await ctx.close();
}

/* ---- the default language: the browser's, fr… -> FR, any other or none -> EN; the page without storage ---- */
async function defaults(browser) {
  console.log('--- the default language');
  const noLanguage = () => Object.defineProperty(Navigator.prototype, 'language', { get: () => undefined, configurable: true });
  for (const [locale, want] of [['fr-FR', 'fr'], ['fr-CA', 'fr'], ['en-US', 'en'], ['de-DE', 'en'], [null, 'en']]) {
    const { ctx, page } = locale ? await open(browser, locale) : await open(browser, 'fr-FR', noLanguage);
    const got = await page.evaluate(() => [navigator.language, document.documentElement.lang]);
    check((locale ? got[0] === locale : got[0] === undefined) && got[1] === want && await page.textContent('#btnConnect') === T[want].connect,
          'navigator.language ' + (locale || 'absent') + ' -> ' + want + ' (' + JSON.stringify(got) + ')');
    await ctx.close();
  }
  /* Without storage (localStorage refused), the page loads, switches language and connects, without an exception. */
  const noStorage = () => { for (const o of [window, Window.prototype]) try { Object.defineProperty(o, 'localStorage', { get() { throw new Error('stockage refusé'); }, configurable: true }); } catch (e) {} };
  const { ctx, page } = await open(browser, 'fr-FR', noStorage);
  const refused = await page.evaluate(() => { try { localStorage; return false; } catch (e) { return true; } });
  await page.click('#btnLang');
  await page.click('#btnConnect');
  await checkSoon(async () => refused && await page.evaluate(() => document.documentElement.lang) === 'en' && await page.textContent('#connTxt') === T.en.connected,
                  'no storage: the page switches to EN and connects (storage refused: ' + refused + ')');
  await ctx.close();
}

/* ---- the switch during a session, then the language remembered on reload ---- */
async function toggle(browser) {
  console.log('--- the switch, connection open');
  const { ctx, page } = await open(browser, 'fr-FR');
  await page.click('#btnConnect');
  await page.waitForFunction(r => document.getElementById('s_state').textContent === r, T.fr.ready, { timeout: 10000 }).catch(() => {});
  await eventually(() => page.evaluate(a => lines.some(l => l.endsWith(a)), T.fr.announce));   /* the snapshot below, once the announcement is written */
  const shown = () => page.$$eval('#log .l', ls => ls.map(l => l.innerHTML));
  const logBefore = await shown(), linesBefore = await page.evaluate(() => lines.slice());
  const count = c => page.evaluate(c => window.__sent.filter(x => x === c).length, c);
  const nf = await count('f'), nv = await count('v');
  check(linesBefore.some(l => l.endsWith('[app] carte : firmware 1.3')) && await page.textContent('#connTxt') === T.fr.connected, 'connected in FR, the log in FR');
  await page.click('#btnLang');
  const txt = s => page.textContent(s), attr = (s, a) => page.getAttribute(s, a);
  check(await page.evaluate(() => document.documentElement.lang) === 'en', 'the switch: <html lang="en">');
  check(await txt('#connTxt') === 'connected' && await txt('#btnDisconnect') === 'Disconnect' && await txt('#btnReboot') === 'Restart lens'
        && await txt('#s_state') === '· ready' && await txt('#s_caps') === 'extended set (ext=1)' && norm(await txt('#scMin')) === '13,723 (near)'
        && (await txt('#s_board')).endsWith(' · last op. boot:ok') && (await attr('#btnStop', 'title')).startsWith('q: stop')
        && (await attr('#cliIn', 'placeholder')).startsWith('command (') && await page.title() === 'emount-bench',
        'the interface texts switch to EN in place, displayed states included (« ' + [await txt('#s_state'), await txt('#scMin'), await txt('#s_board')].join(' | ') + ' »)');
  check(JSON.stringify(await climate(page)) === JSON.stringify(T.en.dew), 'the board sensor switches to EN in place (« ' + (await climate(page)).join(' | ') + ' »)');
  check(await page.evaluate(() => document.getElementById('connDot').classList.contains('on')) && !(await page.isDisabled('#btnDisconnect'))
        && await count('v') === nv && await count('DEBUG') === 1, 'the connection stays open: no disconnection, no new v, no new DEBUG');
  await checkSoon(async () => await count('f') > nf + 2, async () => 'the poll goes on (f: ' + nf + ' -> ' + (await count('f')) + ')');
  check((await txt('#focusRangeVal')).endsWith(' steps'), 'the focus slider in steps: « steps » (« ' + (await txt('#focusRangeVal')) + ' »)');
  const logAfter = (await shown()).slice(0, logBefore.length), linesAfter = (await page.evaluate(() => lines.slice())).slice(0, linesBefore.length);
  check(JSON.stringify(logAfter) === JSON.stringify(logBefore) && JSON.stringify(linesAfter) === JSON.stringify(linesBefore),
        'the lines already written to the log (and so to the export) do not change (' + logBefore.length + ' lines)');
  await page.evaluate(() => { window.__sim.stallNext = true; });
  await page.click('#btnFp100');
  let linesNow = [];
  await checkSoon(async () => { linesNow = (await page.evaluate(() => lines.slice())).slice(linesBefore.length);
                                return linesNow.some(l => l.endsWith(T.en.stall)) && !linesNow.some(l => l.includes('[app] fin du déplacement')) && await txt('#s_move') === 'last move: stall'; },
                  () => 'after the switch, the new [app] lines are in EN (' + JSON.stringify(linesNow.filter(l => l.includes('[app]'))) + ')');
  console.log('--- the remembered language');
  check(await page.evaluate(() => localStorage.getItem('emount-bench.lang')) === 'en', 'the choice is remembered (localStorage)');
  await page.reload();
  check(await page.evaluate(() => document.documentElement.lang) === 'en' && await txt('#btnConnect') === 'Connect',
        'reloaded (browser in fr-FR): the page comes back in EN');
  await page.click('#btnLang'); await page.reload();
  check(await page.evaluate(() => document.documentElement.lang) === 'fr' && await txt('#btnConnect') === 'Connecter',
        'switched back then reloaded: the page comes back in FR');
  await ctx.close();
}

/* ---- no interface text outside the dictionary ----
   Every text of the dictionary is marked ⟦…⟧ (inserted values included, they are inside the mark), the page is
   rewritten (applyLang), then walked through its states: before connection, connected, moving, move stalled, power
   off, start-up, fault, lens absent, disconnected. In each, every text of the page, visible or hidden, every title and
   every placeholder, stripped of its marks and of the apertures (f/1.8), must contain no letter. Excluded: the log (a
   record, checked separately), the lens identity (s_id) and the `t` line (s_t), which are the board's data, the page
   name (h1), the LOG ON/ALL/OFF commands (the protocol; their title is checked) and the FR/EN codes of the switch (its
   title is checked). A label hard-coded, or present in one language only, keeps its letters. */
const strip = s => { let r = String(s), p; do { p = r; r = r.replace(/⟦[^⟦⟧]*⟧/g, ''); } while (r !== p); return r.replace(/f\/[\d.—]*/g, ''); };
const hasLetter = s => /\p{L}/u.test(strip(s));
async function untranslated(browser) {
  console.log('--- no interface text outside the dictionary');
  const { ctx, page } = await open(browser, 'fr-FR');
  await page.evaluate(() => { for (const k in TEXTS) TEXTS[k] = TEXTS[k].map(v => '⟦' + v + '⟧'); applyLang(); });
  const n0 = await page.evaluate(() => lines.length);
  const leaks = async what => {
    const found = await page.evaluate(() => {
      const strip = s => { let r = String(s), p; do { p = r; r = r.replace(/⟦[^⟦⟧]*⟧/g, ''); } while (r !== p); return r.replace(/f\/[\d.—]*/g, ''); };
      const letter = s => /\p{L}/u.test(strip(s)), out = [];
      const w = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
      for (let n; (n = w.nextNode());) {
        const e = n.parentElement;
        if (e.closest('script, style, #log, #s_id, #s_t, #s_debug, .capname, h1, #btnLogOn, #btnLogAll, #btnLogOff, #btnLang')) continue;
        if (letter(n.nodeValue)) out.push((e.id || e.tagName) + ' : « ' + n.nodeValue + ' »');
      }
      for (const e of document.querySelectorAll('[title], [placeholder]'))
        for (const a of ['title', 'placeholder']) if (e.hasAttribute(a) && letter(e.getAttribute(a))) out.push((e.id || e.tagName) + ' @' + a + ' : « ' + e.getAttribute(a) + ' »');
      return out;
    });
    check(found.length === 0, what + ': no text outside the dictionary' + (found.length ? ' (' + found.join(' ; ') + ')' : ''));
  };
  const until = (f, arg) => page.waitForFunction(f, arg, { timeout: 10000 }).then(() => true, () => false);
  const stateHas = s => until(s => document.getElementById('s_state').textContent.includes(s), s);
  await leaks('before connection');
  await page.click('#btnConnect');
  check(await until(() => document.getElementById('s_state').textContent.includes('prêt') && document.getElementById('s_irange').textContent !== '—'), 'pseudo-language: connected, lens ready');
  await leaks('connected, lens ready');
  /* the wizard: a step under way, then recorded, then the package downloaded */
  await page.click('#btnCapStart');
  check(await until(() => !document.getElementById('btnCapStop').disabled), 'pseudo-language: step under way');
  await leaks('step under way');
  await page.click('#btnCapStop');
  check(await until(() => document.querySelectorAll('#capList .st').length === 1 && !document.getElementById('btnCapSave').disabled), 'pseudo-language: step recorded');
  await leaks('step recorded');
  await page.click('#btnCapSave');
  check(await until(() => !document.getElementById('capIssue').hidden), 'pseudo-language: recording downloaded');
  await leaks('recording downloaded');
  await page.click('#btnFp100');
  check(await until(() => document.getElementById('s_moving').textContent !== ''), 'pseudo-language: moving');
  await leaks('moving');
  await page.evaluate(() => { window.__sim.stallNext = true; }); await page.click('#btnFp100');
  check(await until(() => document.getElementById('s_move').textContent.includes('stall')), 'pseudo-language: move stalled');
  await leaks('move stalled');
  await page.click('#btnPowerOff');
  check(await until(() => document.getElementById('s_power').textContent !== ''), 'pseudo-language: power off');
  await leaks('power off');
  await page.click('#btnPowerOn'); await until(() => document.getElementById('s_power').textContent === '');
  await page.click('#btnReboot');
  check(await stateHas('occupé'), 'pseudo-language: start-up');
  await leaks('start-up (« occupé »)');
  await stateHas('prêt');
  await page.evaluate(() => { window.__sim.fault = true; });
  check(await stateHas('FAULT'), 'pseudo-language: fault');
  await leaks('fault');
  await page.evaluate(() => { window.__sim.fault = false; }); await stateHas('prêt');
  await page.evaluate(() => { window.__sim.present = false; });
  check(await stateHas('absent'), 'pseudo-language: lens absent');
  await leaks('lens absent');
  await page.evaluate(() => { window.__sim.present = true; }); await stateHas('prêt');
  /* The log: the [app] lines written by the page since the marking. */
  const app = (await page.evaluate(n => lines.slice(n), n0)).map(l => l.slice(l.indexOf(' ') + 1)).filter(l => l.startsWith('[app] '));
  const appBad = app.filter(l => hasLetter(l.slice(6)));
  check(app.length >= 5 && appBad.length === 0, 'log: the ' + app.length + ' [app] lines come from the dictionary' + (appBad.length ? ' (' + appBad.join(' ; ') + ')' : ''));
  /* The log: what the page adds when it decodes a frame (unknown reference, checksum, table, untiled, length,
     fragments); the decoded header (len= cls= seq=) and the frame names are the protocol. */
  const decs = await page.evaluate(() => ['* tx 70017 ~03 s12', '* rx 1 F0 0A 00 01 02 99 00 00 00 55', '* rx 2 F0 09 00 01 02 10 00 00 00 55',
    '* rx 3 +0/20#1 F0 14 00', '* rx 3 +0/20#1 F0 14 01'].map(l => { addLine(l.slice(2, 4), l); return [...lastEl.querySelectorAll('.dec')].map(d => d.textContent); }));
  const decBad = decs.flat().filter(d => hasLetter(d.replace(/len=\d+ cls=\d+ seq=\d+/, '').replace(/\b[0-9A-F]{2}:\S+/g, '')));
  check(decs.every(d => d.length > 0) && decBad.length === 0, 'log: the decoding annotations come from the dictionary' + (decBad.length ? ' (' + decBad.join(' ; ') + ')' : ''));
  await page.click('#btnDisconnect');
  check(await until(() => !document.getElementById('connDot').classList.contains('on')), 'pseudo-language: disconnected');
  await leaks('disconnected');
  await ctx.close();
}

(async () => {
  const browser = await chromium.launch({ executablePath: process.env.CHROMIUM_PATH || fs.readdirSync('/opt/pw-browsers').filter(d => d.startsWith('chromium-')).map(d => '/opt/pw-browsers/' + d + '/chrome-linux/chrome')[0] });
  await scenario(browser, 'fr');
  await scenario(browser, 'en');
  await startup(browser, 'fr');
  await startup(browser, 'en');
  await dictionary(browser);
  await defaults(browser);
  await toggle(browser);
  await recorder(browser);
  await unknownPosition(browser);
  await unknownScale(browser);
  await untranslated(browser);
  check(pageErrors.length === 0, 'no JavaScript error in the page (' + pageErrors.length + ' pageerror)');
  for (const e of pageErrors) console.log('       ' + (e.stack || e.message).split('\n').join('\n       '));
  console.log(fails + ' failure(s)');
  await browser.close();
  process.exit(fails ? 1 : 0);
})();
