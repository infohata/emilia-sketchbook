// Pointer Events carry pressure, tilt and barrel buttons; SDL mouse events do not.
(function () {
  const kindOf = (t) => t === 'pen' ? 1 : t === 'touch' ? 2 : t === 'mouse' ? 0 : 3;
  function send(e, phase, coalesced, predicted) {
    if (!Module._pen_on_event) return;
    const r = Module.canvas.getBoundingClientRect();
    Module._pen_on_event(kindOf(e.pointerType), e.pointerId, e.clientX - r.left, e.clientY - r.top,
      e.pressure || 0, e.tiltX || 0, e.tiltY || 0, e.altitudeAngle || 0, e.azimuthAngle || 0,
      e.twist || 0, e.buttons || 0, e.width || 1, e.height || 1, coalesced, predicted, phase);
  }
  function handle(e, phase) {
    const coal = e.getCoalescedEvents ? e.getCoalescedEvents() : [];
    const pred = e.getPredictedEvents ? e.getPredictedEvents() : [];
    const n = coal.length || 1, p = pred.length;
    if (phase === 1 && coal.length) {
      for (let i = 0; i < coal.length; ++i)
        send(coal[i], 1, i === coal.length - 1 ? n : 0, i === coal.length - 1 ? p : 0);
    } else send(e, phase, n, p);
    if (e.cancelable) e.preventDefault();
  }
  window.attachPenBridge = function (canvas) {
    canvas.style.touchAction = 'none';
    canvas.addEventListener('pointerdown', (e) => { canvas.setPointerCapture(e.pointerId); handle(e, 0); });
    canvas.addEventListener('pointermove', (e) => handle(e, e.pointerType === 'pen' && e.buttons === 0 ? 3 : 1));
    canvas.addEventListener('pointerup', (e) => handle(e, 2));
    canvas.addEventListener('pointercancel', (e) => handle(e, 2));
    canvas.addEventListener('pointerleave', (e) => { if (e.pointerType === 'pen') handle(e, 4); });
    canvas.addEventListener('contextmenu', (e) => e.preventDefault());
  };
})();
