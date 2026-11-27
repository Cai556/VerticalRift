// =============================================================================
//  探针：验证「拖进右上取消圆松手 = 取消且不进冷却」与「拖到空地松手 = 真正施法」
//  技能键用 sk0（一技能，1 级就解锁），CD 在 hud()[7]
// =============================================================================
(function () {
  var R = window.__RIFT__;
  var H = R.hud();
  var cc = document.getElementById('cast-cancel');
  var out = {};

  function cd0() { return Math.round(R.hud()[7] * 100) / 100; }
  function cls() { return cc.className; }

  var btn = document.getElementById('sk0');
  var r = btn.getBoundingClientRect();
  var cx = r.left + r.width / 2, cy = r.top + r.height / 2;
  var cr = cc.getBoundingClientRect();
  var tx = cr.left + cr.width / 2, ty = cr.top + cr.height / 2;

  function ev(t, x, y) {
    btn.dispatchEvent(new PointerEvent(t, {
      bubbles: true, cancelable: true, pointerId: 41,
      clientX: x, clientY: y, pointerType: 'touch', isPrimary: true, button: 0
    }));
  }

  out.geom = {
    btn: [Math.round(cx), Math.round(cy)],
    circle: [Math.round(tx), Math.round(ty)],
    circleRect: [Math.round(cr.left), Math.round(cr.top), Math.round(cr.right), Math.round(cr.bottom)]
  };
  out.cdStart = cd0();

  // ---- 路径 A：拖进取消圆 ----
  ev('pointerdown', cx, cy);
  out.a_afterDown = cls();
  ev('pointermove', cx - 100, cy);          // 拖出技能键，远离取消圆
  out.a_draggedOut = cls();
  for (var i = 1; i <= 4; i++) {            // 逐步移进取消圆
    ev('pointermove', (cx - 100) + (tx - (cx - 100)) * i / 4, cy + (ty - cy) * i / 4);
  }
  out.a_inCircle = cls();
  ev('pointerup', tx, ty);
  out.a_toast = (document.getElementById('toast') || {}).textContent || '';
  out.a_cd = cd0();
  out.a_clsAfter = cls();

  // ---- 路径 B：拖到空地正常释放 ----
  ev('pointerdown', cx, cy);
  ev('pointermove', cx, cy - 100);          // 往上拖（空地）
  ev('pointermove', cx, cy - 110);
  out.b_aiming = btn.className;
  out.b_inCircle = cls();
  ev('pointerup', cx, cy - 110);
  out.b_cd = cd0();
  out.b_toast = (document.getElementById('toast') || {}).textContent || '';

  out.verdict = {
    cancelShowed: /on/.test(out.a_draggedOut) && /armed/.test(out.a_inCircle),
    cancelCleared: !/on/.test(out.a_clsAfter),
    cancelNoCooldown: out.a_cd === 0,
    castDidFire: out.b_cd > 0
  };
  return JSON.stringify(out);
})()
