import {test, expect} from '@playwright/test';
import {PNG} from 'pngjs';

async function ready(page) {
  await page.goto('/');
  await page.evaluate(async () => {
    if (!navigator.serviceWorker) return;
    const regs = await navigator.serviceWorker.getRegistrations();
    await Promise.all(regs.map((reg) => reg.unregister()));
  });
  await page.waitForFunction(() => window.Module && Module._sketch_debug && document.getElementById('splash')?.style.display === 'none');
  await page.evaluate(() => {
    localStorage.setItem('sketchbook.penProfile', JSON.stringify({v:1, pressureMin:0.1, pressureMax:1, penSeen:true, sideButton:true}));
    localStorage.setItem('sketchbook.tourSeen', '1');
    localStorage.setItem('sketchbook.whatsNewSeen', '2026.12.31.2');
  });
  await page.goto('/');
  await page.waitForFunction(() => window.Module && Module._sketch_debug && /draw=1/.test(Module.UTF8ToString(Module._sketch_debug())));
  await page.waitForTimeout(300);
}

function debug(page) {
  return page.evaluate(() => Module.UTF8ToString(Module._sketch_debug()));
}

function layout(page) {
  return page.evaluate(() => {
    const text = Module.UTF8ToString(Module._sketch_debug_layout());
    const out = {};
    for (const line of text.split('\n')) {
      const m = line.match(/^([a-z0-9]+)=(-?[0-9.]+),(-?[0-9.]+)(?:,(-?[0-9.]+),(-?[0-9.]+))?$/);
      if (!m) continue;
      out[m[1]] = m[4] ? {x:+m[2], y:+m[3], w:+m[4], h:+m[5]} : {w:+m[2], h:+m[3]};
    }
    return out;
  });
}

async function shot(page) {
  const cdp = await page.context().newCDPSession(page);
  const {data} = await cdp.send('Page.captureScreenshot', {format: 'png'});
  await cdp.detach();
  return PNG.sync.read(Buffer.from(data, 'base64'));
}

function pixelOf(png, x, y) {
  const px = Math.min(png.width - 1, Math.round(x));
  const py = Math.min(png.height - 1, Math.round(y));
  const i = (png.width * py + px) * 4;
  return [png.data[i], png.data[i + 1], png.data[i + 2]];
}

async function pixel(page, x, y) {
  return pixelOf(await shot(page), x, y);
}

function dark(rgb) {
  return rgb[0] < 80 && rgb[1] < 80 && rgb[2] < 80;
}

async function penStroke(page, points) {
  await page.evaluate((points) => {
    const c = document.getElementById('canvas');
    const fire = (type, x, y, buttons) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 7,
      clientX: x, clientY: y, buttons, pressure: buttons ? 0.7 : 0, tiltX: 4, tiltY: -2,
    }));
    fire('pointerdown', points[0][0], points[0][1], 1);
    for (const [x, y] of points.slice(1)) fire('pointermove', x, y, 1);
    const last = points[points.length - 1];
    fire('pointerup', last[0], last[1], 0);
  }, points);
  await page.waitForTimeout(80);
}

async function penTap(page, x, y) {
  const cdp = await page.context().newCDPSession(page);
  await cdp.send('Input.dispatchMouseEvent', {type: 'mouseMoved', x, y, pointerType: 'pen'});
  await page.waitForTimeout(40);
  await cdp.send('Input.dispatchMouseEvent', {type: 'mousePressed', x, y, button: 'left', buttons: 1, clickCount: 1, pointerType: 'pen', force: 0.6});
  await page.waitForTimeout(40);
  await cdp.send('Input.dispatchMouseEvent', {type: 'mouseReleased', x, y, button: 'left', buttons: 0, clickCount: 1, pointerType: 'pen'});
  await cdp.detach();
  await page.waitForTimeout(120);
}

async function drawThree(page) {
  for (const y of [240, 300, 360]) await penStroke(page, [[180, y], [420, y]]);
  await page.waitForTimeout(100);
}

test('pen strokes land where drawn and undo reverts them', async ({page}) => {
  await ready(page);
  await drawThree(page);
  expect(await debug(page)).toMatch(/strokes=3/);

  const lay = await layout(page);
  expect(lay.undo.w).toBeGreaterThanOrEqual(43);
  await page.touchscreen.tap(lay.undo.x + 22, lay.undo.y + 22);
  await page.waitForTimeout(150);
  expect(await debug(page)).toMatch(/undo=2/);
  expect(dark(await pixel(page, 300, 240))).toBeTruthy();
  expect(dark(await pixel(page, 300, 360))).toBeFalsy();

  await penTap(page, lay.undo.x + 22, lay.undo.y + 22);
  expect(await debug(page)).toMatch(/undo=1/);
  expect(dark(await pixel(page, 300, 300))).toBeFalsy();

  await page.evaluate(() => {
    const c = document.getElementById('canvas');
    const fire = (type, id, x, y) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'touch', pointerId: id,
      clientX: x, clientY: y, buttons: type === 'pointerup' ? 0 : 1, pressure: type === 'pointerup' ? 0 : 0.4,
    }));
    fire('pointerdown', 81, 500, 420);
    fire('pointerdown', 82, 560, 420);
    fire('pointermove', 81, 514, 430);
    fire('pointermove', 82, 574, 432);
    fire('pointerup', 81, 514, 430);
    fire('pointerup', 82, 574, 432);
  });
  await page.waitForTimeout(150);
  expect(await debug(page)).toMatch(/undo=0/);
  expect(dark(await pixel(page, 300, 240))).toBeFalsy();

  await page.evaluate(() => {
    const c = document.getElementById('canvas');
    const fire = (type, id, x, y) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'touch', pointerId: id,
      clientX: x, clientY: y, buttons: type === 'pointerup' ? 0 : 1, pressure: type === 'pointerup' ? 0 : 0.4,
    }));
    fire('pointerdown', 91, 500, 450);
    fire('pointerdown', 92, 550, 450);
    fire('pointerdown', 93, 600, 450);
    fire('pointerup', 91, 500, 450);
    fire('pointerup', 92, 550, 450);
    fire('pointerup', 93, 600, 450);
  });
  await page.waitForTimeout(150);
  expect(await debug(page)).toMatch(/undo=1/);
  expect(dark(await pixel(page, 300, 240))).toBeTruthy();
});

