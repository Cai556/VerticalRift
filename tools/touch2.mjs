// =============================================================================
//  tools/touch2.mjs —— 双指同时操作回归：左手摇杆 + 右手技能
//
//  用法：node tools/touch2.mjs [url]
//
//  验证两件事：
//    1) 单指点击技能键，技能进入冷却（基线）
//    2) 左指按住摇杆并拖动的同时，右指点击技能键，技能同样进入冷却
//  全部用 CDP Input.dispatchTouchEvent 发真实触摸（不是 element.click），
//  这样才覆盖 pointer capture / 多点触控的真实链路。
// =============================================================================
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';

const EDGE = 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe';
const PORT = 9337;
const URL = process.argv[2] || 'http://127.0.0.1:8766/index.html';
const MODE = Number(process.env.MODE || 0);
const QUICK = !!process.env.QUICK;
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

fs.mkdirSync(path.resolve('.cache/edge-profile-touch2'), { recursive: true });
const proc = spawn(EDGE, [
  '--headless=new', `--remote-debugging-port=${PORT}`,
  `--user-data-dir=${path.resolve('.cache/edge-profile-touch2')}`,
  '--disable-gpu', '--no-first-run', '--no-default-browser-check',
  '--disable-extensions', '--mute-audio', '--hide-scrollbars', 'about:blank'
], { stdio: 'ignore' });

async function findTarget() {
  for (let i = 0; i < 80; i++) {
    try {
      const r = await fetch(`http://127.0.0.1:${PORT}/json/list`);
      const list = await r.json();
      const page = list.find((t) => t.type === 'page');
      if (page && page.webSocketDebuggerUrl) return page.webSocketDebuggerUrl;
    } catch (e) { /* 还没起来 */ }
    await sleep(200);
  }
  throw new Error('DevTools 没有就绪');
}

let ws, msgId = 0;
const pending = new Map();
function send(method, params = {}) {
  return new Promise((resolve, reject) => {
    const id = ++msgId;
    pending.set(id, { resolve, reject });
    ws.send(JSON.stringify({ id, method, params }));
  });
}
async function evaluate(expression) {
  const r = await send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true });
  if (r && r.exceptionDetails) return 'EXCEPTION: ' + JSON.stringify(r.exceptionDetails);
  return r && r.result ? r.result.value : undefined;
}
async function touch(type, points) {
  return send('Input.dispatchTouchEvent', { type, touchPoints: points });
}

const results = [];
function check(name, ok, detail) {
  results.push({ name, ok: !!ok });
  console.log((ok ? 'PASS  ' : 'FAIL  ') + name + '  ' + (detail || ''));
}

