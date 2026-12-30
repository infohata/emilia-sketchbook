// Local drawing store. Nothing leaves the device.
(function () {
  const dbName = 'sketchbook.drawings';
  const storeName = 'current';

  function openDb() {
    return new Promise((resolve, reject) => {
      const req = indexedDB.open(dbName, 1);
      req.onupgradeneeded = () => req.result.createObjectStore(storeName);
      req.onsuccess = () => resolve(req.result);
      req.onerror = () => reject(req.error);
    });
  }

  window.sketchBeginSave = function (active, brush, size, opacity) {
    window.sketchPendingSave = {layers: [], active, brush, size, opacity};
  };
  window.sketchPushSaveLayer = function (ptr, nbytes, w, h, visible, opacity) {
    const bytes = HEAPU8.slice(ptr, ptr + nbytes);
    window.sketchPendingSave.layers.push({w, h, visible, opacity, bytes});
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
  window.sketchSavePanels = function (json) {
    try { localStorage.setItem('sketchbook.panels', json); } catch (e) {}
  };
  window.sketchLoadPanels = function () {
    try { return localStorage.getItem('sketchbook.panels') || ''; } catch (e) { return ''; }
  };

  window.sketchStoreSave = async function (payload) {
    const db = await openDb();
    await new Promise((resolve, reject) => {
      const tx = db.transaction(storeName, 'readwrite');
      tx.objectStore(storeName).put(payload, 'drawing');
      tx.oncomplete = resolve;
      tx.onerror = () => reject(tx.error);
    });
    db.close();
  };

  window.sketchStoreLoad = async function () {
    const db = await openDb();
    const value = await new Promise((resolve, reject) => {
      const tx = db.transaction(storeName, 'readonly');
      const req = tx.objectStore(storeName).get('drawing');
      req.onsuccess = () => resolve(req.result || null);
      req.onerror = () => reject(req.error);
    });
    db.close();
    return value;
  };

  window.sketchStoreClear = async function () {
    await new Promise((resolve) => {
      const req = indexedDB.deleteDatabase(dbName);
      req.onsuccess = req.onerror = req.onblocked = () => resolve();
    });
  };

  window.sketchDownloadPng = function (width, height, bytes) {
    const canvas = document.createElement('canvas');
    canvas.width = width;
    canvas.height = height;
    const ctx = canvas.getContext('2d');
    const image = ctx.createImageData(width, height);
    image.data.set(bytes);
    ctx.putImageData(image, 0, 0);
    const link = document.createElement('a');
    link.download = 'sketchbook.png';
    link.href = canvas.toDataURL('image/png');
    link.click();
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
      const drawing = await window.sketchStoreLoad();
      idb = drawing ? 1 : 0;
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