test('layers panel stays on screen after drag and rotation', async ({page}) => {
  await ready(page);
  await page.evaluate(() => Module._sketch_show_layers(1));
  await page.waitForTimeout(200);
  let lay = await layout(page);
  const grip = lay.layersgrip;
  await penTap(page, grip.x + grip.w / 2, grip.y + grip.h / 2);
  const cdp = await page.context().newCDPSession(page);
  const x0 = grip.x + grip.w / 2;
  const y0 = grip.y + grip.h / 2;
  await cdp.send('Input.dispatchMouseEvent', {type: 'mouseMoved', x: x0, y: y0, pointerType: 'pen'});
  await cdp.send('Input.dispatchMouseEvent', {type: 'mousePressed', x: x0, y: y0, button: 'left', buttons: 1, clickCount: 1, pointerType: 'pen', force: 0.6});
  for (let i = 1; i <= 6; ++i) {
    await cdp.send('Input.dispatchMouseEvent', {type: 'mouseMoved', x: x0 + i * 40, y: y0 + i * 50, buttons: 1, pointerType: 'pen', force: 0.6});
  }
  await cdp.send('Input.dispatchMouseEvent', {type: 'mouseReleased', x: x0 + 240, y: y0 + 300, button: 'left', pointerType: 'pen'});
  await page.waitForTimeout(150);
  await page.setViewportSize({width: 1142, height: 823});
  await page.waitForTimeout(300);
  lay = await layout(page);
  expect(lay.layers.x).toBeGreaterThanOrEqual(0);
  expect(lay.layers.y).toBeGreaterThanOrEqual(0);
  expect(lay.layers.x + lay.layers.w).toBeLessThanOrEqual(lay.view.w + 1);
  expect(lay.layers.y + lay.layers.h).toBeLessThanOrEqual(lay.view.h + 1);
});

test('picker, recent colours, save, gallery, and forget me', async ({page}) => {
  await ready(page);
  await penStroke(page, [[200, 260], [360, 260]]);
  await page.waitForTimeout(100);
  let lay = await layout(page);
  expect(lay.recent0).toBeTruthy();
  await page.evaluate(() => Module._sketch_show_picker(1));
  await page.waitForTimeout(200);
  lay = await layout(page);
  expect(lay.swatch2).toBeTruthy();
  await page.evaluate(() => Module._sketch_show_picker(0));

  const downloadPromise = page.waitForEvent('download');
  lay = await layout(page);
  await page.mouse.click(lay.save.x + 22, lay.save.y + 22);
  const download = await downloadPromise;
  expect(download.suggestedFilename()).toMatch(/^sketchbook-\d{4}-\d{2}-\d{2}-\d{4}\.png$/);
  const path = await download.path();
  const fs = await import('node:fs');
  const bytes = fs.readFileSync(path);
  expect(bytes.subarray(0, 8).equals(Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]))).toBeTruthy();

  lay = await layout(page);
  expect(lay.share).toBeFalsy();

  await page.mouse.click(lay.gallery.x + 22, lay.gallery.y + 22);
  await page.waitForFunction(() => Module.UTF8ToString(Module._sketch_debug_layout()).includes('newdraw='));
  lay = await layout(page);
  await page.mouse.click(lay.newdraw.x + 22, lay.newdraw.y + 22);
  await page.waitForFunction(() => /strokes=0/.test(Module.UTF8ToString(Module._sketch_debug())));
  await page.waitForTimeout(400);
  const count = await page.evaluate(() => window.sketchGalleryList().then((rows) => rows.length));
  expect(count).toBeGreaterThanOrEqual(2);

  const deletedId = await page.evaluate(async () => {
    const rows = await window.sketchGalleryList();
    await window.sketchGalleryDelete(rows[0].id);
    return rows[0].id;
  });
  await page.waitForFunction(async (id) => {
    const rows = await window.sketchGalleryList();
    return rows.length >= 1 && rows.every((row) => row.id !== id);
  }, deletedId);
  const afterDelete = await page.evaluate(() => window.sketchGalleryList().then((rows) => rows.length));
  expect(afterDelete).toBe(count - 1);

  await page.evaluate(() => window.sketchForgetMe());
  await page.waitForTimeout(800);
  await page.waitForFunction(() => window.Module && Module._sketch_debug);
  const storage = await page.evaluate(() => window.sketchStorageReport());
  expect(storage.localStorage).toBe(1);
  expect(await page.evaluate(() => localStorage.getItem('sketchbook.whatsNewSeen'))).toBe('2026.12.31.2');
  expect(storage.indexedDB).toBeLessThanOrEqual(1);
  expect(await debug(page)).toMatch(/strokes=0/);
});

test('gallery card gets a thumbnail after autosave', async ({page}) => {
  await ready(page);
  await penStroke(page, [[200, 260], [420, 260]]);
  await page.evaluate(() => Module._sketch_flush_save());
  await page.waitForTimeout(500);
  const thumb = await page.evaluate(async () => {
    const rows = await window.sketchGalleryList();
    const row = rows.find((item) => item.thumb && item.thumb.bytes && item.thumb.bytes.length > 8);
    return row ? row.thumb.bytes.length : 0;
  });
  expect(thumb).toBeGreaterThan(8);
  const lay = await layout(page);
  await page.mouse.click(lay.gallery.x + 22, lay.gallery.y + 22);
  await page.waitForFunction(() => Module.UTF8ToString(Module._sketch_debug_layout()).includes('newdraw='));
  await page.waitForTimeout(400);
});

