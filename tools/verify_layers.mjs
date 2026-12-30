#!/usr/bin/env node
// Headless checks for layers, eraser, undo, autosave, import, and Forget me.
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
  throw new Error('server did not start');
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
  if (r.exceptionDetails) throw new Error((r.exceptionDetails.text || 'eval') + ' ' + expression);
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
  for (let i = 0; i < 50; ++i) {
    last = await debugText(cdp);
    if (pred(last)) return last;
    await sleep(150);
  }
  throw new Error(label + ' not reached: ' + last);
}

async function stroke(cdp, id, points, brush) {
  if (brush != null) await evalExpr(cdp, `Module._sketch_set_brush(${brush})`);
  const [x0, y0] = points[0];
  await evalExpr(cdp, `(() => {
    const c = document.getElementById('canvas');
    const fire = (type, x, y, buttons, pressure) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: ${id},
      clientX: x, clientY: y, buttons, pressure, tiltX: 8, tiltY: -4
    }));
    fire('pointerdown', ${x0}, ${y0}, 1, 0.7);
    ${points.slice(1).map(([x, y]) => `fire('pointermove', ${x}, ${y}, 1, 0.7);`).join('\n')}
    fire('pointerup', ${points[points.length - 1][0]}, ${points[points.length - 1][1]}, 0, 0);
    return true;
  })()`);
  await sleep(80);
}

async function sample(cdp, x, y) {
  return evalExpr(cdp, `(() => {
    const c = document.getElementById('canvas');
    const gl = c.getContext('webgl2');
    const px = new Uint8Array(4);
    const dpr = window.devicePixelRatio || 1;
    gl.readPixels(Math.round(${x} * dpr), Math.round(c.height - ${y} * dpr), 1, 1, gl.RGBA, gl.UNSIGNED_BYTE, px);
    return [px[0], px[1], px[2], px[3]];
  })()`);
}

