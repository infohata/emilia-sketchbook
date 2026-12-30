#!/usr/bin/env node
// Headless checks that toolbar swatches, Setup, and the More panel stay fully on screen.
import {spawn} from 'node:child_process';
import {mkdirSync, writeFileSync} from 'node:fs';
import {createServer} from 'node:net';
import {setTimeout as sleep} from 'node:timers/promises';

const site = process.argv[2] || 'build/web/site';
const artifacts = process.argv[3] || '/opt/cursor/artifacts';
mkdirSync(artifacts, {recursive: true});

const sizes = [
  {width: 1200, height: 650, dpr: 1, mobile: false},
  {width: 390, height: 844, dpr: 1, mobile: true},
  {width: 360, height: 780, dpr: 1, mobile: true},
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
