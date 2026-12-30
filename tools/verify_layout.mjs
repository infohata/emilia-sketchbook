#!/usr/bin/env node
// Headless checks that toolbar swatches, Setup, More, and floating panels stay on screen.
import {spawn} from 'node:child_process';
import {mkdirSync, writeFileSync} from 'node:fs';
import {createServer} from 'node:net';
import {setTimeout as sleep} from 'node:timers/promises';

const site = process.argv[2] || 'build/web/site';
const artifacts = process.argv[3] || '/opt/cursor/artifacts';
mkdirSync(artifacts, {recursive: true});

const sizes = [
  {width: 823, height: 1142, dpr: 1, mobile: true},
  {width: 1142, height: 823, dpr: 1, mobile: false},
];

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

async function waitHttp(url) {
  for (let i = 0; i < 50; ++i) {
    try { if ((await fetch(url)).ok) return; } catch {}
    await sleep(100);
  }
  throw new Error('server did not start');
}

class Cdp {
  constructor(ws) {
    this.ws = ws; this.id = 0; this.pending = new Map();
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
        await new Promise((resolve, reject) => { ws.addEventListener('open', resolve); ws.addEventListener('error', reject); });
        return new Cdp(ws);
      }
    } catch {}
    await sleep(100);
  }
  throw new Error('could not attach');
}

async function evalExpr(cdp, expression) {
  const r = await cdp.send('Runtime.evaluate', {expression, returnByValue: true, awaitPromise: true});
  if (r.exceptionDetails) throw new Error((r.exceptionDetails.text || 'eval') + ' ' + expression);
  return r.result.value;
}

async function screenshot(cdp, name) {
  const {data} = await cdp.send('Page.captureScreenshot', {format: 'png'});
  writeFileSync(`${artifacts}/${name}`, Buffer.from(data, 'base64'));
}

async function waitReady(cdp) {
  for (let i = 0; i < 80; ++i) {
    if (await evalExpr(cdp, `!!(window.Module && Module._sketch_debug_layout && document.getElementById('splash').style.display === 'none')`)) return;
    await sleep(150);
  }
  throw new Error('app did not start');
}

function parseLayout(text) {
  const out = {};
  for (const line of text.split('\n')) {
    const m = line.match(/^([a-z0-9]+)=([0-9.]+),([0-9.]+)(?:,([0-9.]+),([0-9.]+))?$/);
    if (!m) continue;
    if (m[1] === 'view') out.view = {w: Number(m[2]), h: Number(m[3])};
    else out[m[1]] = {x: Number(m[2]), y: Number(m[3]), w: Number(m[4]), h: Number(m[5])};
  }
  return out;
}

function fullyVisible(rect, view, label) {
  if (!rect) throw new Error(label + ' missing');
  if (rect.w < 43 || rect.h < 43) throw new Error(label + ' smaller than 44px: ' + JSON.stringify(rect));
  if (rect.x < -0.5 || rect.y < -0.5 || rect.x + rect.w > view.w + 0.5 || rect.y + rect.h > view.h + 0.5) {
    throw new Error(label + ' cut off: ' + JSON.stringify(rect) + ' view ' + JSON.stringify(view));
  }
}

function panelOnScreen(rect, view, label) {
  if (!rect) throw new Error(label + ' missing');
  if (rect.w < 43 || rect.h < 43) throw new Error(label + ' too small: ' + JSON.stringify(rect));
  if (rect.x < -0.5 || rect.y < -0.5 || rect.x + rect.w > view.w + 0.5 || rect.y + rect.h > view.h + 0.5) {
    throw new Error(label + ' off screen: ' + JSON.stringify(rect) + ' view ' + JSON.stringify(view));
  }
}

async function readLayout(cdp) {
  return parseLayout(await evalExpr(cdp, `Module.UTF8ToString(Module._sketch_debug_layout())`));
}

async function pen(cdp, type, x, y, extra = {}) {
  await cdp.send('Input.dispatchMouseEvent', {
    type, x, y,
    button: extra.button || 'none',
    buttons: extra.buttons ?? 0,
    clickCount: extra.clickCount ?? 0,
    pointerType: 'pen',
    force: extra.force ?? 0,
  });
}