test('second autosave keeps the new strokes after reload', async ({page}) => {
  await ready(page);
  await penStroke(page, [[200, 260], [420, 260]]);
  await page.evaluate(() => Module._sketch_flush_save());
  await page.waitForTimeout(600);
  await penStroke(page, [[200, 340], [420, 340]]);
  await page.evaluate(() => Module._sketch_flush_save());
  await page.waitForTimeout(600);
  expect(dark(await pixel(page, 300, 260))).toBeTruthy();
  expect(dark(await pixel(page, 300, 340))).toBeTruthy();
  await page.goto('/');
  await page.waitForFunction(() => window.Module && Module._sketch_debug && /draw=1/.test(Module.UTF8ToString(Module._sketch_debug())));
  await page.waitForTimeout(800);
  expect(dark(await pixel(page, 300, 260))).toBeTruthy();
  expect(dark(await pixel(page, 300, 340))).toBeTruthy();
});

async function freshDraw(page, extra) {
  await page.goto('/');
  await page.waitForFunction(() => window.Module && Module._sketch_debug && document.getElementById('splash')?.style.display === 'none');
  await page.evaluate((extra) => {
    localStorage.setItem('sketchbook.penProfile', JSON.stringify({v:1, pressureMin:0.1, pressureMax:1, penSeen:true, sideButton:true}));
    localStorage.setItem('sketchbook.tourSeen', '1');
    localStorage.setItem('sketchbook.whatsNewSeen', '2026.12.31.2');
    if (extra) extra();
  }, extra);
  await page.goto('/');
  await page.waitForFunction(() => window.Module && Module._sketch_debug && /draw=1/.test(Module.UTF8ToString(Module._sketch_debug())));
  await page.waitForTimeout(400);
}

test('tour skips, completes a step, and replays from More', async ({page}) => {
  await page.goto('/');
  await page.waitForFunction(() => window.Module && Module._sketch_debug && document.getElementById('splash')?.style.display === 'none');
  await page.evaluate(() => {
    localStorage.clear();
    localStorage.setItem('sketchbook.penProfile', JSON.stringify({v:1, pressureMin:0.1, pressureMax:1, penSeen:true, sideButton:true}));
    localStorage.setItem('sketchbook.whatsNewSeen', '2026.12.31.2');
  });
  await page.goto('/');
  await page.waitForFunction(() => window.Module && Module._sketch_debug && /tour=1/.test(Module.UTF8ToString(Module._sketch_debug())));
  let lay = await layout(page);
  await page.mouse.click(lay.tourskip.x + 20, lay.tourskip.y + 22);
  await page.waitForFunction(() => /tour=0/.test(Module.UTF8ToString(Module._sketch_debug())));

  await page.evaluate(() => {
    localStorage.removeItem('sketchbook.tourSeen');
  });
  await page.goto('/');
  await page.waitForFunction(() => window.Module && Module._sketch_debug && /tour=1 step=0/.test(Module.UTF8ToString(Module._sketch_debug())));
  await page.waitForTimeout(800);
  await page.mouse.move(300, 240);
  await penStroke(page, [[180, 240], [360, 240]]);
  await page.waitForFunction(() => /strokes=1/.test(Module.UTF8ToString(Module._sketch_debug())));
  await page.waitForFunction(() => /step=1/.test(Module.UTF8ToString(Module._sketch_debug())));
  lay = await layout(page);
  await page.mouse.click(lay.tourskip.x + 20, lay.tourskip.y + 22);
  await page.waitForFunction(() => /tour=0/.test(Module.UTF8ToString(Module._sketch_debug())));

  lay = await layout(page);
  await page.mouse.click(lay.more.x + 22, lay.more.y + 22);
  await page.waitForFunction(() => Module.UTF8ToString(Module._sketch_debug_layout()).includes('showtour='));
  lay = await layout(page);
  await page.mouse.click(lay.showtour.x + 40, lay.showtour.y + 22);
  await page.waitForFunction(() => /tour=1/.test(Module.UTF8ToString(Module._sketch_debug())));

  for (let step = 1; step <= 3; ++step) {
    lay = await layout(page);
    await page.mouse.click(lay.tournext.x + 20, lay.tournext.y + 22);
    await page.waitForFunction((step) => new RegExp('step=' + step).test(Module.UTF8ToString(Module._sketch_debug())), step);
  }
  lay = await layout(page);
  await page.touchscreen.tap(lay.eraser.x + 22, lay.eraser.y + 22);
  await page.waitForTimeout(150);
  expect(await debug(page)).toMatch(/step=3/);
  await page.mouse.move(300, 240);
  await penStroke(page, [[220, 280], [360, 280]]);
  await page.waitForFunction(() => /step=4/.test(Module.UTF8ToString(Module._sketch_debug())));
});

test('a new install does not open the whole what is new history', async ({page}) => {
  await page.goto('/');
  await page.waitForFunction(() => window.Module && Module._sketch_debug && document.getElementById('splash')?.style.display === 'none');
  await page.evaluate(() => localStorage.clear());
  await page.goto('/');
  await page.waitForFunction(() => window.Module && Module._sketch_debug && document.getElementById('splash')?.style.display === 'none');
  const seen = await page.evaluate(() => localStorage.getItem('sketchbook.whatsNewSeen'));
  expect(seen).toBe('2026.12.31.2');
});

async function openGalleryWithDrawings(page, count) {
  await ready(page);
  for (let i = 0; i < count; ++i) {
    await penStroke(page, [[180, 240 + i * 20], [400, 240 + i * 20]]);
    await page.evaluate(() => Module._sketch_flush_save());
    await page.waitForTimeout(400);
    if (i + 1 < count) {
      let lay = await layout(page);
      await page.mouse.click(lay.gallery.x + 22, lay.gallery.y + 22);
      await page.waitForFunction(() => Module.UTF8ToString(Module._sketch_debug_layout()).includes('newdraw='));
      lay = await layout(page);
      await page.mouse.click(lay.newdraw.x + 22, lay.newdraw.y + 22);
      await page.waitForFunction(() => /strokes=0/.test(Module.UTF8ToString(Module._sketch_debug())));
      await page.waitForTimeout(300);
    }
  }
  const lay = await layout(page);
  await page.mouse.click(lay.gallery.x + 22, lay.gallery.y + 22);
  await page.waitForFunction(() => Module.UTF8ToString(Module._sketch_debug_layout()).includes('g0open='));
}

