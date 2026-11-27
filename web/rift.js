/* =============================================================================
   竖屏峡谷 · 前端
   -----------------------------------------------------------------------------
   职责边界：JS 只做三件事
     1. 把触摸操作翻译成摇杆向量 / 技能指令
     2. 回放 C++ 送出的绘制指令缓冲（Canvas2D）
     3. 更新 HUD 与合成音效
   游戏规则、数值、AI 全部在 C++ 中，这里一行都没有。
   ============================================================================= */
(function () {
  'use strict';

  // ---------------------------------------------------------------------------
  //  PointerEvent 兼容层
  //  ---------------------------------------------------------------------------
  //  游戏里所有操作都监听 pointerdown / pointermove / pointerup。
  //  桌面浏览器和 iOS 13+ 都原生支持，但**安卓微信内置的旧 X5 内核（Chromium 53）
  //  没有 PointerEvent**——那种环境下页面上一切正常，就是怎么点都没反应。
  //  分享给朋友时大概率是在微信里打开，所以这里用 touch 事件合成同名事件补上。
  // ?nopointer=1 可以强制走这条分支，方便在桌面浏览器上验证兼容性
  if (!window.PointerEvent || /[?&]nopointer=1/.test(location.search)) {
    var touchOwner = {};      // touch.identifier -> 最初按下的元素
    var touchScroll = {};     // touch.identifier -> 这次触摸是否允许页面滚动

    var synth = function (target, type, t) {
      if (!target) return;
      var e = new CustomEvent(type, { bubbles: true, cancelable: true });
      e.clientX = t.clientX;
      e.clientY = t.clientY;
      e.pageX = t.pageX;
      e.pageY = t.pageY;
      e.pointerId = (t.identifier | 0) + 2;   // 避开 0，保持"真值"
      e.pointerType = 'touch';
      e.isPrimary = true;
      e.button = 0;
      e.buttons = (type === 'pointerup' || type === 'pointercancel') ? 0 : 1;
      target.dispatchEvent(e);
    };

    document.addEventListener('touchstart', function (e) {
      for (var i = 0; i < e.changedTouches.length; i++) {
        var t = e.changedTouches[i];
        touchOwner[t.identifier] = t.target;
        // 首页与弹层里的长列表要能滑动；对局区域一律锁死，避免误触拖动画面
        var inScrollable = false;
        try {
          inScrollable = !!(t.target && t.target.closest &&
                            t.target.closest('.select-wrap, .overlay'));
        } catch (err) { inScrollable = false; }
        touchScroll[t.identifier] = inScrollable;
        synth(t.target, 'pointerdown', t);
      }
    }, { passive: true });

    document.addEventListener('touchmove', function (e) {
      for (var i = 0; i < e.changedTouches.length; i++) {
        var t = e.changedTouches[i];
        // 手指移出原元素后 target 会变成容器，必须回到按下时的元素上派发，
        // 否则拖动瞄准会在半路"断线"。
        synth(touchOwner[t.identifier] || t.target, 'pointermove', t);
        // 只在不能滚动的区域阻止默认行为。以前无条件 preventDefault，
        // 连首页列表都滑不动，而且会把"手指轻微抖动"的点击连 click 一起吃掉。
        if (!touchScroll[t.identifier]) e.preventDefault();
      }
    }, { passive: false });

    var endTouch = function (e, type) {
      for (var i = 0; i < e.changedTouches.length; i++) {
        var t = e.changedTouches[i];
        synth(touchOwner[t.identifier] || t.target, type, t);
        delete touchOwner[t.identifier];
        delete touchScroll[t.identifier];
      }
    };
    document.addEventListener('touchend', function (e) { endTouch(e, 'pointerup'); }, { passive: true });
    document.addEventListener('touchcancel', function (e) { endTouch(e, 'pointercancel'); }, { passive: true });
  }

  var TAU = Math.PI * 2;

  // ---------------------------------------------------------------------------
  //  点击兜底
  //  ---------------------------------------------------------------------------
  //  手机上点菜单按钮经常"点了没反应"，原因有三类：
  //    1. pointerup 与随后的 click 双触发，一次点击执行两遍
  //    2. 拖动列表后手指抬起，仍被当成一次点击
  //    3. 打开全屏面板的那一下点击，其后续 click 穿透到面板背景，面板刚出现就被关掉
  //  下面把 1、2 合并到 onTap，3 由 showBox/bindBackdrop 的时间窗挡住。
  // 换屏瞬间的时间戳（同步记录，不依赖可能被后台标签节流的 setTimeout）。
  // Chrome 会在 touchend 之后按「新界面」的命中结果派发 click，于是新界面
  // 同坐标的按钮收到一次没有 pointerdown 的孤儿 click。真实手势一定先有
  // pointerdown，靠这一点就能挡住误触，不必在捕获阶段生吞事件
  // （生吞会连换屏后的真实点击、自动化点击一起挡掉）。
  var globalNavAt = 0;

  function onTap(node, fn) {
    if (!node) return;
    var last = 0, downX = 0, downY = 0, downAt = 0, hasDown = false;

    node.addEventListener('pointerdown', function (e) {
      hasDown = true;
      downX = e.clientX || 0;
      downY = e.clientY || 0;
      downAt = Date.now();
    });

    function fire(e) {
      var now = Date.now();
      if (now - last < 350) return;                       // 同一次点击的第二次事件
      // 只拦「可信」的孤儿 click：浏览器在 touchend 后补发的那次是
      // isTrusted=true，而脚本 / 自动化派发的 .click() 是 false。
      // 不排除后者会连程序化点击（含回归脚本）一起挡掉。
      if (!hasDown && e.type === 'click' && e.isTrusted && now - globalNavAt < 400) return;
      if (hasDown) {
        if (now - downAt > 1000) { hasDown = false; return; }
        var dx = (e.clientX || 0) - downX;
        var dy = (e.clientY || 0) - downY;
        if (Math.hypot(dx, dy) > 16) { hasDown = false; return; }   // 手指划动，不算点击
      }
      last = now;
      hasDown = false;
      fn(e);
    }

    node.addEventListener('pointerup', fire);
    node.addEventListener('click', fire);
  }

  function showBox(box) {
    if (!box) return;
    box._openedAt = Date.now();
    box.classList.add('show');
  }

  function hideBox(box) {
    if (!box) return;
    box._openedAt = 0;
    box.classList.remove('show');
    // 关闭面板这一下，浏览器会在 touchend 后按"新界面"的命中结果补发一次
    // 可信 click：技能详情的叉号正好压在英雄格子上，结果关面板顺手换了英雄。
    // 记一次换屏时间戳，onTap 会挡掉 400ms 内没有 pointerdown 的孤儿 click。
    globalNavAt = Date.now();
  }

  function bindBackdrop(box, close) {
    if (!box) return;
    box.addEventListener('click', function (e) {
      if (e.target !== box) return;
      if (Date.now() - (box._openedAt || 0) < 450) return;   // 刚打开，忽略穿透点击
      close();
    });
  }

  // ---------------------------------------------------------------------------
  //  英雄数据（只用于界面展示；战斗数值在 C++ 的 Config.h 里）
  // ---------------------------------------------------------------------------
  // 技能图标复用表：按"技能行为"取图，新增英雄只写技能名即可
  var SK = {
    dash:   '<path d="M4 12h10"/><path d="M11 7l5 5-5 5"/><path d="M19 4v16"/>',
    whirl:  '<circle cx="12" cy="12" r="7"/><path d="M12 5a7 7 0 010 14"/><path d="M5 12h4"/>',
    frenzy: '<path d="M4 5l4 14"/><path d="M10 4l4 15"/><path d="M16 5l4 13"/>',
    guard:  '<path d="M12 3l7 3v5c0 4.4-3 7.5-7 8.8-4-1.3-7-4.4-7-8.8V6z"/><path d="M9 12h6"/>',
    exec:   '<path d="M6 4v16"/><path d="M10 12h6"/><circle cx="19" cy="12" r="2.6"/>',
    bolt:   '<path d="M12 2.5l2.6 7.2h-2.6l2 11.8-7.4-12.4h3.2z"/>',
    meteor: '<circle cx="16" cy="8" r="3.2"/><path d="M13 11L4 20"/><path d="M6 15l3 3"/>',
    pierce: '<path d="M3 12h14"/><path d="M13 7l5 5-5 5"/><path d="M3 8v8"/><path d="M20 6v12"/>',
    rain:   '<path d="M4 3l4 9M10 2l4 9M16 3l4 9"/><path d="M3 16h18"/><path d="M6 20h1M11 20h1M16 20h1"/>',
    heal:   '<path d="M12 4v16M4 12h16"/>',
    warp:   '<circle cx="8" cy="12" r="3.2" stroke-dasharray="3 3"/><path d="M13 12h7"/><path d="M17 8l4 4-4 4"/>',
    bash:   '<circle cx="12" cy="12" r="7"/><path d="M12 5v4M12 15v4M5 12h4M15 12h4"/>',
    chain:  '<path d="M4 6l5 6-5 6"/><path d="M12 4l5 8-5 8"/><circle cx="19" cy="12" r="2"/>',
    stealth:'<path d="M2 12s3.6-5.5 10-5.5S22 12 22 12s-3.6 5.5-10 5.5S2 12 2 12z"/><path d="M4 3l16 18"/>',
    warcry: '<path d="M4 12l6-3.4v10.8L4 16z"/><path d="M14 8.5a5 5 0 010 7"/><path d="M17 5.5a9 9 0 010 13"/>'
  };

  var HEROES = [
    { id: 0, name: '剑影', role: '战士', tags: ['近战', '突进', '高容错'],
      desc: '冲刺切入后开盾硬吃伤害，贴脸爆发极高。',
      accent: '#FF8A5B', c1: '#2A1712', c2: '#7A3420',
      skills: ['破风', '铁壁', '千刃'],
      icon: '<path d="M12 2.6l2.6 4.6v6.6H9.4V7.2z"/><path d="M6.8 14.4h10.4"/><path d="M12 14.4V21"/>',
      skillIcons: [
        '<path d="M4 12h12"/><path d="M12 6l6 6-6 6"/><path d="M4 8v8"/>',
        '<path d="M12 3l7 3v5.2c0 4.4-3 7.5-7 8.8-4-1.3-7-4.4-7-8.8V6z"/><path d="M9 12l2 2 4-4"/>',
        '<path d="M5 4l3 7-3 7"/><path d="M12 3l3 7.5-3 7.5"/><path d="M18 4l2 6.5-2 6.5"/>'
      ] },
    { id: 1, name: '铁卫', role: '坦克', tags: ['近战', '厚血', '开团'],
      desc: '全场最肉，靠巨盾和盾舞硬吃一整轮伤害。',
      accent: '#8FB3D9', c1: '#16222E', c2: '#3E5A78',
      skills: ['盾舞', '壁垒', '冲城'],
      icon: '<path d="M12 3l7 3v5.2c0 4.4-3 7.5-7 8.8-4-1.3-7-4.4-7-8.8V6z"/>',
      skillIcons: [
        '<circle cx="12" cy="12" r="7.5"/><path d="M12 4.5v15M4.5 12h15"/>',
        '<path d="M12 2.8l8 3.6v5.4c0 4.8-3.3 7.9-8 9.4-4.7-1.5-8-4.6-8-9.4V6.4z"/><path d="M9 12h6"/>',
        '<path d="M3 12h9"/><path d="M8 6l6 6-6 6"/><path d="M18 5v14"/>'
      ] },
    { id: 2, name: '夜刃', role: '刺客', tags: ['近战', '高攻速', '收割'],
      desc: '最脆也最快，攻速一开贴脸，残血一刀处决。',
      accent: '#B07BFF', c1: '#1A1226', c2: '#4A2E72',
      skills: ['影袭', '杀意', '处决'],
      icon: '<path d="M5 19L19 5"/><path d="M9 5h10v10"/>',
      skillIcons: [
        '<path d="M5 19L19 5"/><path d="M9 5h10v10"/>',
        '<path d="M4 5l4 14"/><path d="M10 4l4 15"/><path d="M16 5l4 13"/>',
        '<path d="M6 4v16"/><path d="M10 12h7"/><circle cx="19.5" cy="12" r="2.5"/>'
      ] },
    { id: 3, name: '灵珑', role: '法师', tags: ['远程', '消耗', '控场'],
      desc: '霜锥减速、幻步拉开身位，陨星落地即秒人。',
      accent: '#6FA8FF', c1: '#131E30', c2: '#2F4E86',
      skills: ['霜锥', '幻步', '陨星'],
      icon: '<path d="M12 3l7 9-7 9-7-9zM12 8v8"/>',
      skillIcons: [
        '<path d="M12 2.5l2.6 7.2h-2.6l2 11.8-7.4-12.4h3.2z"/>',
        '<circle cx="7.5" cy="12" r="3"/><path d="M13 8h7M13 16h7"/><path d="M17 5.5L20 8l-3 2.5" opacity=".55"/>',
        '<circle cx="15.5" cy="8.5" r="3.6"/><path d="M12.5 12L3.5 21"/><path d="M8.5 5.5L3 11"/>'
      ] },
    { id: 4, name: '雷咒', role: '法师', tags: ['远程', '高频', '消耗'],
      desc: '单发不高但 CD 极短，靠频率把对手压在塔下。',
      accent: '#FFD066', c1: '#241C0E', c2: '#6E5417',
      skills: ['雷击', '感电', '雷暴'],
      icon: '<path d="M13 2L5 13h5l-1 9 8-11h-5z"/>',
      skillIcons: [
        '<path d="M13 2L5 13h5l-1 9 8-11h-5z"/>',
        '<path d="M3 12h4l2-4 3 8 2-4h7"/>',
        '<path d="M4 6l4 9"/><path d="M10 4l4 10"/><path d="M16 6l4 8"/><path d="M3 18h18"/>'
      ] },
    { id: 5, name: '羽箭', role: '射手', tags: ['远程', '持续输出', '风筝'],
      desc: '穿云箭穿透兵线，疾风一开攻速暴涨。',
      accent: '#7BE495', c1: '#12251B', c2: '#2F6B44',
      skills: ['穿云', '疾风', '箭雨'],
      icon: '<path d="M6 4a13 13 0 000 16M6 4l11 8-11 8M17 12h4"/>',
      skillIcons: [
        '<path d="M3 12h15"/><path d="M14 7l5 5-5 5"/><path d="M6 4v16"/>',
        '<path d="M3 8h9M3 12h13M3 16h7"/><path d="M16 6l4 4-4 4" opacity=".5"/>',
        '<path d="M4 3l4 10M10 2l4 10M16 3l4 10"/><path d="M3 17h18"/><path d="M6 20h1M11 20h1M16 20h1"/>'
      ] },
    { id: 6, name: '炮手', role: '射手', tags: ['远程', '重炮', '范围'],
      desc: '出手慢但一发顶两发，轰炸能一次清掉整条兵线。',
      accent: '#FF9E5E', c1: '#2A1A12', c2: '#7A4020',
      skills: ['穿甲', '装甲', '轰炸'],
      icon: '<circle cx="12" cy="12" r="5"/><path d="M12 3v4M12 17v4M3 12h4M17 12h4"/>',
      skillIcons: [
        '<path d="M4 12h12"/><circle cx="19" cy="12" r="2.5"/><path d="M7 4v16"/>',
        '<rect x="4" y="6.5" width="16" height="11" rx="2.5"/><path d="M9 12h6"/>',
        '<circle cx="8" cy="7.5" r="2"/><circle cx="16" cy="6.5" r="2.6"/><path d="M8 9.5v9M16 9v9"/><path d="M4 20h16"/>'
      ] },
    { id: 7, name: '森语', role: '辅助', tags: ['远程', '治疗', '续航'],
      desc: '唯一的治疗位，团战里一口群体回复能翻盘。',
      accent: '#7BE4A8', c1: '#12251C', c2: '#2F6B48',
      skills: ['荆棘', '树皮', '生命领域'],
      icon: '<path d="M12 21c0-9 5-14 8-16 1 10-3 16-8 16z"/><path d="M12 21C6 21 3 14 3 5c5 2 8 8 9 16z"/>',
      skillIcons: [
        '<path d="M12 21V8"/><path d="M12 14l-4-3M12 11l4-3"/><circle cx="12" cy="5" r="2.5"/>',
        '<path d="M12 3l6 3v5c0 4-2.6 6.6-6 8-3.4-1.4-6-4-6-8V6z"/><path d="M12 8v6"/>',
        '<circle cx="12" cy="12" r="8"/><path d="M12 8v8M8 12h8"/>'
      ] },
    // ---- 2026-11-15 新增四名 ----
    { id: 8, name: '狂骨', role: '战士', tags: ['近战', '吸血', '续航'],
      desc: '冲刺撕开伤口，嗜血一开边打边回，越残血越难缠。',
      accent: '#F07070', c1: '#2A1012', c2: '#7A2A2E',
      skills: ['血刃', '嗜血', '不死'],
      icon: '<path d="M5 4l3 16"/><path d="M11 3l2 18"/><path d="M17 4l3 16"/>',
      skillIcons: [
        '<path d="M5 19L19 5"/><path d="M14 4h6v6"/><path d="M8 6l2 3"/>',
        '<path d="M12 3c3 5 6 7.5 6 11a6 6 0 01-12 0c0-3.5 3-6 6-11z"/>',
        '<circle cx="12" cy="12" r="8"/><path d="M12 7v10M7 12h10"/>'
      ] },
    { id: 9, name: '霜灵', role: '法师', tags: ['远程', '连锁', '控场'],
      desc: '霜链一次电三个人并减速，极寒落地成冰。',
      accent: '#8FD8FF', c1: '#0F1E2C', c2: '#2A5E80',
      skills: ['霜链', '幻步', '极寒'],
      icon: '<path d="M12 3v18M4.2 7.5l15.6 9M19.8 7.5l-15.6 9"/><circle cx="12" cy="12" r="2.6"/>',
      skillIcons: [
        '<path d="M4 12h4l2-5 3 10 2-5h5"/>',
        '<circle cx="7.5" cy="12" r="3"/><path d="M13 8h7M13 16h7"/>',
        '<path d="M12 2.5l2.6 7.2h-2.6l2 11.8-7.4-12.4h3.2z"/>'
      ] },
    { id: 10, name: '岩盾', role: '坦克', tags: ['近战', '眩晕', '开团'],
      desc: '全场最肉，盾击把人钉在原地，山崩接着收。',
      accent: '#DCC48F', c1: '#241E14', c2: '#6B5732',
      skills: ['盾击', '壁垒', '山崩'],
      icon: '<path d="M12 3l7 3v5.2c0 4.4-3 7.5-7 8.8-4-1.3-7-4.4-7-8.8V6z"/><path d="M7 15l3-4 2.5 3L15 11l2 4"/>',
      skillIcons: [
        '<path d="M12 3l7 3v5c0 4.4-3 7.4-7 8.7-4-1.3-7-4.3-7-8.7V6z"/><path d="M12 8v5M9.5 10.5h5"/>',
        '<path d="M12 2.8l8 3.6v5.4c0 4.8-3.3 7.9-8 9.4-4.7-1.5-8-4.6-8-9.4V6.4z"/><path d="M9 12h6"/>',
        '<path d="M3 19l6-10 4 6 3-4 5 8z"/>'
      ] },
    { id: 11, name: '疾风', role: '射手', tags: ['远程', '位移', '风筝'],
      desc: '攻速最快，凌风随时调整站位，箭雨封死走位。',
      accent: '#8FE8C8', c1: '#10241E', c2: '#2F6B5A',
      skills: ['穿云', '凌风', '箭雨'],
      icon: '<path d="M3 9h11a3 3 0 100-6"/><path d="M3 14h14a3 3 0 110 6"/><path d="M3 19h7"/>',
      skillIcons: [
        '<path d="M3 12h15"/><path d="M14 7l5 5-5 5"/><path d="M6 4v16"/>',
        '<path d="M4 12h10"/><path d="M11 7l5 5-5 5"/><path d="M4 8v8"/>',
        '<path d="M4 3l4 10M10 2l4 10M16 3l4 10"/><path d="M3 17h18"/><path d="M6 20h1M11 20h1M16 20h1"/>'
      ] },

    // ---------------- 第二批：每个职业补齐到 5 人 ----------------
    // 技能图标按"行为"复用，新增英雄不必每个都手写三张图
    { id: 12, name: '赤锋', role: '战士', tags: ['近战', '灼烧', '持续'],
      desc: '火环贴身缠绕，战意一开越打越烫。',
      accent: '#FF7A4D', c1: '#2A130C', c2: '#7A2E14',
      skills: ['火环', '战意', '烈焰突进'],
      icon: '<path d="M12 21c-4 0-6-2.6-6-6 0-3 2-4.6 3-7 1.4 2 2 3.4 2 5 1-1 1.6-2.6 2-4 2 2.4 5 4.6 5 8 0 3.4-2 4-6 4z"/>',
      skillIcons: [SK.whirl, SK.frenzy, SK.dash] },
    { id: 13, name: '裂空', role: '战士', tags: ['近战', '破甲', '斩杀'],
      desc: '破空斩切入，残血一刀处决。',
      accent: '#FFB05C', c1: '#2A1D0E', c2: '#77521A',
      skills: ['裂空斩', '断岳', '剑刃风暴'],
      icon: '<path d="M5 19L19 5"/><path d="M5 5l14 14"/><path d="M9 9l6 6"/>',
      skillIcons: [SK.dash, SK.exec, SK.whirl] },
    { id: 14, name: '铁牙', role: '战士', tags: ['近战', '续航', '换血'],
      desc: '开硬化硬吃伤害，靠血厚把对手磨死。',
      accent: '#E8C58A', c1: '#241C10', c2: '#6B5426',
      skills: ['狂牙', '硬化', '崩山撞'],
      icon: '<path d="M6 4c0 8 2 13 6 16 4-3 6-8 6-16"/><path d="M9.5 6l1 6M14.5 6l-1 6"/>',
      skillIcons: [SK.whirl, SK.guard, SK.dash] },
    { id: 15, name: '玄甲', role: '坦克', tags: ['近战', '护盾', '反打'],
      desc: '护盾比血还厚，顶着伤害往前拱。',
      accent: '#9FC6E8', c1: '#141F2B', c2: '#3B5F82',
      skills: ['铁壁', '旋盾', '震岳击'],
      icon: '<path d="M12 3l7 3v5c0 4.4-3 7.5-7 8.8-4-1.3-7-4.4-7-8.8V6z"/><path d="M12 8.5v6M9 11.5h6"/>',
      skillIcons: [SK.guard, SK.whirl, SK.bash] },
    { id: 16, name: '沼心', role: '坦克', tags: ['近战', '减速', '团控'],
      desc: '泥沼越陷越深，被抓住就走不动。',
      accent: '#8FD6B4', c1: '#10241C', c2: '#2F6B54',
      skills: ['泥沼', '泥甲', '沼泽禁锢'],
      icon: '<path d="M12 3c4 5 6 7.6 6 10.4A6 6 0 016 13.4C6 10.6 8 8 12 3z"/><path d="M4 20h16"/>',
      skillIcons: [SK.whirl, SK.guard, SK.bash] },
    { id: 17, name: '巨像', role: '坦克', tags: ['近战', '巨体', '冲阵'],
      desc: '全场最厚的身板，一撞能把阵型撞散。',
      accent: '#C9B79A', c1: '#231E14', c2: '#5F523A',
      skills: ['巨力横扫', '震地', '蛮冲'],
      icon: '<path d="M4 19h16"/><path d="M6 19V9l6-5 6 5v10"/><path d="M10 19v-5h4v5"/>',
      skillIcons: [SK.whirl, SK.bash, SK.dash] },
    { id: 18, name: '影狐', role: '刺客', tags: ['近战', '隐身', '突袭'],
      desc: '潜行绕后，从背后一刀带走后排。',
      accent: '#C08BFF', c1: '#1B1226', c2: '#4E2E77',
      skills: ['影袭', '潜行', '处决'],
      icon: '<path d="M5 3.5l3.4 5M19 3.5l-3.4 5"/><path d="M6 11.5a6 6 0 0012 0"/><circle cx="9.8" cy="12.4" r="1"/><circle cx="14.2" cy="12.4" r="1"/>',
      skillIcons: [SK.dash, SK.stealth, SK.exec] },
    { id: 19, name: '毒蜂', role: '刺客', tags: ['近战', '毒伤', '爆发'],
      desc: '毒针连刺，攻速一开瞬间叠满伤害。',
      accent: '#D6E85C', c1: '#1F240C', c2: '#5A661A',
      skills: ['毒针', '亢奋', '蜂毒'],
      icon: '<ellipse cx="12" cy="14" rx="4" ry="6"/><path d="M8 11h8M8 15h8"/><path d="M9.5 6.5L7.5 3.5M14.5 6.5l2-3"/>',
      skillIcons: [SK.dash, SK.frenzy, SK.exec] },
    { id: 20, name: '雪鸦', role: '刺客', tags: ['近战', '瞬移', '收割'],
      desc: '幻步切入、雪隐脱身，专收残血。',
      accent: '#A8D8F0', c1: '#13202A', c2: '#35607A',
      skills: ['幻步', '雪隐', '收魂'],
      icon: '<path d="M3 16c3.5 0 6-1.6 8-4.6 1.2 2 3.2 3.4 5.6 3.4L21 8"/><path d="M13 11.4l2.4 4.6"/>',
      skillIcons: [SK.warp, SK.stealth, SK.exec] },
    { id: 21, name: '鬼刃', role: '刺客', tags: ['近战', '连斩', '追命'],
      desc: '夺魂斩冷却极短，贴住就停不下来。',
      accent: '#FF6F8A', c1: '#26101A', c2: '#6E2A3E',
      skills: ['夺魂斩', '嗜战', '连斩'],
      icon: '<path d="M6 20C10 18 14 14 17 6"/><path d="M9 16l6 3"/><path d="M16 4l2 2"/>',
      skillIcons: [SK.exec, SK.frenzy, SK.whirl] },
    { id: 22, name: '星语', role: '法师', tags: ['远程', '连锁', '控场'],
      desc: '星辰链一次串三个人，陨星收尾。',
      accent: '#8AB4FF', c1: '#111B30', c2: '#2C4A86',
      skills: ['星辰链', '星火', '陨星'],
      icon: '<path d="M12 2l2.6 6.4L21 11l-6.4 2.6L12 20l-2.6-6.4L3 11l6.4-2.6z"/>',
      skillIcons: [SK.chain, SK.bolt, SK.meteor] },
    { id: 23, name: '幽烛', role: '法师', tags: ['远程', '护盾', '爆发'],
      desc: '烛火护身，贴脸也敢站着放焚夜。',
      accent: '#FFC98A', c1: '#2A1D10', c2: '#7A5522',
      skills: ['烛焰', '烛罩', '焚夜'],
      icon: '<path d="M9 21V11h6v10"/><path d="M12 3c1.6 1.6 2.4 2.8 2.4 4A2.4 2.4 0 0112 9.4 2.4 2.4 0 019.6 7c0-1.2.8-2.4 2.4-4z"/>',
      skillIcons: [SK.bolt, SK.guard, SK.meteor] },
    { id: 24, name: '鹰眼', role: '射手', tags: ['远程', '狙击', '减速'],
      desc: '射程最远，一枪减速就能追着点。',
      accent: '#9CF0C0', c1: '#0F2418', c2: '#2E6A44',
      skills: ['狙击', '凝神', '箭雨'],
      icon: '<path d="M2 12s3.6-6 10-6 10 6 10 6-3.6 6-10 6S2 12 2 12z"/><circle cx="12" cy="12" r="3"/>',
      skillIcons: [SK.bolt, SK.frenzy, SK.rain] },
    { id: 25, name: '火铳', role: '射手', tags: ['远程', '重弹', '压线'],
      desc: '重弹穿透整条兵线，压塔极快。',
      accent: '#FFB47A', c1: '#2A1A0E', c2: '#7A4A1E',
      skills: ['重弹', '铁膛', '覆盖轰击'],
      icon: '<path d="M3 14h10l3-3h5"/><path d="M7 14v4"/><path d="M3 10h5v4"/>',
      skillIcons: [SK.pierce, SK.guard, SK.rain] },
    { id: 26, name: '灵歌', role: '辅助', tags: ['远程', '鼓舞', '群盾'],
      desc: '战歌一响全队带盾，团战越打越硬。',
      accent: '#FFE08A', c1: '#2A230E', c2: '#7A651E',
      skills: ['音波', '战歌', '生命和弦'],
      icon: '<path d="M9 18V6l9-2v10"/><circle cx="7" cy="18" r="2.4"/><circle cx="16" cy="14" r="2.4"/>',
      skillIcons: [SK.bolt, SK.warcry, SK.heal] },
    { id: 27, name: '清泉', role: '辅助', tags: ['远程', '回复', '续航'],
      desc: '小治疗冷却极短，队友永远半血以上。',
      accent: '#8CE4E0', c1: '#0F2426', c2: '#2E6A6E',
      skills: ['水箭', '涌泉', '潮汐守护'],
      icon: '<path d="M12 3c3 4.2 5 6.6 5 9.2a5 5 0 11-10 0C7 9.6 9 7.2 12 3z"/><path d="M9.5 13.5a2.5 2.5 0 002.5 2.5"/>',
      skillIcons: [SK.bolt, SK.heal, SK.warcry] },
    { id: 28, name: '月祭', role: '辅助', tags: ['远程', '护佑', '连锁'],
      desc: '月链控场、月泉续命，团战定海神针。',
      accent: '#C6B4FF', c1: '#1A1630', c2: '#4A3E82',
      skills: ['月链', '月华', '月泉'],
      icon: '<path d="M16 4a8 8 0 100 16 6.5 6.5 0 010-16z"/>',
      skillIcons: [SK.chain, SK.warcry, SK.heal] },
    { id: 29, name: '藤语', role: '辅助', tags: ['远程', '减速', '结界'],
      desc: '藤鞭缠住走位，生长结界把后排护住。',
      accent: '#A6E08A', c1: '#14240F', c2: '#3E6B2E',
      skills: ['藤鞭', '回春', '生长结界'],
      icon: '<path d="M6 20c0-8 4-12 12-14"/><path d="M9 14c-2-1-3-3-3-5 2 0 4 1 5 3"/><path d="M13 9c0-2 1-4 3-5 1 2 1 4-1 6"/>',
      skillIcons: [SK.bolt, SK.heal, SK.warcry] }
    ,
    // ---------------- 第三批：每个职业补齐到 8 人 ----------------
    { id: 30, name: '破军', role: '战士', tags: ['近战', '破阵', '斩杀'],
      desc: '横扫破阵，残血一刀定胜负。',
      accent: '#FF9A5B', c1: '#2A150C', c2: '#7A3418',
      skills: ['破阵', '斩将', '破军突'],
      icon: '<path d="M5 19L13 7"/><path d="M11 5c4-1 7 1 8 4-3 1-6 0-8-4z"/><path d="M7 21l2-3"/>',
      skillIcons: [SK.whirl, SK.exec, SK.dash] },
    { id: 31, name: '苍狼', role: '战士', tags: ['近战', '追击', '狂攻'],
      desc: '越追越快，撕咬起来停不下来。',
      accent: '#C9D68A', c1: '#1F2410', c2: '#5A6626',
      skills: ['狼突', '狂猎', '狼群撕咬'],
      icon: '<path d="M4 5l4 4M20 5l-4 4"/><path d="M6 11c0 4 2.7 7 6 7s6-3 6-7"/><path d="M9.5 13h1M13.5 13h1"/><path d="M11 17h2"/>',
      skillIcons: [SK.dash, SK.frenzy, SK.whirl] },
    { id: 32, name: '铁槊', role: '战士', tags: ['近战', '长杆', '突刺'],
      desc: '长槊一挑，隔着半个身位就能开团。',
      accent: '#D8C08A', c1: '#241D10', c2: '#6B5626',
      skills: ['长槊', '槊盾', '槊扫'],
      icon: '<path d="M4 20L18 6"/><path d="M16 4l4 4-2 2-4-4z"/><path d="M6 16l2 2"/>',
      skillIcons: [SK.dash, SK.guard, SK.whirl] },
    { id: 33, name: '磐石', role: '坦克', tags: ['近战', '巨盾', '不动'],
      desc: '站着不动就是一座山，硬吃整套伤害。',
      accent: '#A8B8A0', c1: '#1A211A', c2: '#4C5A46',
      skills: ['磐石击', '岩壁', '石破'],
      icon: '<path d="M4 18h16"/><path d="M6 18l3-7 3 4 2-6 4 9"/><path d="M9 18v-3"/>',
      skillIcons: [SK.bash, SK.guard, SK.whirl] },
    { id: 34, name: '玄武', role: '坦克', tags: ['近战', '反打', '龟甲'],
      desc: '龟甲一开，越打自己越安全。',
      accent: '#8FBFA8', c1: '#13231C', c2: '#35604E',
      skills: ['龟甲', '旋甲', '玄武震'],
      icon: '<ellipse cx="12" cy="13" rx="7" ry="5"/><path d="M12 8v10M7 11l10 4M17 11L7 15"/><circle cx="18" cy="8" r="1.4"/>',
      skillIcons: [SK.guard, SK.whirl, SK.bash] },
    { id: 35, name: '铁城', role: '坦克', tags: ['近战', '城壁', '开团'],
      desc: '城墙一样往前压，撞开前排。',
      accent: '#B0B8C8', c1: '#191D24', c2: '#48505E',
      skills: ['城壁扫', '城门', '城墙震'],
      icon: '<path d="M4 20V8l3 2V6l3 2V6l3 2V6l3 2V6l3 2v12z"/><path d="M10 20v-4h4v4"/>',
      skillIcons: [SK.whirl, SK.guard, SK.bash] },
    { id: 36, name: '无影', role: '刺客', tags: ['近战', '潜行', '秒杀'],
      desc: '无影无踪，现身即收割。',
      accent: '#B48CFF', c1: '#1A1326', c2: '#4A3272',
      skills: ['无影刺', '潜行', '影杀'],
      icon: '<path d="M12 4a4 4 0 014 4v3l2 3-2 1v3H8v-3l-2-1 2-3V8a4 4 0 014-4z" stroke-dasharray="3 2"/>',
      skillIcons: [SK.dash, SK.stealth, SK.exec] },
    { id: 37, name: '残月', role: '刺客', tags: ['近战', '连斩', '处决'],
      desc: '月刃成双，残血逃不掉。',
      accent: '#FF8FB0', c1: '#26101A', c2: '#6E2A40',
      skills: ['月刃', '杀意', '月轮斩'],
      icon: '<path d="M15 4a8 8 0 100 16 6.5 6.5 0 010-16z"/><path d="M19 6l2 2-2 2"/>',
      skillIcons: [SK.exec, SK.frenzy, SK.whirl] },
    { id: 38, name: '夜枭', role: '刺客', tags: ['近战', '瞬移', '夜袭'],
      desc: '夜里从背后落下，一击即走。',
      accent: '#8FA8FF', c1: '#121A2A', c2: '#33406E',
      skills: ['夜行', '振翅', '枭首'],
      icon: '<circle cx="8" cy="10" r="3"/><circle cx="16" cy="10" r="3"/><path d="M6 16c2 2 4 3 6 3s4-1 6-3"/><path d="M5 5l3 2M19 5l-3 2"/>',
      skillIcons: [SK.warp, SK.frenzy, SK.exec] },
    { id: 39, name: '流萤', role: '法师', tags: ['远程', '消耗', '位移'],
      desc: '流火不停，靠近就瞬移拉开。',
      accent: '#FFD08A', c1: '#2A2010', c2: '#7A5A22',
      skills: ['流火', '瞬萤', '萤火雨'],
      icon: '<ellipse cx="12" cy="14" rx="3" ry="4.5"/><path d="M9 9l-3-3M15 9l3-3"/><circle cx="12" cy="7" r="1.6"/>',
      skillIcons: [SK.bolt, SK.warp, SK.meteor] },
    { id: 40, name: '织梦', role: '法师', tags: ['远程', '连锁', '控场'],
      desc: '梦链缠住三个人，醒了就输了。',
      accent: '#B8A0FF', c1: '#1A1630', c2: '#4A3E7A',
      skills: ['梦链', '梦罩', '梦魇'],
      icon: '<path d="M12 4a8 8 0 108 8"/><path d="M12 8a4 4 0 104 4"/><circle cx="12" cy="12" r="1"/>',
      skillIcons: [SK.chain, SK.guard, SK.meteor] },
    { id: 41, name: '紫电', role: '法师', tags: ['远程', '连锁', '爆发'],
      desc: '紫电连跳，短时间打出高额法伤。',
      accent: '#A8C0FF', c1: '#141B2E', c2: '#3A4C82',
      skills: ['紫电', '电感', '雷云'],
      icon: '<path d="M6 9a4 4 0 018 0 3 3 0 010 6H7a3 3 0 01-1-6z"/><path d="M12 13l-2 4h3l-2 4"/>',
      skillIcons: [SK.chain, SK.frenzy, SK.meteor] },
    { id: 42, name: '惊弦', role: '射手', tags: ['远程', '穿透', '持续'],
      desc: '弦一响，整条兵线都被穿过去。',
      accent: '#9CE8B0', c1: '#10241A', c2: '#2F6B44',
      skills: ['惊弦', '凝神', '弦雨'],
      icon: '<path d="M6 4a14 14 0 010 16"/><path d="M6 12h12"/><path d="M14 8l4 4-4 4"/>',
      skillIcons: [SK.pierce, SK.frenzy, SK.rain] },
    { id: 43, name: '逐月', role: '射手', tags: ['远程', '位移', '追击'],
      desc: '月下追猎，边退边打。',
      accent: '#A8E0E8', c1: '#122228', c2: '#32626C',
      skills: ['月矢', '踏月', '月落'],
      icon: '<path d="M15 4a8 8 0 100 16 6.5 6.5 0 010-16z"/><path d="M3 12h7"/><path d="M7 9l3 3-3 3"/>',
      skillIcons: [SK.bolt, SK.dash, SK.rain] },
    { id: 44, name: '穿杨', role: '射手', tags: ['远程', '狙击', '减速'],
      desc: '百步穿杨，射程最远的一档。',
      accent: '#C8F0A8', c1: '#1A2412', c2: '#4E6626',
      skills: ['穿杨', '屏息', '箭幕'],
      icon: '<circle cx="12" cy="12" r="8"/><circle cx="12" cy="12" r="4"/><path d="M12 1v6M12 17v6M1 12h6M17 12h6"/>',
      skillIcons: [SK.bolt, SK.frenzy, SK.rain] },
    { id: 45, name: '吟风', role: '辅助', tags: ['远程', '群盾', '鼓舞'],
      desc: '风铃一响，全队带盾提速。',
      accent: '#FFE6A8', c1: '#2A2410', c2: '#7A662A',
      skills: ['风刃', '战歌', '风铃'],
      icon: '<path d="M12 3v4"/><path d="M7 7h10l-2 5H9z"/><path d="M12 12v6"/><circle cx="12" cy="19" r="1.6"/>',
      skillIcons: [SK.bolt, SK.warcry, SK.heal] },
    { id: 46, name: '灵犀', role: '辅助', tags: ['远程', '回复', '群盾'],
      desc: '心有灵犀，治疗与护盾都给到。',
      accent: '#A8E8D8', c1: '#102420', c2: '#2F6058',
      skills: ['犀光', '回春', '心犀'],
      icon: '<path d="M12 20s-6-3.8-6-8a3.4 3.4 0 016-2 3.4 3.4 0 016 2c0 4.2-6 8-6 8z"/><path d="M12 9v5M9.6 11.4h4.8"/>',
      skillIcons: [SK.bolt, SK.heal, SK.warcry] },
    { id: 47, name: '甘露', role: '辅助', tags: ['远程', '护盾', '回复'],
      desc: '甘霖落下，残血队友原地续命。',
      accent: '#A8D8FF', c1: '#101E2A', c2: '#2F5470',
      skills: ['露滴', '甘露罩', '甘霖'],
      icon: '<path d="M12 3c3 4.2 5 6.6 5 9.2a5 5 0 11-10 0C7 9.6 9 7.2 12 3z"/><path d="M14 15c2-1 3-3 3-5"/>',
      skillIcons: [SK.bolt, SK.guard, SK.heal] }
  ];

  // 对局模式：与 C++ 的 GameMode 枚举一一对应
  // ds  = 选模式卡片上的两三个字
  // note= 卡片下方那行玩法提示
  var MODES = [
    { id: 0, big: '1 v 1', name: '单挑', ds: '一条线 · 单人对拼',
      note: '1 条兵线 · 2 座塔 · 推掉对面水晶获胜' },
    { id: 1, big: '3 v 3', name: '小队', ds: '双路 · 六人',
      note: '2 条兵线 · 6 名英雄 · 两名 AI 队友协同推进' },
    { id: 2, big: '5 v 5', name: '大乱斗', ds: '三路 · 十人',
      note: '3 条兵线（上下路带拐弯）· 10 名英雄 · 四名 AI 队友' },
    { id: 3, big: '冒险', name: '闯关挑战', ds: '守住水晶闯 12 关',
      note: '12 关 · 第 4 / 8 / 12 关首领 · 通关算胜利' }
  ];

  // ---------------------------------------------------------------------------
  //  HUD 字段索引（必须与 World.h 的 HudIndex 完全一致）
  // ---------------------------------------------------------------------------
  var H = {
    HP: 0, MAX: 1, LV: 2, XP: 3, XPNEED: 4, GOLD: 5, RES: 6,
    CD: 7, CDMAX: 10, UNLOCK: 13,
    EHP: 16, EMAX: 17, ELV: 18, EROLE: 19,
    BT_HP: 20, RT_HP: 21, BB_HP: 22, RB_HP: 23,
    BT_MAX: 24, RT_MAX: 25, BB_MAX: 26, RB_MAX: 27,
    TIME: 28, STATE: 29, CAM: 30, KILLS: 31, DEATHS: 32,
    CAMX: 51, HUNT: 52, INTRO: 54,
    HEAL: 55, HEALMAX: 56, RECALL: 57, RECALLMAX: 58,
    CHANNEL: 59, CHANNELT: 60, RECALLDONE: 61,
    TMODE: 62, ITEM: 63, EITEM: 64,

    // 模式与队伍（对应 C++ 的 HUD_MODE 起始段）
    MODE: 65, TEAMSIZE: 66, ALLYCOUNT: 67,
    WAVENO: 68, WAVETOTAL: 69, ADVSTATE: 70, ADVTIMER: 71, ENEMYCOUNT: 72,
    ALLY0: 73,    // 队友 i 的字段起点是 ALLY0 + i*5：hp / max / lv / alive / role
    FOE0: 93,     // 敌方英雄 i 同理
    BOSSHP: 118, BOSSMAX: 119,
    RESPAWN: 33, ERESPAWN: 34, SHIELD: 35,
    STEALTH: 39, ESTEALTH: 40, WAVECD: 41,
    EKILLS: 43, ALIVE: 44, EALIVE: 45, SHAKE: 46,
    WAVEIDX: 48, DMG: 50,

    // 召唤师技能
    SUM_ID: 120, SUM_CD: 121, SUM_CDMAX: 122,
    // 对战数据（经济面板）
    TOWER_DOWN_B: 123, TOWER_DOWN_R: 124,
    STAT_ALLY0: 125,   // 每人 6 项：gold / kills / deaths / assists / damage / items
    STAT_FOE0: 155,

    // 法力 / 红蓝 buff / 装备
    MANA: 185, MANAMAX: 186, BLUE: 187, RED: 188,
    ITEM0: 189,        // 18 件装备的持有数（ITEM0 .. ITEM0+17）
    PHYS: 207, MAGIC: 208,
    // 每名英雄 6 个装备槽（存 装备id+1，0 表示空）
    LOADOUT_ALLY0: 209,
    LOADOUT_FOE0: 239,

    // 顶部播报（C++ 侧 HUD_COUNT 尾部新增，顺序不能变）
    FEED_SEQ: 269, FEED_TYPE: 270, FEED_ACTOR: 271, FEED_ACTOR_TEAM: 272,
    FEED_VICTIM: 273, FEED_VICTIM_TEAM: 274, FEED_CAMP: 275, FEED_VALUE: 276,
    OBJBUFF: 277,
    // v8：首领刷新倒计时与最近血包冷却
    TYRANT_CD: 278, OVERLORD_CD: 279, PACK_CD: 280,
    // v10：手动技能加点
    SKILL_RANK0: 281, SKILL_RANK1: 282, SKILL_RANK2: 283,
    SKILL_POINTS: 284, CAN_UPGRADE: 285
  };

  // ---------------------------------------------------------------------------
  //  装备（与 Config.h 的 item_cfg 一一对应）
  // ---------------------------------------------------------------------------
  // from = 合成材料 id 列表；与 Config.h 的 item_cfg::kItems 顺序 / 价格 / 材料一致
  var ITEMS = [
    // 基础小件：250~300 金，开局就能买
    { name: '短剑',   desc: '物理攻击 +8',           cost: 250,  phys: 8,  magic: 0,  hp: 0,   from: [] },
    { name: '咒符',   desc: '法术强度 +10',          cost: 250,  phys: 0,  magic: 10, hp: 0,   from: [] },
    { name: '生命石', desc: '最大生命 +150',         cost: 300,  phys: 0,  magic: 0,  hp: 150, from: [] },
    { name: '铁护腕', desc: '物攻 +5 · 生命 +90',    cost: 300,  phys: 5,  magic: 0,  hp: 90,  from: [] },
    // 中级：小件合成，只补一两百差价
    { name: '长剑',   desc: '物理攻击 +20',          cost: 550,  phys: 20, magic: 0,  hp: 0,   from: [0] },
    { name: '法杖',   desc: '法术强度 +24',          cost: 550,  phys: 0,  magic: 24, hp: 0,   from: [1] },
    { name: '战斧',   desc: '物攻 +16 · 生命 +200',  cost: 700,  phys: 16, magic: 0,  hp: 200, from: [0, 2] },
    { name: '法冠',   desc: '法强 +20 · 生命 +190',  cost: 700,  phys: 0,  magic: 20, hp: 190, from: [1, 2] },
    { name: '护身甲', desc: '最大生命 +340',         cost: 650,  phys: 0,  magic: 0,  hp: 340, from: [2] },
    { name: '双刃',   desc: '物攻 +14 · 法强 +14',   cost: 650,  phys: 14, magic: 14, hp: 0,   from: [0, 1] },
    // 高级：中件继续往上合
    { name: '巨剑',   desc: '物理攻击 +42',          cost: 1200, phys: 42, magic: 0,  hp: 0,   from: [4] },
    { name: '秘典',   desc: '法术强度 +50',          cost: 1200, phys: 0,  magic: 50, hp: 0,   from: [5] },
    { name: '血魔斧', desc: '物攻 +32 · 生命 +560',  cost: 1500, phys: 32, magic: 0,  hp: 560, from: [6, 8] },
    { name: '贤者冠', desc: '法强 +38 · 生命 +560',  cost: 1500, phys: 0,  magic: 38, hp: 560, from: [7, 8] },
    { name: '虚空刃', desc: '物攻 +38 · 法强 +38',   cost: 1600, phys: 38, magic: 38, hp: 0,   from: [9] },
    { name: '不灭铠', desc: '最大生命 +760',         cost: 1400, phys: 0,  magic: 0,  hp: 760, from: [8] },
    { name: '破军',   desc: '物理攻击 +82',          cost: 2200, phys: 82, magic: 0,  hp: 0,   from: [10] },
    { name: '圣杯',   desc: '法术强度 +98',          cost: 2200, phys: 0,  magic: 98, hp: 0,   from: [11] }
  ];
  var ITEM_SLOTS_MAX = 6;

  // 当前这件装备实际要付多少钱：材料齐 → 只补差价；否则 → 全价。
  // 返回 { price, upgrade, need }；格子满且不能合成时 price = -1。
  function shopPrice(h, id) {
    var it = ITEMS[id];
    if (!it) return { price: -1, upgrade: false, need: '' };
    var needCounts = {};
    for (var k = 0; k < it.from.length; k++) {
      var p = it.from[k];
      needCounts[p] = (needCounts[p] || 0) + 1;
    }
    var upgrade = true, paid = 0, names = [];
    for (var key in needCounts) {
      if (!Object.prototype.hasOwnProperty.call(needCounts, key)) continue;
      var pid = +key;
      if ((h[H.ITEM0 + pid] | 0) < needCounts[pid]) upgrade = false;
      paid += ITEMS[pid].cost * needCounts[pid];
      names.push(ITEMS[pid].name + (needCounts[pid] > 1 ? '×' + needCounts[pid] : ''));
    }
    if (it.from.length === 0) upgrade = false;
    var ownedTotal = 0;
    for (var i = 0; i < ITEMS.length; i++) ownedTotal += h[H.ITEM0 + i] | 0;
    if (!upgrade && ownedTotal >= ITEM_SLOTS_MAX) {
      return { price: -1, upgrade: false, need: names.join(' + ') };
    }
    return {
      price: upgrade ? (it.cost - paid) : it.cost,
      upgrade: upgrade,
      need: names.join(' + ')
    };
  }
  // 技能耗蓝比例，与 Config.h 的 mana_cfg::SKILL_COST 一致
  // 与 Config.h mana_cfg::SKILL_COST 一致（v10：小技能更便宜、大招更贵）
  var MANA_COST = [0.050, 0.075, 0.140];

  // ---------------------------------------------------------------------------
  //  召唤师技能（id 与 C++ 的 SummonKind 一一对应）
  // ---------------------------------------------------------------------------
  var SUMMONS = [
    { id: 1, name: '闪现', tip: '向指定方向位移一段距离',
      icon: '<path d="M4 12h11"/><path d="M11 6l6 6-6 6"/><path d="M19 6v12"/>' },
    { id: 2, name: '净化', tip: '解除并免疫控制 1.5 秒',
      icon: '<circle cx="12" cy="12" r="7.5"/><path d="M8.5 12l2.4 2.4 4.6-4.8"/>' },
    { id: 3, name: '终结', tip: '对残血敌人造成斩杀伤害',
      icon: '<path d="M12 3v11"/><path d="M8 10l4 4 4-4"/><path d="M5 19h14"/>' },
    { id: 4, name: '疾跑', tip: '大幅加速并移除减速',
      icon: '<path d="M3 8h10M3 12h14M3 16h8"/><path d="M17 7l4 5-4 5"/>' },
    { id: 5, name: '惩戒', tip: '对野怪与小兵造成伤害',
      icon: '<path d="M13 2L5 13h5l-1 9 8-11h-5z"/>' },
    { id: 6, name: '狂暴', tip: '增加伤害与吸血 7 秒',
      icon: '<path d="M12 3c3 4 5 6 5 9a5 5 0 0 1-10 0c0-2 1-3 2-4 0 2 1 3 2 3 1-3 1-5 1-8z"/>' },
    { id: 7, name: '弱化', tip: '降低周围敌人输出',
      icon: '<path d="M12 4v10"/><path d="M8 10l4 4 4-4"/><circle cx="12" cy="18" r="1.8"/>' },
    { id: 8, name: '晕眩', tip: '眩晕身边所有敌人',
      icon: '<path d="M12 2l2.2 5.4 5.8.5-4.4 3.8 1.3 5.7L12 14.6 7.1 17.4l1.3-5.7L4 7.9l5.8-.5z"/>' },
    { id: 9, name: '干扰', tip: '沉默敌方防御塔',
      icon: '<rect x="8" y="8" width="8" height="12" rx="1.6"/><path d="M4 4l16 16"/><path d="M10 5h4"/>' },
    { id: 10, name: '治疗', tip: '回复自己与附近队友',
      icon: '<path d="M12 20s-7-4.6-7-9.4A4.1 4.1 0 0 1 12 7.6 4.1 4.1 0 0 1 19 10.6C19 15.4 12 20 12 20z"/><path d="M12 10.4v4.4M9.8 12.6h4.4"/>' }
  ];

  // 冷却从 C++ 的 summonDef 读；wasm 还没就绪时用同一份数值兜底
  var SUMMON_CD_FALLBACK = { 1: 90, 2: 90, 3: 90, 4: 90, 5: 30, 6: 60, 7: 75, 8: 90, 9: 60, 10: 60 };
  function summonCd(id) {
    if (M && M._vr_summon_field) {
      var v = M._vr_summon_field(id, 0);
      if (v > 0) return Math.round(v);
    }
    return SUMMON_CD_FALLBACK[id] || 60;
  }

  function summonById(id) {
    for (var i = 0; i < SUMMONS.length; i++) {
      if (SUMMONS[i].id === id) return SUMMONS[i];
    }
    return SUMMONS[SUMMONS.length - 1];   // 兜底：治疗
  }

  // ---------------------------------------------------------------------------
  //  运行时状态
  // ---------------------------------------------------------------------------
  var M = null;
  var cv = document.getElementById('cv');
  var ctx = cv.getContext('2d', { alpha: false });
  var DPR = 1, cw = 0, ch = 0;
  var SCALE = 1, OFFX = 0;   // 世界 → 屏幕的缩放与水平居中偏移
  var running = false;
  var selectedRole = 0;
  var selectedMode = 0;
  var netOnline = false;      // 本局是否为联机对局
  var lastTs = 0;
  var resultTimer = 0, resultShown = false;
  var lastWave = 0, lastRedTower = -1, lastBlueTower = -1;
  var lastKills = 0, lastDeaths = 0, lastLevel = 1, lastHunt = 0;
  var lastRecallDone = 0, lastTargetMode = 0, lastEnemyRole = -1;
  var lastMode = -1, lastTeamN = -1, lastFoeN = -1, lastWaveNo = -1;
  var lastTimeSec = -1, lastPingSec = -1, hudTick = 0, hudCanBuy = false;
  var toastTimer = 0;

  // ---------------------------------------------------------------------------
  //  颜色缓存：绘制指令里最多的是纯色圆点，缓存能省掉大量字符串拼接
  // ---------------------------------------------------------------------------
  var colCache = new Map();
  function css(r, g, b, a) {
    var R = (r * 255) | 0, G = (g * 255) | 0, B = (b * 255) | 0;
    var A = Math.round(a * 63);
    var key = (R << 24 | G << 16 | B << 8 | A) >>> 0;
    var v = colCache.get(key);
    if (v === undefined) {
      if (colCache.size > 6000) colCache.clear();
      v = 'rgba(' + R + ',' + G + ',' + B + ',' + (A / 63).toFixed(3) + ')';
      colCache.set(key, v);
    }
    return v;
  }

  // ---------------------------------------------------------------------------
  //  画布尺寸
  // ---------------------------------------------------------------------------
  function resize() {
    cw = window.innerWidth;
    ch = window.innerHeight;
    DPR = Math.min(window.devicePixelRatio || 1, 2.5);
    cv.width = Math.round(cw * DPR);
    cv.height = Math.round(ch * DPR);
    cv.style.width = cw + 'px';
    cv.style.height = ch + 'px';

    // "cover" 式缩放。取景基准从 720x1280 放到 860x1520：
    // 视野变宽之后，单位在屏幕上的占比更接近王者荣耀的观感，
    // 团战时也不会几个英雄叠在一起就看不清谁是谁。
    SCALE = Math.max(cw / 860, ch / 1520);

    if (M) {
      M._vr_set_view(cw / SCALE, ch / SCALE);
    }
    layoutHudExtras();
  }

  // 小地图上沿（view 坐标）：C++ 用这个值绘制，JS 用它换算点击区域。
  // 队友栏是 CSS 固定像素（top 84 + 28 头像），窄屏 SCALE 小，写死 view 值
  // 就会被头像压住——所以每次 resize 按屏幕比例重新算一次回传。
  var MINIMAP_Y = 258;
  function layoutHudExtras() {
    // 小地图外框上沿和右侧「数据」按钮的上沿齐平，看起来是一条水平线。
    // C++ 的外框比内容再高 7 个 view 单位，这里把那圈边距补回来。
    var yCss = 118;
    var econ = document.getElementById('btn-econ');
    if (econ) {
      var er = econ.getBoundingClientRect();
      if (er.height > 1) yCss = er.top;
    }
    yCss += 7 * SCALE;
    // 有队友头像栏时（3v3/5v5）至少要压在它下面 10px，别又糊在一起
    var tl = document.getElementById('teamline');
    if (tl && tl.classList.contains('on')) {
      var tr = tl.getBoundingClientRect();
      if (tr.height > 1) yCss = Math.max(yCss, tr.bottom + 10);
    }
    if (yCss < 8) yCss = 118 + 7 * SCALE;
    MINIMAP_Y = yCss / Math.max(0.0001, SCALE);
    if (M && M._vr_set_minimap_top) M._vr_set_minimap_top(MINIMAP_Y);
  }
  window.addEventListener('resize', resize);
  window.addEventListener('orientationchange', function () { setTimeout(resize, 220); });

  // ---------------------------------------------------------------------------
  //  绘制指令回放
  // ---------------------------------------------------------------------------
  function roundRectPath(x, y, w, h, r, rot) {
    if (r > w * 0.5) r = w * 0.5;
    if (r > h * 0.5) r = h * 0.5;
    if (rot) {
      ctx.translate(x + w * 0.5, y + h * 0.5);
      ctx.rotate(rot);
      ctx.translate(-(x + w * 0.5), -(y + h * 0.5));
    }
    ctx.beginPath();
    ctx.moveTo(x + r, y);
    ctx.lineTo(x + w - r, y);
    ctx.quadraticCurveTo(x + w, y, x + w, y + r);
    ctx.lineTo(x + w, y + h - r);
    ctx.quadraticCurveTo(x + w, y + h, x + w - r, y + h);
    ctx.lineTo(x + r, y + h);
    ctx.quadraticCurveTo(x, y + h, x, y + h - r);
    ctx.lineTo(x, y + r);
    ctx.quadraticCurveTo(x, y, x + r, y);
    ctx.closePath();
  }

  function replay(ptr, n) {
    if (!ptr || n <= 0) return;

    var f = M.HEAPF32;
    var base = ptr >> 2;
    var STRIDE = 12;

    ctx.lineCap = 'round';
    ctx.lineJoin = 'round';

    for (var i = 0; i < n; i++) {
      var o = base + i * STRIDE;
      var type = f[o];
      var x = f[o + 1], y = f[o + 2];
      var a = f[o + 3], b = f[o + 4];
      var rot = f[o + 5], arc = f[o + 6];
      var r = f[o + 7], g = f[o + 8], bl = f[o + 9];
      var al = f[o + 10], ex = f[o + 11];

      switch (type) {
        case 0: { // 实心圆
          ctx.fillStyle = css(r, g, bl, al);
          ctx.beginPath();
          ctx.arc(x, y, a, 0, TAU);
          ctx.fill();
          break;
        }
        case 1: { // 描边圆
          if (a <= 0) break;
          ctx.strokeStyle = css(r, g, bl, al);
          ctx.lineWidth = ex;
          ctx.beginPath();
          ctx.arc(x, y, a, 0, TAU);
          ctx.stroke();
          break;
        }
        case 2: { // 矩形
          ctx.fillStyle = css(r, g, bl, al);
          ctx.fillRect(x, y, a, b);
          break;
        }
        case 3: { // 圆角矩形
          // 只有带旋转的才需要 save/restore：血条、按钮这些 rot=0 的占了绝大多数，
          // 每帧省下几百次状态入栈/出栈（canvas 的 save/restore 并不便宜）。
          if (rot) {
            ctx.save();
            roundRectPath(x, y, a, b, ex, rot);
            ctx.fillStyle = css(r, g, bl, al);
            ctx.fill();
            ctx.restore();
          } else {
            roundRectPath(x, y, a, b, ex, 0);
            ctx.fillStyle = css(r, g, bl, al);
            ctx.fill();
          }
          break;
        }
        case 4: { // 线段
          ctx.strokeStyle = css(r, g, bl, al);
          ctx.lineWidth = ex;
          ctx.beginPath();
          ctx.moveTo(x, y);
          ctx.lineTo(a, b);
          ctx.stroke();
          break;
        }
        case 5: { // 径向光晕
          if (a <= 0) break;
          var grd = ctx.createRadialGradient(x, y, 0, x, y, a);
          grd.addColorStop(0, css(r, g, bl, al));
          grd.addColorStop(0.45, css(r, g, bl, al * 0.42));
          grd.addColorStop(1, css(r, g, bl, 0));
          ctx.fillStyle = grd;
          ctx.beginPath();
          ctx.arc(x, y, a, 0, TAU);
          ctx.fill();
          break;
        }
        case 6: { // 圆弧
          if (a <= 0) break;
          ctx.strokeStyle = css(r, g, bl, al);
          ctx.lineWidth = ex;
          ctx.beginPath();
          ctx.arc(x, y, a, rot, rot + arc);
          ctx.stroke();
          break;
        }
        case 7: { // 椭圆
          if (a <= 0 || b <= 0) break;
          ctx.fillStyle = css(r, g, bl, al);
          ctx.beginPath();
          ctx.ellipse(x, y, a, b, rot, 0, TAU);
          ctx.fill();
          break;
        }
        case 8: { // 三角形
          ctx.fillStyle = css(r, g, bl, al);
          ctx.beginPath();
          ctx.moveTo(x, y);
          ctx.lineTo(a, b);
          ctx.lineTo(rot, arc);
          ctx.closePath();
          ctx.fill();
          break;
        }
        case 9: { // 旋转方块
          if (a <= 0) break;
          ctx.save();
          ctx.translate(x, y);
          ctx.rotate(rot);
          ctx.fillStyle = css(r, g, bl, al);
          ctx.fillRect(-a, -a, a * 2, a * 2);
          ctx.restore();
          break;
        }
      }
    }
  }

  // 飘字（伤害数字）
  function drawTexts() {
    var ptr = M._vr_text_ptr();
    var n = M._vr_text_count();
    if (!ptr || n <= 0) return;

    var f = M.HEAPF32;
    var base = ptr >> 2;
    var STRIDE = 12;
    var kern = (cw / 720);

    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';

    for (var i = 0; i < n; i++) {
      var o = base + i * STRIDE;
      var x = f[o], y = f[o + 1];
      var life = f[o + 3], maxLife = f[o + 4];
      var val = f[o + 5], size = f[o + 6];
      var r = f[o + 7], g = f[o + 8], b = f[o + 9];
      var aa = f[o + 10], st = f[o + 11];

      var k = Math.max(0, Math.min(1, life / (maxLife || 1)));
      var alpha = Math.min(1, k * 2.2) * (aa > 0 ? aa : 1);
      var pop = 1 + (1 - k) * 0.18;
      var fs = Math.round(19 * size * pop);

      // style: 0=伤害 1=治疗/护盾 2=金币。金币要写清「+N 金」，
      // 否则一串金色数字和技能伤害混在一起，玩家看不出这是进账还是掉血。
      var label = String(Math.round(val));
      if (st > 1.5) label = '+' + Math.round(val) + ' 金';
      else if (st > 0.5) label = '+' + Math.round(val);

      ctx.globalAlpha = alpha;
      ctx.font = '800 ' + fs + 'px -apple-system, "PingFang SC", "Microsoft YaHei", sans-serif';
      ctx.lineWidth = Math.max(2, fs * 0.22);
      ctx.strokeStyle = 'rgba(4,7,12,0.85)';
      ctx.strokeText(label, x, y);
      ctx.fillStyle = css(r, g, b, 1);
      ctx.fillText(label, x, y);
    }
    ctx.globalAlpha = 1;
    void kern;
  }

  // ---------------------------------------------------------------------------
  //  装备商店
  // ---------------------------------------------------------------------------
  var shopOpen = false;
  var shopTick = 0;
  var lastShopRows = '', lastShopRec = '';
  var shopBound = false;   // el 在文件后面才定义，事件绑定必须延迟到首次 renderShop

  // 职业 → 推荐装备池。商店里的推荐条和主界面「推荐」键共用这一张表，
  // 不在两处各写一份，避免改了这边忘了那边。
  var REC_ITEMS = {
    '战士': [0, 4, 6, 12, 16],
    '坦克': [2, 8, 15, 12, 6],
    '刺客': [0, 4, 9, 14, 16],
    '法师': [1, 5, 7, 13, 17],
    '射手': [0, 4, 6, 10, 16],
    '辅助': [1, 2, 7, 13, 17]
  };
  function heroRecIds(roleName) { return REC_ITEMS[roleName] || REC_ITEMS['战士']; }

  function renderShop() {
    var h = hud();
    if (!h) return;

    var gold = h[H.GOLD] | 0;
    var owned = 0;
    for (var i = 0; i < ITEMS.length; i++) owned += h[H.ITEM0 + i] | 0;

    el.shopGold.textContent = gold;
    el.shopSlots.textContent = owned + ' / ' + ITEM_SLOTS_MAX;
    renderShopOwned();
    renderQuickRec();
    el.shopStats.innerHTML =
      '<i>物理攻击 <b>+' + Math.round(h[H.PHYS]) + '</b></i>' +
      '<i>法术强度 <b>+' + Math.round(h[H.MAGIC]) + '</b></i>' +
      '<i>法力 <b>' + Math.round(h[H.MANA]) + ' / ' + Math.round(h[H.MANAMAX]) + '</b></i>';

    // 系统推荐：按职业给一条路线，正好补在装备栏下面，不用在 18 件里翻
    if (el.shopRec) {
      var myRoleId = (h[38] | 0) || selectedRole;
      var myHero = HEROES[myRoleId] || HEROES[0];
      var recIds = heroRecIds(myHero.role);
      var recHtml = '<b class="rec-title">推荐出装 · ' + myHero.role + '</b>';
      var recN = 0;
      for (var ri = 0; ri < recIds.length && recN < 4; ri++) {
        var rid = recIds[ri];
        var rq = shopPrice(h, rid);
        if (rq.price < 0) continue;          // 装备栏满，推荐也没意义
        recHtml += '<button class="rec-item' + (gold >= rq.price ? '' : ' locked') +
                   '" data-rec="' + rid + '">' +
                   '<span class="rn">' + ITEMS[rid].name + '</span>' +
                   '<span class="rd">' + ITEMS[rid].desc + '</span>' +
                   '<em>' + (rq.upgrade ? '合成 +' : '') + rq.price + '</em></button>';
        recN++;
      }
      if (recN === 0) recHtml += '<span class="rec-none">装备栏已满</span>';
      if (recHtml !== lastShopRec) { el.shopRec.innerHTML = recHtml; lastShopRec = recHtml; }
      if (!el.shopRec._bound) {
        el.shopRec._bound = true;
        el.shopRec.addEventListener('click', function (e) {
          var t = e.target;
          while (t && t !== el.shopRec && !(t.classList && t.classList.contains('rec-item'))) t = t.parentNode;
          if (!t || t === el.shopRec) return;
          buyShopItem(+t.dataset.rec);
        });
      }
    }

    var secs = {
      0: '基础小件 · 250~300 金，开局就能买',
      4: '中级 · 用小件合成，只补差价',
      10: '高级 · 中件继续往上合'
    };
    var rows = '';
    for (i = 0; i < ITEMS.length; i++) {
      if (secs[i]) rows += '<div class="shop-sec">' + secs[i] + '</div>';
      var it = ITEMS[i];
      var n = h[H.ITEM0 + i] | 0;
      var q = shopPrice(h, i);
      var cls = 'shop-item';
      if (n > 0) cls += ' have';
      if (q.upgrade) cls += ' up';
      if (q.price < 0 || gold < q.price) cls += ' locked';
      if (q.price < 0) cls += ' full';
      var priceLabel = q.upgrade ? ('合成 +' + q.price) : ('' + q.price);
      var req = q.need ? '<span class="r">材料 ' + q.need + '</span>' : '';
      rows += '<button class="' + cls + '" data-i="' + i + '">' +
        '<span class="n">' + it.name + (q.upgrade ? '<u>可合成</u>' : '') + '</span>' +
        '<span class="d">' + it.desc + '</span>' + req +
        '<span class="p"><span>' + priceLabel + '</span><em>' + (n > 0 ? '×' + n : '') + '</em></span>' +
        '</button>';
    }
    // 只在内容真的变了才重建 DOM：以前每 0.25s 无条件 innerHTML，
    // 用户按住某件装备时按钮被销毁，pointerup 落到新节点 → 点不动或误买。
    if (rows !== lastShopRows) {
      el.shopGrid.innerHTML = rows;
      lastShopRows = rows;
    }
    if (!shopBound) { shopBound = true; bindShopEvents(); }
  }

  // 点击委托到容器：子节点重建不影响监听；再用 pointerdown 记下的物品 id
  // 兜底，避免重建后 pointerup 落到另一件装备上买错。
  var shopDownId = -1, shopDownX = 0, shopDownY = 0, shopDownAt = 0, shopLastFire = 0;
  function shopItemOf(e) {
    var t = e.target;
    while (t && t !== el.shopGrid) {
      if (t.classList && t.classList.contains('shop-item')) return t;
      t = t.parentNode;
    }
    return null;
  }
  // 联机里客机不能直接改自己的镜像英雄：买/卖都发上行给主机权威结算，
  // 金币和装备随下一份快照回传。返回 false 表示"本地还没生效"。
  function buyShopItem(id) {
    var hh = hud();
    if (!hh) return false;
    if (netOnline && !netIsHost) {
      if (netSendBuyItem(id)) toast('已请求购买 · ' + ITEMS[id].name);
      else toast('联机未连接，购买未生效');
      return false;
    }
    var qq = shopPrice(hh, id);
    if (M && M._vr_buy_item(id)) {
      if (navigator.vibrate) navigator.vibrate(10);
      toast(qq.upgrade ? '合成成功 · ' + ITEMS[id].name : '已购买 · ' + ITEMS[id].name);
      renderShop();
      return true;
    } else if (qq.price < 0) {
      toast('装备栏已满（最多 6 件，先合成腾格子）');
    } else {
      toast('金币不足，还差 ' + Math.max(0, qq.price - (hh[H.GOLD] | 0)));
    }
    return false;
  }
  // 卖装备只退 60%（与 C++ World::itemSellPrice 一致），点当前出装格子触发
  function sellShopItem(id) {
    var hh = hud();
    if (!hh || id < 0 || id >= ITEMS.length) return false;
    var refund = Math.floor(ITEMS[id].cost * 0.6);
    if (netOnline && !netIsHost) {
      if (netSendSellItem(id)) toast('已请求出售 · ' + ITEMS[id].name + ' +' + refund + ' 金');
      else toast('联机未连接，出售未生效');
      return false;
    }
    if (M && M._vr_sell_item(id)) {
      if (navigator.vibrate) navigator.vibrate(10);
      toast('已出售 · ' + ITEMS[id].name + ' +' + refund + ' 金');
      renderShop();
      return true;
    }
    toast('没有这件装备可卖');
    return false;
  }

  // ---- 主界面常驻推荐装：只显示一件「方框」——装备名 + 一句属性 + 价格，
  //      点一下直接买，买完自动换下一件推荐。----
  var quickRecId = null, lastQuickRec = '', lastShopOwned = '';
  function pickQuickRec(avoid) {
    var h = hud();
    var myRoleId = (h && (h[38] | 0)) || selectedRole;
    var pool = heroRecIds((HEROES[myRoleId] || HEROES[0]).role);
    var gold = h ? (h[H.GOLD] | 0) : 0;
    var afford = [], cand = [], best = -1, bestP = 1e9;
    for (var i = 0; i < pool.length; i++) {
      var id = pool[i];
      if (id === avoid) continue;
      var q = h ? shopPrice(h, id) : null;
      if (q && q.price < 0) continue;          // 装备栏已满，推荐也没意义
      cand.push(id);
      if (!q || q.price <= gold) afford.push(id);
      var p = q ? q.price : 0;
      if (p < bestP) { bestP = p; best = id; }
    }
    if (!cand.length) return avoid >= 0 ? avoid : pool[0];
    // 优先推现在买得起的；都买不起就推最便宜的那件（点了能知道差多少金）
    var use = afford.length ? afford : [best];
    return use[Math.floor(Math.random() * use.length)];
  }
  function replaceQuickRec(id) {
    quickRecId = pickQuickRec(id);
    lastQuickRec = '';
    renderQuickRec();
  }
  function renderQuickRec() {
    if (!el.recQuick) return;
    if (quickRecId === null) quickRecId = pickQuickRec(-1);
    var h = hud();
    if (!h) return;
    var gold = h[H.GOLD] | 0;
    var q = shopPrice(h, quickRecId);
    var it = ITEMS[quickRecId];
    var cls = (q.price >= 0 && q.price <= gold) ? '' : ' locked';
    var rows = '<button class="rec-line' + cls + '" data-rec="' + quickRecId + '">' +
      '<span class="rc-top"><b>' + it.name + '</b><em>' +
      (q.upgrade ? '合+' : '') + (q.price >= 0 ? q.price : '满') + '</em></span>' +
      '<span class="rc-desc">' + it.desc + '</span></button>';
    // 只在内容变化时重建：每帧 innerHTML 会吃掉按住手势
    if (rows !== lastQuickRec) { el.recQuick.innerHTML = rows; lastQuickRec = rows; }
    if (!el.recQuick._bound) {
      el.recQuick._bound = true;
      el.recQuick.addEventListener('click', function (e) {
        var t = e.target;
        while (t && t !== el.recQuick && !(t.classList && t.classList.contains('rec-line'))) t = t.parentNode;
        if (!t || t === el.recQuick) return;
        var id = +t.dataset.rec;
        if (buyShopItem(id)) replaceQuickRec(id);   // 联机请求未落地时不换，等快照
      });
    }
  }

  // ---- 商店顶部「当前出装」：点一下折价卖掉 ----
  function renderShopOwned() {
    if (!el.shopOwned) return;
    var h = hud();
    if (!h) return;
    var rows = '<b class="ow-title">当前出装</b>';
    var any = false;
    for (var i = 0; i < ITEMS.length; i++) {
      var n = h[H.ITEM0 + i] | 0;
      if (n <= 0) continue;
      any = true;
      rows += '<button class="owned-item" data-sell="' + i + '">' +
        '<b>' + ITEMS[i].name + (n > 1 ? ' ×' + n : '') + '</b>' +
        '<em>卖 +' + Math.floor(ITEMS[i].cost * 0.6) + '</em></button>';
    }
    if (!any) rows += '<span class="owned-none">还没出装，买错了可以在这里折价卖</span>';
    if (rows !== lastShopOwned) { el.shopOwned.innerHTML = rows; lastShopOwned = rows; }
    if (!el.shopOwned._bound) {
      el.shopOwned._bound = true;
      el.shopOwned.addEventListener('click', function (e) {
        var t = e.target;
        while (t && t !== el.shopOwned && !(t.classList && t.classList.contains('owned-item'))) t = t.parentNode;
        if (!t || t === el.shopOwned) return;
        sellShopItem(+t.dataset.sell);
      });
    }
  }

  function bindShopEvents() {
    if (!el.shopGrid) return;
    el.shopGrid.addEventListener('pointerdown', function (e) {
      var b = shopItemOf(e);
      shopDownId = b ? +b.dataset.i : -1;
      shopDownX = e.clientX || 0;
      shopDownY = e.clientY || 0;
      shopDownAt = Date.now();
    });
    var shopFire = function (e) {
      var now = Date.now();
      if (now - shopLastFire < 350) return;      // pointerup + click 双触发
      var b = shopItemOf(e), id = b ? +b.dataset.i : -1;
      var ok = id >= 0 && id === shopDownId &&
               now - shopDownAt <= 1000 &&
               Math.hypot((e.clientX || 0) - shopDownX, (e.clientY || 0) - shopDownY) <= 16;
      shopDownId = -1;
      if (!ok) return;
      shopLastFire = now;
      buyShopItem(id);
    };
    el.shopGrid.addEventListener('pointerup', shopFire);
    el.shopGrid.addEventListener('click', shopFire);
  }

  // ---------------------------------------------------------------------------
  //  主循环
  // ---------------------------------------------------------------------------
  var hudView = null, hudBuf = null, hudSize = 0;

  function hud() {
    if (!M) return null;
    var buf = M.HEAPF32.buffer;
    if (hudBuf !== buf || hudView === null) {
      hudSize = M._vr_hud_size();
      hudView = new Float32Array(buf, M._vr_hud_ptr(), hudSize);
      hudBuf = buf;
    }
    return hudView;
  }

  function render() {
    ctx.setTransform(1, 0, 0, 1, 0, 0);
    ctx.fillStyle = '#05080D';
    ctx.fillRect(0, 0, cv.width, cv.height);
    if (!M) return;

    var h = hud();
    var k = SCALE * DPR;
    var camX = h[H.CAMX];
    var camY = h[H.CAM];
    var sh = h[H.SHAKE];
    var ox = 0, oy = 0;
    if (sh > 0.04) {
      ox = (Math.random() * 2 - 1) * sh * k;
      oy = (Math.random() * 2 - 1) * sh * k;
    }

    // 世界层：跟随摄像机
    ctx.setTransform(k, 0, 0, k, ox - camX * k, oy - camY * k);
    replay(M._vr_draw_ptr(), M._vr_draw_count());
    drawTexts();

    // UI 层：不跟随摄像机（小地图画在这里）
    ctx.setTransform(k, 0, 0, k, 0, 0);
    replay(M._vr_ui_ptr(), M._vr_ui_count());
    ctx.setTransform(1, 0, 0, 1, 0, 0);
  }

  function loop(ts) {
    if (!running) return;
    var dt = lastTs ? (ts - lastTs) / 1000 : 0.016;
    lastTs = ts;
    if (dt > 0.1) dt = 0.016;

    if (M) {
      // 联机主机：前台由 rAF 按 60fps 推进（定时器 33ms 补步会让画面变成
      // 30fps 一顿一顿的）；只有 rAF 被系统节流/切后台时，才由 netSimTimer 兜底。
      if (!netOnline || !netIsHost) {
        M._vr_update(dt);
      } else if (!document.hidden) {
        M._vr_update(dt);
        netSimRafAt = (typeof performance !== 'undefined' && performance.now)
          ? performance.now() : Date.now();
      }
      drainSfx();
      render();
      updateHud();
      updateResult(dt);
    }
    requestAnimationFrame(loop);
  }

  // ---------------------------------------------------------------------------
  //  HUD 刷新
  // ---------------------------------------------------------------------------
  var el = {
    time: document.getElementById('hud-time'),
    wave: document.getElementById('hud-wave'),
    bBlue: document.getElementById('bar-blue-base'),
    bRed: document.getElementById('bar-red-base'),

    // 对阵条
    pHp: document.getElementById('p-hp'),
    pShield: document.getElementById('p-shield'),
    pLv: document.getElementById('p-lv'),
    pName: document.getElementById('p-name'),
    pRole: document.getElementById('p-role'),
    pAvatar: document.getElementById('p-avatar'),
    eHp: document.getElementById('enemy-hp'),
    eName: document.getElementById('e-name'),
    eRole: document.getElementById('e-role2'),
    eAvatar: document.getElementById('e-avatar'),
    eLv: document.getElementById('enemy-lv'),
    eDead: document.getElementById('enemy-dead'),
    scoreBlue: document.getElementById('score-blue'),
    scoreRed: document.getElementById('score-red'),

    // 底部
    pHp2: document.getElementById('p-hp2'),
    pShield2: document.getElementById('p-shield2'),
    pXp: document.getElementById('p-xp2'),
    pLv2: document.getElementById('p-lv2'),
    pGold: document.getElementById('p-gold'),
    items: document.getElementById('p-items'),

    // 操作区
    sk: [document.getElementById('sk0'), document.getElementById('sk1'), document.getElementById('sk2')],
    heal: document.getElementById('btn-heal'),
    recall: document.getElementById('btn-recall'),
    target: document.getElementById('btn-target'),
    targetCap: document.getElementById('target-cap'),
    attack: document.getElementById('btn-attack'),

    respawn: document.getElementById('respawn'),
    respawnNum: document.getElementById('respawn-num'),
    lowhp: document.getElementById('lowhp'),
    toast: document.getElementById('toast'),
    cd: document.getElementById('countdown'),
    cdNum: document.getElementById('countdown-num'),
    banner: document.getElementById('banner'),

    modes: document.getElementById('modes'),
    versus: document.querySelector('.versus'),
    teamline: document.getElementById('teamline'),
    foeline: document.getElementById('foeline'),
    advbar: document.getElementById('advbar'),
    advWave: document.getElementById('adv-wave'),
    advTip: document.getElementById('adv-tip'),
    advBoss: document.getElementById('adv-boss'),
    advBossBar: document.getElementById('adv-boss-bar'),

    // 召唤师技能
    summonIco: document.getElementById('summon-ico'),
    summonCap: document.getElementById('summon-cap'),
    summonBtn: document.getElementById('btn-summon'),
    summonRowIco: document.getElementById('summon-row-ico'),
    summonRowName: document.getElementById('summon-row-name'),
    summonGrid: document.getElementById('summon-grid'),
    summonBox: document.getElementById('summon'),

    // 技能详情
    skillBox: document.getElementById('skillinfo'),
    skIco: document.getElementById('sk-ico'),
    skName: document.getElementById('sk-name'),
    skSlot: document.getElementById('sk-slot'),
    skDesc: document.getElementById('sk-desc'),
    skCd: document.getElementById('sk-cd'),
    skMana: document.getElementById('sk-mana'),
    skRange: document.getElementById('sk-range'),
    skDmg: document.getElementById('sk-dmg'),
    skUnlock: document.getElementById('sk-unlock'),
    skRangeCell: document.getElementById('sk-range-cell'),
    skDmgCell: document.getElementById('sk-dmg-cell'),

    // 对战数据
    econBtn: document.getElementById('btn-econ'),
    econBox: document.getElementById('econ'),
    econSum: document.getElementById('econ-sum'),
    econTable: document.getElementById('econ-table'),
    allStatsBox: document.getElementById('allstats'),
    allStatsTable: document.getElementById('allstats-table'),

    // 顶部播报
    feed: document.getElementById('feed'),

    // 法力 / buff / 装备
    pMp2: document.getElementById('p-mp2'),
    buffs: document.getElementById('buffs'),
    shopBtn: document.getElementById('btn-shop'),
    recQuick: document.getElementById('rec-quick'),
    shopOwned: document.getElementById('shop-owned'),
    shopItemN: document.getElementById('p-item-n'),
    shopBox: document.getElementById('shop'),
    shopGold: document.getElementById('shop-gold'),
    shopSlots: document.getElementById('shop-slots'),
    shopStats: document.getElementById('shop-stats'),
    shopRec: document.getElementById('shop-rec'),
    shopGrid: document.getElementById('shop-grid'),

    castCancel: document.getElementById('cast-cancel')
  };

  // ---------------------------------------------------------------------------
  //  召唤师技能：选择状态（本地保存，下次进游戏还记得）
  // ---------------------------------------------------------------------------
  var SUMMON_KEY = 'vr.summon.v1';
  var summonId = 10;
  try {
    var savedSum = parseInt(localStorage.getItem(SUMMON_KEY), 10);
    if (savedSum >= 1 && savedSum <= 10) summonId = savedSum;
  } catch (e) { /* 隐私模式忽略 */ }

  // ---------------------------------------------------------------------------
  //  首页：模式选择（第 1 步）
  // ---------------------------------------------------------------------------
  function buildModes() {
    MODES.forEach(function (m) {
      var btn = document.createElement('button');
      btn.className = 'mode' + (m.id === selectedMode ? ' on' : '');
      btn.dataset.mode = m.id;
      btn.innerHTML = '<b>' + m.big + '</b>' +
                      '<span class="nm">' + m.name + '</span>' +
                      '<span class="ds">' + m.ds + '</span>';
      onTap(btn, function () {
        selectedMode = m.id;
        syncModeUI();
        if (navigator.vibrate) navigator.vibrate(6);
      });
      el.modes.appendChild(btn);
    });
    syncModeUI();
  }

  // 模式选中态 + 卡片下方玩法提示 + 英雄页顶部的模式标签
  function syncModeUI() {
    Array.prototype.forEach.call(el.modes.children, function (c) {
      c.classList.toggle('on', +c.dataset.mode === selectedMode);
    });
    var m = MODES[selectedMode] || MODES[0];
    if (modeNote) modeNote.textContent = m.note;
    if (modeChip) modeChip.textContent = m.big + ' · ' + m.name;
  }

  // 队伍栏：己方队友竖排在自己头像下方，敌方英雄竖排在右侧。
  // 以前只显示己方一排，5v5 时看不出对面还剩谁；两侧分开后也不挡中间视野。
  var allyNodes = [], foeNodes = [];
  function makeSideNode(container) {
    var d = document.createElement('div');
    d.className = 'ally';
    d.innerHTML = '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" ' +
                  'stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"></svg>' +
                  '<span class="hp"><i></i></span>';
    container.appendChild(d);
    return { box: d, icon: d.querySelector('svg'), bar: d.querySelector('.hp i'), role: -2 };
  }
  function rebuildTeamline(n, fn) {
    el.teamline.innerHTML = '';
    allyNodes = [];
    for (var i = 0; i < n; i++) allyNodes.push(makeSideNode(el.teamline));
    el.teamline.classList.toggle('on', n > 0);

    if (el.foeline) {
      el.foeline.innerHTML = '';
      foeNodes = [];
      for (var j = 0; j < (fn | 0); j++) foeNodes.push(makeSideNode(el.foeline));
      el.foeline.classList.toggle('on', (fn | 0) > 0);
    }
    // 队友栏出现/消失会改变小地图能让到的最高位置，重新对齐一次
    layoutHudExtras();
  }

  // 不同模式切换顶部信息：冒险模式用波次条替换对阵条
  function applyModeChrome(mode) {
    var adv = (mode === 3);
    el.advbar.classList.toggle('on', adv);
    el.versus.style.display = adv ? 'none' : '';
    // 冒险模式没有敌方水晶，别在右上角留一条空血条
    document.querySelector('.hud').classList.toggle('adv-mode', adv);
  }

  // 装备格：6 个槽位，金币每满 150 点亮一格
  var ITEM_SLOTS = 6;
  for (var ii = 0; ii < ITEM_SLOTS; ii++) {
    el.items.appendChild(document.createElement('i'));
  }
  var itemPips = el.items.children;

  // 英雄名直接取 HEROES，8 个英雄都能正确显示（之前硬编码 3 个，扩展后敌方名字变 undefined）
  var ROLE_NAMES = HEROES.map(function (h) { return h.name; });

  function pct(v, max) {
    if (!max || max <= 0) return 0;
    return Math.max(0, Math.min(1, v / max));
  }

  function fmtTime(s) {
    s = Math.max(0, Math.floor(s));
    var m = Math.floor(s / 60);
    var r = s % 60;
    return (m < 10 ? '0' : '') + m + ':' + (r < 10 ? '0' : '') + r;
  }

  // 召唤师技能按钮：冷却时压暗 + 显示秒数
  function setSummoner(btn, cd, cdMax) {
    if (!btn) return;
    if (cd > 0.05) {
      btn.classList.add('cooling');
      btn.style.setProperty('--p', (pct(cd, cdMax || 1) * 100).toFixed(1));
      btn.querySelector('.num').textContent = Math.ceil(cd);
    } else {
      btn.classList.remove('cooling');
      btn.querySelector('.num').textContent = '';
    }
  }

  var TARGET_LABEL = ['自动', '推塔', '清兵'];
  function applyTargetMode(mode, fromHud) {
    mode = mode | 0;
    el.target.classList.toggle('tower', mode === 1);
    el.target.classList.toggle('minion', mode === 2);
    el.targetCap.textContent = TARGET_LABEL[mode] || '自动';
    if (fromHud && mode !== 0) toast('目标优先级 · ' + TARGET_LABEL[mode]);
  }

  // 主界面头像/名字跟着选人走
  function applyHeroIdentity() {
    var h = HEROES[selectedRole];
    el.pName.textContent = h.name;
    el.pRole.textContent = h.role;
    el.pAvatar.querySelector('svg').innerHTML = h.icon;
    el.pAvatar.style.setProperty('--c1', h.c1);
    el.pAvatar.style.setProperty('--c2', h.c2);

    // 敌方职业由 C++ 决定，开局后再写；这里先占位
    el.eName.textContent = '敌方';
    el.eRole.textContent = '';

    for (var i = 0; i < 3; i++) {
      el.sk[i].querySelector('.ico').innerHTML = h.skillIcons[i];
    }
  }

  // ---------------------------------------------------------------------------
  //  召唤师技能：首页一行 + 十选一弹层
  // ---------------------------------------------------------------------------
  function summonSvg(s, w) {
    return '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="' + (w || 1.8) + '" ' +
           'stroke-linecap="round" stroke-linejoin="round">' + s.icon + '</svg>';
  }

  function applySummonIdentity() {
    var s = summonById(summonId);
    el.summonRowIco.innerHTML = summonSvg(s);
    el.summonRowName.textContent = s.name + ' · 冷却 ' + summonCd(s.id) + ' 秒';
    el.summonIco.innerHTML = s.icon;
    el.summonCap.textContent = s.name;
  }

  var summonBuilt = false;
  function buildSummonGrid() {
    if (summonBuilt) return;
    summonBuilt = true;
    SUMMONS.forEach(function (s) {
      var b = document.createElement('button');
      b.className = 'sp-item' + (s.id === summonId ? ' on' : '');
      b.dataset.sid = s.id;
      b.innerHTML = '<i>' + summonSvg(s) + '</i>' +
                    '<span class="t"><b>' + s.name + '</b>' +
                    '<span>' + s.tip + '</span>' +
                    '<span class="cd">冷却 ' + summonCd(s.id) + ' 秒</span></span>';
      onTap(b, function () {
        // 面板刚弹出的那一下（穿透点击）不要立刻选中，否则会"点一下就自动换了"
        if (Date.now() - (el.summonBox._openedAt || 0) < 400) return;
        summonId = s.id;
        try { localStorage.setItem(SUMMON_KEY, String(summonId)); } catch (err) { /* 忽略 */ }
        Array.prototype.forEach.call(el.summonGrid.children, function (c) {
          c.classList.toggle('on', +c.dataset.sid === summonId);
        });
        applySummonIdentity();
        if (navigator.vibrate) navigator.vibrate(8);
        if (M) M._vr_set_summon(summonId);
        setTimeout(function () { el.summonBox.classList.remove('show'); }, 160);
      });
      el.summonGrid.appendChild(b);
    });
  }

  // ---------------------------------------------------------------------------
  //  对战数据（经济面板）
  // ---------------------------------------------------------------------------
  var econOpen = false;
  var econTick = 0;
  var lastBuffSig = '';
  var camDeadHinted = false;

  function fmtK(v) {
    v = v || 0;
    if (v >= 10000) return (v / 1000).toFixed(1) + 'k';
    if (v >= 1000) return (v / 1000).toFixed(2) + 'k';
    return String(Math.round(v));
  }

  function econRow(role, lv, k, d, a, gold, dmg, me, alive, h, loadoutBase) {
    var hr = HEROES[role] || HEROES[0];

    // 装备条：把 6 个槽里的装备名列出来，物理 / 法术用不同颜色
    var gear = '';
    for (var s = 0; s < 6; s++) {
      var id = (h[loadoutBase + s] | 0) - 1;
      if (id >= 0 && ITEMS[id]) {
        gear += '<i class="' + (ITEMS[id].magic > 0 ? 'magic' : 'phys') + '">' +
                ITEMS[id].name + '</i>';
      }
    }
    if (gear === '') gear = '<i class="empty">未出装</i>';

    return '<div class="ec-row' + (me ? ' me' : '') + (alive ? '' : ' dead') + '">' +
        '<span class="av" style="--c1:' + hr.c1 + ';--c2:' + hr.c2 + '">' +
          '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" ' +
          'stroke-linecap="round" stroke-linejoin="round">' + hr.icon + '</svg></span>' +
        '<span class="nm"><b>' + hr.name + (me ? ' · 你' : '') + '</b><span>' + hr.role + '</span></span>' +
        '<span class="lv">' + lv + '</span>' +
        '<span class="kda">' + k + '/' + d + '/' + a + '</span>' +
        '<span class="gold">' + fmtK(gold) + '</span>' +
        '<span class="dmg">' + fmtK(dmg) + '</span>' +
        '<div class="ec-items">' + gear + '</div>' +
      '</div>';
  }

  function buildEconPanel() {
    var h = hud();
    if (!h) return;

    var allyN = Math.max(1, (h[H.ALLYCOUNT] | 0) + 1);   // 含自己
    var foeN = h[H.ENEMYCOUNT] | 0;

    var bGold = 0, rGold = 0, bK = 0, rK = 0, bD = 0, rD = 0;
    for (var i = 0; i < allyN; i++) {
      var b = H.STAT_ALLY0 + i * 6;
      bGold += h[b]; bK += h[b + 1]; bD += h[b + 4];
    }
    for (var j = 0; j < foeN; j++) {
      var f = H.STAT_FOE0 + j * 6;
      rGold += h[f]; rK += h[f + 1]; rD += h[f + 4];
    }

    var sum = '';
    sum += '<div class="es-cell"><span>经济</span><b><span class="b">' + fmtK(bGold) +
           '</span><em>:</em><span class="r">' + fmtK(rGold) + '</span></b></div>';
    sum += '<div class="es-cell"><span>击杀</span><b><span class="b">' + bK +
           '</span><em>:</em><span class="r">' + rK + '</span></b></div>';
    sum += '<div class="es-cell"><span>推塔</span><b><span class="b">' + (h[H.TOWER_DOWN_B] | 0) +
           '</span><em>:</em><span class="r">' + (h[H.TOWER_DOWN_R] | 0) + '</span></b></div>';
    sum += '<div class="es-cell"><span>输出</span><b><span class="b">' + fmtK(bD) +
           '</span><em>:</em><span class="r">' + fmtK(rD) + '</span></b></div>';
    el.econSum.innerHTML = sum;

    var rows = '<div class="ec-head"><span></span><span>英雄</span><span>等级</span>' +
               '<span>K/D/A</span><span>经济</span><span>输出</span></div>';

    // 我方
    rows += '<div class="ec-team blue"><i></i>蓝方 · 我方<b>' + fmtK(bGold) + ' 经济</b></div>';
    for (i = 0; i < allyN; i++) {
      var bi = H.STAT_ALLY0 + i * 6;
      if (i === 0) {
        rows += econRow(selectedRole, h[H.LV] | 0, h[bi + 1] | 0, h[bi + 2] | 0,
                        h[bi + 3] | 0, h[bi], h[bi + 4], true, h[H.ALIVE] > 0.5,
                        h, H.LOADOUT_ALLY0);
      } else {
        var ab = H.ALLY0 + (i - 1) * 5;
        rows += econRow(h[ab + 4] | 0, h[ab + 2] | 0, h[bi + 1] | 0, h[bi + 2] | 0,
                        h[bi + 3] | 0, h[bi], h[bi + 4], false, h[ab + 3] > 0.5,
                        h, H.LOADOUT_ALLY0 + i * 6);
      }
    }

    // 敌方
    if (foeN > 0) {
      rows += '<div class="ec-team red"><i></i>红方 · 敌方<b>' + fmtK(rGold) + ' 经济</b></div>';
      for (j = 0; j < foeN; j++) {
        var fb = H.STAT_FOE0 + j * 6;
        var eo = H.FOE0 + j * 5;
        rows += econRow(h[eo + 4] | 0, h[eo + 2] | 0, h[fb + 1] | 0, h[fb + 2] | 0,
                        h[fb + 3] | 0, h[fb], h[fb + 4], false, h[eo + 3] > 0.5,
                        h, H.LOADOUT_FOE0 + j * 6);
      }
    }
    el.econTable.innerHTML = rows;
  }

  var hudAcc = 0;
  // 每帧都会走的 HUD 写入：值没变就不碰 DOM。
  // 手机上每帧重写 style.width / textContent 会触发样式重算，
  // 表现为"帧率看着够但滑动发涩"，这里统一挡掉重复写入。
  function hText(node, v) {
    if (!node || node.__t === v) return;
    node.__t = v;
    node.textContent = v;
  }
  function hWidth(node, ratio) {
    if (!node) return;
    var s = (ratio * 100).toFixed(1) + '%';
    if (node.__w === s) return;
    node.__w = s;
    node.style.width = s;
  }

  function updateHud() {
    var h = hud();
    updateFeed(h);

    // 计时 1 秒才变一次：别每帧算一遍字符串
    var tSec = h[H.TIME] | 0;
    if (tSec !== lastTimeSec) { lastTimeSec = tSec; el.time.textContent = fmtTime(h[H.TIME]); }
    // 波次文案已取消，这行空位联机时用来显示延迟（1Hz），单机保持空白
    if (tSec !== lastPingSec) {
      lastPingSec = tSec;
      if (netOnline) {
        var rttTxt = (netRtt > 0 && Date.now() - netRttAt < 12000)
          ? ('延迟 ' + Math.round(netRtt) + 'ms') : '正在测速…';
        if (el.wave.textContent !== rttTxt) el.wave.textContent = rttTxt;
        el.wave.classList.toggle('bad', netRtt >= 180);
        el.wave.classList.toggle('mid', netRtt >= 90 && netRtt < 180);
      } else if (el.wave.textContent !== '') {
        el.wave.textContent = '';
        el.wave.classList.remove('bad', 'mid');
      }
    }

    hWidth(el.bBlue, pct(h[H.BB_HP], h[H.BB_MAX]));
    hWidth(el.bRed, pct(h[H.RB_HP], h[H.RB_MAX]));

    // ---- 对阵条：双方血条并排，接战前扫一眼就知道该不该打 ----
    var hpP = pct(h[H.HP], h[H.MAX]);
    hWidth(el.pHp, hpP);
    hWidth(el.pHp2, hpP);
    hWidth(el.eHp, pct(h[H.EHP], h[H.EMAX]));

    var lvNow = h[H.LV] | 0;
    hText(el.pLv, lvNow);
    hText(el.pLv2, lvNow);
    hText(el.eLv, h[H.ELV] | 0);

    // 比分：我方击杀 : 敌方击杀
    // 敌方阵亡时在血条上盖倒计时
    var eAlive = h[H.EALIVE] > 0.5;
    if (el.eDead) {
      if (!eAlive) {
        el.eDead.style.display = 'grid';
        el.eDead.textContent = '复活 ' + Math.max(1, Math.ceil(h[H.ERESPAWN]));
      } else {
        el.eDead.style.display = 'none';
      }
    }

    hText(el.scoreBlue, h[H.KILLS] | 0);
    hText(el.scoreRed, h[H.EKILLS] | 0);

    // ---- 模式与队伍 ----
    var modeNow = h[H.MODE] | 0;
    var teamN = h[H.ALLYCOUNT] | 0;
    var foeN = h[H.ENEMYCOUNT] | 0;
    if (modeNow !== lastMode || teamN !== lastTeamN || foeN !== lastFoeN) {
      rebuildTeamline(teamN, foeN);
      applyModeChrome(modeNow);
      lastMode = modeNow;
      lastTeamN = teamN;
      lastFoeN = foeN;
    }
    function updateSide(nodes, baseIdx) {
      for (var a = 0; a < nodes.length; a++) {
        var base = baseIdx + a * 5;
        var node = nodes[a];
        var roleId = h[base + 4] | 0;
        var alive = h[base + 3] > 0.5;
        if (node.role !== roleId) {
          node.role = roleId;
          node.icon.innerHTML = HEROES[roleId] ? HEROES[roleId].icon : '';
          if (HEROES[roleId]) {
            node.box.style.setProperty('--c1', HEROES[roleId].c1);
            node.box.style.setProperty('--c2', HEROES[roleId].c2);
          }
        }
        hWidth(node.bar, pct(h[base], h[base + 1]));
        if (node.dead !== !alive) {
          node.dead = !alive;
          node.box.classList.toggle('dead', !alive);
        }
      }
    }
    updateSide(allyNodes, H.ALLY0);
    updateSide(foeNodes, H.FOE0);

    // 冒险模式：波次进度与首领血条
    if (modeNow === 3) {
      var waveNo = h[H.WAVENO] | 0;
      var waveTotal = h[H.WAVETOTAL] | 1;
      var advState = h[H.ADVSTATE] | 0;
      el.advWave.textContent = '第 ' + Math.max(1, Math.min(waveNo, waveTotal)) + ' / ' + waveTotal + ' 关';
      if (advState === 2 && waveNo < waveTotal) {
        el.advTip.textContent = '下一关 ' + Math.max(1, Math.ceil(h[H.ADVTIMER])) + ' 秒';
      } else if (advState === 1) {
        el.advTip.textContent = '清理本关怪物';
      } else {
        el.advTip.textContent = '准备迎击';
      }
      var bossMax = h[H.BOSSMAX];
      var bossHp = h[H.BOSSHP];
      el.advBoss.classList.toggle('on', bossMax > 1 && bossHp > 0);
      if (bossMax > 1) el.advBossBar.style.width = (pct(bossHp, bossMax) * 100).toFixed(1) + '%';

      if (waveNo !== lastWaveNo) {
        // 普通关卡由顶部播报提示，只有首领关才占用屏幕中央的大 banner
        if (waveNo > 0 && waveNo % 4 === 0) {
          showBanner(waveNo === waveTotal ? '最终关 · 首领来袭'
                                          : ('第 ' + waveNo + ' 关 · 首领'),
                     'death');
        }
        lastWaveNo = waveNo;
      }
    }

    // 敌方身份：职业由 C++ 轮换决定，头像跟着换
    var er = h[H.EROLE] | 0;
    if (er !== lastEnemyRole) {
      lastEnemyRole = er;
      el.eName.textContent = ROLE_NAMES[er];
      el.eRole.textContent = HEROES[er].role;
      el.eAvatar.querySelector('svg').innerHTML = HEROES[er].icon;
    }

    hText(el.pGold, h[H.GOLD] | 0);
    hWidth(el.pXp, pct(h[H.XP], h[H.XPNEED]));

    // ---- 法力条 ----
    hWidth(el.pMp2, pct(h[H.MANA], h[H.MANAMAX]));

    // ---- buff / 首领刷新倒计时（每秒才重建一次 DOM）----
    var blueT = h[H.BLUE] || 0;
    var redT = h[H.RED] || 0;
    var objT = h[H.OBJBUFF] || 0;    // 暴君 / 主宰增益
    var tyrCd = h[H.TYRANT_CD] || 0;
    var ovlCd = h[H.OVERLORD_CD] || 0;
    var packCd = h[H.PACK_CD] || 0;
    function cdText(t) {
      var s = Math.ceil(t);
      return s < 60 ? s + 's' : Math.floor(s / 60) + ':' + ('0' + (s % 60)).slice(-2);
    }
    var buffSig = [blueT, redT, objT, tyrCd, ovlCd, packCd]
      .map(function (t) { return t > 0.2 ? Math.ceil(t) : 0; }).join('|');
    if (buffSig !== lastBuffSig) {
      lastBuffSig = buffSig;
      var chip = '';
      if (blueT > 0.2) chip += '<span class="buff-chip blue"><i></i>蓝 ' + cdText(blueT) + '</span>';
      if (redT > 0.2) chip += '<span class="buff-chip red"><i></i>红 ' + cdText(redT) + '</span>';
      if (objT > 0.2) chip += '<span class="buff-chip gold"><i></i>主宰 ' + cdText(objT) + '</span>';
      // 只有被击杀进入重生倒计时才提示，在场时不占屏幕
      if (tyrCd > 0.2) chip += '<span class="buff-chip orange"><i></i>暴君 ' + cdText(tyrCd) + '</span>';
      if (ovlCd > 0.2) chip += '<span class="buff-chip purple"><i></i>主宰 ' + cdText(ovlCd) + '</span>';
      if (packCd > 0.2) chip += '<span class="buff-chip low"><i></i>血包 ' + cdText(packCd) + '</span>';
      el.buffs.innerHTML = chip;
      el.buffs.classList.toggle('on', chip !== '');
    }

    // ---- 装备入口 ----
    var ownedN = h[H.ITEM] | 0;
    hText(el.shopItemN, ownedN);
    // 「能不能买得起」要扫 18 件装备，没必要每帧都算：4Hz 足够，
    // 金币一跨过某件装备的价格时按钮亮起，人眼也感觉不到 0.25 秒延迟。
    var hudSlow = ((hudTick++ & 3) === 0);
    if (hudSlow) {
      var canBuy = false;
      for (var si = 0; si < ITEMS.length; si++) {
        var sq = shopPrice(h, si);
        if (sq.price >= 0 && (h[H.GOLD] | 0) >= sq.price) { canBuy = true; break; }
      }
      if (canBuy !== hudCanBuy) {
        hudCanBuy = canBuy;
        el.shopBtn.classList.toggle('ready', canBuy);
      }
    }

    if (shopOpen) {
      shopTick++;
      if (shopTick % 15 === 0) renderShop();
    }
    // 主界面推荐条要跟着金币变亮/变暗，不能只在打开商店时才刷新。
    // 4Hz 刷新：内部本来就有内容 diff，买完还会立即重建一次。
    if (hudSlow) renderQuickRec();

    // 装备格
    var owned = Math.min(ITEM_SLOTS, h[H.ITEM] | 0);
    for (var q = 0; q < ITEM_SLOTS; q++) {
      itemPips[q].classList.toggle('on', q < owned);
    }

    // 护盾接在血条右侧
    var shP = Math.min(0.6, pct(h[H.SHIELD], h[H.MAX]));
    if (shP > 0.002) {
      var shL = (hpP * 100).toFixed(1) + '%';
      var shW = (shP * 100).toFixed(1) + '%';
      el.pShield.style.left = shL; el.pShield.style.width = shW;
      el.pShield2.style.left = shL; el.pShield2.style.width = shW;
    } else {
      el.pShield.style.width = '0%';
      el.pShield2.style.width = '0%';
    }

    // 技能冷却 + 手动加点
    for (var i = 0; i < 3; i++) {
      var btn = el.sk[i];
      var cd = h[H.CD + i];
      var cdMax = h[H.CDMAX + i] || 1;
      var unlocked = h[H.UNLOCK + i] > 0.5;
      var rank = h[H.SKILL_RANK0 + i] | 0;
      var canUp = ((h[H.CAN_UPGRADE] | 0) & (1 << i)) !== 0;

      btn.classList.toggle('locked', !unlocked);
      // 蓝不够时压暗，一眼看出"按了没反应"是因为没蓝
      btn.classList.toggle('no-mana', unlocked && h[H.MANA] + 0.5 < h[H.MANAMAX] * MANA_COST[i]);
      // 等级点：显示当前技能等级 x/上限
      var rk = btn.querySelector('.rk');
      if (rk) rk.textContent = rank > 0 ? rank : '';
      // 加点角标：有可分配点数且该技能能加时点亮
      var up = btn.querySelector('.up');
      if (up) up.classList.toggle('on', canUp);
      if (!unlocked) {
        btn.style.setProperty('--p', 100);
        btn.classList.remove('cooling');
        btn.querySelector('.num').textContent = '';
        btn.querySelector('.nm').textContent = (i === 2 ? '4级解锁' : '加点解锁');
        continue;
      }
      btn.querySelector('.nm').textContent = HEROES[selectedRole].skills[i];
      if (cd > 0.05) {
        btn.classList.add('cooling');
        btn.style.setProperty('--p', (pct(cd, cdMax) * 100).toFixed(1));
        btn.querySelector('.num').textContent = cd >= 1 ? Math.ceil(cd) : cd.toFixed(1);
      } else {
        btn.classList.remove('cooling');
        btn.querySelector('.num').textContent = '';
      }
    }

    // 共鸣充能 → 奥义外圈
    var res = Math.max(0, Math.min(100, h[H.RES]));
    el.sk[2].style.setProperty('--res', res.toFixed(0));
    el.sk[2].classList.toggle('full', res >= 99.5);

    // ---- 召唤师技能冷却 ----
    setSummoner(el.heal, h[H.HEAL], h[H.HEALMAX]);
    setSummoner(el.summonBtn, h[H.SUM_CD], h[H.SUM_CDMAX]);
    setSummoner(el.recall, h[H.RECALL], h[H.RECALLMAX]);

    // 回城吟唱：按钮外圈走一圈进度条
    var channel = h[H.CHANNEL] || 0;
    var channelTotal = h[H.CHANNELT] || 4;
    var channeling = channel > 0.02;
    el.recall.classList.toggle('channeling', channeling);
    if (channeling) {
      el.recall.style.setProperty('--rc', ((1 - channel / channelTotal) * 100).toFixed(1));
    }

    // 回城完成播报
    var rd = h[H.RECALLDONE] | 0;
    if (rd > 0 && lastRecallDone === 0) toast('已回城 · 泉水正在回复');
    lastRecallDone = rd;

    // ---- 目标优先级 ----
    var tm = h[H.TMODE] | 0;
    if (tm !== lastTargetMode) applyTargetMode(tm, true);
    lastTargetMode = tm;

    // 低血警示
    el.lowhp.classList.toggle('on', hpP < 0.28 && h[H.ALIVE] > 0.5);

    // 复活倒计时
    var alive = h[H.ALIVE] > 0.5;
    if (!alive) {
      el.respawn.classList.add('on');
      el.respawnNum.textContent = Math.max(1, Math.ceil(h[H.RESPAWN]));
      if (!camDeadHinted) {
        camDeadHinted = true;
        toast('已阵亡 · 拖动屏幕查看战场');
      }
    } else {
      el.respawn.classList.remove('on');
      camDeadHinted = false;
    }

    updateCountdown(h);

    // 击杀 / 死亡播报用大横幅，升级仍用小提示
    var kk = h[H.KILLS] | 0;
    if (kk > lastKills) { showBanner('击败敌方英雄', 'kill'); lastKills = kk; }
    var dd = h[H.DEATHS] | 0;
    if (dd > lastDeaths) { showBanner('你被击败了', 'death'); lastDeaths = dd; }
    var hunt = h[H.HUNT] || 0;
    if (hunt > 0.5 && lastHunt <= 0.5) toast('狩猎增益 · 普攻 +18%');
    lastHunt = hunt;

    var lv = h[H.LV] | 0;
    if (lv > lastLevel) {
      toast((lastLevel < 3 && lv >= 3) ? ('升级 Lv' + lv + ' · 奥义已解锁') : ('升级 Lv' + lv));
      lastLevel = lv;
    }

    // 事件提示
    var wv = h[H.WAVEIDX] | 0;
    if (wv !== lastWave) {
      if (lastWave > 0) toast('第 ' + wv + ' 波兵线出发');
      lastWave = wv;
    }
    var rt = h[H.RT_HP];
    if (lastRedTower > 0 && rt <= 0) toast('敌方水晶失去保护！');
    if (rt > 0) lastRedTower = rt;
    if (lastRedTower <= 0 && rt > 0) lastRedTower = rt;
    var bt = h[H.BT_HP];
    if (lastBlueTower > 0 && bt <= 0) toast('我方防御塔被摧毁');
    if (bt > 0) lastBlueTower = bt;
    if (lastBlueTower <= 0 && bt > 0) lastBlueTower = bt;

    // 对战数据面板打开时定期刷新（每 20 帧 ≈ 0.33 秒，避免每帧重建 DOM）
    if (econOpen) {
      econTick++;
      if (econTick % 20 === 0) buildEconPanel();
    }

    if (toastTimer > 0) {
      toastTimer -= 1 / 60;
      if (toastTimer <= 0) el.toast.classList.remove('on');
    }
  }

  var bannerTimer = 0;
  function showBanner(text, kind) {
    el.banner.textContent = text;
    el.banner.className = 'banner on ' + kind;
    if (bannerTimer) clearTimeout(bannerTimer);
    bannerTimer = setTimeout(function () { el.banner.className = 'banner'; }, 1300);
  }

  var lastCd = -1;
  function updateCountdown(h) {
    var intro = h[H.INTRO] || 0;
    if (intro > 0.02) {
      var n = Math.ceil(intro);
      if (n !== lastCd) {
        lastCd = n;
        el.cdNum.textContent = n;
        el.cd.classList.remove('go');
        el.cd.classList.add('on');
        // 重播一次缩放动画
        el.cd.style.transition = 'none';
        el.cd.style.transform = 'translate(-50%,-50%) scale(1.5)';
        void el.cd.offsetWidth;
        el.cd.style.transition = '';
        el.cd.style.transform = '';
      }
    } else if (lastCd > 0) {
      lastCd = 0;
      el.cdNum.textContent = '开战';
      el.cd.classList.add('go', 'on');
      setTimeout(function () { el.cd.classList.remove('on'); }, 620);
    }
  }

  function toast(text) {
    el.toast.textContent = text;
    el.toast.classList.add('on');
    toastTimer = 1.8;
  }

  // ---------------------------------------------------------------------------
  //  音效：用 WebAudio 现场合成，不依赖任何音频文件
  // ---------------------------------------------------------------------------
  var AC = null, master = null;

  function audio() {
    if (!AC) {
      try {
        var Ctx = window.AudioContext || window.webkitAudioContext;
        if (!Ctx) return null;
        AC = new Ctx();
        master = AC.createGain();
        master.gain.value = 0.5;
        master.connect(AC.destination);
      } catch (e) { return null; }
    }
    if (AC.state === 'suspended') AC.resume();
    return AC;
  }

  function tone(f0, f1, dur, type, vol, delay) {
    var a = audio(); if (!a) return;
    var t = a.currentTime + (delay || 0);
    var o = a.createOscillator(), g = a.createGain();
    o.type = type || 'sine';
    o.frequency.setValueAtTime(f0, t);
    if (f1 && f1 !== f0) o.frequency.exponentialRampToValueAtTime(Math.max(25, f1), t + dur);
    g.gain.setValueAtTime(0.0001, t);
    g.gain.exponentialRampToValueAtTime(vol, t + 0.008);
    g.gain.exponentialRampToValueAtTime(0.0001, t + dur);
    o.connect(g); g.connect(master);
    o.start(t); o.stop(t + dur + 0.04);
  }

  function noiseBurst(dur, vol, cutoff) {
    var a = audio(); if (!a) return;
    var n = Math.max(1, (a.sampleRate * dur) | 0);
    var buf = a.createBuffer(1, n, a.sampleRate);
    var d = buf.getChannelData(0);
    for (var i = 0; i < n; i++) d[i] = (Math.random() * 2 - 1) * (1 - i / n);
    var src = a.createBufferSource(); src.buffer = buf;
    var flt = a.createBiquadFilter(); flt.type = 'lowpass'; flt.frequency.value = cutoff || 1200;
    var g = a.createGain(); g.gain.value = vol;
    src.connect(flt); flt.connect(g); g.connect(master);
    src.start();
  }

  function playSfx(id) {
    switch (id) {
      case 0: tone(330, 210, 0.06, 'square', 0.045); break;
      case 1: tone(190, 120, 0.1, 'sawtooth', 0.05); noiseBurst(0.05, 0.04, 900); break;
      case 2: tone(520, 800, 0.15, 'sine', 0.06); break;
      case 3: tone(220, 760, 0.34, 'sawtooth', 0.08); noiseBurst(0.3, 0.07, 2400); break;
      case 4: tone(170, 62, 0.4, 'triangle', 0.075); noiseBurst(0.26, 0.05, 700); break;
      case 5: tone(150, 95, 0.09, 'square', 0.035); break;
      case 6: tone(523, 523, 0.11, 'sine', 0.05); tone(659, 659, 0.11, 'sine', 0.05, 0.08);
              tone(784, 784, 0.16, 'sine', 0.05, 0.16); break;
      case 7: tone(980, 980, 0.04, 'sine', 0.022); tone(1420, 1420, 0.05, 'sine', 0.02, 0.045); break;
      case 8: tone(300, 540, 0.24, 'sine', 0.045); break;
      case 9: tone(1250, 320, 0.17, 'sine', 0.045); break;
      case 10: tone(95, 42, 0.5, 'sine', 0.1); noiseBurst(0.34, 0.09, 620); break;
      case 11: noiseBurst(0.22, 0.04, 3200); break;
      case 12: tone(523, 523, 0.5, 'sine', 0.07); tone(659, 659, 0.5, 'sine', 0.07, 0.13);
               tone(784, 784, 0.5, 'sine', 0.07, 0.26); tone(1046, 1046, 0.7, 'sine', 0.07, 0.39); break;
      case 13: tone(392, 392, 0.45, 'sine', 0.06); tone(311, 311, 0.45, 'sine', 0.06, 0.16);
               tone(233, 233, 0.7, 'sine', 0.06, 0.32); break;
      case 14: tone(420, 660, 0.18, 'sine', 0.045); break;
      case 15: tone(1150, 1550, 0.1, 'sine', 0.045); tone(1550, 1900, 0.12, 'sine', 0.038, 0.09); break;
      default: break;
    }
  }

  var sfxBudget = 0;
  function drainSfx() {
    var n = M._vr_sfx_count();
    if (!n) return;
    var p = M._vr_sfx_ptr();
    if (p) {
      var i32 = new Int32Array(M.HEAP32.buffer, p, n);
      for (var i = 0; i < n; i++) {
        if (sfxBudget > 6) break;      // 同帧音效过多会糊成噪音
        sfxBudget++;
        playSfx(i32[i]);
      }
    }
    M._vr_sfx_clear();
    sfxBudget = 0;
  }

  // ---------------------------------------------------------------------------
  //  触摸输入
  // ---------------------------------------------------------------------------
  var stick = document.getElementById('stick');
  var knob = document.getElementById('knob');
  var stickDir = document.getElementById('stickdir');
  var stickId = null;
  var stickCenter = { x: 0, y: 0 };
  var STICK_MAX = 46;
  var netJoyX = 0, netJoyY = 0;   // 联机上报用的摇杆方向（单机时同步到 C++）

  // 加入方是红方，画面做了 180° 镜像，屏幕方向与世界方向正好相反。
  // 所有"上报给主机"的方向（摇杆 / 技能瞄准 / 闪现 / 拖动镜头）都要先翻回
  // 世界坐标，否则玩家往上推摇杆，主机里的红方英雄会往回走。
  // 单机和开房方没有镜像，系数恒为 1。
  function inputFlip() { return (netOnline && !netIsHost) ? -1 : 1; }

  function stickStart(e) {
    if (stickId !== null) return;
    stickId = e.pointerId;
    stick.classList.add('dragging');
    var r = stick.getBoundingClientRect();
    stickCenter.x = r.left + r.width / 2;
    stickCenter.y = r.top + r.height / 2;
    try { stick.setPointerCapture(e.pointerId); } catch (err) { /* 合成事件没有真实指针 */ }
    stickMove(e);
    audio();
    e.preventDefault();
  }

  function stickMove(e) {
    if (e.pointerId !== stickId) return;
    var dx = e.clientX - stickCenter.x;
    var dy = e.clientY - stickCenter.y;
    var len = Math.hypot(dx, dy);
    if (len > STICK_MAX) { dx = dx / len * STICK_MAX; dy = dy / len * STICK_MAX; len = STICK_MAX; }
    knob.style.transform = 'translate(' + dx + 'px,' + dy + 'px)';
    var nx = dx / STICK_MAX, ny = dy / STICK_MAX;
    // 死区，避免手指轻微抖动就走路
    if (Math.hypot(nx, ny) < 0.14) { nx = 0; ny = 0; }
    else {
      stickDir.style.transform = 'rotate(' + (Math.atan2(dy, dx) + Math.PI / 2) + 'rad)';
    }
    netJoyX = nx; netJoyY = ny;
    // 单机和「联机主机」都走本地输入；只有客机把方向记下来上报给主机。
    // 早期写成 !netOnline，导致开房方在联机里摇杆完全失灵。
    if (M && (!netOnline || netIsHost)) M._vr_move(nx, ny);
    e.preventDefault();
  }

  function stickEnd(e) {
    if (e.pointerId !== stickId) return;
    stickId = null;
    stick.classList.remove('dragging');
    knob.style.transform = 'translate(0,0)';
    netJoyX = 0; netJoyY = 0;
    if (M && (!netOnline || netIsHost)) M._vr_move(0, 0);
  }

  stick.addEventListener('pointerdown', stickStart);
  stick.addEventListener('pointermove', stickMove);
  stick.addEventListener('pointerup', stickEnd);
  stick.addEventListener('pointercancel', stickEnd);
  // 兜底：手指在系统弹窗 / 来电 / 切后台时抬起，按钮上的 pointerup 可能永远
  // 收不到，英雄会一直朝一个方向走。窗口级监听保证一定能松手。
  window.addEventListener('pointerup', function (e) {
    if (e.pointerId === stickId) stickEnd(e);
  }, true);
  window.addEventListener('pointercancel', function (e) {
    if (e.pointerId === stickId) stickEnd(e);
  }, true);

  // 技能键：轻点 = 自动索敌；按住拖出去松手 = 朝该方向释放；
  // 按住后技能盘右上方会出现取消圆，拖进去松手 = 取消施法（不进冷却）。
  // 「拖回按钮内松手」作为备用通道保留——打团时拇指不用跨屏跑，两种都能取消。
  var AIM_THRESHOLD = 16;
  var CANCEL_SHOW_DELAY = 80;   // 轻点时别让取消区闪一下

  function bindCastButton(btn, aimFn, castFn) {
    var dragId = null, cx = 0, cy = 0, dragging = false, backInside = false,
        rect = null, cancelRect = null, cancelTimer = null;

    function pulse(on) {
      btn.classList.toggle('cancel-armed', on);
      el.castCancel.classList.toggle('armed', on);
    }

    function showCancel(on) {
      if (cancelTimer) { clearTimeout(cancelTimer); cancelTimer = null; }
      el.castCancel.classList.toggle('on', on);
      if (!on) el.castCancel.classList.remove('armed');
    }

    // 命中判定用元素自己的 rect：取消区尺寸恒定（CSS 里不写 transform/scale），
    // 所以按下那一刻量一次就够，拖拽过程中不用反复 getBoundingClientRect。
    function hitCancel(x, y) {
      if (!cancelRect) return false;
      var pad = 10;   // 圆外再饶 10px，拇指不用精确戳中圆心
      return x > cancelRect.left - pad && x < cancelRect.right + pad &&
             y > cancelRect.top - pad && y < cancelRect.bottom + pad;
    }

    // 取消圆贴到"技能盘右上角的正上方"：320 屏和 414 屏的技能键尺寸不同，
    // 写死 CSS 的 bottom/right 会一边贴太远、一边压到技能键，所以每次按下
    // 按实际按钮边界重算一次（一次 layout 开销，按键频率下完全可忽略）。
    function placeCancelCircle() {
      var btns = document.querySelectorAll('.skills > button');
      if (!btns.length) return;
      var minTop = Infinity, maxRight = -Infinity;
      for (var i = 0; i < btns.length; i++) {
        var b = btns[i].getBoundingClientRect();
        if (b.width <= 0) continue;
        if (b.top < minTop) minTop = b.top;
        if (b.right > maxRight) maxRight = b.right;
      }
      if (!isFinite(minTop) || !isFinite(maxRight)) return;
      var cr = el.castCancel.getBoundingClientRect();
      var h = cr.height || 60, w = cr.width || 60;
      var top = Math.round(minTop - h - 14);
      var right = Math.round(Math.max(6, window.innerWidth - maxRight));
      if (top < 6) top = 6;
      el.castCancel.style.top = top + 'px';
      el.castCancel.style.bottom = 'auto';
      el.castCancel.style.right = right + 'px';
    }

    btn.addEventListener('pointerdown', function (e) {
      e.preventDefault();
      e.stopPropagation();
      if (!M) return;
      // 上一次的 pointerup 丢了（第二根手指介入 / 系统手势）时，先把旧状态
      // 复位，否则按钮会一直停在 aiming，下一次点击看起来"没反应"。
      if (dragId !== null && dragId !== e.pointerId) {
        dragId = null;
        btn.classList.remove('aiming');
        setCancel(false);
        if (M) M._vr_aim_clear();
      }
      audio();
      dragId = e.pointerId;
      dragging = false;
      backInside = false;
      rect = btn.getBoundingClientRect();
      cx = rect.left + rect.width / 2;
      cy = rect.top + rect.height / 2;
      // 先按当前技能盘的实际边界摆好取消圆，再量尺寸（此时尺寸恒定）
      placeCancelCircle();
      cancelRect = el.castCancel.getBoundingClientRect();
      cancelTimer = setTimeout(function () {
        cancelTimer = null;
        el.castCancel.classList.add('on');
      }, CANCEL_SHOW_DELAY);
      try { btn.setPointerCapture(e.pointerId); } catch (err) { /* 合成事件 */ }
    });

    btn.addEventListener('pointermove', function (e) {
      if (dragId !== e.pointerId || !rect) return;
      var dx = e.clientX - cx, dy = e.clientY - cy;
      var len = Math.hypot(dx, dy);
      if (len > AIM_THRESHOLD && !dragging) {
        dragging = true;
        btn.classList.add('aiming');
      }
      // 进入拖拽状态后，指针每次移动都要重新判断是否落在取消区，
      // 否则拖回按钮中心（位移 < 阈值）时状态会停在"仍在瞄准"。
      if (dragging) {
        // 已经拖起来了，取消区立刻显示（不等那 60ms 延迟）
        if (cancelTimer) { clearTimeout(cancelTimer); cancelTimer = null; }
        el.castCancel.classList.add('on');
        var inCancel = hitCancel(e.clientX, e.clientY);
        var pad = 8;
        backInside = !inCancel &&
                     (e.clientX > rect.left - pad && e.clientX < rect.right + pad &&
                      e.clientY > rect.top - pad && e.clientY < rect.bottom + pad);
        pulse(inCancel || backInside);
        if (!inCancel && !backInside && len > 0.001 && aimFn) aimFn(dx / len, dy / len);
      }
      e.preventDefault();
    });

    function finish(e, aborted) {
      if (dragId !== e.pointerId) return;
      dragId = null;
      btn.classList.remove('aiming');
      pulse(false);
      showCancel(false);
      // 松手这一刻再判一次：最后一帧 pointermove 常被系统手势吞掉
      var cancelled = !aborted && (hitCancel(e.clientX, e.clientY) || backInside);
      backInside = false;
      cancelRect = null;
      if (aborted) { if (M) M._vr_aim_clear(); return; }

      if (cancelled) {
        if (M) M._vr_aim_clear();
        toast('已取消施法');
        if (navigator.vibrate) navigator.vibrate(4);
        return;
      }
      var dx = e.clientX - cx, dy = e.clientY - cy;
      var len = Math.hypot(dx, dy);
      var nz = len > 0.001;
      var aimed = dragging;
      castFn(aimed && nz ? dx / len : 0, aimed && nz ? dy / len : 0);
      if (M) M._vr_aim_clear();
    }

    btn.addEventListener('pointerup', function (e) { finish(e, false); e.preventDefault(); });
    btn.addEventListener('pointercancel', function (e) { finish(e, true); });
    // 双指操作时，技能键的 pointerup 偶尔会被系统手势吞掉（尤其左手还按着
    // 摇杆）。窗口级兜底保证"按下去就一定会结算"，不会出现松手没反应。
    window.addEventListener('pointerup', function (e) {
      if (dragId !== null && e.pointerId === dragId) finish(e, false);
    }, true);
    window.addEventListener('pointercancel', function (e) {
      if (dragId !== null && e.pointerId === dragId) finish(e, true);
    }, true);
  }

  [0, 1, 2].forEach(function (i) {
    bindCastButton(el.sk[i],
      function (dx, dy) {
        // 预览画在世界层，方向要跟上报给主机的世界方向保持一致
        if (M) M._vr_aim(i, dx * inputFlip(), dy * inputFlip());
      },
      function (dx, dy) {
        var ok;
        if (netOnline && !netIsHost) {
          ok = netSendSkill(i, dx, dy) === true;
        } else if (dx || dy) {
          ok = M._vr_skill_aim(i, dx, dy);
        } else {
          ok = M._vr_skill(i);
        }
        if (ok && navigator.vibrate) navigator.vibrate(8);
      });
  });

  // 技能加点角标：有可分配点数时点亮，点一下给对应技能 +1 级
  [0, 1, 2].forEach(function (i) {
    var up = el.sk[i].querySelector('.up');
    if (!up) return;
    var upId = null, upX = 0, upY = 0;
    up.addEventListener('pointerdown', function (e) {
      e.preventDefault();
      e.stopPropagation();
      upId = e.pointerId;
      upX = e.clientX; upY = e.clientY;
      try { up.setPointerCapture(e.pointerId); } catch (err) { /* 合成事件 */ }
    });
    up.addEventListener('pointerup', function (e) {
      e.preventDefault();
      e.stopPropagation();
      if (e.pointerId !== upId) return;
      upId = null;
      // 滑动超过阈值视为误触（和全局取消施法一致），不加点
      if (Math.hypot(e.clientX - upX, e.clientY - upY) > 16) return;
      if (!up.classList.contains('on')) return;
      var ok = false;
      if (netOnline && !netIsHost) {
        ok = netSendSkillUpgrade(i) === true;
      } else if (M && M._vr_skill_upgrade) {
        ok = M._vr_skill_upgrade(i) === 1;
      }
      if (ok && navigator.vibrate) navigator.vibrate(10);
    });
    up.addEventListener('pointercancel', function (e) { if (e.pointerId === upId) upId = null; });
    up.addEventListener('click', function (e) { e.stopPropagation(); });
  });

  // 普攻键：轻点立刻出手（配合目标优先级就是"补刀 / 点塔"）
  el.attack.addEventListener('pointerdown', function (e) {
    e.preventDefault();
    e.stopPropagation();
    if (!M) return;
    audio();
    // 先亮脚下的攻击范围，再出手：手机上能看清"这一下够不够得到"
    if (M._vr_show_attack_range) M._vr_show_attack_range();
    if (netOnline && !netIsHost) netSendAction(1);
    else M._vr_attack();
    if (navigator.vibrate) navigator.vibrate(6);
  });

  // 恢复：固定技能，点一下立刻回血（和召唤师技能互不占用）
  el.heal.addEventListener('pointerdown', function (e) {
    e.preventDefault();
    e.stopPropagation();
    if (!M) return;
    audio();
    if (netOnline && !netIsHost) {
      netSendAction(2);
      if (navigator.vibrate) navigator.vibrate(12);
    } else if (M._vr_heal()) {
      if (navigator.vibrate) navigator.vibrate(12);
    } else {
      toast('恢复冷却中');
    }
  });

  // 召唤师技能：和技能键一样支持拖拽方向 + 拖回取消
  bindCastButton(el.summonBtn, null, function (dx, dy) {
    var ok;
    if (netOnline && !netIsHost) {
      netSendSummon(dx, dy);
      ok = true;
    } else {
      ok = M._vr_summon(dx, dy);
    }
    if (ok) {
      if (navigator.vibrate) navigator.vibrate(12);
    } else {
      toast(summonById(summonId).name + ' · 冷却中或没有目标');
    }
  });

  // 回城：点一下开始吟唱，移动或受伤会打断
  el.recall.addEventListener('pointerdown', function (e) {
    e.preventDefault();
    e.stopPropagation();
    if (!M) return;
    audio();
    if (netOnline && !netIsHost) {
      netSendAction(4);
      toast('回城中… 保持不动');
      if (navigator.vibrate) navigator.vibrate(10);
    } else if (M._vr_recall()) {
      toast('回城中… 保持不动');
      if (navigator.vibrate) navigator.vibrate(10);
    } else {
      toast('回城不可用（冷却中或尚未开战）');
    }
  });

  // 目标优先级：自动 → 推塔 → 清兵 → 自动
  el.target.addEventListener('pointerdown', function (e) {
    e.preventDefault();
    e.stopPropagation();
    if (!M) return;
    audio();
    var next = (lastTargetMode + 1) % 3;
    if (netOnline && !netIsHost) {
      // 客机：目标模式随输入包一起发（sendLocalInput 已带上 lastTargetMode）
    } else if (M) {
      next = (M._vr_target_mode(next)) | 0;
    }
    applyTargetMode(next, true);
    lastTargetMode = next;
    if (navigator.vibrate) navigator.vibrate(6);
  });

  document.addEventListener('contextmenu', function (e) { e.preventDefault(); });
  document.addEventListener('gesturestart', function (e) { e.preventDefault(); });

  // ---------------------------------------------------------------------------
  //  界面流程
  // ---------------------------------------------------------------------------
  var roster = document.getElementById('roster');
  var scrSelect = document.getElementById('scr-select');
  var scrGame = document.getElementById('scr-game');

  // 两步式首页：第 1 步选模式，第 2 步选英雄
  var selectWrap = document.getElementById('select-wrap');
  var stepMode = document.getElementById('step-mode');
  var stepHero = document.getElementById('step-hero');
  var modeNote = document.getElementById('mode-note');
  var modeChip = document.getElementById('hero-mode-chip');
  var heroDetail = document.getElementById('hero-detail');

  function showStep(n) {
    var hero = (n === 2);
    if (stepMode) stepMode.classList.toggle('on', !hero);
    if (stepHero) stepHero.classList.toggle('on', hero);
    if (selectWrap) {
      selectWrap.classList.toggle('hero-mode', hero);
      // 320×568 上英雄页比一屏略高，切换时回到顶部，别停在半截
      selectWrap.scrollTop = 0;
    }
    if (navigator.vibrate) navigator.vibrate(5);
  }

  // ---- 阵亡观战：拖动画面 / 拖小地图取景框 ----
  // 活着的时候不动，避免和摇杆 / 技能拖拽抢手势。
  var camDragId = null, camLastX = 0, camLastY = 0;
  var mapDragId = null;

  // 小地图在 C++ UI 层是 (12,MINIMAP_Y,w,h) 的 view 坐标，这里换算成屏幕像素
  function minimapBox() {
    var viewH = ch / SCALE;
    var mh = Math.min(viewH * 0.30, 300);
    var ww = (M && M._vr_world_w) ? M._vr_world_w() : 1900;
    var wh = (M && M._vr_world_h) ? M._vr_world_h() : 6000;
    var mw = mh * (ww / wh);
    return {
      x: 12 * SCALE, y: MINIMAP_Y * SCALE, w: mw * SCALE, h: mh * SCALE,
      vw: mw, vh: mh, ww: ww, wh: wh
    };
  }
  function mapJump(e) {
    if (!M) return;
    var b = minimapBox();
    var fx = (e.clientX - b.x) / Math.max(1, b.w);
    var fy = (e.clientY - b.y) / Math.max(1, b.h);
    fx = Math.max(0, Math.min(1, fx));
    fy = Math.max(0, Math.min(1, fy));
    var flip = M._vr_debug(20) > 0.5;
    var wx = flip ? (1 - fx) * b.ww : fx * b.ww;
    var wy = flip ? (1 - fy) * b.wh : fy * b.wh;
    if (M._vr_cam_to) M._vr_cam_to(wx, wy);
  }

  cv.addEventListener('pointerdown', function (e) {
    if (!M) return;
    var hh = hud();
    if (!hh || hh[H.RESPAWN] <= 0.05) return;
    // 先判小地图：点/拖取景框 = 直接跳到那片区域
    var b = minimapBox();
    if (e.clientX >= b.x - 6 && e.clientX <= b.x + b.w + 6 &&
        e.clientY >= b.y - 6 && e.clientY <= b.y + b.h + 6) {
      mapDragId = e.pointerId;
      try { cv.setPointerCapture(e.pointerId); } catch (err) {}
      mapJump(e);
      e.preventDefault();
      return;
    }
    camDragId = e.pointerId;
    camLastX = e.clientX;
    camLastY = e.clientY;
    e.preventDefault();
  });
  cv.addEventListener('pointermove', function (e) {
    if (mapDragId !== null && e.pointerId === mapDragId) {
      mapJump(e);
      e.preventDefault();
      return;
    }
    if (camDragId === null || e.pointerId !== camDragId) return;
    var dx = e.clientX - camLastX;
    var dy = e.clientY - camLastY;
    camLastX = e.clientX;
    camLastY = e.clientY;
    if (M && SCALE > 0) {
      var f = inputFlip();
      M._vr_cam_pan(-dx / SCALE * f, -dy / SCALE * f);
    }
    e.preventDefault();
  });
  var camDragEnd = function (e) {
    if (camDragId !== null && e.pointerId === camDragId) camDragId = null;
    if (mapDragId !== null && e.pointerId === mapDragId) mapDragId = null;
  };
  cv.addEventListener('pointerup', camDragEnd);
  cv.addEventListener('pointercancel', camDragEnd);
  // ---- 开屏动画 ----
  // 动画本身要 2 秒，所以"载入完成"不能立刻把开屏撤掉，否则看起来像闪了一下；
  // 反过来也不能死等 2 秒，模块慢的时候要让它继续等。
  var splash = document.getElementById('splash');
  var splashBar = document.getElementById('splash-bar');
  var splashTip = document.getElementById('splash-tip');
  var splashT0 = (window.performance && performance.now) ? performance.now() : Date.now();
  var splashP = 0, splashReady = false, splashDone = false;

  // 进度条一直在动：模块没就绪时爬向 0.82，就绪后补齐到 1。
  // 之前写成「就绪就直接 return」，结果模块 200ms 就加载完，
  // 进度条从那之后一直是空的，看起来像坏了。
  var splashTimer = setInterval(function () {
    var target = splashReady ? 1.0 : 0.82;
    splashP += (target - splashP) * 0.11 + 0.005;
    if (splashP > 0.995) splashP = 1;
    if (splashBar) splashBar.style.width = (splashP * 100).toFixed(1) + '%';
  }, 90);

  function splashFail(msg) {
    clearInterval(splashTimer);
    if (splashTip) splashTip.textContent = msg;
    if (splashBar) splashBar.style.background = 'linear-gradient(90deg,#FF5A5F,#FFB199)';
  }

  function splashFinish() {
    if (splashDone) return;
    splashDone = true;
    clearInterval(splashTimer);
    if (splashBar) splashBar.style.width = '100%';
    if (splashTip) splashTip.textContent = '进入峡谷';
    setTimeout(function () {
      if (!splash) return;
      splash.classList.add('out');
      setTimeout(function () {
        if (splash && splash.parentNode) splash.parentNode.removeChild(splash);
      }, 820);
    }, 230);
  }

  function splashReadyUp() {
    splashReady = true;
    var now = (window.performance && performance.now) ? performance.now() : Date.now();
    setTimeout(splashFinish, Math.max(0, 2100 - (now - splashT0)));
  }
  var resultBox = document.getElementById('result');

  // ---- 第 2 步：英雄墙（4 列头像格）+ 选中英雄详情 ----
  var SKILL_SLOT = ['技1', '技2', '大招'];

  // 职业筛选：30 个英雄全列出来会有 8 行，先用职业收一收
  var CLASS_ORDER = ['全部', '战士', '坦克', '刺客', '法师', '射手', '辅助'];
  var heroFilter = '全部';
  function applyHeroFilter() {
    Array.prototype.forEach.call(roster.children, function (c) {
      var h = HEROES[+c.dataset.role];
      c.style.display = (heroFilter === '全部' || (h && h.role === heroFilter)) ? '' : 'none';
    });
  }
  function buildClassFilter() {
    var box = document.getElementById('class-filter');
    if (!box) return;
    CLASS_ORDER.forEach(function (name) {
      var b = document.createElement('button');
      b.type = 'button';
      b.className = 'cls-chip' + (name === heroFilter ? ' on' : '');
      b.dataset.cls = name;
      b.textContent = name;
      onTap(b, function () {
        heroFilter = name;
        Array.prototype.forEach.call(box.children, function (c) {
          c.classList.toggle('on', c.dataset.cls === heroFilter);
        });
        applyHeroFilter();
        if (navigator.vibrate) navigator.vibrate(5);
      });
      box.appendChild(b);
    });
  }

  function buildRoster() {
    HEROES.forEach(function (h) {
      var tile = document.createElement('button');
      tile.className = 'hero-tile' + (h.id === selectedRole ? ' on' : '');
      tile.dataset.role = h.id;
      tile.innerHTML =
        '<i class="emblem" style="background:radial-gradient(circle at 35% 28%, ' + h.accent +
          'cc, ' + h.c2 + ' 70%, #0A0F18);color:' + h.accent + ';">' +
          '<svg viewBox="0 0 24 24">' + h.icon + '</svg></i>' +
        '<span class="nm">' + h.name + '</span>';
      onTap(tile, function () { selectHero(h.id); });
      roster.appendChild(tile);
    });
    renderHeroDetail();
    applyHeroFilter();
  }

  function selectHero(id) {
    selectedRole = id | 0;
    Array.prototype.forEach.call(roster.children, function (c) {
      c.classList.toggle('on', +c.dataset.role === selectedRole);
    });
    renderHeroDetail();
    applySkillLabels();
    if (navigator.vibrate) navigator.vibrate(6);
  }

  // 详情卡：名字 / 定位 / 标签 / 一句话描述 / 三个技能
  function renderHeroDetail() {
    var h = HEROES[selectedRole];
    if (!h || !heroDetail) return;
    var tags = h.tags.map(function (t) { return '<span>' + t + '</span>'; }).join('');
    var skills = h.skills.map(function (s, i) {
      return '<button type="button" class="hd-skill" data-i="' + i + '">' +
               '<i><svg viewBox="0 0 24 24">' + h.skillIcons[i] + '</svg></i>' +
               '<b>' + s + '</b><em>' + (SKILL_SLOT[i] || '') + '</em>' +
             '</button>';
    }).join('');
    heroDetail.innerHTML =
      '<div class="hd-top">' +
        '<i class="hd-emblem" style="background:radial-gradient(circle at 35% 28%, ' + h.accent +
          'cc, ' + h.c2 + ' 74%, #0A0F18);">' +
          '<svg viewBox="0 0 24 24">' + h.icon + '</svg></i>' +
        '<div class="hd-main">' +
          '<div class="hd-name">' + h.name + '<em>' + h.role + '</em></div>' +
          '<div class="hd-tags">' + tags + '</div>' +
        '</div>' +
      '</div>' +
      '<p class="hd-desc">' + h.desc + '</p>' +
      '<div class="hd-skills">' + skills + '</div>';

    // 三张技能卡都能点开看详情（冷却 / 法力 / 伤害 / 解锁等级）
    Array.prototype.forEach.call(heroDetail.querySelectorAll('.hd-skill'), function (b) {
      onTap(b, function () { showSkillInfo(+b.dataset.i); });
    });
  }

  // ---------------------------------------------------------------------------
  //  技能详情：数值从 C++ 的 Config.h 直接读（vr_skill_field），前端不再抄一份
  // ---------------------------------------------------------------------------
  // 与 Config.h 的 SkillKind 顺序一致
  var SKILL_ID = {
    DASH: 0, GUARD: 1, WHIRL: 2, BOLT: 3, BLINK: 4, METEOR: 5, PIERCE: 6,
    FRENZY: 7, RAIN: 8, EXEC: 9, HEAL: 10, CHAIN: 11, BASH: 12, STEALTH: 13, WARCRY: 14
  };
  var SLOT_NAME = ['技1', '技2', '大招'];

  function num(v) { return Math.round(v); }
  function dec(v) { return (Math.round(v * 10) / 10).toFixed(1); }

  function readSkill(role, idx) {
    var f = function (i) { return (M && M._vr_skill_field) ? M._vr_skill_field(role, idx, i) : 0; };
    return {
      kind: f(0) | 0,
      cd: f(1),
      unlock: f(2) | 0,
      range: f(3),
      radius: f(4),
      damage: f(5),
      per: f(6),
      dur: f(7),
      tick: f(8),
      slow: f(9),
      slowTime: f(10),
      shield: f(11),
      shieldPer: f(12)
    };
  }

  function skillDesc(kind, s) {
    var dmg = num(s.damage) + '（每级 +' + num(s.per) + '）';
    var sh = num(s.shield) + '（每级 +' + num(s.shieldPer) + '）';
    var slow = num(s.slow * 100);
    var slowTxt = slow > 0 ? '，减速 ' + slow + '%（' + dec(s.slowTime) + ' 秒）' : '';
    switch (kind) {
    case SKILL_ID.DASH:
      return '向前突进 ' + num(s.range) + '，对路径上的敌人造成 ' + dmg + ' 伤害' + slowTxt + '。';
    case SKILL_ID.GUARD:
      return '获得 ' + sh + ' 点护盾，持续 ' + dec(s.dur) + ' 秒，护盾期间不吃控制外的打断。';
    case SKILL_ID.WHIRL:
      return '身周 ' + num(s.radius) + ' 范围持续 ' + dec(s.dur) + ' 秒，每 ' +
             dec(Math.max(s.tick, 0.1)) + ' 秒造成 ' + dmg + ' 伤害。';
    case SKILL_ID.BOLT:
      return '向指定方向射出弹道（射程 ' + num(s.range) + '），命中造成 ' + dmg + ' 伤害' + slowTxt + '。';
    case SKILL_ID.BLINK:
      return '向指定方向瞬移 ' + num(s.range) + '，用来切入或拉开身位。';
    case SKILL_ID.METEOR:
      return '在 ' + num(s.range) + ' 内指定落点，' + dec(s.dur) + ' 秒后落下，对 ' +
             num(s.radius) + ' 范围造成 ' + dmg + ' 伤害' + slowTxt + '。';
    case SKILL_ID.PIERCE:
      return '射出穿透弹道，对直线上所有敌人造成 ' + dmg + ' 伤害，射程 ' + num(s.range) + '。';
    case SKILL_ID.FRENZY:
      return dec(s.dur) + ' 秒内提升攻速与移速，用来追击或拉扯。';
    case SKILL_ID.RAIN:
      return '在落点降下箭雨 ' + dec(s.dur) + ' 秒，每 ' + dec(Math.max(s.tick, 0.1)) +
             ' 秒对 ' + num(s.radius) + ' 范围造成 ' + dmg + ' 伤害' + slowTxt + '。';
    case SKILL_ID.EXEC:
      return '斩击 ' + num(s.radius) + ' 内血量最低的敌人，造成 ' + dmg +
             ' 伤害；目标越残血伤害越高（最高 2.2 倍）。';
    case SKILL_ID.HEAL:
      return '为自己与 ' + num(s.radius) + ' 内友军回复 ' + dmg + ' 生命，持续 ' + dec(s.dur) + ' 秒。';
    case SKILL_ID.CHAIN:
      return '向敌人释放连锁闪电，最多弹跳 3 次（每跳伤害递减），每次 ' + dmg +
             ' 伤害' + slowTxt + '。';
    case SKILL_ID.BASH:
      return '对身周 ' + num(s.radius) + ' 敌人造成 ' + dmg + ' 伤害，眩晕 ' +
             dec(s.dur) + ' 秒' + slowTxt + '。';
    case SKILL_ID.STEALTH:
      return '进入潜行 ' + dec(s.dur) + ' 秒：隐身并提升移速，出手不会立刻显形。';
    case SKILL_ID.WARCRY:
      return '为 ' + num(s.radius) + ' 内友军提供 ' + sh + ' 点护盾，并提升攻速与移速 ' +
             dec(s.dur) + ' 秒。';
    default:
      return '';
    }
  }

  function showSkillInfo(idx) {
    if (!M || !M._vr_skill_field) return;
    var hero = HEROES[selectedRole];
    if (!hero || idx < 0 || idx > 2) return;
    var s = readSkill(selectedRole, idx);

    el.skName.textContent = hero.skills[idx];
    el.skSlot.textContent = SLOT_NAME[idx];
    el.skIco.innerHTML = '<svg viewBox="0 0 24 24">' + hero.skillIcons[idx] + '</svg>';
    el.skDesc.textContent = skillDesc(s.kind, s);

    el.skCd.textContent = (s.cd < 10 ? dec(s.cd) : num(s.cd)) + ' 秒';
    var manaPct = (M._vr_skill_mana_pct ? M._vr_skill_mana_pct(idx) : 0);
    el.skMana.textContent = dec(manaPct) + '% 最大法力';

    var hasRange = (s.range > 1 || s.radius > 1);
    el.skRangeCell.style.visibility = hasRange ? 'visible' : 'hidden';
    if (s.range > 1 && s.radius > 1) {
      el.skRange.textContent = '射程 ' + num(s.range) + ' / 范围 ' + num(s.radius);
    } else if (s.range > 1) {
      el.skRange.textContent = '射程 ' + num(s.range);
    } else {
      el.skRange.textContent = '范围 ' + num(s.radius);
    }

    // 局内（已开局）按当前技能等级显示真实数值；选英雄页显示 1 级基础值
    var hh = hud();
    // 用 running（明确的局内标志）而不是 hud()[LV]：选英雄页 LV 是上一局残留值，
    // 会让技能详情显示上一局的 rank 和错误伤害。
    var inMatch = !!running && !!hh;
    var rank = (inMatch && hh[H.SKILL_RANK0 + idx]) ? (hh[H.SKILL_RANK0 + idx] | 0) : 0;
    var effectiveRank = rank > 0 ? rank : 1;
    var rankSteps = effectiveRank - 1;
    var realDmg = s.damage + s.per * rankSteps * 1.35;
    var realShield = s.shield + s.shieldPer * rankSteps * 1.35;
    var amount = '';
    if (s.damage > 0.5) amount = '伤害 ' + num(realDmg) + '（当前 ' + effectiveRank + ' 级）';
    else if (s.shield > 0.5) amount = '护盾 ' + num(realShield) + '（当前 ' + effectiveRank + ' 级）';
    el.skDmgCell.style.visibility = amount ? 'visible' : 'hidden';
    el.skDmg.textContent = amount || '—';

    // 冷却随技能等级递减
    var realCd = s.cd * (1 - 0.045 * rankSteps);
    el.skCd.textContent = (realCd < 10 ? dec(realCd) : num(realCd)) + ' 秒';

    el.skUnlock.textContent = (idx === 2 ? '4 级可加点' : '1 级可加点');
    el.skUnlock.parentNode.classList.toggle('cool', idx === 2);

    showBox(el.skillBox);
  }

  // ---------------------------------------------------------------------------
  //  顶部播报：英雄击杀 / 野怪 / 暴君主宰 / 关卡
  //  C++ 每发生一件事就把 feed 序号 +1，这里只按序号去重，
  //  不重复弹同一条；每条 3 秒后自动淡出，最多同时挂 3 条。
  // ---------------------------------------------------------------------------
  var FEED_CAMPS = ['战狼', '灵鹿', '红BUFF', '蓝BUFF', '双狼', '蜥蜴',
                    '三猪', '河道蟹', '暴君', '主宰', '石甲虫'];
  var FEED_ICONS = {
    hero: '<path d="M5 19L19 5"/><path d="M5 5l14 14"/>',
    camp: '<path d="M12 4c3 3 5 5 5 8a5 5 0 11-10 0c0-3 2-5 5-8z"/>',
    boss: '<path d="M4 18l2-9 4 5 2-8 2 8 4-5 2 9z"/>',
    stage: '<path d="M5 4h14v16l-7-4-7 4z"/>'
  };
  var feedSeqSeen = 0;

  function feedTeamCls(team) { return (team | 0) === 0 ? 'blue' : 'red'; }
  function feedHeroName(role) {
    return (role >= 0 && role < HEROES.length) ? HEROES[role].name : '某人';
  }

  function addFeed(html, kind, icoKind) {
    if (!el.feed) return;
    var d = document.createElement('div');
    d.className = 'feed-item ' + kind;
    d.innerHTML = '<i><svg viewBox="0 0 24 24">' + FEED_ICONS[icoKind || kind] + '</svg></i>' + html;
    el.feed.appendChild(d);
    while (el.feed.children.length > 3) el.feed.removeChild(el.feed.firstChild);
    setTimeout(function () {
      d.classList.add('out');
      setTimeout(function () { if (d.parentNode) d.parentNode.removeChild(d); }, 380);
    }, 3000);
  }

  function updateFeed(h) {
    var seq = Math.round(h[H.FEED_SEQ] || 0);   // 0 = 还没有任何播报
    if (seq === feedSeqSeen) return;
    feedSeqSeen = seq;
    if (seq <= 0) return;

    // 注意：不能用 `x || 默认值`——0 是合法值（0 号英雄、战狼营地、蓝方），
    // 用 || 会把 0 当成空值，播报里的英雄名会变成"某人"。
    function fi(idx, dflt) {
      var v = h[idx];
      return (typeof v === 'number' && isFinite(v)) ? Math.round(v) : dflt;
    }
    var type   = fi(H.FEED_TYPE, 0);
    var actor  = fi(H.FEED_ACTOR, -1);
    var aTeam  = fi(H.FEED_ACTOR_TEAM, 0);
    var victim = fi(H.FEED_VICTIM, -1);
    var vTeam  = fi(H.FEED_VICTIM_TEAM, 1);
    var camp   = fi(H.FEED_CAMP, -1);
    var value  = fi(H.FEED_VALUE, 0);

    if (type === 1) {
      // 英雄击杀：我方蓝、敌方红，和 HUD 配色一致
      if (actor >= 0) {
        addFeed('<b class="' + feedTeamCls(aTeam) + '">' + feedHeroName(actor) + '</b>' +
                '<span class="dim">击败</span>' +
                '<b class="' + feedTeamCls(vTeam) + '">' + feedHeroName(victim) + '</b>',
                'hero', 'hero');
      } else if (victim >= 0) {
        addFeed('<b class="' + feedTeamCls(vTeam) + '">' + feedHeroName(victim) + '</b>' +
                '<span class="dim">被击败</span>', 'hero', 'hero');
      }
    } else if (type === 2) {
      var nm = (camp >= 0 && camp < FEED_CAMPS.length) ? FEED_CAMPS[camp] : '野怪';
      addFeed('<b class="' + feedTeamCls(aTeam) + '">' + feedHeroName(actor) + '</b>' +
              '<span class="dim">击杀</span><span class="gold">' + nm + '</span>' +
              (value > 0 ? '<span class="dim">+' + value + '</span>' : ''),
              'camp', 'camp');
    } else if (type === 3) {
      var bn = (camp === 9) ? '主宰' : '暴君';
      addFeed('<b class="' + feedTeamCls(aTeam) + '">' + feedHeroName(actor) + '</b>' +
              '<span class="dim">击杀</span><span class="gold">' + bn + '</span>' +
              '<span class="dim">· 全队增益</span>', 'boss', 'boss');
    } else if (type === 4) {
      var boss = camp === 1;
      addFeed('<span class="gold">第 ' + value + ' 关</span>' +
              '<span class="dim">' + (boss ? '首领来袭' : '开战') + '</span>',
              'stage', 'stage');
    }
  }

  // ---------------------------------------------------------------------------
  //  全部英雄属性总览：数值直接读 Config.h（vr_role_field），前端不抄一份
  // ---------------------------------------------------------------------------
  var STAT_CLASS = [['战士', 'w'], ['坦克', 't'], ['刺客', 'a'],
                    ['法师', 'm'], ['射手', 's'], ['辅助', 'p']];

  function buildAllStats() {
    if (!el.allStatsTable) return;
    if (!M || !M._vr_hero_stat) return;
    // 只列"这一局真正在场上的人"：玩家 → 队友 → 敌方。
    // 数值取 C++ 的实时值，等级成长 / 装备 / 红蓝 buff / 暴君增益都已算进去。
    var n = M._vr_hero_count ? (M._vr_hero_count() | 0) : 0;
    if (n <= 0) {
      el.allStatsTable.innerHTML = '<tr><td class="nm">本局还没有英雄</td></tr>';
      return;
    }
    var CLS_KEY = { '战士': 'w', '坦克': 't', '刺客': 'a', '法师': 'm', '射手': 's', '辅助': 'p' };
    // 生命 / 法力只写一个数（以前写成 当前/上限，斜杠两遍太啰嗦）；
    // 防御单独两列，和物攻法强一起看才知道这个英雄"耐不耐打"。
    var rows = '<tr><th>英雄</th><th>阵营</th><th>职业</th><th>级</th><th>生命</th>' +
               '<th>物防</th><th>法防</th><th>物攻</th><th>法强</th><th>攻速</th>' +
               '<th>射程</th><th>移速</th><th>法力</th></tr>';
    for (var i = 0; i < n; ++i) {
      var f = function (k) { return M._vr_hero_stat(i, k); };
      var role = Math.round(f(1));
      var hero = HEROES[role] || HEROES[0];
      var team = Math.round(f(0));
      var lv = Math.round(f(2));
      var hp = Math.round(f(4));
      var armor = Math.round(f(26));
      var mres = Math.round(f(27));
      var atk = Math.round(f(5));
      var magic = Math.round(f(13));
      var spd = f(6);
      var range = Math.round(f(7));
      var move = Math.round(f(8));
      var mana = Math.round(f(10));
      rows += '<tr class="' + (i === 0 ? 'me' : (team === (netOnline && !netIsHost ? 1 : 0) ? 'ally' : 'foe')) + '">' +
              '<td class="nm">' + hero.name + '</td>' +
              '<td><span class="side ' + (team === 0 ? 'b' : 'r') + '">' + (team === 0 ? '蓝' : '红') + '</span></td>' +
              '<td><span class="cls ' + (CLS_KEY[hero.role] || '') + '">' + hero.role + '</span></td>' +
              '<td>' + lv + '</td>' +
              '<td>' + hp + '</td>' +
              '<td>' + armor + '</td>' +
              '<td>' + mres + '</td>' +
              '<td>' + atk + '</td>' +
              '<td>' + magic + '</td>' +
              '<td>' + spd.toFixed(2) + '</td>' +
              '<td>' + range + '</td>' +
              '<td>' + move + '</td>' +
              '<td>' + mana + '</td></tr>';
    }
    el.allStatsTable.innerHTML = rows;
  }

  function applySkillLabels() {
    var h = HEROES[selectedRole];
    for (var i = 0; i < 3; i++) {
      var btn = el.sk[i];
      btn.querySelector('.nm').textContent = h.skills[i];
      btn.querySelector('.ico').innerHTML = h.skillIcons[i];
      btn.style.setProperty('--c1', h.c1);
      btn.style.setProperty('--c2', h.c2);
      btn.style.setProperty('--res', 0);
      btn.classList.remove('cooling', 'locked', 'full');
    }
  }

  function startMatch() {
    audio();

    // 手机端进入全屏，把地址栏占掉的视野拿回来
    try {
      if (window.matchMedia && window.matchMedia('(pointer: coarse)').matches) {
        var root = document.documentElement;
        if (root.requestFullscreen) {
          var p = root.requestFullscreen({ navigationUI: 'hide' });
          if (p && p.catch) p.catch(function () {});
        }
      }
    } catch (err) { /* 不支持全屏就算了 */ }
    resultShown = false;
    resultTimer = 0;
    lastWave = 0;
    lastRedTower = -1;
    lastBlueTower = -1;
    lastKills = 0;
    lastDeaths = 0;
    lastLevel = 1;
    lastHunt = 0;
    lastCd = -1;
    lastRecallDone = 0;
    lastEnemyRole = -1;
    lastTargetMode = 0;
    lastMode = -1;
    lastTeamN = -1; lastFoeN = -1;
    lastWaveNo = -1;
    applyHeroIdentity();
    applySummonIdentity();
    applyTargetMode(0, false);
    el.heal.classList.remove('cooling');
    if (el.summonBtn) el.summonBtn.classList.remove('cooling');
    el.recall.classList.remove('cooling', 'channeling');
    el.banner.className = 'banner';
    el.cd.classList.remove('on', 'go');
    resultBox.classList.remove('show');
    shopOpen = false;
    hideBox(el.shopBox);
    // 每局重新抽一组推荐装，别把上一局买剩下的推荐带进来
    quickRecId = null;
    lastQuickRec = '';
    lastShopOwned = '';
    lastShopRows = '';
    lastShopRec = '';

    resize();
    if (M) M._vr_set_summon(summonId);      // 先告诉 C++ 选的哪个召唤师技能
    M._vr_start_mode(selectedRole, selectedMode);

    // 调试用：?fast=20 可以瞬间模拟 20 秒对局，方便截图核对画面
    var fm = /[?&]fast=([\d.]+)/.exec(location.search);
    if (fm) {
      var steps = Math.min(36000, Math.round(parseFloat(fm[1]) * 60));
      // 调试机器人：按坐标行动，而不是按固定时间（否则加入倒计时后会走错位置）
      var stopY = -100.0;
      var sm = /[?&]stop=(-?[\d.]+)/.exec(location.search);
      if (sm) stopY = parseFloat(sm[1]);
      else if (!/[?&]push=1/.test(location.search)) stopY = 2200.0;

      var hv = hud();
      for (var s = 0; s < steps; s++) {
        // 残血先撤退 + 交恢复，模拟一个会自保的玩家（否则会一直送）
        var pct = (hv && hv[1] > 0) ? hv[0] / hv[1] : 1;
        if (pct < 0.5) M._vr_heal();
        var py = M._vr_debug(1);
        // 靠近敌方塔时切"推塔"优先级，平时切回自动（先打英雄）
        M._vr_target_mode(py < 1500.0 ? 1 : 0);
        var moving = pct < 0.22 ? 1 : (py > stopY ? -1 : 0);
        M._vr_move(0, moving);
        if (s % 90 === 0) M._vr_skill(1);
        if (s % 150 === 0) M._vr_skill(2);
        M._vr_update(1 / 60);
      }
      M._vr_move(0, 0);
      M._vr_sfx_clear();
    }

    scrSelect.classList.remove('active');
    scrGame.classList.add('active');
    running = true;
    lastTs = 0;
    requestAnimationFrame(loop);
  }


  // ===========================================================================
  //  联机（同源 HTTPS 中转）
  //
  //  开房方跑权威模拟（World 的 Host 角色），把 float 快照发给对方；加入方跑
  //  Guest 角色，只回放快照、上传自己的输入。双方只需约定同一个 6 位房间码，
  //  所有消息经本站 /api/net 转发：不同 WiFi、手机流量、严格 NAT 都能连，
  //  不再依赖 STUN / TURN（公共 TURN 在国内网络基本不可达）。
  // ===========================================================================
  // 线上网关给首页下发 __wb_rsc cookie；顺带把 sharecode 也带上更保险。
  var SHARE_Q = (function () {
    var m = /[?&]sharecode=([A-Za-z0-9_-]+)/.exec(location.search);
    return m ? 'sharecode=' + encodeURIComponent(m[1]) : '';
  }());
  function apiUrl(p, extra) {
    var parts = [];
    if (SHARE_Q) parts.push(SHARE_Q);
    if (extra) parts.push(extra);
    return p + (parts.length ? '?' + parts.join('&') : '');
  }
  // 托管网关偶尔吐「链接不完整」HTML 403（不是游戏服务），重新取一次首页
  // 就能把 __wb_rsc 分享态 cookie 刷新回来。带 1.5s 节流，别每包都拉首页。
  var netShareRefreshAt = 0;
  function refreshShareCookie() {
    var now = Date.now();
    if (now - netShareRefreshAt < 1500) return;
    netShareRefreshAt = now;
    fetch(location.pathname + location.search,
          { cache: 'no-store', credentials: 'same-origin' }).catch(function () {});
  }

  function apiPost(p, obj, timeoutMs) {
    // 手机切网 / 网关挂起时，fetch 可能几秒都不返回。没有超时的话
    // 主机那个"在途快照"计数会永远减不回去，最后彻底停发（客机画面冻结）。
    var ctrl = (typeof AbortController !== 'undefined') ? new AbortController() : null;
    var timer = null;
    if (ctrl) {
      timer = setTimeout(function () {
        try { ctrl.abort(); } catch (e) { /* 忽略 */ }
      }, timeoutMs || 6000);
    }
    var req = {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(obj),
      cache: 'no-store',
      signal: ctrl ? ctrl.signal : undefined
    };
    function once() {
      return fetch(apiUrl(p), req).then(function (r) {
        return r.text().then(function (txt) {
          var o = null;
          try { o = JSON.parse(txt); } catch (e) { /* 网关 HTML 错误页 */ }
          // 游戏服务自己回的 {ok:false}（房间不存在 / 服务重启）要原样交给
          // 上层处理，不能当网络错误抛掉，否则"错误房间码"就没提示了。
          if (o && typeof o.ok === 'boolean') return o;
          if (r.ok) return o || {};
          var err = new Error('post http ' + r.status);
          err.status = r.status;
          err.fromApp = false;
          throw err;
        });
      });
    }
    var result = once();
    // 只有快照 / 输入这类可重发的消息才重试；join/leave 重试会重复建/退房。
    // 网关 HTML 403 之前被 r.json() 抛错、又被 send() 吞成"成功"，
    // 主机以为发了 137 包、客机其实一包没收到，正是线上 3v3 冻结的根因。
    if (p === '/api/net/send') {
      result = result.catch(function (err) {
        if (err && err.status && !err.fromApp) {
          refreshShareCookie();
          return once();
        }
        throw err;
      });
    }
    return result.then(function (o) { if (timer) clearTimeout(timer); return o; },
                       function (err) { if (timer) clearTimeout(timer); throw err; });
  }

  // 与 C++ buildSnapshot 的 v3 布局一致；两端不一致时宁可拒绝开局并提示刷新，
  // 也不要出现"连上了但一个人不动 / 画面乱闪"的静默故障。
  // v4：红方 180° 镜像视角 + 两个闪现范围的视野过滤（快照布局未变，
  // 但两端版本不一致会一个往上走、一个往下走，所以必须在 hello 阶段挡住）
  // v5：快照二进制前加 4 字节序号，允许 3 个在途并按序丢弃旧包（抗高延迟）
  // v6：联机支持 3v3 / 5v5，房主选的模式随 hello 下发
  // v7：大地图 / 主宰暴君 / 可穿越墙体，快照尾部追加播报字段
  var NET_VERSION = 10;  // v10：英雄扩展区追加三个技能加点等级
  var netDC = null, netIsHost = false, netConnected = false, netStarted = false;
  var netMyRole = 0, netPeerRole = 0, netPeerSummon = 10;
  // 联机模式：0=1v1 1=3v3 2=5v5。房主在面板里选，客机从 hello 里拿。
  var netMyMode = 0, netPeerMode = 0;
  // 主机快照间隔：单位越多包越大，5v5 降到 12.5Hz 省流量，插值会按实测间隔自适应
  var netSnapMs = 50;
  var netMaxPending = 3;   // 在途快照上限：5v5 包大，允许 4 个以维持帧率
  var netPendingAt = 0;    // 上一次"在途计数增加"的时间（卡死时用来兜底复位）
  var netPollTimer = null, netLinkTimer = null, netBusy = false, netBusyAt = 0;
  var netPollGen = 0;                      // 轮询代次：看门狗 / 超时重拉时只让最新一轮续链
  var netPollFails = 0;                     // 连续 403 次数（房间被回收 / 服务重启）
  var netStallFails = 0;                    // 连续网络超时 / 网关异常次数
  var netSimTimer = null, netSimLast = 0;   // 主机模拟兜底（rAF 被节流时才接管）
  var netSimRafAt = 0;                       // 最近一次由 rAF 推进模拟的时间
  var netPending = 0;                       // 主机：在途快照数（最多 3 个，靠序号去乱序）
  var netRoom = { code: '', side: '', token: '', after: 0 };

  // 只读探针：联机自检用它区分「房间被清」「轮询卡住」「网关报错」三种断流，
  // 不改动任何状态，也不暴露给游戏 UI。
  window.__netDebug = function () {
    return {
      code: netRoom.code, after: netRoom.after, busy: netBusy,
      busyAge: netBusy ? (Date.now() - netBusyAt) : 0,
      gen: netPollGen, fails: netPollFails,
      connected: netConnected, started: netStarted, online: netOnline,
      ws: netWsReady, wsFails: netWsFails, wsOpen: window.__wsOpen || 0,
      wsClose: window.__wsClose || 0, wsDead: window.__wsDead || 0,
      rtt: Math.round(netRtt),
      lastSeq: netLastSeq, timer: !!netLinkTimer,
      poll: window.__pollN || 0, pollErr: window.__pollErr || 0,
      stalls: netStallFails,
      httpErr: window.__pollHttpErr || 0, lastHttp: window.__pollLastHttp || 0,
      lastFromApp: window.__pollLastFromApp || 0
    };
  };

  var onlineBox = document.getElementById('online');
  var hostCodeEl = document.getElementById('host-code');
  var hostStatusEl = document.getElementById('host-status');
  var joinStatusEl = document.getElementById('join-status');

  function setNetStatus(el, text, cls) {
    el.textContent = text;
    el.className = 'conn-status ' + (cls || '');
  }
  function statusEl() { return netIsHost ? hostStatusEl : joinStatusEl; }

  function fallbackCopy(text, done) {
    var ta = document.createElement('textarea');
    ta.value = text; ta.style.position = 'fixed'; ta.style.opacity = '0';
    document.body.appendChild(ta); ta.select();
    try { document.execCommand('copy'); done(); } catch (e) { toast('复制失败，请长按手动复制'); }
    document.body.removeChild(ta);
  }
  function copyText(text, msg) {
    var done = function () { toast(msg); };
    if (navigator.clipboard && navigator.clipboard.writeText) {
      navigator.clipboard.writeText(text).then(done, function () { fallbackCopy(text, done); });
    } else fallbackCopy(text, done);
  }
  function copyRoomCode() {
    if (hostCodeEl.dataset.full) copyText(hostCodeEl.dataset.full, '房间码已复制');
  }

  // 填充两个英雄下拉
  function fillOnlineRoles() {
    var hostSel = document.getElementById('on-host-role');
    var joinSel = document.getElementById('on-join-role');
    var opts = HEROES.map(function (h) {
      return '<option value="' + h.id + '">' + h.name + ' · ' + h.role + '</option>';
    }).join('');
    hostSel.innerHTML = opts;
    joinSel.innerHTML = opts;
    hostSel.value = selectedRole;
    joinSel.value = selectedRole;
  }

  // ---- 中转通道：netDC.send 走 POST，收包走 55ms 轮询 ----
  function b64ToBuf(s) {
    var bin = atob(s), buf = new ArrayBuffer(bin.length), u = new Uint8Array(buf);
    for (var i = 0; i < bin.length; i++) u[i] = bin.charCodeAt(i);
    return buf;
  }
  function makeNetDC() {
    return {
      send: function (data) {
        // 二进制快照不再提前转 base64：WS 通道直接发二进制帧
        // （省掉每包 ~9KB 的字符串垃圾和 33% 体积），只有兜底 POST 才编码。
        if (typeof data === 'string') return netSendRaw({ k: 's', v: data });
        return netSendRaw({ k: 'b', buf: data });
      }
    };
  }

  // ---- 传输层：WebSocket 优先，长轮询兜底 ----
  function netSendRaw(m) {
    if (netWsReady && netWs && netWs.readyState === 1 && netWs.bufferedAmount < 512 * 1024) {
      try {
        if (m.k === 'b') netWs.send(m.buf);
        else netWs.send(JSON.stringify({ m: { k: m.k, v: m.v } }));
        return Promise.resolve(true);
      } catch (e) { /* 发送失败就退回 POST */ }
    }
    var msg = m;
    if (m.k === 'b') {
      var bytes = new Uint8Array(m.buf), bin = '';
      for (var i = 0; i < bytes.length; i++) bin += String.fromCharCode(bytes[i]);
      msg = { k: 'b', v: btoa(bin) };
    }
    return apiPost('/api/net/send', {
      code: netRoom.code, side: netRoom.side, token: netRoom.token, m: msg
    }).then(function (o) {
      // 失败要如实回报：以前无论 HTTP 403 / 超时都 resolve(true)，
      // 主机统计里 137 包"成功"其实一包都没进房间。
      return !!(o && o.ok !== false);
    }, function () { return false; });
  }

  // 快照序号：主机在二进制前面加 4 字节递增号。这样允许 2~3 个快照同时在途
  // （手机流量 RTT 高时也能维持十几 Hz），客机按序号丢掉迟到的旧包即可。
  var netSnapSeq = 0;      // 主机：已发出的快照号
  var netLastSeq = 0;      // 客机：已应用的快照号

  // 快照缓冲复用：以前每收到一包都 _malloc/_free 一次，手机上会带来
  // 额外的堆分配与 GC 抖动；这里一次分配 64KB 反复用。
  var netSnapPtr = 0, netSnapCap = 0;
  function applySnapshotBuffer(buf) {
    var f = new Float32Array(buf);
    var bytes = f.length * 4;
    if (netSnapPtr === 0 || netSnapCap < bytes) {
      if (netSnapPtr) { try { M._free(netSnapPtr); } catch (e) {} }
      netSnapCap = Math.max(64 * 1024, bytes * 2);
      netSnapPtr = M._malloc(netSnapCap);
    }
    M.HEAPF32.set(f, netSnapPtr / 4);
    M._vr_snapshot_apply(netSnapPtr, f.length);
    window.__snapN = (window.__snapN || 0) + 1;   // 诊断用：已应用的快照数
  }

  // 连续拿不到有效响应时明确断线，而不是让客机永远停在最后一帧快照上。
  function netRoomLost() {
    netPollFails = 0;
    var inMatch = netStarted;
    leaveRoom();
    netConnected = false;
    var tip = '联机连接中断（房间失效或网络异常），请重新创建 / 加入';
    setNetStatus(hostStatusEl, tip, 'err');
    setNetStatus(joinStatusEl, tip, 'err');
    toast('联机已断开，请重新开房');
    if (inMatch) setTimeout(backToMenu, 1200);
  }

  // ---------------------------------------------------------------------------
  //  WebSocket：同一套房间码 / 令牌，握手成功就由它接管收包与发包。
  //  托管网关不支持 Upgrade、或者中途断线时，自动回退长轮询，一局不会断。
  // ---------------------------------------------------------------------------
  var netWs = null, netWsReady = false, netWsFails = 0, netWsTimer = null, netWsPingTimer = null;
  var netWsLastMsg = 0;
  // RTT：WS 心跳往返，平滑后显示在顶部中间（顺便给排障看）
  var netRtt = 0, netRttAt = 0;

  function netWsUrl() {
    var proto = (location.protocol === 'https:') ? 'wss:' : 'ws:';
    return proto + '//' + location.host + '/api/ws' +
      '?code=' + encodeURIComponent(netRoom.code) +
      '&side=' + encodeURIComponent(netRoom.side) +
      '&token=' + encodeURIComponent(netRoom.token) +
      '&after=' + (netRoom.after | 0);
  }
  function netWsSchedule(ms) {
    if (netWsTimer) clearTimeout(netWsTimer);
    netWsTimer = setTimeout(function () { netWsTimer = null; netWsOpen(); }, ms);
  }
  function netWsStop() {
    netWsReady = false;
    if (netWsPingTimer) { clearInterval(netWsPingTimer); netWsPingTimer = null; }
    if (netWsTimer) { clearTimeout(netWsTimer); netWsTimer = null; }
    var ws = netWs;
    netWs = null;
    if (ws) { try { ws.onclose = null; ws.close(); } catch (e) {} }
  }
  function netWsOpen() {
    if (!netRoom.code || netWs) return;
    if (typeof WebSocket === 'undefined') return;
    // 排障开关：?nws=1 强制走长轮询，用来验证兜底链路
    if (/[?&]nws=1/.test(location.search)) return;
    // 连续失败 4 次就先歇 30 秒：网关不支持 Upgrade 时别把流量耗在握手重试上
    if (netWsFails >= 4) { netWsSchedule(30000); return; }
    var ws;
    try { ws = new WebSocket(netWsUrl()); } catch (e) { netWsFails++; netWsSchedule(2000); return; }
    netWs = ws;
    ws.onopen = function () {
      if (netWs !== ws) return;
      netWsReady = true;
      netWsFails = 0;
      window.__wsOpen = (window.__wsOpen || 0) + 1;
      // WS 接管收包：停掉长轮询，并作废在途的那一轮（它回来也不会再续链）
      netPollGen++;
      netBusy = false;
      if (netLinkTimer) { clearInterval(netLinkTimer); netLinkTimer = null; }
      if (netWsPingTimer) clearInterval(netWsPingTimer);
      // 2s 一次自检：20s 发一次心跳；对局中 6s 收不到任何包就认为这条
      // WS 已经是"死连接"（手机切网 / 进后台被系统掐），主动关掉让它回退长轮询。
      netWsLastMsg = Date.now();
      var tick = 0;
      netWsPingTimer = setInterval(function () {
        if (!netWsReady || !netWs || netWs.readyState !== 1) return;
        tick++;
        if (netStarted && Date.now() - netWsLastMsg > 3500) {
          window.__wsDead = (window.__wsDead || 0) + 1;
          try { netWs.close(); } catch (e) {}
          return;
        }
        if (tick % 2 === 0) {   // 4s 一次：够算 RTT，又不浪费流量
          try { netWs.send(JSON.stringify({ t: 'ping', ts: Date.now() })); } catch (e) { /* onclose 兜底 */ }
        }
      }, 2000);
    };
    ws.binaryType = 'arraybuffer';
    ws.onmessage = function (ev) {
      netWsLastMsg = Date.now();
      if (typeof ev.data === 'string') {
        var o = null;
        try { o = JSON.parse(ev.data); } catch (e) { return; }
        if (!o) return;
        if (o.t === 'pong') {
          if (o.ts) {
            var rtt = Date.now() - o.ts;
            if (rtt >= 0 && rtt < 5000) {
              netRtt = netRtt > 0 ? (netRtt * 0.7 + rtt * 0.3) : rtt;
              netRttAt = Date.now();
            }
          }
          return;
        }
        if (o.t === 'm' && o.m) netApplyMsgs([o.m]);
        return;
      }
      // 二进制帧：首字节 1 = 快照，后面是 4 字节序号 + 浮点快照
      if (!(ev.data instanceof ArrayBuffer) || ev.data.byteLength < 6) return;
      window.__snapBytes = ev.data.byteLength - 1;
      var body = ev.data.slice(1);
      var seq = new DataView(body).getUint32(0);
      if (netIsHost || !M || seq <= netLastSeq) return;
      netLastSeq = seq;
      // 计数由 applySnapshotBuffer 统一 +1，这里不要重复累加
      applySnapshotBuffer(body.slice(4));
    };
    ws.onclose = function () {
      if (netWs !== ws) return;
      netWs = null;
      netWsReady = false;
      if (netWsPingTimer) { clearInterval(netWsPingTimer); netWsPingTimer = null; }
      window.__wsClose = (window.__wsClose || 0) + 1;
      if (!netRoom.code) return;
      // 先回长轮询保证这一局不断流，后台继续尝试 WS
      startNetLink();
      netWsFails++;
      netWsSchedule(Math.min(15000, 1200 * netWsFails));
    };
    ws.onerror = function () { try { ws.close(); } catch (e) {} };
  }

  // 从后台回到前台：手机切网 / 锁屏后那条 WS 多半已经是半死状态，
  // 迟迟等不到 close 就会白卡好几秒，这里直接判死回退长轮询。
  document.addEventListener('visibilitychange', function () {
    if (document.visibilityState !== 'visible') return;
    if (!netWsReady || !netStarted) return;
    if (Date.now() - netWsLastMsg > 2000) {
      window.__wsDead = (window.__wsDead || 0) + 1;
      try { if (netWs) netWs.close(); } catch (e) {}
    }
  });

  // 一条消息列表（长轮询 / WebSocket 共用）：文本立刻处理，
  // 二进制只解序号最大的一包，中间过期包直接丢。
  function netApplyMsgs(list) {
    if (!list || !list.length) return;
    window.__msgN = (window.__msgN || 0) + list.length;
    var bins = [];
    for (var i = 0; i < list.length; i++) {
      if (list[i].k === 'b') bins.push(list[i].v);
      else if (list[i].k === 's') handleNetMessage(list[i].v);
    }
    var bestSeq = -1, bestSnap = null;
    for (var j = Math.max(0, bins.length - 4); j < bins.length; j++) {
      var raw = b64ToBuf(bins[j]);
      var seq = raw.byteLength >= 4 ? new DataView(raw).getUint32(0) : 0;
      if (seq > bestSeq) { bestSeq = seq; bestSnap = raw; }
    }
    // 诊断：单包字节数，用来判断要不要提高快照频率 / 改二进制传输
    if (bins.length) window.__snapBytes = Math.round(bins[bins.length - 1].length * 0.75);
    if (bestSnap !== null && bestSeq > netLastSeq && !netIsHost && M) {
      netLastSeq = bestSeq;                    // 迟到的旧包直接丢
      applySnapshotBuffer(bestSnap.slice(4));
    }
  }

  // 长轮询（WebSocket 不可用时的兜底）：服务端没消息就挂起（最多 500ms），
  // 有消息立刻回。拿到响应后马上接下一轮，不再用 55ms 定时器空转 ——
  // 那是客机每帧多出来的半拍延迟，也是"手感发飘"的主要来源。
  function netLinkPoll() {
    if (!netRoom.code || netBusy || netWsReady) return;
    netBusy = true;
    netBusyAt = Date.now();
    var gen = ++netPollGen;
    var q = 'code=' + encodeURIComponent(netRoom.code) +
            '&side=' + encodeURIComponent(netRoom.side) +
            '&token=' + encodeURIComponent(netRoom.token) +
            '&after=' + netRoom.after +
            '&wait=500';
    // 长轮询本身也要超时：网关把请求挂死时，裸 fetch 永远不 settle，
    // netBusy 只能靠被浏览器节流的 setInterval 看门狗救，切后台就会整局收不到快照。
    // 1400ms > 服务端 wait=500 + 手机流量 RTT，但小于看门狗的 2000ms。
    var ctrl = (typeof AbortController !== 'undefined') ? new AbortController() : null;
    var pt = ctrl ? setTimeout(function () {
      try { ctrl.abort(); } catch (e) { /* 忽略 */ }
    }, 1400) : null;
    function settle() {
      if (pt) { clearTimeout(pt); pt = null; }
      if (gen !== netPollGen) return false;   // 已有更新的轮询在跑，旧包不许碰 netBusy / 不许再续链
      netBusy = false;
      return true;
    }
    fetch(apiUrl('/api/net/poll', q), {
      cache: 'no-store', signal: ctrl ? ctrl.signal : undefined
    })
      .then(function (r) {
        if (!r.ok) {
          // 403 有两种来源：游戏服务自己返回的 {ok:false}（房间确实没了），
          // 以及网关临时吐的 HTML 错误页（一次网络抖动，不该直接判死）。
          return r.text().then(function (txt) {
            var fromApp = false;
            try {
              var j = JSON.parse(txt);
              fromApp = !!(j && typeof j.ok === 'boolean');
            } catch (e) { /* HTML 错误页 */ }
            var e = new Error('poll http ' + r.status);
            e.status = r.status;
            e.fromApp = fromApp;
            throw e;
          });
        }
        return r.json();
      })
      .then(function (o) {
        if (!settle()) return;
        window.__pollN = (window.__pollN || 0) + 1;
        if (!o || !o.ok) {
          window.__pollErr = (window.__pollErr || 0) + 1;
          // 403 = 房间/令牌不认了（房间只存在服务进程内存里，服务重启就没了）。
          // 不能一直空转，否则客机会永远停在"正在进入对局"的冻结画面。
          netPollFails++;
          if (netPollFails >= 2) { netRoomLost(); return; }
          if (netRoom.code) setTimeout(netLinkPoll, 250);
          return;
        }
        netPollFails = 0;
        netStallFails = 0;
        if (typeof o.next === 'number') netRoom.after = o.next;
        // 长轮询与 WebSocket 共用同一套消费逻辑（文本 + 只取最新快照）
        netApplyMsgs(o.msgs || []);
        // 如果 WS 已经接管，就不再续长轮询链
        if (netRoom.code && !netWsReady) netLinkPoll();
      })
      .catch(function (err) {
        if (!settle()) return;
        window.__pollHttpErr = (window.__pollHttpErr || 0) + 1;
        window.__pollLastHttp = (err && err.status) || 0;
        window.__pollLastFromApp = (err && err.fromApp) ? 1 : 0;
        // 网关偶尔直接吐一个 HTML 错误页 / 请求挂死，旧代码在这里静默重试，
        // 客机看起来就是「收不到快照、整局冻结」而且没有任何提示。
        // 游戏服务明确回 {ok:false, 403/404} 才算房间失效（连续 2 次）；
        // 网关错误页、超时、5xx 只算网络抖动，连续 8 次（约 11 秒）才断线。
        if (err && err.fromApp && (err.status === 403 || err.status === 404)) {
          netPollFails++;
          if (netPollFails >= 2) { netRoomLost(); return; }
        } else {
          netStallFails++;
          if (netStallFails === 2) {
            // 托管网关吐「链接不完整」HTML 403（不是游戏服务）：
            // 刷新分享态 cookie，与 POST 侧重用同一个带节流的入口。
            refreshShareCookie();
          }
          if (netStallFails === 3) toast('联机网络不稳，正在重连…');
          if (netStallFails >= 30) { netRoomLost(); return; }
        }
        // 网关错误页 / 超时按退避重试：手机切网时给几秒恢复窗口，
        // 别因为一两次抖动就把还在进行的对局判死。
        var retryMs = netStallFails > 0 ? Math.min(1000, 200 + netStallFails * 120) : 200;
        if (netRoom.code) setTimeout(netLinkPoll, retryMs);
      });
  }
  function startNetLink() {
    if (netLinkTimer) { clearInterval(netLinkTimer); netLinkTimer = null; }
    netLinkPoll();
    // 看门狗：万一某个长轮询卡死（切后台 / 网络切换），1.5 秒后强制放行，
    // 否则 netBusy 会一直挂住，整局都收不到快照。
    netLinkTimer = setInterval(function () {
      if (!netRoom.code) return;
      if (netBusy && Date.now() - netBusyAt > 2000) {
        netBusy = false;
        netLinkPoll();
      }
    }, 900);
  }
  function leaveRoom() {
    if (netRoom.code && netRoom.token) {
      var b = { code: netRoom.code, side: netRoom.side, token: netRoom.token };
      try {
        if (navigator.sendBeacon) {
          navigator.sendBeacon(apiUrl('/api/net/leave'),
            new Blob([JSON.stringify(b)], { type: 'text/plain;charset=UTF-8' }));
        } else apiPost('/api/net/leave', b).catch(function () {});
      } catch (e) { /* 页面关闭时发不出去无所谓 */ }
    }
    if (netLinkTimer) { clearInterval(netLinkTimer); netLinkTimer = null; }
    if (netPollTimer) { clearInterval(netPollTimer); netPollTimer = null; }
    if (netSimTimer) { clearInterval(netSimTimer); netSimTimer = null; }
    netWsStop();
    netWsFails = 0;
    netSimLast = 0;
    netRoom = { code: '', side: '', token: '', after: 0 };
    netDC = null; netConnected = false; netStarted = false; netBusy = false;
    netPending = 0; netSnapSeq = 0; netLastSeq = 0;
    // 输入队列也要清空：否则上一局没发出去的技能会带到下一局
    netInputBusy = false; netInputPending = null; netInputActions.length = 0;
    netInputLastJson = ''; netInputLastAt = 0;
    netPollGen++; netPollFails = 0; netStallFails = 0;   // 作废所有在途轮询，避免退房后又续上链
    if (netSnapPtr) {
      if (M) { try { M._free(netSnapPtr); } catch (e) {} }
      netSnapPtr = 0; netSnapCap = 0;
    }
  }
  function resetNetPC() { leaveRoom(); }

  function wireDataChannel(dc, isHost) {
    netDC = dc;
    netConnected = true;
    // 配对完成后立刻交换英雄选择
    try {
      netDC.send(JSON.stringify({
        t: 'hello', role: netMyRole, sum: summonId, v: NET_VERSION,
        mode: netIsHost ? netMyMode : 0
      }));
    }
    catch (e) {}
  }
  function onPeerJoined() {
    if (netConnected) return;
    wireDataChannel(makeNetDC(), netIsHost);
    setNetStatus(statusEl(), '对手已加入，正在进入对局…', 'ok');
  }
  function onPeerLeft() {
    netConnected = false;
    setNetStatus(statusEl(), '对手已离开，请重新创建 / 加入房间', 'err');
    toast('对手已离开房间');
  }

  function handleNetMessage(data) {
    if (typeof data === 'string') {
      try {
        var msg = JSON.parse(data);
        if (msg.t === 'peer') {
          onPeerJoined();
        } else if (msg.t === 'left') {
          onPeerLeft();
        } else if (msg.t === 'hello') {
          if (msg.v !== NET_VERSION) {
            netConnected = false;
            setNetStatus(statusEl(), '双方游戏版本不一致，请两端都刷新页面后重新开房', 'err');
            toast('版本不一致，请两端刷新页面');
            return;
          }
          netPeerRole = msg.role | 0;
          netPeerMode = msg.mode | 0;
          if (netPeerMode < 0 || netPeerMode > 2) netPeerMode = 0;
          netPeerSummon = msg.sum | 0;
          if (netPeerSummon < 1 || netPeerSummon > 10) netPeerSummon = 10;
          beginOnlineMatch();
        } else if (msg.t === 'input' && netIsHost) {
          M._vr_remote_input(msg.mx, msg.my, msg.skill, msg.ax, msg.ay, msg.flags, msg.mode);
        }
      } catch (e) { /* 忽略坏包 */ }
      return;
    }
    // 二进制：主机发的快照（float 数组）
    if (!netIsHost && M) applySnapshotBuffer(data);
  }

  function beginOnlineMatch() {
    if (netStarted) return;
    netStarted = true;
    if (M) M._vr_set_summon(summonId);
    if (netIsHost) {
      M._vr_set_guest_summon(netPeerSummon);
      M._vr_start_host(netMyRole, netPeerRole, netMyMode);
      netSnapMs = (netMyMode === 2) ? 78 : (netMyMode === 1) ? 62 : 45;
      netMaxPending = (netMyMode === 2) ? 4 : 3;
    } else {
      M._vr_start_guest(netMyRole, netPeerMode);
    }
    netOnline = true;
    onlineBox.classList.remove('show');
    startOnlineGame();
  }

  function startOnlineGame() {
    // 复用单人开局的前置，但不走单人 startMatch 的 _vr_start_mode
    audio();
    resultShown = false;
    resultTimer = 0;
    lastWave = 0; lastRedTower = -1; lastBlueTower = -1;
    lastKills = 0; lastDeaths = 0; lastLevel = 1; lastHunt = 0; lastCd = -1;
    lastRecallDone = 0; lastEnemyRole = -1; lastTargetMode = 0;
    lastMode = -1; lastTeamN = -1; lastFoeN = -1; lastWaveNo = -1;
    applyHeroIdentity();
    applySummonIdentity();
    applyTargetMode(0, false);
    el.heal.classList.remove('cooling');
    if (el.summonBtn) el.summonBtn.classList.remove('cooling');
    el.recall.classList.remove('cooling', 'channeling');
    el.banner.className = 'banner';
    el.cd.classList.remove('on', 'go');
    resultBox.classList.remove('show');
    quickRecId = null;
    lastQuickRec = '';
    lastShopOwned = '';
    lastShopRows = '';
    lastShopRec = '';
    resize();

    scrSelect.classList.remove('active');
    scrGame.classList.add('active');
    running = true;
    lastTs = 0;

    // 主机：每 50ms 广播一次快照（20Hz）
    if (netIsHost) {
      // 手机切到微信发房间码 / 锁屏时 rAF 会被暂停，只靠 rAF 推进会让
      // 对局时间冻结、快照停发（视频里计时一直停在 00:05）。
      // 用定时器按真实时间差补步，前台后台都保持 60Hz 模拟。
      netSimLast = 0;
      netSimRafAt = 0;
      netSimTimer = setInterval(function () {
        if (!running || !M) return;
        var now = (typeof performance !== 'undefined' && performance.now)
          ? performance.now() : Date.now();
        // 前台 rAF 正在按帧推进：这里只更新基准时间，别重复步进
        if (now - netSimRafAt < 60) { netSimLast = now; return; }
        var d = netSimLast ? Math.min(1.0, (now - netSimLast) / 1000) : 1 / 60;
        netSimLast = now;
        var steps = Math.max(1, Math.min(60, Math.round(d * 60)));
        for (var i = 0; i < steps; i++) M._vr_update(1 / 60);
      }, 33);
      netPollTimer = setInterval(function () {
        if (!netConnected || !M) return;
        // 最多 3 个在途：手机流量 RTT 高时，纯串行会把快照压到 5Hz 以下；
        // 放开到 3 个既能维持十几 Hz，又不会无限堆积（乱序由序号过滤兜底）。
        if (netPending >= netMaxPending) {
          // 兜底：真遇到请求挂死（超时没生效 / 网关半开），2.5 秒后强制复位，
          // 宁可丢两帧也不能让整场对局永远停发快照。
          if (Date.now() - netPendingAt > 2500) netPending = 0;
          return;
        }
        M._vr_snapshot_build();
        var ptr = M._vr_snapshot_ptr();
        var n = M._vr_snapshot_size();
        var f = M.HEAPF32.subarray(ptr / 4, ptr / 4 + n);
        var raw = new ArrayBuffer(4 + n * 4);
        new DataView(raw).setUint32(0, ++netSnapSeq);      // 前 4 字节：快照序号
        new Float32Array(raw, 4).set(f);
        netPending++;
        netPendingAt = Date.now();
        window.__sendTry = (window.__sendTry || 0) + 1;
        try {
          var p = netDC.send(raw);
          if (p && p.then) {
            p.then(function (ok) {
              netPending = Math.max(0, netPending - 1);
              if (ok === false) window.__sendFail = (window.__sendFail || 0) + 1;
              else window.__sendOk = (window.__sendOk || 0) + 1;
            }, function () {
              netPending = Math.max(0, netPending - 1);
              window.__sendFail = (window.__sendFail || 0) + 1;
            });
          } else netPending = Math.max(0, netPending - 1);
        } catch (e) { netPending = Math.max(0, netPending - 1); window.__sendThrow = (window.__sendThrow || 0) + 1; }
      }, netSnapMs);
    } else {
      // 客机：每 40ms 把本地输入发给主机
      netPollTimer = setInterval(function () {
        if (!netConnected || !M) return;
        sendLocalInput();
      }, 40);
    }

    requestAnimationFrame(loop);
  }

  // 客机输入合并发送：以前摇杆每 40ms、每个技能/普攻都单独 POST，
  // 手机流量下一次操作能同时压 5~6 个请求，网关一限流就表现为
  // "拖着摇杆放不出技能"。改成同一条通道最多一个在途请求：
  //   - 方向包只保留最新一份（旧方向过期没意义）
  //   - 技能 / 召唤 / 恢复 / 回城进小队列，绝不丢
  var netInputBusy = false;
  var netInputPending = null;      // { j, act } 只保留最新方向
  var netInputActions = [];        // { j, act } 技能类，最多 4 条
  var netInputLastJson = '';
  var netInputLastAt = 0;

  function netInputFlush() {
    if (netInputBusy || !netConnected || netIsHost || !netDC) return;
    var item = null;
    if (netInputActions.length) item = netInputActions.shift();
    else if (netInputPending !== null) { item = netInputPending; netInputPending = null; }
    if (!item) return;
    netInputBusy = true;
    if (!item.act) { netInputLastJson = item.j; netInputLastAt = Date.now(); }
    function done() {
      netInputBusy = false;
      netInputFlush();          // 队列里还有技能包就立刻接着发
    }
    try {
      var p = netDC.send(item.j);
      if (p && p.then) p.then(done, done); else done();
    } catch (e) { done(); }
  }

  function netSendInput(msg, isAction) {
    if (!netConnected || netIsHost || !netDC) return false;
    var item = { j: JSON.stringify(msg), act: !!isAction };
    if (item.act) {
      // 队列满时明确拒绝（返回 false），调用方据此给"未生效"反馈，
      // 不再静默丢弃玩家的加点 / 技能输入
      if (netInputActions.length >= 12) return false;
      netInputActions.push(item);
    } else {
      // 站桩时方向没变：最多 0.4 秒发一次心跳，省掉大量空请求
      if (item.j === netInputLastJson && Date.now() - netInputLastAt < 400) return true;
      netInputPending = item;
    }
    netInputFlush();
    return true;
  }

  function sendLocalInput() {
    netSendInput({
      t: 'input',
      mx: netJoyX * inputFlip(), my: netJoyY * inputFlip(),
      skill: -1, ax: 0, ay: 0, flags: 0, mode: lastTargetMode
    }, false);
  }

  // 所有 netSendXxx 返回是否真正入队；断线 / 队列满时返回 false，
  // 调用方据此给"未生效"反馈，不再让玩家误以为技能已经放出去。
  function netSendSkill(idx, ax, ay) {
    if (!netConnected || netIsHost || !M) return false;
    return netSendInput({ t: 'input', mx: netJoyX, my: netJoyY, skill: idx, ax: (ax || 0) * inputFlip(), ay: (ay || 0) * inputFlip(),
                flags: 0, mode: lastTargetMode }, true);
  }
  function netSendAction(flags) {
    if (!netConnected || netIsHost || !M) return false;
    return netSendInput({ t: 'input', mx: netJoyX, my: netJoyY, skill: -1, ax: 0, ay: 0,
                flags: flags, mode: lastTargetMode }, true);
  }
  // 技能加点上行：flags bit4（16）+ skill 字段 = 要加的技能下标
  function netSendSkillUpgrade(idx) {
    if (!netConnected || netIsHost || !M) return false;
    return netSendInput({ t: 'input', mx: netJoyX, my: netJoyY, skill: idx, ax: 0, ay: 0,
                flags: 16, mode: lastTargetMode }, true);
  }
  // 商店买/卖上行：flags bit5=买、bit6=卖，skill 字段带装备 id。
  // 主机用同一套 buyItemFor/sellItemFor 权威结算，快照回传金币和装备；
  // 客机绝不本地改镜像英雄，否则下一包就会被主机覆盖成"买了又没了"。
  function netSendBuyItem(id) {
    if (!netConnected || netIsHost || !M) return false;
    return netSendInput({ t: 'input', mx: netJoyX, my: netJoyY, skill: id, ax: 0, ay: 0,
                flags: 32, mode: lastTargetMode }, true);
  }
  function netSendSellItem(id) {
    if (!netConnected || netIsHost || !M) return false;
    return netSendInput({ t: 'input', mx: netJoyX, my: netJoyY, skill: id, ax: 0, ay: 0,
                flags: 64, mode: lastTargetMode }, true);
  }
  // 召唤师技能：flags bit3，方向放在 ax/ay
  function netSendSummon(ax, ay) {
    if (!netConnected || netIsHost || !M) return false;
    return netSendInput({ t: 'input', mx: netJoyX, my: netJoyY, skill: -1, ax: (ax || 0) * inputFlip(), ay: (ay || 0) * inputFlip(),
                flags: 8, mode: lastTargetMode }, true);
  }

  // ---- 开房 / 加入 ----
  function hostRoom() {
    resetNetPC();
    netMyRole = document.getElementById('on-host-role').value | 0;
    setNetStatus(hostStatusEl, '正在创建房间…', '');
    apiPost('/api/net/join', { code: '', want: 'host' }).then(function (o) {
      if (!o || !o.ok || o.side !== 'host') {
        setNetStatus(hostStatusEl, '创建房间失败：' + ((o && o.error) || '联机服务不可用'), 'err');
        return;
      }
      netIsHost = true;
      netRoom = { code: o.code, side: o.side, token: o.token, after: 0 };
      hostCodeEl.textContent = o.code;
      hostCodeEl.dataset.full = o.code;
      setNetStatus(hostStatusEl,
        '房间 ' + o.code + '（' + (MODES[netMyMode] ? MODES[netMyMode].big : '1 v 1') +
        '）已创建，把房间码发给朋友', 'ok');
      // 小屏上房间码在下面，创建后滚过去，免得还要手动找
      setTimeout(function () {
        var st = document.getElementById('host-state');
        if (st && st.scrollIntoView) {
          try { st.scrollIntoView({ block: 'nearest' }); } catch (e) { /* 老浏览器忽略 */ }
        }
      }, 80);
      startNetLink();
      netWsOpen();          // 先试着升到 WebSocket，连不上就继续长轮询
    }).catch(function () {
      setNetStatus(hostStatusEl, '连不上联机服务：请用线上地址打开本页', 'err');
    });
  }
  function joinRoom() {
    var code = (document.getElementById('join-code').value || '').trim().toUpperCase();
    if (code.length < 4) { setNetStatus(joinStatusEl, '请输入朋友发来的 6 位房间码', 'err'); return; }
    resetNetPC();
    netMyRole = document.getElementById('on-join-role').value | 0;
    setNetStatus(joinStatusEl, '正在加入房间 ' + code + '…', '');
    apiPost('/api/net/join', { code: code, want: 'guest' }).then(function (o) {
      if (!o || !o.ok || o.side !== 'guest') {
        setNetStatus(joinStatusEl, (o && o.error) || '加入失败，请检查房间码', 'err');
        return;
      }
      netIsHost = false;
      netRoom = { code: o.code, side: o.side, token: o.token, after: 0 };
      setNetStatus(joinStatusEl, '已加入房间 ' + o.code + '，等待开房方…', 'ok');
      startNetLink();
      netWsOpen();          // 先试着升到 WebSocket，连不上就继续长轮询
    }).catch(function () {
      setNetStatus(joinStatusEl, '连不上联机服务：请用线上地址打开本页', 'err');
    });
  }
  function quitRoom() {
    leaveRoom();
    setNetStatus(hostStatusEl, '已退出房间', '');
    setNetStatus(joinStatusEl, '已退出房间', '');
    hostCodeEl.textContent = '——';
    delete hostCodeEl.dataset.full;
  }

  // ---- 联机 UI 绑定 ----
  // 房间模式：房主在面板里选，客机由 hello 下发（自己不用选）
  var modeSegEl = document.getElementById('on-mode-seg');
  function syncModeSeg() {
    if (!modeSegEl) return;
    Array.prototype.forEach.call(modeSegEl.children, function (b) {
      b.classList.toggle('on', (+b.dataset.m) === netMyMode);
    });
  }
  if (modeSegEl) {
    Array.prototype.forEach.call(modeSegEl.children, function (b) {
      onTap(b, function () {
        netMyMode = (+b.dataset.m) | 0;
        syncModeSeg();
        if (navigator.vibrate) navigator.vibrate(5);
      });
    });
  }

  // 模式页下方「联机组队」区两个入口：创建房间 / 加入房间。
  // 打开面板时直接停在对应分页，少点一次。
  function openOnline(host) {
    audio();
    fillOnlineRoles();
    switchNetTab(!!host);
    syncModeSeg();
    showBox(onlineBox);
  }
  onTap(document.getElementById('btn-online-host'),
        deferNav(function () { openOnline(true); }));
  onTap(document.getElementById('btn-online-join'),
        deferNav(function () { openOnline(false); }));
  onTap(document.getElementById('btn-online-close'), function () {
    hideBox(onlineBox);
  });
  bindBackdrop(onlineBox, function () { hideBox(onlineBox); });

  onTap(document.getElementById('tab-host'), function () {
    switchNetTab(true);
  });
  onTap(document.getElementById('tab-join'), function () {
    switchNetTab(false);
  });
  function switchNetTab(host) {
    document.getElementById('tab-host').classList.toggle('on', host);
    document.getElementById('tab-join').classList.toggle('on', !host);
    document.getElementById('pane-host').style.display = host ? 'flex' : 'none';
    document.getElementById('pane-join').style.display = host ? 'none' : 'flex';
  }

  onTap(document.getElementById('btn-host-create'), hostRoom);
  onTap(document.getElementById('btn-host-copy'), copyRoomCode);
  onTap(document.getElementById('btn-host-leave'), quitRoom);
  onTap(document.getElementById('btn-join'), joinRoom);
  onTap(document.getElementById('btn-join-leave'), quitRoom);
  // 注意：不要监听 pagehide 退房。开房方要切到微信把 6 位房间码发给朋友，
  // 手机一离开页面就会触发 pagehide，退房后朋友根本加不进来。
  // 房间由服务端 30 分钟超时回收；主动退出走「退出房间」/「返回菜单」。

  function backToMenu() {
    leaveRoom();
    netOnline = false;
    running = false;
    resultBox.classList.remove('show');
    scrGame.classList.remove('active');
    scrSelect.classList.add('active');
    econOpen = false;
    shopOpen = false;
    hideBox(el.econBox);
    hideBox(el.shopBox);
    el.summonBox.classList.remove('show');
    el.castCancel.classList.remove('on');
    if (M) M._vr_move(0, 0);
    if (navigator.vibrate) navigator.vibrate(6);
  }

  function updateResult(dt) {
    if (resultShown) return;
    var h = hud();
    var st = h[H.STATE];
    if (st !== 0) {
      resultTimer += dt;
      if (resultTimer > 0.9) {
        resultShown = true;
        showResult(st === 1, h);
      }
    }
  }

  // ---------------------------------------------------------------------------
  //  战绩面板：localStorage 存最近 20 局
  //  没有账号系统，所以数据跟着浏览器走；清缓存会丢，这点在面板底部有提示。
  // ---------------------------------------------------------------------------
  var REC_KEY = 'vr.records.v1';
  var recordBox = document.getElementById('record');
  var recSum = document.getElementById('record-sum');
  var recList = document.getElementById('record-list');
  var recCount = document.getElementById('record-count');
  var recBtn = document.getElementById('btn-record');

  function loadRecords() {
    try {
      var raw = localStorage.getItem(REC_KEY);
      if (!raw) return [];
      var arr = JSON.parse(raw);
      return Object.prototype.toString.call(arr) === '[object Array]' ? arr : [];
    } catch (e) { return []; }
  }

  function saveRecords(list) {
    try { localStorage.setItem(REC_KEY, JSON.stringify(list.slice(0, 20))); } catch (e) { /* 无痕模式忽略 */ }
  }

  function pushRecord(rec) {
    var list = loadRecords();
    list.unshift(rec);
    saveRecords(list);
    if (recBtn) recBtn.classList.add('has');
  }

  function modeLabel(id, online) {
    if (online) return '联机';
    var m = MODES[id] || MODES[0];
    return m.big.replace(/\s/g, '') + ' ' + m.name;
  }

  function fmtAgo(ts) {
    var d = new Date(ts);
    var hh = d.getHours(), mi = d.getMinutes();
    return (d.getMonth() + 1) + '/' + d.getDate() + ' ' +
           (hh < 10 ? '0' : '') + hh + ':' + (mi < 10 ? '0' : '') + mi;
  }

  function renderRecords() {
    var list = loadRecords();
    var n = list.length;
    recCount.textContent = n + ' 场';

    var wins = 0, best = 0, cur = 0, kSum = 0, dSum = 0, tSum = 0;
    // 列表是时间倒序，连胜要从最早那局开始数
    for (var i = n - 1; i >= 0; i--) {
      if (list[i].win) { cur++; if (cur > best) best = cur; } else { cur = 0; }
    }
    for (var j = 0; j < n; j++) {
      if (list[j].win) wins++;
      kSum += list[j].k | 0;
      dSum += list[j].d | 0;
      tSum += list[j].dur | 0;
    }
    var rate = n ? Math.round(wins * 100 / n) : 0;

    recSum.innerHTML =
      '<div><b>' + n + '</b><span>总场次</span></div>' +
      '<div><b class="win">' + rate + '%</b><span>胜率</span></div>' +
      '<div><b class="gold">' + best + '</b><span>最佳连胜</span></div>' +
      '<div><b>' + (n ? (kSum / n).toFixed(1) : '0.0') + '</b><span>场均击杀</span></div>';

    if (!n) {
      recList.innerHTML = '<p class="rec-empty">还没有战绩，先去打一局</p>';
      return;
    }

    var rows = [];
    for (var q = 0; q < n; q++) {
      var r = list[q];
      var hero = HEROES[r.role] || HEROES[0];
      rows.push(
        '<div class="rec-row ' + (r.win ? 'win' : 'lose') + '">' +
          '<i class="emb" style="background:radial-gradient(circle at 35% 28%,' + hero.accent +
            'bb,' + hero.c2 + ' 72%,#0A0F18);color:' + hero.accent + '">' +
            '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" ' +
            'stroke-linecap="round" stroke-linejoin="round">' + hero.icon + '</svg></i>' +
          '<div class="main"><b>' + hero.name + ' · ' + modeLabel(r.mode | 0, r.online) + '</b>' +
            '<span>' + (r.k | 0) + ' / ' + (r.d | 0) + ' / ' + Math.round(r.dmg || 0) +
            ' 伤害 · ' + fmtTime(r.dur | 0) + ' · ' + fmtAgo(r.t) + '</span></div>' +
          '<em class="res">' + (r.win ? '胜' : '负') + '</em>' +
        '</div>');
    }
    recList.innerHTML = rows.join('');
  }

  function openRecords() {
    renderRecords();
    showBox(recordBox);
  }

  function showResult(win, h) {
    var card = resultBox.querySelector('.result-card');
    card.classList.toggle('lose', !win);
    document.getElementById('res-title').textContent = win ? '胜利' : '失败';
    document.getElementById('res-sub').textContent =
      win ? '敌方水晶已被击碎' : '我方水晶已被击碎';

    var rows = [
      ['击杀', (h[H.KILLS] | 0)],
      ['死亡', (h[H.DEATHS] | 0)],
      ['金币', (h[H.GOLD] | 0)],
      ['输出', Math.round(h[H.DMG])],
      ['时长', fmtTime(h[H.TIME])],
      ['等级', 'Lv' + (h[H.LV] | 0)]
    ];
    document.getElementById('res-stats').innerHTML = rows.map(function (r) {
      return '<div class="stat"><b>' + r[1] + '</b><span>' + r[0] + '</span></div>';
    }).join('');

    // 写入战绩（每局只记一次，resultShown 已经保证不重复）
    pushRecord({
      t: Date.now(),
      mode: lastMode < 0 ? 0 : lastMode,
      role: selectedRole,
      online: netOnline ? 1 : 0,
      win: win ? 1 : 0,
      k: h[H.KILLS] | 0,
      d: h[H.DEATHS] | 0,
      dmg: Math.round(h[H.DMG]),
      dur: Math.round(h[H.TIME]),
      lv: h[H.LV] | 0
    });

    showBox(resultBox);
    if (navigator.vibrate) navigator.vibrate(win ? [18, 60, 18] : 40);
  }

  onTap(recBtn, function () {
    audio();
    openRecords();
  });
  onTap(document.getElementById('btn-record-close'), function () {
    hideBox(recordBox);
  });
  onTap(document.getElementById('btn-record-clear'), function () {
    saveRecords([]);
    renderRecords();
    recBtn.classList.remove('has');
  });
  bindBackdrop(recordBox, function () { hideBox(recordBox); });

  // ---- 召唤师技能选择 ----
  onTap(document.getElementById('btn-summon-pick'), function () {
    audio();
    buildSummonGrid();
    Array.prototype.forEach.call(el.summonGrid.children, function (c) {
      c.classList.toggle('on', +c.dataset.sid === summonId);
    });
    showBox(el.summonBox);
  });
  onTap(document.getElementById('btn-summon-close'), function () {
    hideBox(el.summonBox);
  });
  bindBackdrop(el.summonBox, function () { hideBox(el.summonBox); });

  // ---- 装备商店 ----
  onTap(el.shopBtn, function (e) {
    e.preventDefault();
    e.stopPropagation();
    audio();
    renderShop();
    shopOpen = true;
    showBox(el.shopBox);
  });
  onTap(document.getElementById('btn-shop-close'), function () {
    shopOpen = false;
    hideBox(el.shopBox);
  });
  bindBackdrop(el.shopBox, function () { shopOpen = false; hideBox(el.shopBox); });

  // ---- 对战数据面板 ----
  onTap(el.econBtn, function (e) {
    e.preventDefault();
    e.stopPropagation();
    audio();
    buildEconPanel();
    econOpen = true;
    showBox(el.econBox);
  });
  onTap(document.getElementById('btn-skill-close'), function () {
    hideBox(el.skillBox);
  });

  // 数据面板 → 全部英雄属性
  onTap(document.getElementById('btn-all-stats'), function () {
    buildAllStats();
    showBox(el.allStatsBox);
  });
  onTap(document.getElementById('btn-allstats-close'), function () {
    hideBox(el.allStatsBox);
  });
  bindBackdrop(el.allStatsBox, function () { hideBox(el.allStatsBox); });
  bindBackdrop(el.skillBox, function () { hideBox(el.skillBox); });

  onTap(document.getElementById('btn-econ-close'), function () {
    econOpen = false;
    hideBox(el.econBox);
  });
  bindBackdrop(el.econBox, function () { econOpen = false; hideBox(el.econBox); });

  // 两步式首页：模式 → 英雄
  //
  // 注意：换屏不能直接在 pointerup 里做。Chrome 的 click 是在 touchend 之后
  // 按"当时的命中结果"派发的，如果这一拍就把界面换掉，同一次点击会继续落到
  // 新界面同一坐标的按钮上（实测点「下一步 · 选英雄」会顺手把召唤师技能弹层点开）。
  // 延后 60ms 换屏，click 就留在旧界面上了。
  function deferNav(fn) {
    return function () {
      // 切屏仍然延后 60ms（等 touchend 派发完），孤儿 click 由 onTap 里
      // 的 globalNavAt 判断，不依赖定时器窗口 —— 后台标签把 setTimeout
      // 节流到 1s 时，定时移除的保护会一直挂着，反而吞掉真实点击。
      globalNavAt = Date.now();
      setTimeout(fn, 60);
    };
  }

  onTap(document.getElementById('btn-to-hero'), deferNav(function () {
    audio();
    showStep(2);
  }));
  onTap(document.getElementById('btn-back-mode'), deferNav(function () {
    audio();
    showStep(1);
  }));
  onTap(document.getElementById('btn-start'), deferNav(startMatch));
  onTap(document.getElementById('btn-again'), deferNav(startMatch));
  onTap(document.getElementById('btn-menu'), deferNav(backToMenu));
  onTap(document.getElementById('btn-quit'), deferNav(backToMenu));

  // ---------------------------------------------------------------------------
  //  启动
  // ---------------------------------------------------------------------------
  buildModes();
  buildClassFilter();
  buildRoster();
  applySummonIdentity();
  if (loadRecords().length) recBtn.classList.add('has');
  applySkillLabels();
  resize();

  if (typeof createRift !== 'function') {
    splashFail('找不到 game.js，请先运行 build_web.sh');
  } else {
    createRift({}).then(function (mod) {
      M = mod;
      window.__RIFT__ = {
        M: mod,
        hud: function () { return Array.prototype.slice.call(hud()); },
        info: function () { return { cw: cw, ch: ch, scale: SCALE, dpr: DPR, viewW: cw / SCALE, viewH: ch / SCALE }; },
        // 小地图矩形（屏幕像素）：回归脚本点击/拖动必须用这个，别写死 view 坐标
        mapBox: function () { return minimapBox(); },
        // 回归探针：走真实加点路径（客机上行 / 主机与单机本地），供自动化脚本验证联机加点链路
        skillUp: function (i) {
          if (netOnline && !netIsHost) { netSendSkillUpgrade(i); return 'sent'; }
          return M && M._vr_skill_upgrade ? M._vr_skill_upgrade(i) : -1;
        },
        // 回归探针：买/卖走真实路径（客机上行给主机权威结算）
        shopBuy: function (id) {
          if (netOnline && !netIsHost) { netSendBuyItem(id); return 'sent'; }
          return M && M._vr_buy_item ? M._vr_buy_item(id) : -1;
        },
        shopSell: function (id) {
          if (netOnline && !netIsHost) { netSendSellItem(id); return 'sent'; }
          return M && M._vr_sell_item ? M._vr_sell_item(id) : -1;
        }
      };
      resize();
      M._vr_start_mode(selectedRole, 0);
      splashReadyUp();
    }).catch(function (err) {
      splashFail('载入失败：' + err);
    });
  }
})();
