(async () => {
  try {
    var mode = window.__PROBE_MODE || 0, secs = window.__PROBE_SECS || 90;
    document.querySelectorAll('#modes .mode')[mode].click();
    await new Promise(r => setTimeout(r, 150));
    document.getElementById('btn-start').click();
    await new Promise(r => setTimeout(r, 1300));
    var M = window.__RIFT__.M, still = {}, pos = {}, maxStatic = 0;
    var unitsMin = 999, unitsMax = 0;
    for (var s = 0; s < secs; s++) {
      for (var f = 0; f < 60; f++) M._vr_update(1 / 60);
      var n = M._vr_debug(99) | 0;
      if (n < unitsMin) unitsMin = n;
      if (n > unitsMax) unitsMax = n;
      for (var i = 0; i < n; i++) {
        if ((M._vr_debug_unit(i, 0) | 0) !== 0) continue;
        if (M._vr_debug_unit(i, 5) < 0.5 || M._vr_debug_unit(i, 6) < 0.5) { still[i] = 0; continue; }
        var x = M._vr_debug_unit(i, 2), y = M._vr_debug_unit(i, 3), p = pos[i];
        var d = p ? Math.hypot(x - p[0], y - p[1]) : 99;
        pos[i] = [x, y];
        if (d < 3) { still[i] = (still[i] || 0) + 1; if (still[i] > maxStatic) maxStatic = still[i]; }
        else still[i] = 0;
      }
    }
    var hud = window.__RIFT__.hud();
    return JSON.stringify({ mode: mode, secs: secs, unitsMin: unitsMin, unitsMax: unitsMax,
      state: Math.round(hud[29]), maxHeroStatic: maxStatic,
      waveNo: Math.round(hud[68] || 0), waveTotal: Math.round(hud[69] || 0),
      advState: Math.round(hud[70] || 0), timeSec: Math.round(hud[28] || 0),
      drawCmds: M._vr_draw_count() });
  } catch (e) { return 'ERR ' + e.message; }
})()
