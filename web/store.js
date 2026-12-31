// Local drawing store. Nothing leaves the device.
(function () {
  const dbName = 'sketchbook.drawings';
  const legacyStore = 'current';
  const galleryStore = 'gallery';
  const metaStore = 'meta';

  function openDb() {
    return new Promise((resolve, reject) => {
      const req = indexedDB.open(dbName, 2);
      req.onupgradeneeded = () => {
        const db = req.result;
        if (!db.objectStoreNames.contains(legacyStore)) db.createObjectStore(legacyStore);
        if (!db.objectStoreNames.contains(galleryStore)) db.createObjectStore(galleryStore, {keyPath: 'id'});
        if (!db.objectStoreNames.contains(metaStore)) db.createObjectStore(metaStore);
      };
      req.onsuccess = () => resolve(req.result);
      req.onerror = () => reject(req.error);
    });
  }

  function txDone(tx) {
    return new Promise((resolve, reject) => {
      tx.oncomplete = resolve;
      tx.onerror = () => reject(tx.error);
    });
  }

  function newId() {
    return 'd' + Date.now().toString(36) + Math.floor(Math.random() * 1e6).toString(36);
  }

  async function migrate(db) {
    const migrated = await new Promise((resolve, reject) => {
      const tx = db.transaction(metaStore, 'readonly');
      const req = tx.objectStore(metaStore).get('migrated');
      req.onsuccess = () => resolve(!!req.result);
      req.onerror = () => reject(req.error);
    });
    if (migrated) return;
    const existing = await new Promise((resolve, reject) => {
      const tx = db.transaction(galleryStore, 'readonly');
      const req = tx.objectStore(galleryStore).getAll();
      req.onsuccess = () => resolve(req.result || []);
      req.onerror = () => reject(req.error);
    });
    if (existing.length) {
      const tx = db.transaction([metaStore, legacyStore], 'readwrite');
      tx.objectStore(metaStore).put(true, 'migrated');
      if (db.objectStoreNames.contains(legacyStore)) tx.objectStore(legacyStore).delete('drawing');
      await txDone(tx);
      return;
    }
    const legacy = await new Promise((resolve, reject) => {
      if (!db.objectStoreNames.contains(legacyStore)) return resolve(null);
      const tx = db.transaction(legacyStore, 'readonly');
      const req = tx.objectStore(legacyStore).get('drawing');
      req.onsuccess = () => resolve(req.result || null);
      req.onerror = () => reject(req.error);
    });
    const id = newId();
    const drawing = legacy && legacy.layers ? legacy : {layers: [], active: 0, brush: 1, size: 10, opacity: 1};
    drawing.id = id;
    drawing.title = 'My drawing';
    drawing.updated = Date.now();
    const tx = db.transaction([galleryStore, metaStore, legacyStore], 'readwrite');
    tx.objectStore(galleryStore).put(drawing);
    tx.objectStore(metaStore).put(id, 'current');
    tx.objectStore(metaStore).put(true, 'migrated');
    if (db.objectStoreNames.contains(legacyStore)) tx.objectStore(legacyStore).delete('drawing');
    await txDone(tx);
    window.sketchCurrentId = id;
    window.sketchTargetId = id;
  }

  async function currentId(db) {
    await migrate(db);
    return new Promise((resolve, reject) => {
      const tx = db.transaction(metaStore, 'readonly');
      const req = tx.objectStore(metaStore).get('current');
      req.onsuccess = () => resolve(req.result || null);
      req.onerror = () => reject(req.error);
    });
  }

  function aimedId() {
    return window.sketchTargetId || window.sketchCurrentId || null;
  }

  window.sketchBeginSave = function (active, brush, size, opacity) {
    window.sketchPendingSave = {layers: [], active, brush, size, opacity, id: window.sketchCurrentId || null};
  };
  window.sketchPushSaveLayer = function (ptr, nbytes, w, h, visible, opacity) {
    const bytes = HEAPU8.slice(ptr, ptr + nbytes);
    window.sketchPendingSave.layers.push({w, h, visible, opacity, bytes});
  };
  window.sketchSetThumb = function (ptr, nbytes, w, h) {
    if (!window.sketchPendingSave) return;
    window.sketchPendingSave.thumb = {w, h, bytes: HEAPU8.slice(ptr, ptr + nbytes)};
  };
  window.sketchFinishSave = function () {
    if (window.sketchPendingSave) {
      try { window.sketchPendingSave.recent = JSON.parse(localStorage.getItem('sketchbook.recentColours') || '[]'); } catch (e) {}
    }
    if (window.sketchStoreSave && window.sketchPendingSave) window.sketchStoreSave(window.sketchPendingSave);
  };
  window.sketchSaveRecent = function (json) {
    try { localStorage.setItem('sketchbook.recentColours', json); } catch (e) {}
  };
  window.sketchLoadRecent = function () {
    try { return localStorage.getItem('sketchbook.recentColours') || '[]'; } catch (e) { return '[]'; }
  };
  window.sketchSaveFavourites = function (json) {
    try { localStorage.setItem('sketchbook.favourites', json); } catch (e) {}
  };
  window.sketchLoadFavourites = function () {
    try { return localStorage.getItem('sketchbook.favourites') || '[]'; } catch (e) { return '[]'; }
  };
  window.sketchSavePanels = function (json) {
    try { localStorage.setItem('sketchbook.panels', json); } catch (e) {}
  };
  window.sketchLoadPanels = function () {
    try { return localStorage.getItem('sketchbook.panels') || ''; } catch (e) { return ''; }
  };

  const deletedIds = new Set();

  window.sketchStoreSave = async function (payload) {
    const db = await openDb();
    const id = payload.id || (await currentId(db)) || newId();
    if (deletedIds.has(id)) {
      db.close();
      return;
    }
    const previous = await new Promise((resolve, reject) => {
      const tx = db.transaction(galleryStore, 'readonly');
      const req = tx.objectStore(galleryStore).get(id);
      req.onsuccess = () => resolve(req.result || null);
      req.onerror = () => reject(req.error);
    });
    const drawing = Object.assign({}, previous || {}, payload, {
      id,
      title: (previous && previous.title) || 'My drawing',
      updated: Date.now(),
    });
    if (deletedIds.has(id)) {
      db.close();
      return;
    }
    const tx = db.transaction([galleryStore, metaStore], 'readwrite');
    tx.objectStore(galleryStore).put(drawing);
    const aimed = aimedId();
    if (!aimed || aimed === id) tx.objectStore(metaStore).put(id, 'current');
    await txDone(tx);
    db.close();
    const aimedAfter = aimedId();
    if (!aimedAfter || aimedAfter === id) window.sketchCurrentId = id;
    if (window.sketchGalleryRefresh) window.sketchGalleryRefresh();
  };

  window.sketchApplyDrawing = function (drawing) {
    if (!Module._sketch_reset_document) return;
    Module._sketch_reset_document();
    if (!drawing || !drawing.layers) return;
    if (drawing.id) {
      window.sketchCurrentId = drawing.id;
      if (!window.sketchTargetId) window.sketchTargetId = drawing.id;
    }
    drawing.layers.forEach((layer, index) => {
      if (index > 0 && Module._sketch_add_layer) Module._sketch_add_layer();
      const bytes = layer.bytes;
      const ptr = Module._malloc(bytes.length);
      Module.HEAPU8.set(bytes, ptr);
      Module._sketch_write_layer(index, ptr, layer.w, layer.h);
      Module._free(ptr);
      if (Module._sketch_set_layer_visible) Module._sketch_set_layer_visible(index, layer.visible === false ? 0 : 1);
      if (Module._sketch_set_layer_opacity && layer.opacity != null) Module._sketch_set_layer_opacity(index, layer.opacity);
    });
    if (drawing.active != null && Module._sketch_select_layer) Module._sketch_select_layer(drawing.active);
    if (drawing.brush != null && Module._sketch_set_brush) Module._sketch_set_brush(drawing.brush);
  };

  window.sketchStoreLoad = async function () {
    const db = await openDb();
    const id = await currentId(db);
    const value = await new Promise((resolve, reject) => {
      const tx = db.transaction(galleryStore, 'readonly');
      const req = tx.objectStore(galleryStore).get(id);
      req.onsuccess = () => resolve(req.result || null);
      req.onerror = () => reject(req.error);
    });
    db.close();
    return value;
  };

  let refreshBusy = false;
  let refreshAgain = false;
  window.sketchGalleryRefresh = function () {
    if (refreshBusy) {
      refreshAgain = true;
      return;
    }
    refreshBusy = true;
    window.sketchGalleryList().then((rows) => { window.sketchGalleryCache = rows; }).catch(() => {}).finally(() => {
      refreshBusy = false;
      if (refreshAgain) {
        refreshAgain = false;
        window.sketchGalleryRefresh();
      }
    });
  };

  window.sketchGalleryList = async function () {
    const db = await openDb();
    await migrate(db);
    const rows = await new Promise((resolve, reject) => {
      const tx = db.transaction(galleryStore, 'readonly');
      const req = tx.objectStore(galleryStore).getAll();
      req.onsuccess = () => resolve(req.result || []);
      req.onerror = () => reject(req.error);
    });
    db.close();
    rows.sort((a, b) => (b.updated || 0) - (a.updated || 0));
    return rows.map((row) => ({
      id: row.id,
      title: row.title || 'My drawing',
      updated: row.updated || 0,
      thumb: row.thumb || null,
    }));
  };

  window.sketchGalleryOpen = async function (id) {
    window.sketchTargetId = id;
    const db = await openDb();
    const tx = db.transaction(metaStore, 'readwrite');
    tx.objectStore(metaStore).put(id, 'current');
    await txDone(tx);
    db.close();
    window.sketchCurrentId = id;
    window.sketchTargetId = id;
    return window.sketchStoreLoad();
  };

  window.sketchGalleryNew = async function () {
    const db = await openDb();
    await migrate(db);
    const id = newId();
    window.sketchTargetId = id;
    const drawing = {id, title: 'New drawing', updated: Date.now(), layers: [], active: 0, brush: 1, size: 10, opacity: 1};
    const tx = db.transaction([galleryStore, metaStore], 'readwrite');
    tx.objectStore(galleryStore).put(drawing);
    tx.objectStore(metaStore).put(id, 'current');
    await txDone(tx);
    db.close();
    window.sketchCurrentId = id;
    window.sketchTargetId = id;
    return drawing;
  };

  window.sketchGalleryDuplicate = async function (id) {
    const db = await openDb();
    const source = await new Promise((resolve, reject) => {
      const tx = db.transaction(galleryStore, 'readonly');
      const req = tx.objectStore(galleryStore).get(id);
      req.onsuccess = () => resolve(req.result || null);
      req.onerror = () => reject(req.error);
    });
    if (!source) {
      db.close();
      return null;
    }
    const copy = Object.assign({}, source, {
      id: newId(),
      title: (source.title || 'My drawing') + ' copy',
      updated: Date.now(),
    });
    const tx = db.transaction(galleryStore, 'readwrite');
    tx.objectStore(galleryStore).put(copy);
    await txDone(tx);
    db.close();
    return copy;
  };

  window.sketchGalleryDelete = async function (id) {
    deletedIds.add(id);
    const db = await openDb();
    const current = await currentId(db);
    const tx = db.transaction(galleryStore, 'readwrite');
    tx.objectStore(galleryStore).delete(id);
    await txDone(tx);
    db.close();
    if (current === id) {
      const left = await window.sketchGalleryList();
      if (left.length) return window.sketchGalleryOpen(left[0].id);
      return window.sketchGalleryNew();
    }
    return null;
  };

  window.sketchStoreClear = async function () {
    await new Promise((resolve) => {
      const req = indexedDB.deleteDatabase(dbName);
      req.onsuccess = req.onerror = req.onblocked = () => resolve();
    });
  };

  function stampName(extra) {
    const d = new Date();
    const pad = (n) => String(n).padStart(2, '0');
    return 'sketchbook-' + d.getFullYear() + '-' + pad(d.getMonth() + 1) + '-' + pad(d.getDate()) +
      '-' + pad(d.getHours()) + pad(d.getMinutes()) + (extra || '') + '.png';
  }

  function downloadBlob(blob, name) {
    const link = document.createElement('a');
    link.download = name;
    link.href = URL.createObjectURL(blob);
    link.click();
    setTimeout(() => URL.revokeObjectURL(link.href), 2000);
  }

  window.sketchDownloadBytes = function (ptr, nbytes, name) {
    const bytes = HEAPU8.slice(ptr, ptr + nbytes);
    downloadBlob(new Blob([bytes], {type: 'image/png'}), name || stampName(''));
  };

  window.sketchPngName = function (sharp) {
    return stampName(sharp ? '-sharp' : '');
  };

  let shareFilesOk = null;
  window.sketchCanShareFiles = function () {
    if (shareFilesOk != null) return shareFilesOk;
    try {
      if (!navigator.canShare || !navigator.share) shareFilesOk = false;
      else {
        const file = new File([new Uint8Array([137, 80, 78, 71])], 'sketch.png', {type: 'image/png'});
        shareFilesOk = navigator.canShare({files: [file]});
      }
    } catch (e) {
      shareFilesOk = false;
    }
    return shareFilesOk;
  };

  window.sketchShareBytes = async function (ptr, nbytes, name) {
    const bytes = HEAPU8.slice(ptr, ptr + nbytes);
    const file = new File([bytes], name || stampName(''), {type: 'image/png'});
    if (!navigator.canShare || !navigator.canShare({files: [file]})) return false;
    await navigator.share({files: [file], title: 'My sketch'});
    return true;
  };

  window.sketchDownloadPng = function (width, height, bytes) {
    const canvas = document.createElement('canvas');
    canvas.width = width;
    canvas.height = height;
    const ctx = canvas.getContext('2d');
    const image = ctx.createImageData(width, height);
    image.data.set(bytes);
    ctx.putImageData(image, 0, 0);
    canvas.toBlob((blob) => { if (blob) downloadBlob(blob, stampName('')); }, 'image/png');
  };

  window.sketchPickImage = function () {
    const input = document.createElement('input');
    input.type = 'file';
    input.accept = 'image/*';
    input.onchange = async () => {
      const file = input.files && input.files[0];
      if (!file) return;
      const bitmap = await createImageBitmap(file);
      const canvas = document.createElement('canvas');
      canvas.width = bitmap.width;
      canvas.height = bitmap.height;
      const ctx = canvas.getContext('2d');
      ctx.drawImage(bitmap, 0, 0);
      const data = ctx.getImageData(0, 0, canvas.width, canvas.height);
      if (Module._sketch_import_rgba) {
        const ptr = Module._malloc(data.data.length);
        Module.HEAPU8.set(data.data, ptr);
        Module._sketch_import_rgba(ptr, canvas.width, canvas.height);
        Module._free(ptr);
      }
    };
    input.click();
  };

  window.sketchWhatsNewData = null;
  window.sketchLoadWhatsNew = function () {
    if (window.sketchWhatsNewData) return;
    try {
      const req = new XMLHttpRequest();
      req.open('GET', 'whats-new.json', false);
      req.send();
      if (req.status === 200 || req.status === 0) window.sketchWhatsNewData = JSON.parse(req.responseText);
    } catch (e) {}
  };
  window.sketchWhatsNewVersion = function () {
    window.sketchLoadWhatsNew();
    return (window.sketchWhatsNewData && window.sketchWhatsNewData.version) || '';
  };
  window.sketchWhatsNewCount = function () {
    window.sketchLoadWhatsNew();
    return window.sketchWhatsNewData && window.sketchWhatsNewData.entries ? window.sketchWhatsNewData.entries.length : 0;
  };
  window.sketchWhatsNewEntry = function (index) {
    window.sketchLoadWhatsNew();
    const entries = window.sketchWhatsNewData && window.sketchWhatsNewData.entries;
    return entries && entries[index] ? entries[index] : null;
  };
  window.sketchWhatsNewSeen = function () {
    try { return localStorage.getItem('sketchbook.whatsNewSeen') || ''; } catch (e) { return ''; }
  };
  window.sketchMarkWhatsNewSeen = function () {
    try { localStorage.setItem('sketchbook.whatsNewSeen', window.sketchWhatsNewVersion()); } catch (e) {}
  };
  try {
    if (!localStorage.getItem('sketchbook.penProfile') && !localStorage.getItem('sketchbook.whatsNewSeen')) {
      window.sketchMarkWhatsNewSeen();
    }
  } catch (e) {}

  window.sketchForgetMe = async function () {
    try { localStorage.clear(); } catch (e) {}
    try { await window.sketchStoreClear(); } catch (e) {}
    try {
      if (window.caches) {
        const keys = await caches.keys();
        await Promise.all(keys.map((k) => caches.delete(k)));
      }
    } catch (e) {}
    try {
      if (navigator.serviceWorker) {
        const regs = await navigator.serviceWorker.getRegistrations();
        await Promise.all(regs.map((r) => r.unregister()));
      }
    } catch (e) {}
    location.reload();
  };

  window.sketchStorageReport = async function () {
    let idb = 0;
    try {
      const rows = await window.sketchGalleryList();
      idb = rows.length;
    } catch (e) {}
    let cacheCount = 0;
    try { cacheCount = (await caches.keys()).length; } catch (e) {}
    let sw = 0;
    try { sw = (await navigator.serviceWorker.getRegistrations()).length; } catch (e) {}
    return {
      localStorage: localStorage.length,
      indexedDB: idb,
      caches: cacheCount,
      serviceWorkers: sw,
    };
  };
})();