async function assertGalleryCards(page) {
  const seen = new Set();
  for (let step = 0; step < 6; ++step) {
    const lay = await layout(page);
    for (const fit of ['newfit', 'backfit']) {
      if (!lay[fit]) continue;
      expect(lay[fit].w).toBeLessThanOrEqual(lay[fit].h + 0.5);
    }
    for (let i = 0; i < 3; ++i) {
      const open = lay['g' + i + 'open'];
      const copy = lay['g' + i + 'copy'];
      const del = lay['g' + i + 'delete'];
      const scroll = lay['g' + i + 'scroll'];
      if (!open || open.h < 44) continue;
      expect(scroll).toBeTruthy();
      expect(scroll.w).toBeLessThanOrEqual(scroll.h + 0.5);
      expect(copy).toBeTruthy();
      expect(del).toBeTruthy();
      expect(Math.abs(open.y - copy.y)).toBeLessThan(1.5);
      expect(Math.abs(copy.y - del.y)).toBeLessThan(1.5);
      expect(open.x).toBeLessThan(copy.x);
      expect(copy.x).toBeLessThan(del.x);
      expect(open.w).toBeGreaterThanOrEqual(44);
      for (const fit of ['openfit', 'copyfit', 'delfit']) {
        const label = lay['g' + i + fit];
        expect(label).toBeTruthy();
        expect(label.w).toBeLessThanOrEqual(label.h + 0.5);
      }
      seen.add(i);
    }
    if (seen.size === 3) return;
    await page.mouse.move(180, 420);
    await page.mouse.wheel(0, 420);
    await page.waitForTimeout(250);
  }
  expect([...seen].sort()).toEqual([0, 1, 2]);
}

test('gallery cards do not scroll and keep actions in one row', async ({page}) => {
  await openGalleryWithDrawings(page, 3);
  await assertGalleryCards(page);
  await page.setViewportSize({width: 1142, height: 823});
  await page.waitForTimeout(400);
  await assertGalleryCards(page);
  await page.setViewportSize({width: 390, height: 844});
  await page.waitForTimeout(400);
  await assertGalleryCards(page);
});

async function assertOneCardActionsOnScreen(page) {
  const lay = await layout(page);
  const view = lay.view;
  expect(view).toBeTruthy();
  for (const name of ['g0open', 'g0copy', 'g0delete']) {
    const button = lay[name];
    expect(button).toBeTruthy();
    expect(button.y).toBeGreaterThanOrEqual(-0.5);
    expect(button.y + button.h).toBeLessThanOrEqual(view.h + 0.5);
    expect(button.x).toBeGreaterThanOrEqual(-0.5);
    expect(button.x + button.w).toBeLessThanOrEqual(view.w + 0.5);
  }
}

test('one gallery card keeps its actions on screen', async ({page}) => {
  await openGalleryWithDrawings(page, 1);
  await page.setViewportSize({width: 1142, height: 823});
  await page.waitForTimeout(400);
  await assertOneCardActionsOnScreen(page);
  let lay = await layout(page);
  await page.mouse.click(lay.g0delete.x + lay.g0delete.w * 0.5, lay.g0delete.y + lay.g0delete.h * 0.5);
  await page.waitForFunction(() => Module.UTF8ToString(Module._sketch_debug_layout()).includes('gdelconfirm='));
  lay = await layout(page);
  expect(lay.gdelconfirm.y + lay.gdelconfirm.h).toBeLessThanOrEqual(lay.view.h + 0.5);
  await page.mouse.click(lay.gdelkeep.x + 20, lay.gdelkeep.y + 16);

  await page.setViewportSize({width: 390, height: 844});
  await page.waitForTimeout(400);
  await assertOneCardActionsOnScreen(page);
  lay = await layout(page);
  await page.mouse.click(lay.g0delete.x + lay.g0delete.w * 0.5, lay.g0delete.y + lay.g0delete.h * 0.5);
  await page.waitForFunction(() => Module.UTF8ToString(Module._sketch_debug_layout()).includes('gdelconfirm='));
  lay = await layout(page);
  expect(lay.gdelconfirm.y + lay.gdelconfirm.h).toBeLessThanOrEqual(lay.view.h + 0.5);
});

test('gallery list scrolls when dragged with a finger', async ({page}) => {
  await openGalleryWithDrawings(page, 4);
  await page.setViewportSize({width: 390, height: 844});
  await page.waitForTimeout(400);
  const before = await layout(page);
  expect(before.g0open).toBeTruthy();
  const startY = 620;
  const cdp = await page.context().newCDPSession(page);
  await cdp.send('Input.dispatchTouchEvent', {type: 'touchStart', touchPoints: [{x: 180, y: startY}]});
  for (let y = startY - 20; y >= startY - 220; y -= 20) {
    await cdp.send('Input.dispatchTouchEvent', {type: 'touchMove', touchPoints: [{x: 180, y}]});
  }
  await cdp.send('Input.dispatchTouchEvent', {type: 'touchEnd', touchPoints: []});
  await cdp.detach();
  await page.waitForTimeout(300);
  const after = await layout(page);
  expect(after.g0open.y).toBeLessThan(before.g0open.y - 20);
});

test('a drag that starts on Open scrolls and does not open or copy', async ({page}) => {
  await openGalleryWithDrawings(page, 4);
  await page.setViewportSize({width: 390, height: 844});
  await page.waitForTimeout(400);
  const before = await layout(page);
  expect(before.g0open).toBeTruthy();
  const countBefore = await page.evaluate(() => window.sketchGalleryList().then((rows) => rows.length));
  const x = before.g0open.x + before.g0open.w * 0.5;
  const y = before.g0open.y + before.g0open.h * 0.5;
  const cdp = await page.context().newCDPSession(page);
  await cdp.send('Input.dispatchTouchEvent', {type: 'touchStart', touchPoints: [{x, y}]});
  for (let step = 1; step <= 10; ++step) {
    await cdp.send('Input.dispatchTouchEvent', {type: 'touchMove', touchPoints: [{x, y: y - step * 18}]});
  }
  await cdp.send('Input.dispatchTouchEvent', {type: 'touchEnd', touchPoints: []});
  await cdp.detach();
  await page.waitForTimeout(400);
  const after = await layout(page);
  expect(after.newdraw).toBeTruthy();
  expect(after.g0open).toBeTruthy();
  expect(after.g0open.y).toBeLessThan(before.g0open.y - 20);
  const countAfter = await page.evaluate(() => window.sketchGalleryList().then((rows) => rows.length));
  expect(countAfter).toBe(countBefore);
  expect(await debug(page)).toMatch(/draw=1/);
});

