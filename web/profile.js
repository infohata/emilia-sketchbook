// Local pen profile. Nothing leaves the device.
(function () {
  const key = 'sketchbook.penProfile';
  window.sketchHasProfile = function () {
    try { return !!localStorage.getItem(key); } catch (e) { return false; }
  };
  window.sketchSaveProfile = function (json) {
    try { localStorage.setItem(key, json); } catch (e) {}
  };
  window.sketchLoadProfile = function () {
    try { return localStorage.getItem(key) || ''; } catch (e) { return ''; }
  };
})();
