(async () => {
  try {
    document.querySelectorAll('#modes .mode')[2].click();
    await new Promise(r => setTimeout(r, 150));
    document.getElementById('btn-start').click();
    await new Promise(r => setTimeout(r, 1300));
    var M = window.__RIFT__.M;
    var marks = [], lastState = 0;
    for (var s = 0; s < 15 * 60; s++) {            // 15 分钟
      for (var f = 0; f < 60; f++) M._vr_update(1 / 60);
      var h = window.__RIFT__.hud();
      var st = Math.round(h[29]);
      if (st !== lastState) { marks.push({ sec: s, state: st }); lastState = st; }
      if (st !== 0) break;
      if (s % 120 === 0) {
        marks.push({ sec: s, state: st, blueBase: Math.round(h[22]), redBase: Math.round(h[23]),
                     blueTower: Math.round(h[20]), redTower: Math.round(h[21]),
                     killsB: Math.round(h[31]), killsR: Math.round(h[43]) });
      }
    }
    var h2 = window.__RIFT__.hud();
    return JSON.stringify({ marks: marks, finalState: Math.round(h2[29]), time: Math.round(h2[28]),
      blueBase: Math.round(h2[22]), redBase: Math.round(h2[23]) });
  } catch (e) { return 'ERR ' + e.message; }
})()
