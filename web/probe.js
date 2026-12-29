window.sketchProbe = function () {
  const yn = (v) => v ? 'yes' : 'no';
  const lines = [];
  lines.push('dynamic-range high: ' + yn(matchMedia('(dynamic-range: high)').matches));
  lines.push('color-gamut p3: ' + yn(matchMedia('(color-gamut: p3)').matches));
  const c = document.createElement('canvas');
  const gl = c.getContext('webgl2');
  if (!gl) {
    lines.push('WebGL2: no');
  } else {
    lines.push('WebGL2: yes');
    lines.push('EXT_color_buffer_float: ' + yn(!!gl.getExtension('EXT_color_buffer_float')));
    lines.push('EXT_color_buffer_half_float: ' + yn(!!gl.getExtension('EXT_color_buffer_half_float')));
    const tex = gl.createTexture();
    gl.bindTexture(gl.TEXTURE_2D, tex);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA16F, 4, 4, 0, gl.RGBA, gl.HALF_FLOAT, null);
    const fb = gl.createFramebuffer();
    gl.bindFramebuffer(gl.FRAMEBUFFER, fb);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, tex, 0);
    lines.push('RGBA16F framebuffer complete: ' + yn(gl.checkFramebufferStatus(gl.FRAMEBUFFER) === gl.FRAMEBUFFER_COMPLETE));
    let p3 = false;
    try {
      if ('drawingBufferColorSpace' in gl) {
        gl.drawingBufferColorSpace = 'display-p3';
        p3 = gl.drawingBufferColorSpace === 'display-p3';
      }
    } catch (e) {}
    lines.push('drawingBufferColorSpace display-p3: ' + yn(p3));
  }
  let c2d = false;
  try {
    const ctx = document.createElement('canvas').getContext('2d', {colorSpace: 'display-p3'});
    c2d = !!(ctx && ctx.getContextAttributes && ctx.getContextAttributes().colorSpace === 'display-p3');
    if (!c2d && ctx && 'colorSpace' in ctx) c2d = true;
  } catch (e) {}
  lines.push('canvas 2D colorSpace: ' + yn(c2d));
  const text = lines.join('\n');
  if (Module.probe_on_text) Module.probe_on_text(text);
  else if (Module.ccall) Module.ccall('probe_on_text', null, ['string'], [text]);
};
