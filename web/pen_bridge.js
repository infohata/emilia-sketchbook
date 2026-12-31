// Pointer Events carry pressure, tilt and barrel buttons; SDL mouse events do not.
(function () {
  const LOG_MAX = 40;
  const log = [];
  let lastLogAt = 0;
  let lastPenId = null;
  let lastPenAt = 0;
  let canvasEl = null;
  let penDowns = 0;
  let penUps = 0;
  let penOpen = false;
  let eraseHeld = false;
  let eraseBitOnContact = false;

  const kindOf = (t) => t === 'pen' ? 1 : t === 'touch' ? 2 : t === 'mouse' ? 0 : 3;

  function noTipContact(e) {
    const buttons = e.buttons || 0;
    // Eraser-end contact reports buttons 32 and often leaves the tip bit clear.
    return (buttons & 1) === 0 && (buttons & 32) === 0;
  }

  function matchesPenId(e) {
    return lastPenId !== null && e.pointerId === lastPenId;
  }

  function isPenLike(e) {
    return e.pointerType === 'pen' || matchesPenId(e);
  }

  function recentPen() {
    return lastPenAt !== 0 && (performance.now() - lastPenAt) < 2000;
  }

  function sideButtonSignal(e) {
    const buttons = e.buttons || 0;
    const button = typeof e.button === 'number' ? e.button : -1;
    if ((buttons & 2) !== 0) return true;
    if ((buttons & 32) !== 0) return true;
    if (button === 5) return true;
    if (button === 2 && (isPenLike(e) || recentPen())) return true;
    if ((e.type === 'contextmenu' || e.type === 'auxclick') && (isPenLike(e) || recentPen())) return true;
    return false;
  }

  function tipContact(e, buttons) {
    if ((buttons & 1) !== 0 || (buttons & 32) !== 0) return true;
    if (e.type === 'pointerdown' && (e.pressure || 0) > 0) return true;
    return false;
  }

  function noteEraseHold(e, buttons) {
    const pen = isPenLike(e) || e.pointerType === 'pen';
    if (!pen && e.type !== 'contextmenu' && e.type !== 'auxclick') return;
    if (e.type === 'pointerup' || e.type === 'pointercancel' || e.type === 'lostpointercapture' ||
        e.type === 'pointerleave') {
      eraseHeld = false;
      eraseBitOnContact = false;
      return;
    }
    const contact = tipContact(e, buttons) || e.type === 'pointerdown';
    if (sideButtonSignal(e) || (buttons & 32) !== 0) {
      eraseHeld = true;
      if (contact) eraseBitOnContact = true;
      return;
    }
    // Some pens report the button only while hovering. Keep that hold through contact
    // until the tip lifts. If contact itself reported the button and then dropped it,
    // the button was released mid-stroke.
    if (contact && eraseBitOnContact) {
      eraseHeld = false;
      eraseBitOnContact = false;
      return;
    }
    if (!contact && (e.pressure || 0) === 0 &&
        (e.type === 'pointermove' || e.type === 'pointerrawupdate')) {
      eraseHeld = false;
      eraseBitOnContact = false;
    }
  }

  function hoverSignal(e) {
    if (e.type !== 'pointermove' && e.type !== 'pointerrawupdate') return false;
    if (!noTipContact(e)) return false;
    return e.pointerType === 'pen' || matchesPenId(e);
  }

  function snapshot(e) {
    const now = performance.now();
    const dt = lastLogAt ? Math.round(now - lastLogAt) : 0;
    lastLogAt = now;
    return {
      type: e.type || '',
      pointerType: e.pointerType || (e.type && e.type.indexOf('pointer') === 0 ? '' : 'mouse'),
      pointerId: e.pointerId == null ? -1 : e.pointerId,
      button: typeof e.button === 'number' ? e.button : -1,
      buttons: e.buttons || 0,
      pressure: typeof e.pressure === 'number' ? e.pressure : 0,
      isPrimary: e.isPrimary ? 1 : 0,
      dt,
      n: 1,
    };
  }

  function sameMove(a, b) {
    if (a.type !== b.type) return false;
    if (a.type !== 'pointermove' && a.type !== 'pointerrawupdate') return false;
    return a.pointerType === b.pointerType && a.pointerId === b.pointerId &&
      a.button === b.button && a.buttons === b.buttons &&
      Math.round(a.pressure * 100) === Math.round(b.pressure * 100) &&
      a.isPrimary === b.isPrimary;
  }

  function record(e) {
    const row = snapshot(e);
    const last = log.length ? log[log.length - 1] : null;
    if (last && sameMove(last, row)) {
      last.n += 1;
      last.dt = row.dt;
      last.pressure = row.pressure;
      return;
    }
    log.push(row);
    if (log.length > LOG_MAX) log.shift();
    const penLike = e.pointerType === 'pen' || (lastPenId !== null && e.pointerId === lastPenId);
    if (penLike && e.type === 'pointerdown') {
      penDowns += 1;
      penOpen = true;
    } else if (penLike && (e.type === 'pointerup' || e.type === 'pointercancel' ||
               e.type === 'lostpointercapture' || e.type === 'pointerleave')) {
      if (penOpen) penUps += 1;
      penOpen = false;
    }
  }

  function formatLog() {
    const pairs = 'stroke pairs: down=' + penDowns + ' up=' + penUps +
      ' open=' + (penOpen ? 1 : 0) + (penDowns === penUps && !penOpen ? ' matched' : ' MISSING up');
    if (!log.length) return pairs + '\nevent log: (none yet)';
    return pairs + '\n' + log.map((r) => {
      const repeat = r.n > 1 ? ' x' + r.n : '';
      return '+' + r.dt + 'ms ' + r.type + ' ' + (r.pointerType || '-') +
        ' id=' + r.pointerId + ' btn=' + r.button + ' btns=' + r.buttons +
        ' p=' + r.pressure.toFixed(2) + ' prim=' + r.isPrimary + repeat;
    }).join('\n');
  }

  window.sketchEventLog = formatLog;
  window.sketchEventLogCount = function () { return log.length; };

  const captureTypes = [
    'pointerover', 'pointerenter', 'pointermove', 'pointerrawupdate', 'pointerdown',
    'pointerup', 'pointercancel', 'pointerleave', 'pointerout', 'gotpointercapture',
    'lostpointercapture',
    'mousedown', 'mouseup', 'auxclick', 'contextmenu',
  ];
  for (const type of captureTypes) {
    window.addEventListener(type, (e) => {
      record(e);
      if (e.pointerType === 'pen') {
        lastPenId = e.pointerId;
        lastPenAt = performance.now();
      }
    }, {capture: true, passive: true});
  }

  function send(e, phase, coalesced, predicted) {
    if (!Module._pen_on_event) return;
    const canvas = canvasEl || Module.canvas;
    const r = canvas.getBoundingClientRect();
    const x = (e.clientX || 0) - r.left;
    const y = (e.clientY || 0) - r.top;
    let buttons = e.buttons || 0;
    noteEraseHold(e, buttons);
    if (sideButtonSignal(e) || eraseHeld) buttons |= 2;
    // Eraser-end contact is buttons 32, often without the tip bit.
    if ((buttons & 32) !== 0 && ((e.pressure || 0) > 0 || e.type === 'pointerdown' || phase === 0 || phase === 1))
      buttons |= 1;
    let kind = kindOf(e.pointerType);
    if (isPenLike(e) || hoverSignal(e) || (!e.pointerType && recentPen() && sideButtonSignal(e)))
      kind = 1;
    const id = e.pointerId == null ? (lastPenId == null ? 0 : lastPenId) : e.pointerId;
    Module._pen_on_event(kind, id, x, y,
      e.pressure || 0, e.tiltX || 0, e.tiltY || 0, e.altitudeAngle || 0, e.azimuthAngle || 0,
      e.twist || 0, buttons, e.width || 1, e.height || 1, coalesced, predicted, phase,
      typeof e.button === 'number' ? e.button : -1);
  }

  function handle(e, phase) {
    const coal = e.getCoalescedEvents ? e.getCoalescedEvents() : [];
    const pred = e.getPredictedEvents ? e.getPredictedEvents() : [];
    const n = coal.length || 1, p = pred.length;
    if (phase === 1 && coal.length) {
      for (let i = 0; i < coal.length; ++i)
        send(coal[i], 1, i === coal.length - 1 ? n : 0, i === coal.length - 1 ? p : 0);
    } else send(e, phase, n, p);
    // Hover must keep flowing; only suppress default on contact so the page does not scroll.
    if (e.cancelable && phase !== 3 && phase !== 4) e.preventDefault();
  }

  function onPointerMove(e) {
    if (hoverSignal(e)) handle(e, 3);
    else handle(e, 1);
  }

  function onSideMouse(e) {
    if (!sideButtonSignal(e)) return;
    send(e, 3, 1, 0);
  }

  window.attachPenBridge = function (canvas) {
    canvasEl = canvas;
    canvas.style.touchAction = 'none';
    canvas.addEventListener('pointerdown', (e) => {
      if (e.pointerType === 'pen') {
        lastPenId = e.pointerId;
        lastPenAt = performance.now();
      }
      try { canvas.setPointerCapture(e.pointerId); } catch (err) {}
      handle(e, 0);
    });
    canvas.addEventListener('pointermove', onPointerMove);
    canvas.addEventListener('pointerrawupdate', (e) => {
      // Drawing still uses pointermove; raw updates only fill hover gaps.
      if (hoverSignal(e)) handle(e, 3);
    });
    canvas.addEventListener('pointerup', (e) => handle(e, 2));
    canvas.addEventListener('pointercancel', (e) => handle(e, 2));
    canvas.addEventListener('lostpointercapture', (e) => handle(e, 2));
    canvas.addEventListener('pointerleave', (e) => {
      if (e.pointerType === 'pen' || matchesPenId(e)) handle(e, 4);
    });
    canvas.addEventListener('contextmenu', (e) => {
      onSideMouse(e);
      e.preventDefault();
    });
    canvas.addEventListener('auxclick', onSideMouse);
    window.addEventListener('auxclick', onSideMouse);
    window.addEventListener('contextmenu', onSideMouse);
  };
})();