function crc32(bytes) {
  let c = 0xffffffff;
  for (const value of bytes) {
    c ^= value;
    for (let k = 0; k < 8; ++k) c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
  }
  return (c ^ 0xffffffff) >>> 0;
}

function solidThumbPng(width, height, rgb) {
  const raw = [];
  for (let y = 0; y < height; ++y) {
    raw.push(0);
    for (let x = 0; x < width; ++x) raw.push(rgb[0], rgb[1], rgb[2], 255);
  }
  const zlib = [0x78, 0x01];
  let offset = 0;
  while (offset < raw.length) {
    const n = Math.min(65535, raw.length - offset);
    const last = offset + n >= raw.length;
    zlib.push(last ? 1 : 0, n & 0xff, n >> 8, (~n) & 0xff, ((~n) >> 8) & 0xff);
    for (let i = 0; i < n; ++i) zlib.push(raw[offset + i]);
    offset += n;
  }
  let a = 1;
  let b = 0;
  for (const value of raw) {
    a = (a + value) % 65521;
    b = (b + a) % 65521;
  }
  zlib.push((b >> 8) & 0xff, b & 0xff, (a >> 8) & 0xff, a & 0xff);
  const chunk = (type, data) => {
    const body = [...type].map((ch) => ch.charCodeAt(0)).concat(data);
    const crc = crc32(body);
    return [(data.length >>> 24) & 0xff, (data.length >>> 16) & 0xff, (data.length >>> 8) & 0xff, data.length & 0xff, ...body, (crc >>> 24) & 0xff, (crc >>> 16) & 0xff, (crc >>> 8) & 0xff, crc & 0xff];
  };
  const ihdr = [(width >>> 24) & 0xff, (width >>> 16) & 0xff, (width >>> 8) & 0xff, width & 0xff, (height >>> 24) & 0xff, (height >>> 16) & 0xff, (height >>> 8) & 0xff, height & 0xff, 8, 6, 0, 0, 0];
  return Uint8Array.from([137, 80, 78, 71, 13, 10, 26, 10, ...chunk('IHDR', ihdr), ...chunk('IDAT', zlib), ...chunk('IEND', [])]);
}

test('a gallery card past the thumbnail cache still gets its picture', async ({page}) => {
  await ready(page);
  const bytes = Array.from(solidThumbPng(16, 16, [255, 0, 170]));
  const last = await page.evaluate(async (thumbBytes) => {
    const db = await new Promise((resolve, reject) => {
      const req = indexedDB.open('sketchbook.drawings', 2);
      req.onsuccess = () => resolve(req.result);
      req.onerror = () => reject(req.error);
    });
    const tx = db.transaction('gallery', 'readwrite');
    const store = tx.objectStore('gallery');
    const now = Date.now();
    const bytes = new Uint8Array(thumbBytes);
    for (let i = 0; i < 70; ++i) {
      store.put({
        id: 'seed' + i,
        title: 'Drawing ' + i,
        updated: now - 1000 - i,
        layers: [],
        active: 0,
        brush: 1,
        size: 10,
        opacity: 1,
        thumb: {w: 16, h: 16, bytes},
      });
    }
    await new Promise((resolve, reject) => {
      tx.oncomplete = resolve;
      tx.onerror = () => reject(tx.error);
    });
    db.close();
    return (await window.sketchGalleryList()).length - 1;
  }, bytes);
  expect(last).toBeGreaterThan(64);
  let lay = await layout(page);
  await page.mouse.click(lay.gallery.x + 22, lay.gallery.y + 22);
  await page.waitForFunction(() => Module.UTF8ToString(Module._sketch_debug_layout()).includes('g0open='));
  await page.setViewportSize({width: 390, height: 844});
  await page.waitForTimeout(300);
  const openName = 'g' + last + 'open';
  let found = false;
  for (let step = 0; step < 80; ++step) {
    lay = await layout(page);
    const open = lay[openName];
    if (open && open.h > 20 && open.y > 40 && open.y + open.h < lay.view.h - 4) {
      await page.waitForTimeout(250);
      const png = await shot(page);
      const top = Math.max(0, Math.floor(open.y - 160));
      const bottom = Math.max(top + 1, Math.floor(open.y - 28));
      for (let y = top; y < bottom && !found; y += 2) {
        for (let x = Math.floor(open.x); x < open.x + open.w; x += 2) {
          const sample = pixelOf(png, x, y);
          if (sample[0] > 200 && sample[1] < 40 && sample[2] > 120) {
            found = true;
            break;
          }
        }
      }
      if (found) break;
    }
    await page.mouse.move(180, 420);
    await page.mouse.wheel(0, 1800);
    await page.waitForTimeout(40);
  }
  expect(found).toBeTruthy();
});

async function penPath(page, points, opts = {}) {
  await page.evaluate(({points, opts}) => {
    const c = document.getElementById('canvas');
    const fire = (type, x, y, buttons, button, pressure) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: opts.id || 7,
      clientX: x, clientY: y, buttons, button, pressure, tiltX: 4, tiltY: -2,
    }));
    const buttons = opts.buttons ?? 1;
    const button = opts.button ?? 0;
    fire('pointerdown', points[0][0], points[0][1], buttons, button, 0.7);
    const moves = opts.moves || points.slice(1).map(([x, y]) => ({x, y, buttons, button: opts.moveButton ?? -1}));
    for (const move of moves) fire('pointermove', move.x, move.y, move.buttons, move.button ?? -1, 0.7);
    if (opts.end !== false) {
      const last = points[points.length - 1];
      fire(opts.end || 'pointerup', last[0], last[1], opts.endButtons ?? 0, button, 0);
    }
  }, {points, opts});
  await page.waitForTimeout(80);
}

