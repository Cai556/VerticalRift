(async () => {
  try {
    document.querySelectorAll('#modes .mode')[2].click();
    await new Promise(r => setTimeout(r, 150));
    document.getElementById('btn-start').click();
    await new Promise(r => setTimeout(r, 1200));
    var M = window.__RIFT__.M;
    for (var i = 0; i < 60 * 40; i++) M._vr_update(1 / 60);      // 快进 40 秒，场上单位齐全
    // 1) 纯模拟耗时
    var t0 = performance.now();
    for (var k = 0; k < 600; k++) M._vr_update(1 / 60);
    var simMs = (performance.now() - t0) / 600;
    // 2) 真实帧间隔（含渲染）
    var deltas = [];
    await new Promise(function (res) {
      var last = performance.now(), n = 0;
      function tick(t) {
        deltas.push(t - last); last = t;
        if (++n < 180) requestAnimationFrame(tick); else res();
      }
      requestAnimationFrame(tick);
    });
    deltas = deltas.slice(2);
    var sum = 0, worst = 0, over20 = 0;
    for (var j = 0; j < deltas.length; j++) {
      sum += deltas[j];
      if (deltas[j] > worst) worst = deltas[j];
      if (deltas[j] > 20) over20++;
    }
    return JSON.stringify({
      units: M._vr_debug(99) | 0,
      simMsPerStep: +(simMs).toFixed(3),
      avgFrameMs: +(sum / deltas.length).toFixed(2),
      worstFrameMs: +worst.toFixed(1),
      framesOver20ms: over20,
      drawCmds: M._vr_draw_count(), uiCmds: M._vr_ui_count(),
      snaps: window.__snapN || 0
    });
  } catch (e) { return 'ERR ' + e.message; }
})()
