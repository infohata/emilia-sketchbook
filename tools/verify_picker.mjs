#!/usr/bin/env node
// Headless checks for the colour picker, shades, overbright strokes, and eyedropper.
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
    if (await evalExpr(cdp, `!!(window.Module && Module._sketch_debug && document.getElementById('splash').style.display === 'none')`)) return;
    await sleep(150);
  }
  throw new Error('app did not start');
}

function debugText(cdp) {
  return evalExpr(cdp, `Module.UTF8ToString(Module._sketch_debug())`);
}

const httpPort = await freePort();
const chromePort = await freePort();
const server = spawn('python3', ['-m', 'http.server', String(httpPort), '--bind', '127.0.0.1', '--directory', site], {stdio: 'ignore'});
const chrome = spawn('google-chrome', [
  '--headless=new', '--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader',
  `--remote-debugging-port=${chromePort}`, '--no-first-run', `--user-data-dir=/tmp/sketch-picker-${chromePort}`,
  'about:blank',
], {stdio: 'ignore'});

const report = {ok: false};
try {
  await waitHttp(`http://127.0.0.1:${httpPort}/index.html`);
  const cdp = await connect(chromePort);
  await cdp.send('Page.enable');
  await cdp.send('Runtime.enable');
  await cdp.send('Emulation.setDeviceMetricsOverride', {width: 823, height: 1142, deviceScaleFactor: 1.75, mobile: true});
  await cdp.send('Page.navigate', {url: `http://127.0.0.1:${httpPort}/`});
  await waitReady(cdp);
  await evalExpr(cdp, `localStorage.setItem('sketchbook.penProfile', JSON.stringify({v:1,pressureMin:0.1,pressureMax:1,penSeen:true,sideButton:true}))`);
  await cdp.send('Page.navigate', {url: `http://127.0.0.1:${httpPort}/`});
  await waitReady(cdp);
  await sleep(400);
  await evalExpr(cdp, `Module._sketch_show_picker(1)`);
  await sleep(300);
  report.portrait = await debugText(cdp);
  if (!/picker=1/.test(report.portrait)) throw new Error('picker did not open: ' + report.portrait);
  await screenshot(cdp, 'picker_823x1142.png');

  await evalExpr(cdp, `Module._sketch_show_picker(0)`);
  await evalExpr(cdp, `(() => {
    const c = document.getElementById('canvas');
    const fire = (type, x, y, buttons, pressure) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 91,
      clientX: x, clientY: y, buttons, pressure
    }));
    fire('pointerdown', 140, 280, 1, 0.7);
    fire('pointermove', 360, 300, 1, 0.7);
    fire('pointerup', 360, 300, 0, 0);
    return true;
  })()`);
  await sleep(200);
  report.shadeStroke = await debugText(cdp);
  if (!/strokes=1/.test(report.shadeStroke)) throw new Error('shade stroke missing: ' + report.shadeStroke);
  await screenshot(cdp, 'picker_shade_stroke_823x1142.png');

  await evalExpr(cdp, `Module._sketch_set_rgb(0.95, 0.82, 0.25)`);
  await evalExpr(cdp, `Module._sketch_show_picker(1)`);
  await sleep(100);
  await evalExpr(cdp, `Module._sketch_set_bright(2.4)`);
  await evalExpr(cdp, `Module._sketch_show_picker(0)`);
  await evalExpr(cdp, `(() => {
    const c = document.getElementById('canvas');
    const fire = (type, x, y, buttons, pressure) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 93,
      clientX: x, clientY: y, buttons, pressure
    }));
    fire('pointerdown', 160, 360, 1, 0.8);
    fire('pointermove', 400, 380, 1, 0.8);
    fire('pointerup', 400, 380, 0, 0);
    return true;
  })()`);
  await sleep(200);
  report.glow = await debugText(cdp);
  if (!/bright=2\.40/.test(report.glow)) throw new Error('overbright not applied: ' + report.glow);
  await screenshot(cdp, 'picker_overbright_stroke_823x1142.png');

  await evalExpr(cdp, `Module._sketch_set_eyedropper(1)`);
  await evalExpr(cdp, `(() => {
    const c = document.getElementById('canvas');
    const fire = (type, x, y, buttons, pressure) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 92,
      clientX: x, clientY: y, buttons, pressure
    }));
    fire('pointermove', 220, 290, 0, 0);
    fire('pointerdown', 220, 290, 1, 0.6);
    fire('pointerup', 220, 290, 0, 0);
    return true;
  })()`);
  await sleep(800);
  report.drop = await debugText(cdp);
  if (/drop=1/.test(report.drop)) throw new Error('eyedropper stayed armed: ' + report.drop);
  await screenshot(cdp, 'picker_eyedropper_823x1142.png');

  await cdp.send('Emulation.setDeviceMetricsOverride', {width: 1142, height: 823, deviceScaleFactor: 1, mobile: false});
  await sleep(400);
  await evalExpr(cdp, `Module._sketch_show_picker(1)`);
  await sleep(300);
  await screenshot(cdp, 'picker_1142x823.png');
  report.landscape = await debugText(cdp);
  if (!/picker=1/.test(report.landscape)) throw new Error('landscape picker closed');

  report.ok = true;
  writeFileSync(`${artifacts}/verify_picker.json`, JSON.stringify(report, null, 2));
  console.log('picker screenshots ok');
} catch (err) {
  report.error = String(err && err.stack || err);
  writeFileSync(`${artifacts}/verify_picker.json`, JSON.stringify(report, null, 2));
  console.error(report.error);
  process.exit(1);
} finally {
  chrome.kill('SIGKILL');
  server.kill('SIGKILL');
}
