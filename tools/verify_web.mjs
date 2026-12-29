#!/usr/bin/env node
// Drive the pen adventure in headless Chrome through the DevTools protocol.
import {spawn} from 'node:child_process';
import {mkdirSync, writeFileSync} from 'node:fs';
import {createServer} from 'node:net';
import {setTimeout as sleep} from 'node:timers/promises';

const site = process.argv[2] || 'build/web/site';
const artifacts = process.argv[3] || '/opt/cursor/artifacts';
mkdirSync(artifacts, {recursive: true});

function freePort() {
  return new Promise((resolve, reject) => {
    const s = createServer();
    s.listen(0, '127.0.0.1', () => {
      const {port} = s.address();
      s.close(() => resolve(port));
    });
    s.on('error', reject);
  });
}

async function waitHttp(url, tries = 50) {
  for (let i = 0; i < tries; ++i) {
    try {
      const r = await fetch(url);
      if (r.ok) return;
    } catch {}
    await sleep(100);
  }
  throw new Error('server did not start: ' + url);
}

class Cdp {
  constructor(ws) {
    this.ws = ws;
    this.id = 0;
    this.pending = new Map();
    this.ws.addEventListener('message', (ev) => {
      const msg = JSON.parse(ev.data);
      if (msg.id && this.pending.has(msg.id)) {
        const {resolve, reject} = this.pending.get(msg.id);
        this.pending.delete(msg.id);
        if (msg.error) reject(new Error(JSON.stringify(msg.error)));
        else resolve(msg.result);
      }
    });
  }
  send(method, params = {}) {
    const id = ++this.id;
    this.ws.send(JSON.stringify({id, method, params}));
    return new Promise((resolve, reject) => this.pending.set(id, {resolve, reject}));
  }
}

async function connect(port) {
  for (let i = 0; i < 50; ++i) {
    try {
      const list = await fetch(`http://127.0.0.1:${port}/json/list`).then((r) => r.json());
      const page = list.find((t) => t.type === 'page') || list[0];
      if (page?.webSocketDebuggerUrl) {
        const ws = new WebSocket(page.webSocketDebuggerUrl);
        await new Promise((resolve, reject) => {
          ws.addEventListener('open', resolve);
          ws.addEventListener('error', reject);
        });
        return new Cdp(ws);
      }
    } catch {}
    await sleep(100);
  }
  throw new Error('could not attach to Chrome');
}

async function evalExpr(cdp, expression) {
  const r = await cdp.send('Runtime.evaluate', {expression, returnByValue: true, awaitPromise: true});
  if (r.exceptionDetails) throw new Error(r.exceptionDetails.text + ' ' + expression);
  return r.result.value;
}

async function screenshot(cdp, name) {
  const {data} = await cdp.send('Page.captureScreenshot', {format: 'png'});
  const path = `${artifacts}/${name}`;
  writeFileSync(path, Buffer.from(data, 'base64'));
  return path;
}

async function waitReady(cdp) {
  for (let i = 0; i < 80; ++i) {
    const ready = await evalExpr(cdp, `!!(window.Module && Module._sketch_debug && document.getElementById('splash') && document.getElementById('splash').style.display === 'none')`);
    if (ready) return;
    await sleep(150);
  }
  throw new Error('app did not start');
}

function debugText(cdp) {
  return evalExpr(cdp, `Module.UTF8ToString(Module._sketch_debug())`);
}

async function waitDebug(cdp, pred, label) {
  let last = '';
  for (let i = 0; i < 40; ++i) {
    last = await debugText(cdp);
    if (pred(last)) return last;
    await sleep(150);
  }
  throw new Error(label + ' not reached: ' + last);
}

async function pen(cdp, type, x, y, extra = {}) {
  await cdp.send('Input.dispatchMouseEvent', {
    type,
    x,
    y,
    button: extra.button || 'none',
    buttons: extra.buttons ?? 0,
    clickCount: extra.clickCount ?? 0,
    pointerType: 'pen',
    force: extra.force ?? 0,
    tiltX: extra.tiltX ?? 0,
    tiltY: extra.tiltY ?? 0,
    twist: extra.twist ?? 0,
  });
}

