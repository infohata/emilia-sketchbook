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
    localStorage.setItem('sketchbook.whatsNewSeen', '2026.12.31.1');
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
      const m = line.match(/^([a-z0-9]+)=([0-9.]+),([0-9.]+)(?:,([0-9.]+),([0-9.]+))?$/);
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
  expect(await page.evaluate(() => localStorage.getItem('sketchbook.whatsNewSeen'))).toBe('2026.12.31.1');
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
    localStorage.setItem('sketchbook.whatsNewSeen', '2026.12.31.1');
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
    localStorage.setItem('sketchbook.whatsNewSeen', '2026.12.31.1');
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
  expect(seen).toBe('2026.12.31.1');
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