async function canvasPixel(page, x, y) {
  await page.waitForTimeout(40);
  return pixel(page, x, y);
}

async function clickBrush(page, kind) {
  const lay = await layout(page);
  const eraser = lay.eraser;
  for (let dx = 0; dx <= 280; dx += 6) {
    await page.mouse.click(eraser.x + eraser.w / 2 - dx, eraser.y + eraser.h / 2);
    await page.mouse.move(300, 200);
    await page.waitForTimeout(60);
    if ((await debug(page)).includes('brush=' + kind)) return;
  }
  throw new Error('brush ' + kind + ' was not selected');
}

test('eraser switches back to each brush and still draws', async ({page}) => {
  await ready(page);
  await penPath(page, [[180, 220], [420, 220]]);
  expect(dark(await canvasPixel(page, 300, 220))).toBeTruthy();
  for (const [kind, y] of [[0, 260], [1, 300], [2, 340], [3, 380]]) {
    await clickBrush(page, 4);
    await penPath(page, [[180, 220], [420, 220]]);
    expect(dark(await canvasPixel(page, 300, 220))).toBeFalsy();
    await clickBrush(page, kind);
    await penPath(page, [[180, y], [420, y]]);
    const drawn = await canvasPixel(page, 300, y);
    expect(drawn[0] + drawn[1] + drawn[2]).toBeLessThan(700);
    await penPath(page, [[180, 220], [420, 220]]);
    const again = await canvasPixel(page, 300, 220);
    expect(again[0] + again[1] + again[2]).toBeLessThan(700);
  }
});

test('side button and eraser end erase, then drawing returns', async ({page}) => {
  await ready(page);
  await penPath(page, [[180, 240], [420, 240]]);
  await penPath(page, [[180, 240], [420, 240]], {buttons: 3});
  expect(dark(await canvasPixel(page, 300, 240))).toBeFalsy();
  await penPath(page, [[180, 280], [420, 280]]);
  expect(dark(await canvasPixel(page, 300, 280))).toBeTruthy();

  await penPath(page, [[180, 320], [420, 320]]);
  await penPath(page, [[180, 320], [420, 320]], {buttons: 33, button: 5, moveButton: 5});
  expect(dark(await canvasPixel(page, 300, 320))).toBeFalsy();
  await penPath(page, [[180, 360], [420, 360]]);
  expect(dark(await canvasPixel(page, 300, 360))).toBeTruthy();

  await penPath(page, [[180, 400], [420, 400]]);
  await penPath(page, [[180, 400], [420, 400]], {
    buttons: 32, button: 5, moveButton: -1,
  });
  expect(dark(await canvasPixel(page, 300, 400))).toBeFalsy();
  await penPath(page, [[180, 440], [420, 440]]);
  expect(dark(await canvasPixel(page, 300, 440))).toBeTruthy();
});

test('side button mid-stroke, cancel, and a dropped button bit do not stick', async ({page}) => {
  await ready(page);
  await penPath(page, [[180, 240], [460, 240]], {moves: [
    {x: 240, y: 240, buttons: 1},
    {x: 320, y: 240, buttons: 3},
    {x: 400, y: 240, buttons: 1},
    {x: 460, y: 240, buttons: 1},
  ]});
  expect(dark(await canvasPixel(page, 200, 240))).toBeTruthy();
  expect(dark(await canvasPixel(page, 270, 240))).toBeFalsy();
  expect(dark(await canvasPixel(page, 400, 240))).toBeTruthy();
  await penPath(page, [[180, 280], [420, 280]]);
  expect(dark(await canvasPixel(page, 300, 280))).toBeTruthy();

  await page.evaluate(() => Module._sketch_set_brush(4));
  await penPath(page, [[180, 280], [300, 280]], {end: 'pointercancel'});
  await page.evaluate(() => Module._sketch_set_brush(1));
  await page.mouse.move(300, 200);
  await penPath(page, [[180, 320], [420, 320]]);
  expect(dark(await canvasPixel(page, 300, 320))).toBeTruthy();

  await page.evaluate(() => Module._sketch_set_brush(4));
  await penPath(page, [[180, 320], [280, 320]], {end: 'lostpointercapture'});
  await page.evaluate(() => Module._sketch_set_brush(1));
  await penPath(page, [[180, 360], [420, 360]]);
  expect(dark(await canvasPixel(page, 300, 360))).toBeTruthy();

  await penPath(page, [[180, 400], [420, 400]]);
  await page.evaluate(() => {
    const c = document.getElementById('canvas');
    c.dispatchEvent(new PointerEvent('pointermove', {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 7,
      clientX: 220, clientY: 400, buttons: 2, button: -1, pressure: 0,
    }));
  });
  await penPath(page, [[180, 400], [420, 400]], {buttons: 1});
  expect(dark(await canvasPixel(page, 300, 400))).toBeTruthy();
  await penPath(page, [[180, 440], [420, 440]]);
  expect(dark(await canvasPixel(page, 300, 440))).toBeTruthy();
});

test('a hover with bit 32 and a bare contextmenu do not erase the next line', async ({page}) => {
  await ready(page);
  await penPath(page, [[180, 240], [420, 240]]);
  expect(dark(await canvasPixel(page, 300, 240))).toBeTruthy();
  await page.evaluate(() => {
    const c = document.getElementById('canvas');
    for (let x = 180; x <= 420; x += 20) {
      c.dispatchEvent(new PointerEvent('pointermove', {
        bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 7,
        clientX: x, clientY: 240, buttons: 32, button: -1, pressure: 0,
      }));
    }
  });
  await page.waitForTimeout(80);
  expect(dark(await canvasPixel(page, 300, 240))).toBeTruthy();

  await page.evaluate(() => {
    const c = document.getElementById('canvas');
    c.dispatchEvent(new MouseEvent('contextmenu', {
      bubbles: true, cancelable: true, clientX: 220, clientY: 280, button: 0, buttons: 0,
    }));
  });
  await penPath(page, [[180, 280], [420, 280]]);
  expect(dark(await canvasPixel(page, 300, 280))).toBeTruthy();
  expect(dark(await canvasPixel(page, 300, 240))).toBeTruthy();
});