const httpPort = await freePort();
const chromePort = await freePort();
const server = spawn('python3', ['-m', 'http.server', String(httpPort), '--bind', '127.0.0.1', '--directory', site], {stdio: 'ignore'});
const chrome = spawn('google-chrome', [
  '--headless=new', '--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader',
  `--remote-debugging-port=${chromePort}`, '--no-first-run', `--user-data-dir=/tmp/sketch-chrome-${chromePort}`,
  'about:blank',
], {stdio: 'ignore'});

const report = {ok: false};
try {
  await waitHttp(`http://127.0.0.1:${httpPort}/index.html`);
  const cdp = await connect(chromePort);
  await cdp.send('Page.enable');
  await cdp.send('Runtime.enable');
  await cdp.send('Emulation.setDeviceMetricsOverride', {width: 1280, height: 800, deviceScaleFactor: 1, mobile: false});
  await cdp.send('Page.navigate', {url: `http://127.0.0.1:${httpPort}/`});
  await waitReady(cdp);
  await sleep(300);
  report.start = await debugText(cdp);
  if (!/step=0/.test(report.start)) throw new Error('first launch did not open pen setup: ' + report.start);
  report.step1 = await screenshot(cdp, 'wizard_step_pressure.png');

  await pen(cdp, 'mousePressed', 520, 520, {button: 'left', buttons: 1, clickCount: 1, force: 0.2, tiltX: 4, tiltY: 2});
  await pen(cdp, 'mouseMoved', 600, 540, {button: 'left', buttons: 1, force: 0.25, tiltX: 4, tiltY: 2});
  await pen(cdp, 'mouseMoved', 700, 560, {button: 'left', buttons: 1, force: 0.85, tiltX: 5, tiltY: 2});
  await pen(cdp, 'mouseReleased', 700, 560, {button: 'left', buttons: 0, clickCount: 1, force: 0});
  report.afterPressure = await waitDebug(cdp, (t) => /r0=1/.test(t), 'pressure pass');
  report.step1pass = await screenshot(cdp, 'wizard_step_pressure_pass.png');
  await waitDebug(cdp, (t) => /step=1/.test(t), 'tilt step');

  await pen(cdp, 'mousePressed', 540, 600, {button: 'left', buttons: 1, clickCount: 1, force: 0.5, tiltX: 2, tiltY: 1});
  await pen(cdp, 'mouseMoved', 640, 610, {button: 'left', buttons: 1, force: 0.5, tiltX: 28, tiltY: -12});
  await pen(cdp, 'mouseReleased', 640, 610, {button: 'left', buttons: 0, clickCount: 1});
  report.afterTilt = await waitDebug(cdp, (t) => /r1=1/.test(t), 'tilt pass');
  await waitDebug(cdp, (t) => /step=2/.test(t), 'hover step');
  report.stepHover = await screenshot(cdp, 'wizard_step_hover.png');

  for (const [x, y] of [[500, 480], [560, 490], [620, 500], [680, 510]]) {
    await pen(cdp, 'mouseMoved', x, y, {buttons: 0, force: 0, tiltX: 10, tiltY: -6});
  }
  report.afterHover = await waitDebug(cdp, (t) => /r2=1/.test(t), 'hover pass');
  await waitDebug(cdp, (t) => /step=3/.test(t), 'barrel step');

  await pen(cdp, 'mouseMoved', 700, 530, {buttons: 2, force: 0, tiltX: 8, tiltY: -4});
  await pen(cdp, 'mousePressed', 710, 540, {button: 'left', buttons: 3, clickCount: 1, force: 0.4});
  await pen(cdp, 'mouseReleased', 710, 540, {button: 'left', buttons: 0, clickCount: 1});
  report.afterBarrel = await waitDebug(cdp, (t) => /r3=1/.test(t) || /barrel=1/.test(t), 'barrel pass');
  if (!/r3=1/.test(report.afterBarrel)) throw new Error('barrel buttons=2 did not pass: ' + report.afterBarrel);
  await waitDebug(cdp, (t) => /step=4/.test(t), 'eraser step');

  // Chrome CDP clamps pen buttons=32 to the tip bit, so also fire a page PointerEvent with buttons=32.
  await pen(cdp, 'mousePressed', 760, 580, {button: 'left', buttons: 32, clickCount: 1, force: 0.5});
  await evalExpr(cdp, `(() => {
    const c = document.getElementById('canvas');
    const fire = (type, x, y, buttons) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 9,
      clientX: x, clientY: y, buttons, pressure: buttons ? 0.55 : 0, tiltX: 6, tiltY: -3
    }));
    fire('pointerdown', 760, 580, 32);
    fire('pointermove', 800, 590, 32);
    fire('pointerup', 800, 590, 0);
    return true;
  })()`);
  report.afterEraser = await waitDebug(cdp, (t) => /eraser=1/.test(t), 'eraser seen');
  await waitDebug(cdp, (t) => /step=5/.test(t), 'finger step');

  const beforeTouch = await debugText(cdp);
  const penPts = (beforeTouch.match(/pen_pts=(\d+)/) || [])[1];
  await cdp.send('Input.dispatchTouchEvent', {type: 'touchStart', touchPoints: [{x: 900, y: 640, id: 1, force: 0.4}]});
  await cdp.send('Input.dispatchTouchEvent', {type: 'touchMove', touchPoints: [{x: 930, y: 650, id: 1, force: 0.4}]});
  await cdp.send('Input.dispatchTouchEvent', {type: 'touchEnd', touchPoints: []});
  report.afterTouch = await waitDebug(cdp, (t) => /r5=1/.test(t), 'finger pass');
  const penPtsAfter = (report.afterTouch.match(/pen_pts=(\d+)/) || [])[1];
  if (penPts !== penPtsAfter) throw new Error('touch drew a pen line');

  report.summaryDebug = await waitDebug(cdp, (t) => /step=7/.test(t), 'summary');
  for (const [w, h, name] of [[1280, 640, 'summary_1280x640.png'], [1280, 800, 'summary_1280x800.png'], [800, 1100, 'summary_800x1100.png']]) {
    await cdp.send('Emulation.setDeviceMetricsOverride', {width: w, height: h, deviceScaleFactor: 1, mobile: false});
    await sleep(350);
    report[name] = await screenshot(cdp, name);
  }
  report.profile = await evalExpr(cdp, `localStorage.getItem('sketchbook.penProfile')`);
  await cdp.send('Page.navigate', {url: `http://127.0.0.1:${httpPort}/`});
  await waitReady(cdp);
  report.afterSave = await debugText(cdp);

  report.checks = {
    pressure: /r0=1/.test(report.summaryDebug),
    tilt: /r1=1/.test(report.summaryDebug),
    hover: /r2=1/.test(report.summaryDebug),
    barrel: /r3=1/.test(report.summaryDebug),
    eraser: /r4=1/.test(report.summaryDebug),
    finger: /r5=1/.test(report.summaryDebug),
    screen: /r6=1/.test(report.summaryDebug),
    ua: /ua:/.test(report.summaryDebug),
    mode: /display-mode:/.test(report.summaryDebug),
    profile: !!(report.profile && report.profile.includes('"v":1') && report.profile.includes('"pressureMax"')),
    homeAfter: /test=0/.test(report.afterSave),
  };
  report.ok = Object.values(report.checks).every(Boolean);
  writeFileSync(`${artifacts}/verify_report.json`, JSON.stringify(report, null, 2));
  console.log(JSON.stringify(report.checks, null, 2));
  console.log(report.summaryDebug);
  if (!report.ok) process.exit(1);
} catch (err) {
  report.error = String(err && err.stack || err);
  writeFileSync(`${artifacts}/verify_report.json`, JSON.stringify(report, null, 2));
  console.error(report.error);
  process.exit(1);
} finally {
  chrome.kill('SIGKILL');
  server.kill('SIGKILL');
}
