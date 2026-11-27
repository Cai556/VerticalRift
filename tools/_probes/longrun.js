(async () => {
  try {
    document.querySelectorAll('#modes .mode')[2].click();
    await new Promise(r => setTimeout(r, 150));
    document.getElementById('btn-start').click();
    await new Promise(r => setTimeout(r, 1300));
    var M = window.__RIFT__.M;
    function stats() {
      var n = M._vr_debug(99) | 0, heroes = 0, minions = 0, dead = 0, alive = 0;
      for (var i = 0; i < n; i++) {
        var k = M._vr_debug_unit(i, 0) | 0, a = M._vr_debug_unit(i, 5);
        if (k === 0) heroes++;
        if (k === 1) { minions++; if (a > 0.5) alive++; else dead++; }
      }
      return { units: n, heroes: heroes, minions: minions, minionAlive: alive };
    }
    var rows = [], maxHeroStatic = 0, prevHero = {}, prevPos = {}, jam = 0;
    for (var s = 0; s < 300; s++) {
      for (var f = 0; f < 60; f++) M._vr_update(1 / 60);
      // 每秒统计英雄是否静止（排除交战中 / 玩家）
      var n = M._vr_debug(99) | 0;
      for (var i = 0; i < n; i++) {
        if ((M._vr_debug_unit(i, 0) | 0) !== 0) continue;
        if (M._vr_debug_unit(i, 5) < 0.5 || M._vr_debug_unit(i, 6) < 0.5) { prevHero[i] = 0; continue; }
        var x = M._vr_debug_unit(i, 2), y = M._vr_debug_unit(i, 3);
        var p = prevPos[i];
        var d = p ? Math.hypot(x - p[0], y - p[1]) : 99;
        prevPos[i] = [x, y];
        if (d < 3) { prevHero[i] = (prevHero[i] || 0) + 1; if (prevHero[i] > maxHeroStatic) maxHeroStatic = prevHero[i]; }
        else prevHero[i] = 0;
      }
      if (s % 60 === 59) {
        var st = stats();
        st.sec = s + 1;
        st.state = M._vr_debug(2) >= 0 ? Math.round(window.__RIFT__.hud()[36]) : 0;   // H.STATE
        rows.push(st);
      }
    }
    var hud = window.__RIFT__.hud();
    return JSON.stringify({
      rows: rows, maxHeroStaticSec: maxHeroStatic,
      state: Math.round(hud[36]), timeSec: Math.round(hud[0] / 60),
      blueTowers: M._vr_debug(21), redTowers: M._vr_debug(23)
    });
  } catch (e) { return 'ERR ' + e.message; }
})()