let failed = false;
try {
  ws = new WebSocket(await findTarget());
  await new Promise((res, rej) => { ws.onopen = res; ws.onerror = rej; });
  ws.onmessage = (ev) => {
    const m = JSON.parse(ev.data);
    if (m.id && pending.has(m.id)) { pending.get(m.id).resolve(m.result || m); pending.delete(m.id); }
  };
  await send('Page.enable');
  await send('Runtime.enable');
  await send('Emulation.setDeviceMetricsOverride', { width: 390, height: 844, deviceScaleFactor: 1, mobile: true });
  await send('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 });
  await send('Page.navigate', { url: URL });

  for (let i = 0; i < 80; i++) {
    if (await evaluate(`!!(window.__RIFT__ && window.__RIFT__.M)`)) break;
    await sleep(250);
  }
  await sleep(500);
  // 等开屏动画退场（它盖在整页之上，提前点会被 splash-rays 吃掉）
  for (let i = 0; i < 40; i++) {
    if (await evaluate(`(function(){var s=document.getElementById('splash');
      if(!s) return true; var st=getComputedStyle(s);
      return s.classList.contains('out') || st.pointerEvents==='none' || st.display==='none' || +st.opacity < 0.05;})()`)) break;
    await sleep(200);
  }
  await sleep(300);

  // 1v1 人机开局
  await evaluate(`document.querySelector('.mode[data-mode="${MODE}"]').click(); 'ok'`);
  await sleep(150);
  await evaluate(`document.getElementById('btn-to-hero').click(); 'ok'`);
  await sleep(400);

  // ---- 技能详情叉号：关面板不能顺手选中下面的英雄 ----
  await evaluate(`document.querySelector('.hd-skill[data-i="0"]').click(); 'ok'`);
  await sleep(450);
  const selBefore = await evaluate(`(function(){var n=document.querySelector('.hero-tile.on');return n?+n.dataset.role:-1;})()`);
  const closePt = JSON.parse(await evaluate(`(function(){
    var b=document.getElementById('btn-skill-close').getBoundingClientRect();
    return JSON.stringify({x:Math.round(b.left+b.width/2),y:Math.round(b.top+b.height/2)});})()`));
  console.log('close diag:', await evaluate(`(function(){
    var b=document.getElementById('btn-skill-close').getBoundingClientRect();
    var el=document.elementFromPoint(${closePt.x},${closePt.y});
    return JSON.stringify({x:${closePt.x},y:${closePt.y},w:Math.round(b.width),h:Math.round(b.height),
      shown:document.getElementById('skillinfo').classList.contains('show'),
      hit:el?(el.id||el.className.baseVal||el.className):'null'});})()`));
  await touch('touchStart', [{ x: closePt.x, y: closePt.y, id: 31, radiusX: 3, radiusY: 3, force: 1 }]);
  await sleep(50);
  await touch('touchEnd', []);
  await sleep(420);
  const selAfter = await evaluate(`(function(){var n=document.querySelector('.hero-tile.on');return n?+n.dataset.role:-1;})()`);
  const boxClosed = await evaluate(`!document.getElementById('skillinfo').classList.contains('show')`);
  check('点技能详情叉号不会误选下面的英雄',
    selBefore === selAfter && boxClosed === true,
    `选中 ${selBefore} -> ${selAfter}，面板已关=${boxClosed}`);

  await evaluate(`document.getElementById('btn-start').click(); 'ok'`);
  for (let i = 0; i < 40; i++) {
    if (await evaluate(`document.getElementById('scr-game').classList.contains('active')`)) break;
    await sleep(200);
  }
  await sleep(600);
  // 跳过开局倒计时（后台标签 rAF 会被节流，手动推进）
  await evaluate(`(function(){var M=window.__RIFT__.M;for(var i=0;i<320;i++)M._vr_update(1/60);return 'ok';})()`);
  await sleep(400);
  // v10：1 级技能需要手动加点。用真实触摸点技能 0 的加号角标（验证 pointerup 判定），
  // 否则技能放不出来。先滑动一次验证不加点，再轻点验证加点。
  const upPt = JSON.parse(await evaluate(`(function(){var e=document.querySelector('#sk0 .up');
    if(!e) return 'null'; var b=e.getBoundingClientRect();
    return JSON.stringify({x:Math.round(b.left+b.width/2),y:Math.round(b.top+b.height/2),
      shown:getComputedStyle(e).display!=='none'});})()`));
  if (upPt && upPt.shown) {
    // 滑动误触：按下后拖远再松手，不应加点
    await touch('touchStart', [{ x: upPt.x, y: upPt.y, id: 60, radiusX: 3, radiusY: 3, force: 1 }]);
    await touch('touchMove', [{ x: upPt.x + 45, y: upPt.y + 30, id: 60, radiusX: 3, radiusY: 3, force: 1 }]);
    await touch('touchEnd', []);
    await sleep(120);
    const afterSwipe = await evaluate(`window.__RIFT__.hud()[281] | 0`);
    check('滑动经过加点角标不会误加点', afterSwipe === 0, `rank0=${afterSwipe}`);
    // 轻点角标：应加点
    await touch('touchStart', [{ x: upPt.x, y: upPt.y, id: 61, radiusX: 3, radiusY: 3, force: 1 }]);
    await sleep(50);
    await touch('touchEnd', []);
    await evaluate(`(function(){var M=window.__RIFT__.M;M._vr_update(1/60);return 'ok';})()`);
    const afterTap = await evaluate(`window.__RIFT__.hud()[281] | 0`);
    check('轻点角标给技能加点', afterTap === 1, `rank0=${afterTap}`);
  } else {
    // 角标未显示时的兜底：直接调导出（保证后续技能测试能跑）
    await evaluate(`(function(){var M=window.__RIFT__.M;M._vr_skill_upgrade(0);M._vr_update(1/60);return 'ok';})()`);
    check('加点角标可见', false, `角标坐标=${JSON.stringify(upPt)}`);
  }

  if (process.env.SHOTLAYOUT) {
    await evaluate(`(function(){var M=window.__RIFT__.M;for(var i=0;i<40;i++)M._vr_update(1/60);return 'ok';})()`);
    await sleep(350);
    const shot = await send('Page.captureScreenshot', { format: 'png', fromSurface: true });
    if (shot && shot.data) {
      fs.writeFileSync(path.resolve('.cache/qa-layout.png'), Buffer.from(shot.data, 'base64'));
      console.log('layout shot -> .cache/qa-layout.png');
    }
    throw new Error('SHOTLAYOUT_DONE');
  }

  if (process.env.SHOTBUFF) {
    await evaluate(`(function(){var b=document.getElementById('buffs');
      b.innerHTML='<span class="buff-chip gold"><i></i>主宰 88s</span>'+
        '<span class="buff-chip purple"><i></i>主宰 120s</span>'+
        '<span class="buff-chip orange"><i></i>暴君 75s</span>'+
        '<span class="buff-chip blue"><i></i>蓝 42s</span>';
      b.classList.add('on'); return 'ok';})()`);
    await sleep(250);
    const shot = await send('Page.captureScreenshot', { format: 'png', fromSurface: true });
    if (shot && shot.data) {
      fs.writeFileSync(path.resolve('.cache/qa-buff.png'), Buffer.from(shot.data, 'base64'));
      console.log('buff shot -> .cache/qa-buff.png');
    }
    throw new Error('SHOTBUFF_DONE');
  }

  if (process.env.SHOTBASE) {
    await evaluate(`(function(){var M=window.__RIFT__.M;M._vr_debug_warp(950,5730);
      for(var i=0;i<30;i++)M._vr_update(1/60);return 'ok';})()`);
    await sleep(350);
    const shot = await send('Page.captureScreenshot', { format: 'png', fromSurface: true });
    if (shot && shot.data) {
      fs.writeFileSync(path.resolve('.cache/qa-base.png'), Buffer.from(shot.data, 'base64'));
      console.log('base shot -> .cache/qa-base.png');
    }
    throw new Error('SHOTBASE_DONE');
  }

  // ---- 局内属性面板：只列本局英雄，且装备加成算进数值 ----
  const st = JSON.parse(await evaluate(`(function(){
    var M=window.__RIFT__.M, R=window.__RIFT__;
    var n=M._vr_hero_count();
    var a0=M._vr_hero_stat(0,5), h0=M._vr_hero_stat(0,4);
    var bought=M._vr_buy_item(0);          // 短剑：物攻 +8
    M._vr_update(1/60);
    var a1=M._vr_hero_stat(0,5), h1=M._vr_hero_stat(0,4);
    var items=[];
    for(var s=0;s<6;s++){var v=Math.round(M._vr_hero_stat(0,19+s))-1; if(v>=0)items.push(v);}
    return JSON.stringify({n:n,a0:a0,a1:a1,h0:h0,h1:h1,bought:bought,items:items});
  })()`));
  // 本局人数随模式变化：1v1 = 2、3v3 = 6、5v5 = 10
  const expectN = MODE === 2 ? 10 : (MODE === 1 ? 6 : 2);
  check('属性面板只统计本局英雄', st.n === expectN, `人数=${st.n}（期望 ${expectN}）`);
  check('装备加成算入物攻', st.bought === 1 && st.a1 - st.a0 >= 7.5 && st.items.indexOf(0) >= 0,
    `物攻 ${st.a0.toFixed(0)} -> ${st.a1.toFixed(0)}，装备=${JSON.stringify(st.items)}`);
  await evaluate(`document.getElementById('btn-all-stats').click(); 'ok'`);
  await sleep(300);
  const panel = JSON.parse(await evaluate(`(function(){
    var rows=document.querySelectorAll('#allstats-table tr');
    return JSON.stringify({rows:rows.length, text:rows[1]?rows[1].textContent:''});})()`));
  check('属性面板按本局人数出行数', panel.rows === expectN + 1,
    `行数=${panel.rows}（表头 + ${expectN} 名英雄）`);
  check('属性面板不再显示装备列', !/装备/.test(panel.text), `第一行=${panel.text}`);
  if (QUICK) {
    const dump = await evaluate(`(function(){var out=[];
      document.querySelectorAll('#allstats-table tr').forEach(function(tr){out.push(tr.textContent);});
      return JSON.stringify(out);})()`);
    console.log('ROWS:', dump);
  }
  await evaluate(`document.getElementById('btn-allstats-close').click(); 'ok'`);
  await sleep(300);
  if (QUICK) {
    const shot = await send('Page.captureScreenshot', {
      format: 'png',
      clip: { x: 0, y: 0, width: 390, height: 340, scale: 3 }
    });
    if (shot && shot.data) {
      fs.writeFileSync(path.resolve('.cache/qa-team.png'), Buffer.from(shot.data, 'base64'));
      console.log('team shot -> .cache/qa-team.png');
    }
    throw new Error('QUICK_DONE');
  }

  // ---- 商店：推荐出装（按本局英雄职业）----
  // 先用真实结算拿两笔赏金，保证买得起推荐装
  await evaluate(`(function(){var M=window.__RIFT__.M;
    M._vr_debug_kill_hero(1,1); M._vr_debug_kill_hero(1,1);
    M._vr_update(1/60); return 'ok';})()`);
  await evaluate(`document.getElementById('btn-shop').click(); 'ok'`);
  await sleep(500);
  const rec = JSON.parse(await evaluate(`(function(){
    var items=document.querySelectorAll('#shop-rec .rec-item');
    if(!items.length) return JSON.stringify({n:0});
    var b=items[0], id=+b.dataset.rec;
    var before=window.__RIFT__.hud()[5];
    b.click();
    window.__RIFT__.M._vr_update(1/60);
    var after=window.__RIFT__.hud()[5];
    return JSON.stringify({n:items.length, id:id, before:before, after:after,
      owned:Math.round(window.__RIFT__.M._vr_hero_stat(0,19+0))});})()`));
  check('商店有推荐出装且能一键购买', rec.n >= 3 && rec.after < rec.before,
    `推荐 ${rec.n} 件，买 ${rec.id} 号：金币 ${rec.before} -> ${rec.after}`);
  await evaluate(`document.getElementById('btn-shop-close').click(); 'ok'`);
  await sleep(250);

  const rects = await evaluate(`(function(){
    var miss=[];
    ['stick','sk0','btn-attack'].forEach(function(id){ if(!document.getElementById(id)) miss.push(id); });
    if (miss.length) return 'MISSING:'+miss.join(',')+' href='+location.href+' ready='+document.readyState;
    function r(id){var b=document.getElementById(id).getBoundingClientRect();
      return {x:Math.round(b.left+b.width/2), y:Math.round(b.top+b.height/2), w:Math.round(b.width), h:Math.round(b.height)};}
    return JSON.stringify({stick:r('stick'), sk0:r('sk0'), atk:r('btn-attack'), intro:Math.round(window.__RIFT__.hud()[54])});
  })()`);
  console.log('rects raw:', rects);
  const R = JSON.parse(rects);
  console.log('rects:', rects);

  const hud = async () => JSON.parse(await evaluate(`JSON.stringify(window.__RIFT__.hud())`));

  // ---- 基线：单指点击技能 0 ----
  let h = await hud();
  const cd0a = h[7];
  await touch('touchStart', [{ x: R.sk0.x, y: R.sk0.y, id: 1, radiusX: 3, radiusY: 3, force: 1 }]);
  await sleep(90);
  await touch('touchEnd', []);
  await sleep(260);
  h = await hud();
  const castSingle = h[7] > 0.1;
  check('单指点击技能键能释放', castSingle, `CD0 ${cd0a.toFixed(2)} -> ${h[7].toFixed(2)}`);

  // 等技能冷却结束（手动推进，避免后台节流）
  await evaluate(`(function(){var M=window.__RIFT__.M;for(var i=0;i<600;i++)M._vr_update(1/60);return 'ok';})()`);
  await sleep(200);
  h = await hud();
  const cdReady = h[7];
  check('技能冷却已就绪（测试前置）', cdReady <= 0.05, `CD0=${cdReady.toFixed(2)}`);

  // ---- 双指：左指摇杆 + 右指技能 ----
  // 记录真实到达页面的 pointer 事件，失败时能看出是被谁吃掉了
  await evaluate(`(function(){
    window.__pd=[];
    document.addEventListener('pointerdown',function(e){
      window.__pd.push('down:'+(e.target.id||e.target.className||'?')+'@'+(e.clientX|0)+','+(e.clientY|0)+'#'+e.pointerId);
    },true);
    document.addEventListener('pointerup',function(e){
      window.__pd.push('up:'+(e.target.id||e.target.className||'?')+'#'+e.pointerId);
    },true);
    return 'ok';})()`);
  const sx = R.stick.x, sy = R.stick.y;
  await touch('touchStart', [{ x: sx, y: sy, id: 11, radiusX: 3, radiusY: 3, force: 1 }]);
  await sleep(60);
  // 拖动摇杆（手掌按住不放）
  for (let k = 1; k <= 4; k++) {
    await touch('touchMove', [{ x: sx, y: sy - k * 9, id: 11, radiusX: 3, radiusY: 3, force: 1 }]);
    await sleep(30);
  }
  // 后台标签 rAF 可能被节流：手动推进模拟，确认摇杆方向真的传到了 C++
  const jy0 = await evaluate(`window.__RIFT__.M._vr_debug(1)`);
  await evaluate(`(function(){var M=window.__RIFT__.M;for(var i=0;i<40;i++)M._vr_update(1/60);return 'ok';})()`);
  const jy1 = await evaluate(`window.__RIFT__.M._vr_debug(1)`);
  check('单指摇杆能推动英雄', Math.abs(jy1 - jy0) > 2, `y ${jy0.toFixed(0)} -> ${jy1.toFixed(0)}`);

  const before = (await hud())[7];
  // 第二根手指按下技能键
  await touch('touchStart', [
    { x: sx, y: sy - 36, id: 11, radiusX: 3, radiusY: 3, force: 1 },
    { x: R.sk0.x, y: R.sk0.y, id: 12, radiusX: 3, radiusY: 3, force: 1 }
  ]);
  await sleep(80);
  // 摇杆仍按住时英雄应该在移动（手动推进，排除 rAF 节流）
  const py0 = await evaluate(`window.__RIFT__.M._vr_debug(1)`);
  await evaluate(`(function(){var M=window.__RIFT__.M;for(var i=0;i<40;i++)M._vr_update(1/60);return 'ok';})()`);
  const py1 = await evaluate(`window.__RIFT__.M._vr_debug(1)`);
  check('双指期间摇杆仍生效（仍在移动）', Math.abs(py1 - py0) > 2, `y ${py0.toFixed(0)} -> ${py1.toFixed(0)}`);

  // 抬起（CDP 的 touchEnd 会按触点集合结束整组触摸；真机上先抬右手也只是
  // 先收到 pointerup，不影响"双指同时按下时技能能不能出手"这个结论）
  await touch('touchEnd', []);
  await sleep(300);
  const during = await hud();
  const pd = await evaluate(`JSON.stringify(window.__pd)`);
  console.log('pointer log:', pd);
  check('摇杆按住时右指技能能释放', during[7] > 0.1,
    `CD0 ${before.toFixed(2)} -> ${during[7].toFixed(2)}`);

  // 收尾：抬起第一根手指
  await touch('touchEnd', []);

  // ---- 阵亡观战：拖小地图取景框 ----
  await evaluate(`(function(){var M=window.__RIFT__.M;
    M._vr_debug_kill_hero(0,0);
    for(var i=0;i<8;i++)M._vr_update(1/60);
    return 'ok';})()`);
  const inf = JSON.parse(await evaluate(`JSON.stringify(window.__RIFT__.info())`));
  const sc = inf.scale;
  // 小地图矩形直接问页面要（上沿由前端按队友栏换算后回传 C++），
  // 世界尺寸也不再写死，5v5 之后地图高度会变。
  const mb = JSON.parse(await evaluate(`JSON.stringify(window.__RIFT__.mapBox())`));
  const mpx = mb.x + mb.w * 0.5;
  const topPy = mb.y + 10;
  const camBefore = await evaluate(`window.__RIFT__.M._vr_debug(23)`);
  await touch('touchStart', [{ x: mpx, y: topPy, id: 41, radiusX: 3, radiusY: 3, force: 1 }]);
  await sleep(70);
  await touch('touchEnd', []);
  await evaluate(`(function(){var M=window.__RIFT__.M;for(var i=0;i<4;i++)M._vr_update(1/60);return 'ok';})()`);
  const camAfter = await evaluate(`window.__RIFT__.M._vr_debug(23)`);
  check('阵亡后点小地图能跳转镜头', Math.abs(camAfter - camBefore) > 200,
    `camY ${Math.round(camBefore)} -> ${Math.round(camAfter)}`);

  // ---- 双指：摇杆 + 普攻 ----
  await evaluate(`(function(){
    var M=window.__RIFT__.M;
    if(!M.__atkWrap){ M.__atkWrap=1; var o=M._vr_attack;
      M._vr_attack=function(){ window.__atk=(window.__atk||0)+1; return o.apply(M,arguments); }; }
    for(var i=0;i<600;i++)M._vr_update(1/60);
    return 'ok';})()`);
  await touch('touchStart', [{ x: sx, y: sy, id: 21, radiusX: 3, radiusY: 3, force: 1 }]);
  await sleep(60);
  await touch('touchMove', [{ x: sx, y: sy - 30, id: 21, radiusX: 3, radiusY: 3, force: 1 }]);
  await sleep(40);
  const atk0 = (await evaluate(`window.__atk||0`)) | 0;
  await touch('touchStart', [
    { x: sx, y: sy - 30, id: 21, radiusX: 3, radiusY: 3, force: 1 },
    { x: R.atk.x, y: R.atk.y, id: 22, radiusX: 3, radiusY: 3, force: 1 }
  ]);
  await sleep(80);
  await touch('touchEnd', []);
  await sleep(300);
  const atk1 = (await evaluate(`window.__atk||0`)) | 0;
  check('摇杆按住时右指普攻能出手', atk1 > atk0, `攻击调用 ${atk0} -> ${atk1}`);
  await touch('touchEnd', []);

  // ---- 取消施法：按住技能后拖到右上角取消圆，松手必须"不施法、不进冷却" ----
  // 用合成 PointerEvent 驱动（CDP 的触摸序列在拖拽中途偶尔会自行结束，
  // 拿不到"按住的中间态"），逻辑和真实触摸走的是同一套 pointerdown/move/up。
  await sleep(400);
  const cancelRes = JSON.parse(await evaluate(`(function(){
    var M = window.__RIFT__.M, cc = document.getElementById('cast-cancel');
    var orig = M._vr_skill_aim, origTap = M._vr_skill, nAim = 0, nTap = 0;
    M._vr_skill_aim = function(){ nAim++; return orig.apply(M, arguments); };
    M._vr_skill = function(){ nTap++; return origTap.apply(M, arguments); };

    function fire(btn, t, x, y, id){
      btn.dispatchEvent(new PointerEvent(t, { bubbles:true, cancelable:true,
        pointerId:id, clientX:x, clientY:y, pointerType:'touch', isPrimary:true, button:0 }));
    }

    var out = {};
    // A：拖进取消圆
    var b = document.getElementById('sk0');
    var r = b.getBoundingClientRect();
    var cx = r.left + r.width/2, cy = r.top + r.height/2;
    fire(b,'pointerdown',cx,cy,91);
    fire(b,'pointermove',cx-110,cy,91);
    var cr = cc.getBoundingClientRect();
    var tx = cr.left + cr.width/2, ty = cr.top + cr.height/2;
    out.circleOn = /on/.test(cc.className);
    out.w = Math.round(cr.width); out.h = Math.round(cr.height);
    out.aboveSkills = cr.bottom <= cy - 40;      // 必须在技能键上方
    for (var i=1;i<=4;i++) fire(b,'pointermove',(cx-110)+(tx-(cx-110))*i/4, cy+(ty-cy)*i/4, 91);
    out.armed = /armed/.test(cc.className);
    fire(b,'pointerup',tx,ty,91);
    out.aCalls = nAim; out.aTap = nTap;
    out.aToast = (document.getElementById('toast')||{}).textContent || '';
    out.cleared = !/on|armed/.test(cc.className);

    // B：拖到空地，必须真的放技能
    nAim = 0; nTap = 0;
    fire(b,'pointerdown',cx,cy,92);
    fire(b,'pointermove',cx-24,cy-44,92);
    fire(b,'pointermove',cx-70,cy-130,92);
    fire(b,'pointerup',cx-70,cy-130,92);
    out.bCalls = nAim;

    // C：轻点，走自动索敌
    nAim = 0; nTap = 0;
    fire(b,'pointerdown',cx,cy,93);
    fire(b,'pointerup',cx,cy,93);
    out.cTap = nTap; out.cAim = nAim;

    M._vr_skill_aim = orig; M._vr_skill = origTap;
    return JSON.stringify(out);
  })()`));
  check('按住技能会亮出右上角取消圆', cancelRes.circleOn && cancelRes.armed,
    `显示=${cancelRes.circleOn} 高亮=${cancelRes.armed} 尺寸=${cancelRes.w}×${cancelRes.h}`);
  check('取消圆位于技能键右上方', cancelRes.aboveSkills, `底边是否低于技能键=${!cancelRes.aboveSkills}`);
  check('拖进取消圆松手 = 取消且不施法', cancelRes.aCalls === 0 && cancelRes.aTap === 0 &&
    /取消/.test(cancelRes.aToast) && cancelRes.cleared,
    `施法调用 aim=${cancelRes.aCalls} tap=${cancelRes.aTap} toast=${cancelRes.aToast}`);
  check('拖到空地仍能正常施法', cancelRes.bCalls === 1, `aim 调用=${cancelRes.bCalls}`);
  check('轻点技能仍是自动索敌', cancelRes.cTap === 1 && cancelRes.cAim === 0,
    `tap=${cancelRes.cTap} aim=${cancelRes.cAim}`);
} catch (e) {
  console.error('ERROR', e);
  failed = true;
} finally {
  try { await send('Browser.close'); } catch (e) {}
  try { proc.kill(); } catch (e) {}
  const bad = results.filter((r) => !r.ok).length;
  console.log(`SUMMARY ${results.length - bad}/${results.length}${failed ? ' (异常)' : ''}`);
  process.exit(bad || failed ? 1 : 0);
}
