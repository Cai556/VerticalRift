(async () => {
  try {
    document.querySelectorAll('#modes .mode')[2].click();
    await new Promise(r => setTimeout(r, 150));
    document.getElementById('btn-start').click();
    await new Promise(r => setTimeout(r, 1300));
    var M = window.__RIFT__.M;
    function units() {
      var n = M._vr_debug(99) | 0, out = [];
      for (var i = 0; i < n; i++) {
        out.push({
          i: i, k: M._vr_debug_unit(i, 0) | 0, t: M._vr_debug_unit(i, 1) | 0,
          x: M._vr_debug_unit(i, 2), y: M._vr_debug_unit(i, 3), a: M._vr_debug_unit(i, 5),
          w: M._vr_debug_unit(i, 6), atk: M._vr_debug_unit(i, 7),
          hp: M._vr_debug_unit(i, 8), stun: M._vr_debug_unit(i, 9),
          rng: M._vr_debug_unit(i, 10)
        });
      }
      return out;
    }
    var px = M._vr_debug(0), py = M._vr_debug(1);
    var start = units(), playerIdx = -1;
    for (var i = 0; i < start.length; i++)
      if (start[i].k === 0 && Math.abs(start[i].x - px) < 2 && Math.abs(start[i].y - py) < 2) playerIdx = i;
    var prev = start, heroStill = {}, detail = null;
    var maxHero = 0, maxHeroIdx = -1;
    var jamWindows = 0, maxJam = 0, jamSample = null, minStill = {};
    for (var s = 0; s < 120; s++) {
      for (var f = 0; f < 60; f++) M._vr_update(1 / 60);
      var cur = units(), jam = 0;
      for (var j = 0; j < cur.length && j < prev.length; j++) {
        var b = cur[j], p = prev[j];
        if (!b || !p || b.i !== p.i) continue;
        var d = Math.hypot(b.x - p.x, b.y - p.y);
        if (b.k === 0) {
          if (b.a < 0.5 || b.i === playerIdx) { heroStill[b.i] = 0; continue; }
          // 附近有敌人（英雄/小兵/塔都算）= 正在打架或清兵，站着打不算卡死
          var fight = false;
          for (var q = 0; q < cur.length; q++) {
            var o = cur[q];
            if (o.t === b.t || o.a < 0.5) continue;
            if (Math.hypot(o.x - b.x, o.y - b.y) < 320) { fight = true; break; }
          }
          if (fight || d >= 3) { heroStill[b.i] = 0; continue; }
          heroStill[b.i] = (heroStill[b.i] || 0) + 1;
          if (heroStill[b.i] > maxHero) {
            maxHero = heroStill[b.i]; maxHeroIdx = b.i;
            detail = { x: Math.round(b.x), y: Math.round(b.y), team: b.t,
                       want: b.w, atk: +b.atk.toFixed(2), hp: Math.round(b.hp),
                       stun: +b.stun.toFixed(2), wall: M._vr_point_in_wall(b.x, b.y) };
          }
        } else if (b.k === 1) {
          if (b.a < 0.5 || b.t === 2) { minStill[b.i] = 0; continue; }
          if (d >= 2) { minStill[b.i] = 0; continue; }
          minStill[b.i] = (minStill[b.i] || 0) + 1;
          if (minStill[b.i] === 6) {
            var foe = false;
            for (var q2 = 0; q2 < cur.length; q2++) {
              var o2 = cur[q2];
              if (o2.t === b.t || o2.a < 0.5) continue;
              if (Math.hypot(o2.x - b.x, o2.y - b.y) < 220) { foe = true; break; }
            }
            if (!foe) {
              jam++;
              if (!jamSample) jamSample = { x: Math.round(b.x), y: Math.round(b.y), team: b.t,
                                            want: b.w, atk: +b.atk.toFixed(2), wall: M._vr_point_in_wall(b.x, b.y) };
            }
          }
        }
      }
      if (jam > 2) jamWindows++;
      if (jam > maxJam) maxJam = jam;
      prev = cur;
    }
    return JSON.stringify({
      maxHeroStaticSec: maxHero, maxHeroIdx: maxHeroIdx, detail: detail,
      jamWindows: jamWindows, maxJamMinions: maxJam, jamSample: jamSample,
      units: M._vr_debug(99) | 0
    });
  } catch (e) { return 'ERR ' + e.message; }
})()
