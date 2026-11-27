(async () => {
  try {
    document.querySelectorAll('#modes .mode')[2].click();
    await new Promise(r => setTimeout(r, 150));
    document.getElementById('btn-start').click();
    await new Promise(r => setTimeout(r, 1300));
    var M = window.__RIFT__.M;
    function minions(team) {
      var n = M._vr_debug(99) | 0, out = [];
      for (var i = 0; i < n; i++) {
        if ((M._vr_debug_unit(i, 0) | 0) !== 1) continue;
        if ((M._vr_debug_unit(i, 1) | 0) !== team) continue;
        if (M._vr_debug_unit(i, 5) < 0.5) continue;
        out.push({ i: i, x: M._vr_debug_unit(i, 2), y: M._vr_debug_unit(i, 3) });
      }
      return out;
    }
    for (var i = 0; i < 60 * 20; i++) M._vr_update(1 / 60);
    var mids = minions(0).filter(function (m) { return Math.abs(m.x - 620) < 220; });
    if (!mids.length) return JSON.stringify({ err: 'no blue mid minions' });
    mids.sort(function (a, b) { return a.y - b.y; });
    var front = mids[0];
    var wallY = front.y - 90;
    M._vr_debug_warp(620, wallY);
    for (var k = 0; k < 20; k++) M._vr_update(1 / 60);
    var start = minions(0), startIds = {};
    start.forEach(function (m) { startIds[m.i] = m.y; });
    var passed = 0, blocked = 0, bestPass = 0, maxSide = 0;
    for (var s = 0; s < 6; s++) {
      for (var f = 0; f < 60; f++) M._vr_update(1 / 60);
      var cur = minions(0);
      passed = 0; blocked = 0;
      for (var j = 0; j < cur.length; j++) {
        var m = cur[j];
        if (!(m.i in startIds)) continue;
        if (m.y < wallY - 40) passed++;
        else if (Math.abs(m.y - wallY) < 55) blocked++;
        var lat = Math.abs(m.x - 620);
        if (lat > maxSide && Math.abs(m.y - wallY) < 160) maxSide = lat;
      }
      if (passed > bestPass) bestPass = passed;
    }
    return JSON.stringify({
      wallY: Math.round(wallY), waveStart: start.length,
      passedWallBest: bestPass, passedNow: passed, blockedNearWall: blocked,
      maxSideOffset: Math.round(maxSide),
      hero: [Math.round(M._vr_debug(0)), Math.round(M._vr_debug(1))]
    });
  } catch (e) { return 'ERR ' + e.message; }
})()
