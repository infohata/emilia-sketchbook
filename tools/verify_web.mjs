#!/usr/bin/env node
// Drive the packed web build in headless Chrome through the DevTools protocol.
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
  const html = await evalExpr(cdp, 'document.body.innerText');
  throw new Error('app did not start: ' + html);
}

function debugText(cdp) {
  return evalExpr(cdp, `Module.UTF8ToString(Module._sketch_debug())`);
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
  '--headless=new',
  '--disable-gpu=false',
  '--use-gl=angle',
  '--use-angle=swiftshader',
  '--enable-unsafe-swiftshader',
  `--remote-debugging-port=${chromePort}`,
  '--no-first-run',
  `--user-data-dir=/tmp/sketch-chrome-${chromePort}`,
  'about:blank',
], {stdio: 'ignore'});

const report = {ok: false};
try {
  await waitHttp(`http://127.0.0.1:${httpPort}/index.html`);
  const cdp = await connect(chromePort);
  await cdp.send('Page.enable');
  await cdp.send('Runtime.enable');
  await cdp.send('Network.enable');
  await cdp.send('Emulation.setDeviceMetricsOverride', {width: 1280, height: 800, deviceScaleFactor: 1, mobile: false});

  await cdp.send('Network.emulateNetworkConditions', {offline: false, latency: 400, downloadThroughput: 80 * 1024, uploadThroughput: 80 * 1024});
  await cdp.send('Page.navigate', {url: `http://127.0.0.1:${httpPort}/`});
  await sleep(500);
  report.loader = await screenshot(cdp, 'loader_splash.png');
  await cdp.send('Network.emulateNetworkConditions', {offline: false, latency: 0, downloadThroughput: -1, uploadThroughput: -1});
  await waitReady(cdp);
  report.home = await screenshot(cdp, 'app_home.png');
  report.homeDebug = await debugText(cdp);

  await cdp.send('Page.navigate', {url: `http://127.0.0.1:${httpPort}/?test`});
  await waitReady(cdp);
  await sleep(400);
  report.testBefore = await debugText(cdp);

  await pen(cdp, 'mouseMoved', 640, 520, {buttons: 0, force: 0, tiltX: 12, tiltY: -8});
  await sleep(200);
  report.afterHover = await debugText(cdp);

  await pen(cdp, 'mousePressed', 420, 560, {button: 'left', buttons: 1, clickCount: 1, force: 0.35, tiltX: 18, tiltY: -10});
  for (const [x, y, f] of [[500, 590, 0.5], [590, 610, 0.7], [690, 590, 0.85], [790, 550, 0.6]]) {
    await pen(cdp, 'mouseMoved', x, y, {button: 'left', buttons: 1, force: f, tiltX: 18, tiltY: -10});
  }
  await pen(cdp, 'mouseReleased', 790, 550, {button: 'left', buttons: 0, clickCount: 1, force: 0});
  await sleep(250);
  report.afterPen = await debugText(cdp);

  await cdp.send('Input.dispatchTouchEvent', {
    type: 'touchStart',
    touchPoints: [{x: 980, y: 620, id: 1, force: 0.4}],
  });
  await cdp.send('Input.dispatchTouchEvent', {
    type: 'touchMove',
    touchPoints: [{x: 1010, y: 640, id: 1, force: 0.4}],
  });
  await cdp.send('Input.dispatchTouchEvent', {type: 'touchEnd', touchPoints: []});
  await sleep(250);
  report.afterTouch = await debugText(cdp);
  report.test = await screenshot(cdp, 'pen_test_page.png');

  const sw = await evalExpr(cdp, `navigator.serviceWorker.getRegistration().then(r => r ? r.active && r.active.scriptURL : '')`);
  report.sw = sw;
  const cacheKeys = await evalExpr(cdp, `caches.keys()`);
  report.caches = cacheKeys;
  const cached = await evalExpr(cdp, `caches.open(caches.keys().then ? undefined : undefined).catch(()=>null)`);
  const cacheDump = await evalExpr(cdp, `(async () => { const names = await caches.keys(); const out = {}; for (const n of names) { const c = await caches.open(n); out[n] = (await c.keys()).map(r => r.url); } return out; })()`);
  report.cacheDump = cacheDump;

  await cdp.send('Network.emulateNetworkConditions', {offline: true, latency: 0, downloadThroughput: 0, uploadThroughput: 0});
  await cdp.send('Page.navigate', {url: `http://127.0.0.1:${httpPort}/?test`});
  await waitReady(cdp);
  report.offlineDebug = await debugText(cdp);
  report.offline = await screenshot(cdp, 'offline_reload.png');

  const hoverOk = /hover=1/.test(report.afterHover) && /tilt=12\.0,-8\.0/.test(report.afterHover);
  const penOk = /pen pen /.test(report.afterPen) && /pen_pts=[1-9]/.test(report.afterPen);
  const touchOk = /touch_pts=[1-9]/.test(report.afterTouch);
  const penUnchangedByTouch = (() => {
    const before = (report.afterPen.match(/pen_pts=(\d+)/) || [])[1];
    const after = (report.afterTouch.match(/pen_pts=(\d+)/) || [])[1];
    return before && after && before === after;
  })();
  report.checks = {hoverOk, penOk, touchOk, penUnchangedByTouch, offline: /test=1/.test(report.offlineDebug)};
  report.ok = Object.values(report.checks).every(Boolean);
  writeFileSync(`${artifacts}/verify_report.json`, JSON.stringify(report, null, 2));
  console.log(JSON.stringify(report, null, 2));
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
