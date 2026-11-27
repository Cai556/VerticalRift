// =============================================================================
//  探针：给 _vr_skill_aim 打桩，直接看"松手时到底有没有真的放技能"
//  取消路径必须 0 次调用；拖到空地必须 1 次
// =============================================================================
(function () {
  var R = window.__RIFT__, M = R.M;
  var cc = document.getElementById('cast-cancel');
  var out = { calls: [] };

  var orig = M._vr_skill_aim, origTap = M._vr_skill;
  var n = 0, nTap = 0, lastArgs = null;
  M._vr_skill_aim = function () {
    n++; lastArgs = Array.prototype.slice.call(arguments);
    return orig.apply(M, arguments);
  };
  M._vr_skill = function () { nTap++; return origTap.apply(M, arguments); };

  var btn = document.getElementById('sk0');
  var r = btn.getBoundingClientRect();
  var cx = r.left + r.width / 2, cy = r.top + r.height / 2;
  var cr = cc.getBoundingClientRect();
  var tx = cr.left + cr.width / 2, ty = cr.top + cr.height / 2;

  function ev(t, x, y) {
    btn.dispatchEvent(new PointerEvent(t, {
      bubbles: true, cancelable: true, pointerId: 51,
      clientX: x, clientY: y, pointerType: 'touch', isPrimary: true, button: 0
    }));
  }

  // A：拖进取消圆松手
  n = 0;
  ev('pointerdown', cx, cy);
  ev('pointermove', cx - 100, cy);
  ev('pointermove', tx - 20, ty + 18);
  ev('pointermove', tx, ty);
  ev('pointerup', tx, ty);
  out.a_calls = n;
  out.a_armedClass = cc.className;

  // B：拖到左上空地松手
  n = 0;
  ev('pointerdown', cx, cy);
  ev('pointermove', cx - 20, cy - 40);
  ev('pointermove', cx - 60, cy - 130);
  out.b_circleWhileDrag = cc.className;
  ev('pointerup', cx - 60, cy - 130);
  out.b_calls = n;
  out.b_args = lastArgs;

  // C：轻点（不移动）—— 走自动索敌 _vr_skill，不能被当成取消
  n = 0; nTap = 0;
  ev('pointerdown', cx, cy);
  ev('pointerup', cx, cy);
  out.c_calls = n;
  out.c_taps = nTap;

  M._vr_skill_aim = orig;
  M._vr_skill = origTap;

  out.verdict = {
    cancelNeverCasts: out.a_calls === 0,
    aimCasts: out.b_calls === 1,
    tapCasts: out.c_taps === 1 && out.c_calls === 0,
    cancelCircleCleared: !/on/.test(cc.className)
  };
  return JSON.stringify(out);
})()
