(async () => {
  try {
    document.querySelectorAll('#modes .mode')[2].click();
    await new Promise(r => setTimeout(r, 150));
    document.getElementById('btn-start').click();
    await new Promise(r => setTimeout(r, 1200));
    var M = window.__RIFT__.M;
    for (var i = 0; i < 60 * 40; i++) M._vr_update(1 / 60);
    function count(ptr, n, stride) {
      var f = M.HEAPF32, base = ptr >> 2, out = {};
      for (var i = 0; i < n; i++) {
        var t = f[base + i * stride] | 0;
        out[t] = (out[t] || 0) + 1;
      }
      return out;
    }
    var names = ['circle','ring','rect','roundRect','line','glow','arc','ellipse','tri','square'];
    var d = count(M._vr_draw_ptr(), M._vr_draw_count(), 12);
    var u = count(M._vr_ui_ptr(), M._vr_ui_count(), 12);
    var dn = {}, un = {};
    Object.keys(d).forEach(function (k) { dn[names[k] || k] = d[k]; });
    Object.keys(u).forEach(function (k) { un[names[k] || k] = u[k]; });
    return JSON.stringify({ draw: dn, ui: un, texts: M._vr_text_count(), units: M._vr_debug(99) | 0 });
  } catch (e) { return 'ERR ' + e.message; }
})()