test('drawing works after eraser undo, layer, colour, eyedropper, and the tour', async ({page}) => {
  await ready(page);
  await penPath(page, [[180, 240], [420, 240]]);
  await clickBrush(page, 4);
  await penPath(page, [[180, 240], [420, 240]]);
  expect(dark(await canvasPixel(page, 300, 240))).toBeFalsy();
  await clickBrush(page, 1);
  let lay = await layout(page);
  await page.mouse.click(lay.undo.x + 22, lay.undo.y + 22);
  await page.mouse.move(300, 200);
  await page.waitForTimeout(80);
  expect(dark(await canvasPixel(page, 300, 240))).toBeTruthy();
  lay = await layout(page);
  await page.mouse.click(lay.redo.x + 22, lay.redo.y + 22);
  await page.mouse.move(300, 200);
  await page.waitForTimeout(80);
  await penPath(page, [[180, 280], [420, 280]]);
  expect(dark(await canvasPixel(page, 300, 280))).toBeTruthy();

  await page.evaluate(() => { Module._sketch_add_layer(); Module._sketch_select_layer(1); });
  await penPath(page, [[180, 320], [420, 320]]);
  expect(dark(await canvasPixel(page, 300, 320))).toBeTruthy();
  await page.evaluate(() => Module._sketch_select_layer(0));
  await page.evaluate(() => Module._sketch_set_rgb(0.86, 0.22, 0.24));
  await penPath(page, [[180, 360], [420, 360]]);
  const coloured = await canvasPixel(page, 300, 360);
  expect(coloured[0]).toBeGreaterThan(160);
  expect(coloured[1]).toBeLessThan(100);

  await page.evaluate(() => Module._sketch_set_eyedropper(1));
  await penPath(page, [[300, 360], [300, 360]]);
  await page.waitForTimeout(80);
  await penPath(page, [[180, 400], [420, 400]]);
  const picked = await canvasPixel(page, 300, 400);
  expect(picked[0]).toBeGreaterThan(160);

  await page.evaluate(() => {
    localStorage.removeItem('sketchbook.tourSeen');
  });
  await page.goto('/');
  await page.waitForFunction(() => window.Module && Module._sketch_debug && /tour=1/.test(Module.UTF8ToString(Module._sketch_debug())));
  await page.waitForTimeout(400);
  await page.mouse.move(300, 240);
  await penPath(page, [[180, 240], [360, 240]]);
  await page.waitForFunction(() => /step=1/.test(Module.UTF8ToString(Module._sketch_debug())));
  for (let step = 2; step <= 3; ++step) {
    lay = await layout(page);
    await page.mouse.click(lay.tournext.x + 20, lay.tournext.y + 22);
    await page.mouse.move(300, 200);
    await page.waitForFunction((step) => new RegExp('step=' + step).test(Module.UTF8ToString(Module._sketch_debug())), step);
  }
  lay = await layout(page);
  await page.touchscreen.tap(lay.eraser.x + 22, lay.eraser.y + 22);
  await page.waitForTimeout(150);
  await page.mouse.move(300, 240);
  await penPath(page, [[220, 280], [360, 280]]);
  await page.waitForFunction(() => /step=4/.test(Module.UTF8ToString(Module._sketch_debug())));
  for (let i = 0; i < 5; ++i) {
    if (/tour=0/.test(await debug(page))) break;
    lay = await layout(page);
    await page.mouse.click(lay.tournext.x + 20, lay.tournext.y + 22);
    await page.mouse.move(300, 200);
    await page.waitForTimeout(120);
  }
  await page.waitForFunction(() => /tour=0/.test(Module.UTF8ToString(Module._sketch_debug())));
  expect(await debug(page)).toMatch(/brush=1/);
  await penPath(page, [[180, 460], [420, 460]]);
  expect(dark(await canvasPixel(page, 300, 460))).toBeTruthy();
});

async function reachEraseTourStep(page) {
  await page.evaluate(() => localStorage.removeItem('sketchbook.tourSeen'));
  await page.goto('/');
  await page.waitForFunction(() => window.Module && Module._sketch_debug && /tour=1/.test(Module.UTF8ToString(Module._sketch_debug())));
  await page.waitForTimeout(400);
  await page.mouse.move(300, 240);
  await penPath(page, [[180, 240], [360, 240]]);
  await page.waitForFunction(() => /step=1/.test(Module.UTF8ToString(Module._sketch_debug())));
  for (let step = 2; step <= 3; ++step) {
    const lay = await layout(page);
    await page.mouse.click(lay.tournext.x + 20, lay.tournext.y + 22);
    await page.mouse.move(300, 200);
    await page.waitForFunction((step) => new RegExp('step=' + step).test(Module.UTF8ToString(Module._sketch_debug())), step);
  }
}