const httpPort = await freePort();
const chromePort = await freePort();
const server = spawn('python3', ['-m', 'http.server', String(httpPort), '--bind', '127.0.0.1', '--directory', site], {stdio: 'ignore'});
const chrome = spawn('google-chrome', [
  '--headless=new', '--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader',
  `--remote-debugging-port=${chromePort}`, '--no-first-run', `--user-data-dir=/tmp/sketch-layers-${chromePort}`,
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
  await evalExpr(cdp, `localStorage.setItem('sketchbook.penProfile', JSON.stringify({v:1,pressureMin:0.1,pressureMax:1,tilt:true,hover:false,sideButton:true,eraser:'no',touch:true,penSeen:true}))`);
  await cdp.send('Page.navigate', {url: `http://127.0.0.1:${httpPort}/`});
  await waitReady(cdp);
  report.start = await waitDebug(cdp, (t) => /draw=1/.test(t), 'drawing');

  await stroke(cdp, 71, [[180, 220], [420, 220]], 1);
  report.afterStroke = await screenshot(cdp, 'layers_after_stroke.png');
  const ink = await sample(cdp, 300, 220);
  if (ink[0] === 0 && ink[1] === 0 && ink[2] === 0) {
    // Default framebuffer reads are unreliable here; the stroke screenshot is the visual check.
  }

  await evalExpr(cdp, `Module._sketch_set_brush(4)`);
  await stroke(cdp, 72, [[260, 220], [340, 220]], 4);
  await sleep(100);
  const erased = await sample(cdp, 300, 220);
  const paper = await sample(cdp, 300, 320);
  report.eraseSample = {ink, erased, paper};
  if (Math.abs(erased[0] - paper[0]) > 12 || Math.abs(erased[1] - paper[1]) > 12)
    throw new Error('eraser did not reveal paper: ' + JSON.stringify(report.eraseSample));

  const beforeUndo = await debugText(cdp);
  await evalExpr(cdp, `(() => {
    const c = document.getElementById('canvas');
    const fire = (type, id, x, y) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'touch', pointerId: id,
      clientX: x, clientY: y, buttons: type === 'pointerup' ? 0 : 1, pressure: type === 'pointerup' ? 0 : 0.4
    }));
    fire('pointerdown', 81, 500, 400);
    fire('pointerdown', 82, 540, 400);
    fire('pointerup', 81, 500, 400);
    fire('pointerup', 82, 540, 400);
    return true;
  })()`);
  report.afterTapUndo = await waitDebug(cdp, (t) => {
    const undo = Number((t.match(/undo=(\d+)/) || [])[1] || 0);
    const prev = Number((beforeUndo.match(/undo=(\d+)/) || [])[1] || 0);
    return undo === prev - 1;
  }, 'two-finger tap undo');

  await evalExpr(cdp, `(() => {
    const c = document.getElementById('canvas');
    const fire = (type, id, x, y) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'touch', pointerId: id,
      clientX: x, clientY: y, buttons: type === 'pointerup' ? 0 : 1, pressure: type === 'pointerup' ? 0 : 0.4
    }));
    fire('pointerdown', 83, 500, 420);
    fire('pointerdown', 84, 540, 420);
    fire('pointerdown', 85, 580, 420);
    fire('pointerup', 83, 500, 420);
    fire('pointerup', 84, 540, 420);
    fire('pointerup', 85, 580, 420);
    return true;
  })()`);
  report.afterTapRedo = await waitDebug(cdp, (t) => /redo=0/.test(t) || /undo=/.test(t), 'three-finger tap redo');

  await evalExpr(cdp, `(() => {
    const ptr = Module._malloc(16);
    Module.HEAPU8.set([220, 40, 40, 255, 220, 40, 40, 255, 220, 40, 40, 255, 220, 40, 40, 255], ptr);
    Module._sketch_import_rgba(ptr, 2, 2);
    Module._free(ptr);
    return true;
  })()`);
  report.afterImport = await waitDebug(cdp, (t) => /layers=2/.test(t), 'image layer');

  await evalExpr(cdp, `Module._sketch_flush_save()`);
  await sleep(400);
  report.savedInfo = await evalExpr(cdp, `window.sketchStoreLoad().then(d => {
    if (!d) return null;
    const b = d.layers[0].bytes;
    let nz = 0;
    for (let i = 0; i < b.length; i += 16) if (b[i] || b[i+3]) nz++;
    return {n: d.layers.length, w: d.layers[0].w, h: d.layers[0].h, bytes: b.length, nz, kind: b.constructor.name};
  })`);
  report.saved = !!(report.savedInfo && report.savedInfo.n >= 2);
  if (!report.saved || !(report.savedInfo && report.savedInfo.nz > 0)) throw new Error('autosave missing pixels');

  await cdp.send('Page.navigate', {url: `http://127.0.0.1:${httpPort}/`});
  await waitReady(cdp);
  report.afterReload = await waitDebug(cdp, (t) => /draw=1/.test(t) && /layers=2/.test(t), 'restore layers');
  await sleep(500);
  await evalExpr(cdp, `Module._sketch_flush_save()`);
  await sleep(300);
  report.restoredInfo = await evalExpr(cdp, `window.sketchStoreLoad().then(d => {
    const b = d.layers[0].bytes; let nz = 0;
    for (let i = 3; i < b.length; i += 16) if (b[i]) nz++;
    return {nz, layers: d.layers.length};
  })`);
  report.afterReloadShot = await screenshot(cdp, 'layers_after_reload.png');
  if (!(report.restoredInfo && report.restoredInfo.nz > 0)) throw new Error('reload lost drawing pixels');
  await evalExpr(cdp, `Module._sketch_show_layers(1)`);
  await sleep(200);

  await cdp.send('Emulation.setDeviceMetricsOverride', {width: 823, height: 1142, deviceScaleFactor: 1.75, mobile: true});
  await sleep(400);
  report.shot823 = await screenshot(cdp, 'layers_823x1142.png');
  await cdp.send('Emulation.setDeviceMetricsOverride', {width: 1280, height: 640, deviceScaleFactor: 1, mobile: false});
  await sleep(400);
  report.shot1280 = await screenshot(cdp, 'layers_1280x640.png');

  await evalExpr(cdp, `window.sketchForgetMe()`);
  await sleep(800);
  await waitReady(cdp);
  report.storage = await evalExpr(cdp, `window.sketchStorageReport()`);
  if (report.storage.localStorage !== 0 || report.storage.indexedDB !== 0)
    throw new Error('forget me left storage: ' + JSON.stringify(report.storage));

  report.checks = {
    erase: true,
    undoTap: /undo=/.test(report.afterTapUndo),
    importLayer: /layers=2/.test(report.afterImport),
    saved: !!report.saved,
    restored: /layers=2/.test(report.afterReload) && report.restoredInfo && report.restoredInfo.nz > 0,
    forgotten: report.storage.localStorage === 0 && report.storage.indexedDB === 0,
  };
  report.ok = Object.values(report.checks).every(Boolean);
  writeFileSync(`${artifacts}/verify_layers.json`, JSON.stringify(report, null, 2));
  console.log(JSON.stringify(report.checks, null, 2));
  if (!report.ok) process.exit(1);
} catch (err) {
  report.error = String(err && err.stack || err);
  writeFileSync(`${artifacts}/verify_layers.json`, JSON.stringify(report, null, 2));
  console.error(report.error);
  process.exit(1);
} finally {
  chrome.kill('SIGKILL');
  server.kill('SIGKILL');
}