async function touchDrag(cdp, x0, y0, x1, y1) {
  await evalExpr(cdp, `(() => {
    const c = document.getElementById('canvas');
    const fire = (type, x, y, buttons) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'touch', pointerId: 41,
      clientX: x, clientY: y, buttons, pressure: buttons ? 0.6 : 0
    }));
    fire('pointerdown', ${x0}, ${y0}, 1);
    const steps = 8;
    for (let i = 1; i <= steps; ++i) {
      const t = i / steps;
      fire('pointermove', ${x0} + (${x1} - ${x0}) * t, ${y0} + (${y1} - ${y0}) * t, 1);
    }
    fire('pointerup', ${x1}, ${y1}, 0);
    return true;
  })()`);
  await sleep(120);
}

function zoomOf(text) {
  const m = String(text).match(/zoom=([0-9.]+)/);
  return m ? Number(m[1]) : -1;
}

async function penDrag(cdp, x0, y0, x1, y1) {
  await pen(cdp, 'mouseMoved', x0, y0);
  await sleep(80);
  await pen(cdp, 'mousePressed', x0, y0, {button: 'left', buttons: 1, clickCount: 1, force: 0.6});
  const steps = 8;
  for (let i = 1; i <= steps; ++i) {
    const t = i / steps;
    await pen(cdp, 'mouseMoved', x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, {buttons: 1, force: 0.6});
    await sleep(30);
  }
  await pen(cdp, 'mouseReleased', x1, y1, {button: 'left', buttons: 0, clickCount: 1});
  await sleep(200);
}

async function penTap(cdp, x, y) {
  await pen(cdp, 'mouseMoved', x, y);
  await sleep(40);
  await pen(cdp, 'mousePressed', x, y, {button: 'left', buttons: 1, clickCount: 1, force: 0.5});
  await sleep(40);
  await pen(cdp, 'mouseReleased', x, y, {button: 'left', buttons: 0, clickCount: 1});
  await sleep(120);
}

async function setView(cdp, width, height, mobile) {
  await cdp.send('Emulation.setDeviceMetricsOverride', {
    width, height, deviceScaleFactor: 1, mobile,
  });
  await sleep(350);
}

function strokeCount(text) {
  const m = String(text).match(/strokes=(\d+)/);
  return m ? Number(m[1]) : -1;
}

const httpPort = await freePort();
const chromePort = await freePort();
const server = spawn('python3', ['-m', 'http.server', String(httpPort), '--bind', '127.0.0.1', '--directory', site], {stdio: 'ignore'});
const chrome = spawn('google-chrome', [
  '--headless=new', '--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader',
  `--remote-debugging-port=${chromePort}`, '--no-first-run', `--user-data-dir=/tmp/sketch-layout-${chromePort}`,
  'about:blank',
], {stdio: 'ignore'});

