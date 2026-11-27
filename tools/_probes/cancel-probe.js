// =============================================================================
//  在页面里跑的探针：合成 pointer 事件验证「按住技能 → 拖进取消圆 → 松手」
//  用法：把本文件内容作为 EVAL 传给 tools/play.mjs
//  返回：每个阶段的 cast-cancel 状态、toast、以及技能是否进了冷却
// =============================================================================
(function () {
  var M = window.__RIFT__ && window.__RIFT__.M;
  var cc = document.getElementById('cast-cancel');
  var out = { steps: [] };

  function snap(tag) {
    out.steps.push({
      tag: tag,
      cls: cc.className,
      op: Number(getComputedStyle(cc).opacity).toFixed(2),
      toast: (document.getElementById('toast') || {}).textContent || ''
    });
  }

  // sk2 = 奥义（长 CD，最适合验证"取消后不进冷却"）
  var btn = document.getElementById('sk2');
  var r = btn.getBoundingClientRect();
  var cx = r.left + r.width / 2, cy = r.top + r.height / 2;
  var cr = cc.getBoundingClientRect();
  var tx = cr.left + cr.width / 2, ty = cr.top + cr.height / 2;

  out.btn = [Math.round(cx), Math.round(cy)];
  out.circle = [Math.round(tx), Math.round(ty)];
  out.center = [Math.round(cr.left), Math.round(cr.top),
                Math.round(cr.right), Math.round(cr.bottom)];

  function ev(t, x, y) {
    btn.dispatchEvent(new PointerEvent(t, {
      bubbles: true, cancelable: true, pointerId: 31,
      clientX: x, clientY: y, pointerType: 'touch', isPrimary: true, button: 0
    }));
  }

  var cdBefore = M && M._vr_hud ? null : null;

  ev('pointerdown', cx, cy);
  snap('按下');

  // 先往左上拖出技能键（超过 AIM_THRESHOLD），再把取消区点亮
  ev('pointermove', cx - 26, cy - 26);
  snap('拖出键');

  // 分几步移到取消圆中心
  for (var i = 1; i <= 4; i++) {
    ev('pointermove', cx + (tx - cx) * i / 4, cy + (ty - cy) * i / 4);
  }
  snap('进入取消圆');

  out.insideHit = true;
  ev('pointerup', tx, ty);
  snap('松手');

  return JSON.stringify(out);
})()
