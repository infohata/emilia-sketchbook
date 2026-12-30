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

function stampsOk(report) {
  return Object.values(report.brushDebug || {}).every((t) => /stamps=\d+/.test(t) && /draw=1/.test(t));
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
  const tiltStrokes = Number((report.afterTilt.match(/strokes=(\d+)/) || [])[1] || 0);
  if (tiltStrokes < 2) throw new Error('tilt stroke joined the first stroke: ' + report.afterTilt);
  await waitDebug(cdp, (t) => /step=2/.test(t), 'hover step');
  report.hoverDebug = await waitDebug(cdp, (t) => /log=1/.test(t), 'hover raw log');
  await cdp.send('Emulation.setDeviceMetricsOverride', {width: 823, height: 1142, deviceScaleFactor: 1.75, mobile: true});
  await sleep(350);
  report.log823 = await screenshot(cdp, 'raw_log_823x1142.png');
  await cdp.send('Emulation.setDeviceMetricsOverride', {width: 1280, height: 640, deviceScaleFactor: 1, mobile: false});
  await sleep(350);
  report.log1280 = await screenshot(cdp, 'raw_log_1280x640.png');
  await cdp.send('Emulation.setDeviceMetricsOverride', {width: 1280, height: 800, deviceScaleFactor: 1, mobile: false});
  await sleep(250);
  report.stepHover = await screenshot(cdp, 'wizard_step_hover.png');

  const penId = await evalExpr(cdp, `(() => {
    const text = window.sketchEventLog ? window.sketchEventLog() : '';
    const match = [...text.matchAll(/pointer(?:down|move|up) pen id=(\\d+)/g)].pop();
    return match ? Number(match[1]) : 1;
  })()`);
  await evalExpr(cdp, `(() => {
    const c = document.getElementById('canvas');
    const id = ${penId};
    for (const [x, y] of [[500, 480], [560, 490], [620, 500], [680, 510]]) {
      c.dispatchEvent(new PointerEvent('pointermove', {
        bubbles: true, cancelable: true, pointerType: 'mouse', pointerId: id,
        clientX: x, clientY: y, buttons: 0, pressure: 0
      }));
    }
    return true;
  })()`);
  report.afterHover = await waitDebug(cdp, (t) => /r2=1/.test(t), 'hover pass');
  report.eventLog = await evalExpr(cdp, `window.sketchEventLog ? window.sketchEventLog() : ''`);
  if (!/pointermove/.test(report.eventLog)) throw new Error('raw log missing pointermove: ' + report.eventLog);
  if (!/stroke pairs: down=\d+ up=\d+/.test(report.eventLog)) throw new Error('raw log missing down/up pairs: ' + report.eventLog);
  await waitDebug(cdp, (t) => /step=3/.test(t), 'barrel step');
  report.barrelLog = await waitDebug(cdp, (t) => /log=1/.test(t), 'barrel raw log');

  await evalExpr(cdp, `(() => {
    const c = document.getElementById('canvas');
    c.dispatchEvent(new PointerEvent('pointermove', {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: ${penId},
      clientX: 700, clientY: 530, buttons: 0, button: 5, pressure: 0
    }));
    c.dispatchEvent(new MouseEvent('contextmenu', {
      bubbles: true, cancelable: true, clientX: 710, clientY: 540, button: 2, buttons: 2
    }));
    return true;
  })()`);
  report.afterBarrel = await waitDebug(cdp, (t) => /r3=1/.test(t) || /barrel=1/.test(t), 'barrel pass');
  if (!/r3=1/.test(report.afterBarrel)) throw new Error('side button contextmenu/button=5 did not pass: ' + report.afterBarrel);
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
  const strokesBefore = Number((report.summaryDebug.match(/strokes=(\d+)/) || [])[1] || 0);
  await evalExpr(cdp, `(() => {
    const c = document.getElementById('canvas');
    const fire = (type, x, y, buttons, pressure) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 21,
      clientX: x, clientY: y, buttons, pressure
    }));
    fire('pointerdown', 180, 700, 1, 0.6);
    fire('pointermove', 260, 700, 1, 0.6);
    fire('pointerup', 260, 700, 0, 0);
    fire('pointerdown', 420, 700, 1, 0.6);
    fire('pointermove', 500, 700, 1, 0.6);
    fire('pointerup', 500, 700, 0, 0);
    return true;
  })()`);
  report.afterTwoStrokes = await waitDebug(cdp, (t) => {
    const n = Number((t.match(/strokes=(\d+)/) || [])[1] || 0);
    return n === strokesBefore + 2;
  }, 'two separate strokes');
  await evalExpr(cdp, `(() => {
    const c = document.getElementById('canvas');
    const fire = (type, x, y, buttons, pressure) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 11,
      clientX: x, clientY: y, buttons, pressure
    }));
    fire('pointerdown', 180, 740, 1, 0.5);
    fire('pointermove', 250, 740, 1, 0.5);
    fire('pointerdown', 420, 740, 1, 0.5);
    fire('pointermove', 500, 740, 1, 0.5);
    fire('pointerup', 500, 740, 0, 0);
    return true;
  })()`);
  report.afterMissingUp = await waitDebug(cdp, (t) => {
    const n = Number((t.match(/strokes=(\d+)/) || [])[1] || 0);
    return n === strokesBefore + 4;
  }, 'missing pointerup still splits strokes');
  report.strokeLog = await evalExpr(cdp, `window.sketchEventLog ? window.sketchEventLog() : ''`);
  if (!/stroke pairs:/.test(report.strokeLog)) throw new Error('stroke pair log missing');
  for (const [w, h, dpr, mobile, name] of [
    [823, 1142, 1.75, true, 'summary_823x1142.png'],
    [1280, 640, 1, false, 'summary_1280x640.png'],
    [1280, 800, 1, false, 'summary_1280x800.png'],
    [800, 1100, 1, false, 'summary_800x1100.png'],
  ]) {
    await cdp.send('Emulation.setDeviceMetricsOverride', {width: w, height: h, deviceScaleFactor: dpr, mobile});
    await sleep(350);
    report[name] = await screenshot(cdp, name);
  }
  report.profile = await evalExpr(cdp, `localStorage.getItem('sketchbook.penProfile')`);
  await cdp.send('Emulation.setDeviceMetricsOverride', {width: 1280, height: 800, deviceScaleFactor: 1, mobile: false});
  await cdp.send('Page.navigate', {url: `http://127.0.0.1:${httpPort}/`});
  await waitReady(cdp);
  report.afterSave = await debugText(cdp);
  if (!/draw=1/.test(report.afterSave)) throw new Error('saved profile did not open drawing: ' + report.afterSave);

  const brushes = ['pencil', 'ink', 'marker', 'airbrush', 'eraser'];
  report.brushDebug = {};
  report.frameMs = [];
  for (let i = 0; i < brushes.length; ++i) {
    await evalExpr(cdp, `Module._sketch_set_brush(${i})`);
    const y = 180 + i * 70;
    await evalExpr(cdp, `(() => {
      const c = document.getElementById('canvas');
      const fire = (type, x, y, buttons, pressure, tiltX, tiltY) => c.dispatchEvent(new PointerEvent(type, {
        bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 31,
        clientX: x, clientY: y, buttons, pressure, tiltX, tiltY
      }));
      fire('pointerdown', 160, ${y}, 1, 0.18, 4, 2);
      for (let s = 1; s <= 8; ++s) {
        fire('pointermove', 160 + s * 40, ${y} + Math.sin(s) * 10, 1, 0.18 + s * 0.09, 8 + s * 4, -6);
      }
      fire('pointerup', 480, ${y}, 0, 0, 0, 0);
      return true;
    })()`);
    await sleep(80);
    const dbg = await debugText(cdp);
    report.brushDebug[brushes[i]] = dbg;
    const ms = Number((dbg.match(/frame_ms=([0-9.]+)/) || [])[1] || 0);
    report.frameMs.push(ms);
    if (!/draw=1/.test(dbg)) throw new Error(brushes[i] + ' left drawing mode: ' + dbg);
  }
  const stamps = Number(((await debugText(cdp)).match(/stamps=(\d+)/) || [])[1] || 0);
  if (stamps < 20) throw new Error('brushes did not stamp enough: ' + stamps);

  await evalExpr(cdp, `Module._sketch_set_brush(1)`);
  const beforeSplit = Number(((await debugText(cdp)).match(/strokes=(\d+)/) || [])[1] || 0);
  await evalExpr(cdp, `(() => {
    const c = document.getElementById('canvas');
    const fire = (type, x, y, buttons, pressure) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 41,
      clientX: x, clientY: y, buttons, pressure, tiltX: 6, tiltY: -3
    }));
    fire('pointerdown', 180, 560, 1, 0.55);
    fire('pointermove', 280, 560, 1, 0.55);
    fire('pointerup', 280, 560, 0, 0);
    fire('pointerdown', 420, 560, 1, 0.55);
    fire('pointermove', 520, 560, 1, 0.55);
    fire('pointerup', 520, 560, 0, 0);
    fire('pointerdown', 180, 600, 1, 0.5);
    fire('pointermove', 260, 600, 1, 0.5);
    fire('pointerdown', 420, 600, 1, 0.5);
    fire('pointermove', 520, 600, 1, 0.5);
    fire('pointerup', 520, 600, 0, 0);
    return true;
  })()`);
  report.afterDrawSplit = await waitDebug(cdp, (t) => {
    const n = Number((t.match(/strokes=(\d+)/) || [])[1] || 0);
    return n === beforeSplit + 4;
  }, 'drawing strokes stay split');
  report.draw1280x800 = await screenshot(cdp, 'draw_1280x800.png');

  const live = [];
  await evalExpr(cdp, `Module._sketch_set_brush(1)`);
  await evalExpr(cdp, `(() => {
    const c = document.getElementById('canvas');
    c.dispatchEvent(new PointerEvent('pointerdown', {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 51,
      clientX: 200, clientY: 240, buttons: 1, pressure: 0.4, tiltX: 10, tiltY: -4
    }));
    return true;
  })()`);
  for (let s = 1; s <= 6; ++s) {
    await evalExpr(cdp, `document.getElementById('canvas').dispatchEvent(new PointerEvent('pointermove', {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 51,
      clientX: ${200 + s * 30}, clientY: 240, buttons: 1, pressure: 0.55, tiltX: 12, tiltY: -5
    }))`);
    await sleep(40);
    const dbg = await debugText(cdp);
    live.push(Number((dbg.match(/frame_ms=([0-9.]+)/) || [])[1] || 0));
  }
  await evalExpr(cdp, `document.getElementById('canvas').dispatchEvent(new PointerEvent('pointerup', {
    bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 51,
    clientX: 380, clientY: 240, buttons: 0, pressure: 0
  }))`);
  report.liveFrameMs = live;

  await cdp.send('Emulation.setDeviceMetricsOverride', {width: 823, height: 1142, deviceScaleFactor: 1.75, mobile: true});
  await sleep(400);
  await evalExpr(cdp, `(() => {
    const c = document.getElementById('canvas');
    const fire = (type, x, y, buttons, pressure) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 61,
      clientX: x, clientY: y, buttons, pressure, tiltX: 18, tiltY: -8
    }));
    fire('pointerdown', 120, 420, 1, 0.35);
    fire('pointermove', 280, 460, 1, 0.8);
    fire('pointerup', 280, 460, 0, 0);
    return true;
  })()`);
  await sleep(80);
  report.draw823 = await screenshot(cdp, 'draw_823x1142.png');
  report.draw823debug = await debugText(cdp);
  await cdp.send('Emulation.setDeviceMetricsOverride', {width: 1280, height: 640, deviceScaleFactor: 1, mobile: false});
  await sleep(400);
  await evalExpr(cdp, `(() => {
    const c = document.getElementById('canvas');
    const fire = (type, x, y, buttons, pressure) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 62,
      clientX: x, clientY: y, buttons, pressure, tiltX: 10, tiltY: -4
    }));
    fire('pointerdown', 700, 220, 1, 0.4);
    fire('pointermove', 980, 260, 1, 0.75);
    fire('pointerup', 980, 260, 0, 0);
    return true;
  })()`);
  await sleep(80);
  report.draw1280 = await screenshot(cdp, 'draw_1280x640.png');
  report.draw1280debug = await debugText(cdp);

  report.sizes = {
    wasm: (await fetch(`http://127.0.0.1:${httpPort}/index.wasm`).then((r) => r.arrayBuffer())).byteLength,
    js: (await fetch(`http://127.0.0.1:${httpPort}/index.js`).then((r) => r.arrayBuffer())).byteLength,
  };

  report.checks = {
    pressure: /r0=1/.test(report.summaryDebug),
    tilt: /r1=1/.test(report.summaryDebug),
    hover: /r2=1/.test(report.summaryDebug),
    barrel: /r3=1/.test(report.summaryDebug),
    eraser: /r4=1/.test(report.summaryDebug),
    finger: /r5=1/.test(report.summaryDebug),
    screen: /r6=1/.test(report.summaryDebug),
    ua: /ua:/.test(report.summaryDebug),
    uaData: /ua-data:/.test(report.summaryDebug),
    log: /pointermove/.test(report.eventLog || ''),
    strokes: /strokes=/.test(report.afterTwoStrokes || '') && /strokes=/.test(report.afterMissingUp || ''),
    pairs: /stroke pairs:/.test(report.strokeLog || ''),
    mode: /display-mode:/.test(report.summaryDebug),
    profile: !!(report.profile && report.profile.includes('"v":1') && report.profile.includes('"pressureMax"')),
    drawAfter: /draw=1/.test(report.afterSave),
    brushes: stampsOk(report),
    drawSplit: /strokes=/.test(report.afterDrawSplit || ''),
    float16: /float16=1/.test(report.draw823debug || '') || /float16=1/.test(report.afterSave || ''),
    frame: (report.liveFrameMs || []).length > 0 && (report.liveFrameMs || []).every((n) => n >= 0),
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