const report = {ok: false, sizes: {}};
try {
  await waitHttp(`http://127.0.0.1:${httpPort}/index.html`);
  const cdp = await connect(chromePort);
  await cdp.send('Page.enable');
  await cdp.send('Runtime.enable');
  await cdp.send('Emulation.setDeviceMetricsOverride', {width: 823, height: 1142, deviceScaleFactor: 1, mobile: true});
  await cdp.send('Page.navigate', {url: `http://127.0.0.1:${httpPort}/`});
  await waitReady(cdp);
  await evalExpr(cdp, `localStorage.setItem('sketchbook.penProfile', JSON.stringify({v:1,pressureMin:0.1,pressureMax:1,penSeen:true,sideButton:true}))`);

  for (const size of sizes) {
    const key = `${size.width}x${size.height}`;
    await cdp.send('Emulation.setDeviceMetricsOverride', {
      width: size.width, height: size.height, deviceScaleFactor: size.dpr, mobile: size.mobile,
    });
    await cdp.send('Page.navigate', {url: `http://127.0.0.1:${httpPort}/`});
    await waitReady(cdp);
    await sleep(400);
    await evalExpr(cdp, `Module._sketch_show_more(0)`);
    await sleep(200);
    const layout = parseLayout(await evalExpr(cdp, `Module.UTF8ToString(Module._sketch_debug_layout())`));
    if (!layout.view) throw new Error(key + ' missing view');
    fullyVisible(layout.setup, layout.view, key + ' setup');
    for (let i = 0; i < 10; ++i) fullyVisible(layout['swatch' + i], layout.view, key + ' swatch' + i);
    await screenshot(cdp, `layout_${key}.png`);

    await evalExpr(cdp, `Module._sketch_show_more(1)`);
    await sleep(250);
    const more = parseLayout(await evalExpr(cdp, `Module.UTF8ToString(Module._sketch_debug_layout())`));
    fullyVisible(more.forget, more.view, key + ' forget');
    fullyVisible(more.close, more.view, key + ' close');
    if (!more.more) throw new Error(key + ' more panel missing');
    for (const name of ['forget', 'close']) {
      const rect = more[name];
      if (rect.x < more.more.x - 0.5 || rect.y < more.more.y - 0.5 ||
          rect.x + rect.w > more.more.x + more.more.w + 0.5 ||
          rect.y + rect.h > more.more.y + more.more.h + 0.5) {
        throw new Error(key + ' ' + name + ' clipped by More panel: ' + JSON.stringify(rect) + ' panel ' + JSON.stringify(more.more));
      }
    }
    await screenshot(cdp, `layout_more_${key}.png`);
    report.sizes[key] = {toolbar: layout, more};
  }

  // Drag the Layers panel toward the portrait edge, then rotate and keep it on screen.
  await setView(cdp, 823, 1142, true);
  await cdp.send('Page.navigate', {url: `http://127.0.0.1:${httpPort}/`});
  await waitReady(cdp);
  await sleep(400);
  await evalExpr(cdp, `Module._sketch_show_layers(1)`);
  await sleep(250);
  let layers = await readLayout(cdp);
  if (!layers.layersgrip || layers.layersgrip.h < 43) {
    throw new Error('layers grab handle missing or short: ' + JSON.stringify(layers.layersgrip));
  }
  const beforeStrokes = strokeCount(await evalExpr(cdp, `Module.UTF8ToString(Module._sketch_debug())`));
  const grip = layers.layersgrip;
  const targetX = Math.min(layers.view.w - 24, grip.x + grip.w + 280);
  const targetY = Math.min(layers.view.h - 24, grip.y + 520);
  await penDrag(cdp, grip.x + grip.w * 0.5, grip.y + grip.h * 0.5, targetX, targetY);
  layers = await readLayout(cdp);
  panelOnScreen(layers.layers, layers.view, 'portrait layers after drag');
  const afterStrokes = strokeCount(await evalExpr(cdp, `Module.UTF8ToString(Module._sketch_debug())`));
  if (afterStrokes !== beforeStrokes) {
    throw new Error('dragging Layers drew on the canvas: ' + beforeStrokes + ' -> ' + afterStrokes);
  }
  const saved = await evalExpr(cdp, `localStorage.getItem('sketchbook.panels') || ''`);
  if (!saved.includes('layers')) throw new Error('panel position was not saved: ' + saved);
  if (/more=0(\.0)?,0(\.0)?/.test(saved) || /picker=0(\.0)?,0(\.0)?/.test(saved)) {
    throw new Error('unset panel positions were saved: ' + saved);
  }
  await evalExpr(cdp, `(() => {
    const c = document.getElementById('canvas');
    const fire = (type, x, y, buttons) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 51,
      clientX: x, clientY: y, buttons, pressure: buttons ? 0.7 : 0, tiltX: 4, tiltY: 2
    }));
    fire('pointerdown', 180, 220, 1);
    fire('pointermove', 260, 220, 1);
    fire('pointerup', 260, 220, 0);
    return true;
  })()`);
  await sleep(150);
  const inkBefore = await evalExpr(cdp, `Module._sketch_debug_pixel(220, 220)`);
  const beforeFinger = await readLayout(cdp);
  const beforeZoom = zoomOf(await evalExpr(cdp, `Module.UTF8ToString(Module._sketch_debug())`));
  const fingerGrip = beforeFinger.layersgrip;
  if (!fingerGrip) throw new Error('layers grip missing before finger drag');
  await penDrag(cdp, fingerGrip.x + fingerGrip.w * 0.5, fingerGrip.y + fingerGrip.h * 0.5,
                fingerGrip.x + fingerGrip.w * 0.5 - 80, fingerGrip.y + fingerGrip.h * 0.5);
  const afterFinger = await readLayout(cdp);
  panelOnScreen(afterFinger.layers, afterFinger.view, 'portrait layers after finger drag');
  if (Math.hypot(afterFinger.layers.x - beforeFinger.layers.x, afterFinger.layers.y - beforeFinger.layers.y) < 20) {
    throw new Error('panel drag did not move Layers: ' + JSON.stringify({before: beforeFinger.layers, after: afterFinger.layers}));
  }
  const touchGrip = afterFinger.layersgrip;
  await touchDrag(cdp, touchGrip.x + touchGrip.w * 0.5, touchGrip.y + touchGrip.h * 0.5,
                  touchGrip.x + touchGrip.w * 0.5 - 80, touchGrip.y + touchGrip.h * 0.5 + 30);
  const afterZoom = zoomOf(await evalExpr(cdp, `Module.UTF8ToString(Module._sketch_debug())`));
  if (Math.abs(afterZoom - beforeZoom) > 0.001) {
    throw new Error('finger drag on Layers changed canvas zoom: ' + beforeZoom + ' -> ' + afterZoom);
  }
  const inkAfter = await evalExpr(cdp, `Module._sketch_debug_pixel(220, 220)`);
  if (inkAfter !== inkBefore) {
    throw new Error('finger drag on Layers moved the canvas: ' + inkBefore + ' -> ' + inkAfter);
  }
  await screenshot(cdp, 'layers_drag_before_rotate.png');
  report.dragPortrait = layers;

  await setView(cdp, 1142, 823, false);
  await sleep(400);
  layers = await readLayout(cdp);
  panelOnScreen(layers.layers, layers.view, 'landscape layers after rotate');
  fullyVisible(layers.layersgrip, layers.view, 'landscape layers grip');
  await screenshot(cdp, 'layers_drag_after_rotate.png');
  report.dragLandscape = layers;

  for (const size of [{width: 844, height: 390}, {width: 740, height: 360}]) {
    const key = `${size.width}x${size.height}`;
    await setView(cdp, size.width, size.height, true);
    await cdp.send('Page.navigate', {url: `http://127.0.0.1:${httpPort}/`});
    await waitReady(cdp);
    await evalExpr(cdp, `window.sketchStoreClear ? window.sketchStoreClear() : null`);
    await evalExpr(cdp, `localStorage.setItem('sketchbook.penProfile', JSON.stringify({v:1,pressureMin:0.1,pressureMax:1,penSeen:true,sideButton:true}))`);
    await cdp.send('Page.navigate', {url: `http://127.0.0.1:${httpPort}/`});
    await waitReady(cdp);
    await sleep(500);
    await evalExpr(cdp, `Module._sketch_show_layers(1)`);
    await sleep(250);
    let view = await readLayout(cdp);
    if (!view.addlayer) throw new Error(key + ' add layer missing');
    let debug = await evalExpr(cdp, `Module.UTF8ToString(Module._sketch_debug())`);
    let count = Number((debug.match(/layers=(\d+)/) || [])[1] || 0);
    while (count < 4) {
      await penTap(cdp, view.addlayer.x + view.addlayer.w * 0.5, view.addlayer.y + view.addlayer.h * 0.5);
      view = await readLayout(cdp);
      debug = await evalExpr(cdp, `Module.UTF8ToString(Module._sketch_debug())`);
      const next = Number((debug.match(/layers=(\d+)/) || [])[1] || 0);
      if (next <= count) throw new Error(key + ' add layer did not increase: ' + debug);
      count = next;
    }
    if (count !== 4) throw new Error(key + ' expected 4 layers: ' + debug);
    panelOnScreen(view.layers, view.view, key + ' layers panel');
    if (view.layers.h > view.view.h - 16 + 0.5) {
      throw new Error(key + ' layers taller than viewport: ' + JSON.stringify(view.layers));
    }
    // Scroll the layer list so the bottom layer actions can be reached.
    const cx = view.layers.x + view.layers.w * 0.5;
    const cy = view.layers.y + Math.min(view.layers.h * 0.7, view.layers.h - 20);
    await pen(cdp, 'mouseMoved', cx, cy);
    await sleep(80);
    for (let i = 0; i < 12; ++i) {
      await cdp.send('Input.dispatchMouseEvent', {
        type: 'mouseWheel', x: cx, y: cy, deltaX: 0, deltaY: 180, pointerType: 'pen',
      });
      await sleep(40);
    }
    await sleep(200);
    view = await readLayout(cdp);
    fullyVisible(view.layerup0, view.view, key + ' bottom up');
    fullyVisible(view.layerdown0, view.view, key + ' bottom down');
    fullyVisible(view.layerdel0, view.view, key + ' bottom delete');
    await screenshot(cdp, `layers_${key}.png`);
    report.sizes[key] = view;
  }

  report.ok = true;
  writeFileSync(`${artifacts}/verify_layout.json`, JSON.stringify(report, null, 2));
  console.log('layout checks ok');
} catch (err) {
  report.error = String(err && err.stack || err);
  writeFileSync(`${artifacts}/verify_layout.json`, JSON.stringify(report, null, 2));
  console.error(report.error);
  process.exit(1);
} finally {
  chrome.kill('SIGKILL');
  server.kill('SIGKILL');
}