test('tour erase stays an erase until the pen lifts', async ({page}) => {
  await ready(page);
  await penPath(page, [[180, 240], [420, 240]]);
  expect(dark(await canvasPixel(page, 300, 240))).toBeTruthy();
  await reachEraseTourStep(page);
  let lay = await layout(page);
  await page.touchscreen.tap(lay.eraser.x + 22, lay.eraser.y + 22);
  await page.waitForTimeout(150);
  await page.mouse.move(300, 240);
  await page.evaluate(() => {
    const c = document.getElementById('canvas');
    c.dispatchEvent(new PointerEvent('pointerdown', {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 7,
      clientX: 200, clientY: 240, buttons: 1, button: 0, pressure: 0.7,
    }));
  });
  await page.waitForTimeout(120);
  expect(await debug(page)).toMatch(/step=3/);
  expect(await debug(page)).toMatch(/brush=4/);
  await page.evaluate(() => {
    const c = document.getElementById('canvas');
    for (const x of [260, 320, 380, 420]) {
      c.dispatchEvent(new PointerEvent('pointermove', {
        bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 7,
        clientX: x, clientY: 240, buttons: 1, button: -1, pressure: 0.7,
      }));
    }
  });
  await page.waitForTimeout(80);
  expect(dark(await canvasPixel(page, 400, 240))).toBeFalsy();
  expect(await debug(page)).toMatch(/step=3/);
  await page.evaluate(() => {
    const c = document.getElementById('canvas');
    c.dispatchEvent(new PointerEvent('pointerup', {
      bubbles: true, cancelable: true, pointerType: 'pen', pointerId: 7,
      clientX: 420, clientY: 240, buttons: 0, button: 0, pressure: 0,
    }));
  });
  await page.waitForFunction(() => /step=4/.test(Module.UTF8ToString(Module._sketch_debug())));
  expect(await debug(page)).toMatch(/brush=1/);
});

test('replaying the tour after Skip keeps the brush chosen afterwards', async ({page}) => {
  await ready(page);
  await reachEraseTourStep(page);
  await page.waitForFunction(() => {
    const text = Module.UTF8ToString(Module._sketch_debug_layout());
    const skip = text.match(/tourskip=([0-9.]+),([0-9.]+)/);
    return skip && +skip[2] > 700;
  });
  let lay = await layout(page);
  await page.mouse.click(lay.tourskip.x + lay.tourskip.w * 0.5, lay.tourskip.y + lay.tourskip.h * 0.5);
  await page.mouse.move(300, 200);
  await page.waitForFunction(() => /tour=0/.test(Module.UTF8ToString(Module._sketch_debug())));
  await clickBrush(page, 2);
  lay = await layout(page);
  await page.mouse.click(lay.more.x + 22, lay.more.y + 22);
  await page.waitForFunction(() => Module.UTF8ToString(Module._sketch_debug_layout()).includes('showtour='));
  lay = await layout(page);
  await page.mouse.click(lay.showtour.x + 40, lay.showtour.y + 22);
  await page.mouse.move(300, 200);
  await page.waitForFunction(() => /tour=1/.test(Module.UTF8ToString(Module._sketch_debug())));
  expect(await debug(page)).toMatch(/brush=2/);
});

test('a quick gallery flick does not press Open, and a second touch does not steal the drag', async ({page}) => {
  await openGalleryWithDrawings(page, 4);
  await page.setViewportSize({width: 390, height: 844});
  await page.waitForTimeout(400);
  const before = await layout(page);
  const x = before.g0open.x + before.g0open.w * 0.5;
  const y = before.g0open.y + before.g0open.h * 0.5;
  await page.evaluate(({x, y}) => {
    const c = document.getElementById('canvas');
    const fire = (type, px, py, id) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'touch', pointerId: id,
      clientX: px, clientY: py, buttons: type === 'pointerup' ? 0 : 1, pressure: type === 'pointerup' ? 0 : 0.5,
    }));
    fire('pointerdown', x, y, 3);
    fire('pointermove', x, y - 30, 3);
    fire('pointerup', x, y - 30, 3);
  }, {x, y});
  await page.waitForTimeout(200);
  let after = await layout(page);
  expect(after.newdraw).toBeTruthy();
  expect(after.g0open).toBeTruthy();

  const start = after.g0open.y;
  await page.evaluate(({x, y}) => {
    const c = document.getElementById('canvas');
    const fire = (type, px, py, id) => c.dispatchEvent(new PointerEvent(type, {
      bubbles: true, cancelable: true, pointerType: 'touch', pointerId: id,
      clientX: px, clientY: py, buttons: type === 'pointerup' ? 0 : 1, pressure: type === 'pointerup' ? 0 : 0.5,
    }));
    fire('pointerdown', x, y, 4);
    fire('pointermove', x, y - 40, 4);
    fire('pointerdown', x + 40, y, 5);
    fire('pointermove', x + 40, y + 80, 5);
    fire('pointerup', x + 40, y + 80, 5);
    fire('pointermove', x, y - 120, 4);
    fire('pointerup', x, y - 120, 4);
  }, {x, y: start});
  await page.waitForTimeout(200);
  after = await layout(page);
  expect(after.newdraw).toBeTruthy();
  expect(after.g0open.y).toBeLessThan(start - 20);
});

test('what is new shows once, then again after an older seen version', async ({page}) => {
  await page.goto('/');
  await page.waitForFunction(() => window.Module && Module._sketch_debug && document.getElementById('splash')?.style.display === 'none');
  await page.evaluate(() => {
    localStorage.clear();
    localStorage.setItem('sketchbook.penProfile', JSON.stringify({v:1, pressureMin:0.1, pressureMax:1, penSeen:true}));
    localStorage.setItem('sketchbook.tourSeen', '1');
  });
  await page.goto('/');
  await page.waitForFunction(() => window.Module && Module._sketch_debug && /whats=1/.test(Module.UTF8ToString(Module._sketch_debug())));
  await page.waitForTimeout(300);
  let lay = await layout(page);
  await page.mouse.click(lay.whatsgot.x + 60, lay.whatsgot.y + 22);
  await page.waitForFunction(() => window.Module && Module._sketch_debug && /whats=0/.test(Module.UTF8ToString(Module._sketch_debug())));
  await page.goto('/');
  await page.waitForFunction(() => window.Module && Module._sketch_debug && /draw=1/.test(Module.UTF8ToString(Module._sketch_debug())));
  await page.waitForTimeout(400);
  expect(await debug(page)).toMatch(/whats=0/);

  await page.evaluate(() => localStorage.setItem('sketchbook.whatsNewSeen', '2026.12.10'));
  await page.goto('/');
  await page.waitForFunction(() => window.Module && Module._sketch_debug && /whats=1/.test(Module.UTF8ToString(Module._sketch_debug())));
});
