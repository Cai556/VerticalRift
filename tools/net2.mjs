// =============================================================================
//  tools/net2.mjs —— 双标签页联机端到端回归测试
//
//  用法：node tools/net2.mjs [URL]
//    本地：node tools/net2.mjs http://127.0.0.1:8766/index.html
//    线上：node tools/net2.mjs "https://vertical-rift.app.workbuddy.host/?sharecode=RGIKXZRJOA"
//
//  除了「两端都进对局」，还会验证曾经出过的三个真实故障：
//    1) 开房方摇杆被 !netOnline 屏蔽 → 主机完全不能动
//    2) 客机按 id 原地更新镜像 + 自己算镜头 → 不再每 50ms 重建世界导致闪屏
//    3) 主机 rAF 被后台节流 → 对局时间冻结、快照停发
// =============================================================================
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';

const EDGE = 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe';
const PORT = 9336;
const URL = process.argv[2] || 'http://127.0.0.1:8766/index.html';
// LATENCY=100 可以模拟手机流量的往返延迟，验证插值抗抖动能力
const LATENCY = Number(process.env.LATENCY || 0);
// MODE=0/1/2 选择联机房间模式（1v1 / 3v3 / 5v5），默认 1v1
const ONLINE_MODE = Math.max(0, Math.min(2, Number(process.env.MODE || 0)));
const MODE_NAME = ['1v1', '3v3', '5v5'][ONLINE_MODE];
const TEAM_SIZE = [1, 3, 5][ONLINE_MODE];
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

fs.mkdirSync(path.resolve('.cache/edge-profile-2'), { recursive: true });
const proc = spawn(EDGE, [
  '--headless=new', `--remote-debugging-port=${PORT}`,
  `--user-data-dir=${path.resolve('.cache/edge-profile-2')}`,
  '--disable-gpu', '--no-first-run', '--no-default-browser-check',
  '--disable-extensions', '--mute-audio', '--autoplay-policy=no-user-gesture-required',
  'about:blank'
], { stdio: 'ignore' });

async function newTab(url) {
  for (let i = 0; i < 60; i++) {
    try {
      const r = await fetch(`http://127.0.0.1:${PORT}/json/new?${encodeURIComponent(url)}`, { method: 'PUT' });
      const j = await r.json();
      if (j.webSocketDebuggerUrl) return j.webSocketDebuggerUrl;
    } catch (e) { /* 还没起来 */ }
    await sleep(200);
  }
  throw new Error('DevTools 没就绪');
}

function connect(wsUrl) {
  const ws = new WebSocket(wsUrl);
  let id = 0;
  const pending = new Map();
  const badResponses = [];
  ws.onmessage = (ev) => {
    const m = JSON.parse(ev.data);
    if (m.id && pending.has(m.id)) { pending.get(m.id)(m); pending.delete(m.id); }
    else if (m.method === 'Network.responseReceived' && m.params.response.status >= 400) {
      badResponses.push({ id: m.params.requestId,
        url: m.params.response.url, status: m.params.response.status });
      if (badResponses.length > 8) badResponses.shift();
    }
  };
  const ready = new Promise((res, rej) => { ws.onopen = res; ws.onerror = rej; });
  return {
    ws, ready, badResponses,
    send(method, params = {}) {
      const n = ++id;
      return new Promise((res) => { pending.set(n, (m) => res(m.result)); ws.send(JSON.stringify({ id: n, method, params })); });
    },
    async eval(expression) {
      const r = await this.send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true });
      if (r && r.exceptionDetails) return 'EXCEPTION: ' + JSON.stringify(r.exceptionDetails);
      return r && r.result ? r.result.value : null;
    }
  };
}

// 页面内探针：坐标用 C++ 的 vr_debug，时间/血量用 HUD
const probe = `(function(){var R=window.__RIFT__,M=R&&R.M,h=R?R.hud():[];return JSON.stringify({
  inGame:document.getElementById('scr-game').classList.contains('active'),
  hudLen:h.length, state:h[29], time:Math.round(h[28]), mode:h[65], teamSize:h[66],
  allyN:h[67], foeN:h[72],
  allyDots:document.querySelectorAll('#teamline .ally').length,
  teamlineOn:document.getElementById('teamline').classList.contains('on'),
  hp:Math.round(h[0]), role:M?M._vr_net_role():-1, hero:h[38],
  px:M?Math.round(M._vr_debug(0)):-1, py:M?Math.round(M._vr_debug(1)):-1,
  ex:M?Math.round(M._vr_debug(2)):-1, ey:M?Math.round(M._vr_debug(3)):-1,
  flip:M?M._vr_debug(20):-1, visFoe:M?M._vr_debug(21):-1,
  vision:M?M._vr_debug(22):-1, camV:M?Math.round(M._vr_debug(23)):-1,
  walls:(M&&M._vr_wall_count)?M._vr_wall_count():-1,
  skillRanks:(function(){var MM=R&&R.M;if(!MM||!MM._vr_hero_count)return '';
    var out=[];for(var i=0;i<MM._vr_hero_count();i++){
      out.push(''+Math.round(MM._vr_hero_stat(i,28))+Math.round(MM._vr_hero_stat(i,29))+Math.round(MM._vr_hero_stat(i,30)));}
    return out.join(',');})(),
  feedSeq:Math.round(h[269]||0), feedType:Math.round(h[270]||0),
  selfPct:(function(){var R=window.__RIFT__,MM=R&&R.M,hh=R?R.hud():[];
    if(!MM||!hh.length)return -1;var vh=R.info().viewH,py=MM._vr_debug(1);
    var vy=MM._vr_debug(20)?(MM._vr_world_h()-py):py;
    return Math.round((vy-hh[30])/vh*100);})(),
  errs:window.__errs||[]});})()`;

function info(s) { try { return JSON.parse(s); } catch (e) { return { raw: s }; } }
const results = [];
function check(name, ok, detail) {
  results.push({ name, ok: !!ok, detail });
  console.log((ok ? 'PASS  ' : 'FAIL  ') + name + '  ' + detail);
}

let A, B;
try {
  const [ua, ub] = [await newTab(URL), await newTab(URL)];
  A = connect(ua); B = connect(ub);
  await Promise.all([A.ready, B.ready]);
  for (const C of [A, B]) {
    await C.send('Page.enable'); await C.send('Runtime.enable');
    await C.send('Network.enable');
    await C.send('Network.setCacheDisabled', { cacheDisabled: true });
    await C.send('Emulation.setDeviceMetricsOverride', { width: 414, height: 896, deviceScaleFactor: 1, mobile: true });
    // 联机测试是两个标签页轮流前台，后台那个的 50ms 定时器会被 Chrome 节流到 1s，
    // 快照频率直接掉到 1~2Hz（看起来就是"客机特别卡"）。真实场景两台手机各自前台，
    // 这里用生命周期 + 焦点模拟把两边都当成活跃页，测的才是真实节奏。
    try { await C.send('Page.setWebLifecycleState', { state: 'active' }); } catch (e) {}
    try { await C.send('Emulation.setFocusEmulationEnabled', { enabled: true }); } catch (e) {}
    if (LATENCY > 0) {
      await C.send('Network.emulateNetworkConditions', {
        offline: false, latency: LATENCY,
        downloadThroughput: 2 * 1024 * 1024, uploadThroughput: 1024 * 1024
      });
    }
    await C.send('Page.navigate', { url: URL });
  }
  // 等两端的 wasm 都就绪再操作。线上沙箱冷启动时首页要 5~15 秒，
  // 固定 sleep 会把"还没加载完"误判成"点不动 / 没进对局"。
  let ready = false;
  for (let i = 0; i < 80; i++) {
    const st = await Promise.all([
      A.eval(`!!(window.__RIFT__ && window.__RIFT__.M && document.getElementById('btn-online-host'))`),
      B.eval(`!!(window.__RIFT__ && window.__RIFT__.M && document.getElementById('btn-online-join'))`)
    ]);
    if (st[0] === true && st[1] === true) { ready = true; break; }
    await sleep(250);
  }
  if (!ready) console.log('WARN: 页面 20 秒内没就绪，继续跑（可能会失败）');
  await sleep(600);

  // A：开房（先选房间模式，再创建）
  await A.eval(`document.getElementById('btn-online-host').click(); 'ok'`);
  await sleep(450);
  await A.eval(`document.querySelector('#on-mode-seg [data-m="${ONLINE_MODE}"]').click(); 'ok'`);
  await sleep(250);
  await A.eval(`document.getElementById('btn-host-create').click(); 'ok'`);
  await sleep(900);
  const code = await A.eval(`document.getElementById('host-code').textContent.trim()`);
  console.log('room code:', code);

  // B：先试一个不存在的房间码，必须明确报错，不能静默失败
  await B.eval(`document.getElementById('btn-online-join').click(); 'ok'`);
  await sleep(450);
  await B.eval(`document.getElementById('tab-join').click(); document.getElementById('join-code').value='ZZZZZZ'; 'ok'`);
  await sleep(300);
  await B.eval(`document.getElementById('btn-join').click(); 'ok'`);
  await sleep(800);
  const badMsg = await B.eval(`document.getElementById('join-status').textContent`);
  check('错误房间码有明确提示', /房间不存在|已失效/.test(badMsg || ''), badMsg);

  // B：加入（模拟真实手机：开房方发码后并没有关掉页面）
  // 顺便选一个新英雄（9 = 霜灵），确认 12 个英雄在联机里都能用
  await B.eval(`document.getElementById('on-join-role').value='9';
    document.getElementById('join-code').value=${JSON.stringify(code)}; 'ok'`);
  await sleep(300);
  await B.eval(`document.getElementById('btn-join').click(); 'ok'`);
  // 不等固定 3.2s：线上沙箱冷启动时加入可能慢好几秒，固定等待会把
  // "还没进对局"误判成"客机不动"。这里轮询到两端都进对局为止（最多 15s）。
  for (let i = 0; i < 60; i++) {
    const both = await Promise.all([
      A.eval(`document.getElementById('scr-game').classList.contains('active')`),
      B.eval(`document.getElementById('scr-game').classList.contains('active')`)
    ]);
    if (both[0] === true && both[1] === true) break;
    await sleep(250);
  }
  await sleep(900);   // 再给第一包快照一点时间

  let a = info(await A.eval(probe));
  let b = info(await B.eval(probe));
  console.log('HOST :', JSON.stringify(a));
  console.log('GUEST:', JSON.stringify(b));
  check('两端都进入对局', a.inGame && b.inGame, `host=${a.inGame} guest=${b.inGame}`);
  check('联机角色正确', a.role === 1 && b.role === 2, `host role=${a.role} guest role=${b.role}`);
  check('联机可用新英雄（霜灵）', b.hero === 9, `客机英雄 role=${b.hero}（期望 9）`);
  check(`联机是 ${MODE_NAME}（两端模式/人数一致）`,
    a.mode === ONLINE_MODE && b.mode === ONLINE_MODE &&
    a.teamSize === TEAM_SIZE && b.teamSize === TEAM_SIZE,
    `host mode=${a.mode} size=${a.teamSize} / guest mode=${b.mode} size=${b.teamSize}`);
  check(`联机队友数量正确（${TEAM_SIZE - 1} 名 AI 队友）`,
    a.allyN === TEAM_SIZE - 1 && b.allyN === TEAM_SIZE - 1,
    `host ally=${a.allyN} / guest ally=${b.allyN}`);
  check('客机 HUD 与主机一致', a.hudLen === b.hudLen && a.hudLen > 0, `${a.hudLen} / ${b.hudLen}`);
  check('无页面异常', !(a.errs && a.errs.length) && !(b.errs && b.errs.length),
    `host=${JSON.stringify(a.errs)} guest=${JSON.stringify(b.errs)}`);

  // ---- 新增：镜像视角 + 两个闪现的视野过滤 ----
  check('红方（加入方）视角已镜像', a.flip === 0 && b.flip === 1,
    `host flip=${a.flip} guest flip=${b.flip}`);
  check('视野半径 = 两个闪现 = 500', a.vision === 500 && b.vision === 500,
    `host=${a.vision} guest=${b.vision}`);
  check('视野外的敌方英雄不可见', a.visFoe === 0 && b.visFoe === 0,
    `主机可见敌人=${a.visFoe} 客机可见敌人=${b.visFoe}`);
  check('双方英雄都在屏幕下半（从下往上推进）', a.selfPct >= 50 && b.selfPct >= 50,
    `主机 ${a.selfPct}% / 客机 ${b.selfPct}%（0=顶端 100=底端）`);
  // 可穿越墙体只在三路大地图上启用（1v1/3v3 不该出现，避免堵路）
  const wantWalls = (ONLINE_MODE === 2) ? 4 : 0;
  check('可穿越墙体随地图启用', a.walls === wantWalls && b.walls === wantWalls,
    `host 墙=${a.walls} guest 墙=${b.walls}（期望 ${wantWalls}）`);

  // ---- 建筑结构：每队一座水晶 + 每路一座高地塔（原三座水晶改的）----
  const lanes = [1, 2, 3][ONLINE_MODE];
  const sa = JSON.parse(await A.eval(`JSON.stringify({b0:window.__RIFT__.M._vr_debug(26),
    b1:window.__RIFT__.M._vr_debug(27),h0:window.__RIFT__.M._vr_debug(28),h1:window.__RIFT__.M._vr_debug(29)})`));
  const sb = JSON.parse(await B.eval(`JSON.stringify({b0:window.__RIFT__.M._vr_debug(26),
    b1:window.__RIFT__.M._vr_debug(27),h0:window.__RIFT__.M._vr_debug(28),h1:window.__RIFT__.M._vr_debug(29)})`));
  check('每队只有一座水晶', sa.b0 === 1 && sa.b1 === 1 && sb.b0 === 1 && sb.b1 === 1,
    `host ${sa.b0}/${sa.b1} guest ${sb.b0}/${sb.b1}`);
  check('高地塔数量随路数', sa.h0 === lanes && sa.h1 === lanes && sb.h0 === lanes && sb.h1 === lanes,
    `host ${sa.h0}/${sa.h1} guest ${sb.h0}/${sb.h1}（期望 ${lanes}）`);

  // 开局有 3 秒倒计时，期间 World::update 不跑 updatePlayerInput，谁都动不了。
  // headless 后台标签的定时器会被节流，这里手动把主机推过倒计时。
  await A.eval(`(function(){var M=window.__RIFT__.M;for(var i=0;i<300;i++)M._vr_update(1/60);return 'ok';})()`);
  await sleep(1200);
  const boot = info(await A.eval(probe));
  check('开局倒计时已结束', boot.time >= 1, `主机对局时间=${boot.time}`);

  // 开局实拍：核对红方出生点在屏幕下方（从下往上推进）与血包 / 塔没有倒置
  const bootShot = await B.send('Page.captureScreenshot', { format: 'png', fromSurface: true });
  const hostShot = await A.send('Page.captureScreenshot', { format: 'png', fromSurface: true });
  if (bootShot && bootShot.data && hostShot && hostShot.data) {
    fs.mkdirSync(path.resolve('.cache'), { recursive: true });
    fs.writeFileSync(path.resolve('.cache/qa-guest-start.png'), Buffer.from(bootShot.data, 'base64'));
    fs.writeFileSync(path.resolve('.cache/qa-host-start.png'), Buffer.from(hostShot.data, 'base64'));
    console.log('start screenshots -> .cache/qa-guest-start.png / .cache/qa-host-start.png');
  }

  // ---- 1) 主机摇杆：联机中开房方也必须能本地移动 ----
  const a0 = info(await A.eval(probe));
  await A.eval(`(function(){var M=window.__RIFT__.M;M._vr_move(1,0);
    for(var i=0;i<90;i++)M._vr_update(1/60);return 'ok';})()`);
  await sleep(300);
  const a1 = info(await A.eval(probe));
  await A.eval(`window.__RIFT__.M._vr_move(0, 0); 'ok'`);
  const hostMove = Math.abs(a1.px - a0.px) + Math.abs(a1.py - a0.py);
  check('开房方能移动', hostMove > 20, `玩家坐标 (${a0.px},${a0.py}) -> (${a1.px},${a1.py}) Δ=${hostMove}`);

  // ---- 2) 客机输入：真实摇杆 pointer 事件 -> 中转 -> 主机 -> 快照回放 ----
  await B.send('Page.bringToFront');   // 让客机 40ms 输入定时器正常跑
  await sleep(300);
  const b0 = info(await B.eval(probe));
  const ea0 = info(await A.eval(probe));
  await B.eval(`(function(){var s=document.getElementById('stick'),r=s.getBoundingClientRect();
    var cx=r.left+r.width/2, cy=r.top+r.height/2;
    function pe(t,x,y){s.dispatchEvent(new PointerEvent(t,{pointerId:7,clientX:x,clientY:y,bubbles:true,cancelable:true}));}
    pe('pointerdown',cx,cy); pe('pointermove',cx+62,cy-30);
    window.__netHold=setInterval(function(){pe('pointermove',cx+62,cy-30);},60);
    return 'ok';})()`);
  await sleep(1000);
  // 输入包到主机后推进模拟，才能看到远端英雄真的走了
  await A.eval(`(function(){var M=window.__RIFT__.M;for(var i=0;i<120;i++)M._vr_update(1/60);return 'ok';})()`);
  await A.send('Page.bringToFront');   // 让主机 50ms 快照广播定时器正常跑
  await sleep(1100);
  await B.send('Page.bringToFront');   // 让客机 55ms 收包定时器正常跑（线上 RTT 更长）
  await sleep(1100);
  await B.eval(`(function(){var M=window.__RIFT__.M;for(var i=0;i<4;i++)M._vr_update(1/60);return 'ok';})()`);
  const b1 = info(await B.eval(probe));
  const ea1 = info(await A.eval(probe));
  await B.eval(`clearInterval(window.__netHold);(function(){var s=document.getElementById('stick');
    s.dispatchEvent(new PointerEvent('pointerup',{pointerId:7,bubbles:true,cancelable:true}));return 'ok';})()`);
  const foeMove = Math.abs(ea1.ex - ea0.ex) + Math.abs(ea1.ey - ea0.ey);
  const guestMove = Math.abs(b1.px - b0.px) + Math.abs(b1.py - b0.py);
  check('加入方能移动（主机看到远端英雄位移）', foeMove > 20,
    `主机侧敌人 (${ea0.ex},${ea0.ey}) -> (${ea1.ex},${ea1.ey}) Δ=${foeMove}`);
  check('加入方画面同步自己的位移', guestMove > 10,
    `客机自己 (${b0.px},${b0.py}) -> (${b1.px},${b1.py}) Δ=${guestMove}`);

  // ---- 3) 主机后台 / 定时器驱动：两端时间都要继续走 ----
  const t0 = info(await B.eval(probe)).time;
  await A.eval(`(function(){var M=window.__RIFT__.M;for(var i=0;i<180;i++)M._vr_update(1/60);return 'ok';})()`);
  await A.send('Page.bringToFront');           // 主机前台，50ms 快照广播正常跑
  await sleep(900);
  await B.send('Page.bringToFront');           // 客机前台，55ms 收包 + rAF 刷 HUD
  await sleep(900);
  // hud() 读的是 writeHud 的缓存，后台标签 rAF 被节流时补几帧即可
  await B.eval(`(function(){var M=window.__RIFT__.M;for(var i=0;i<4;i++)M._vr_update(1/60);return 'ok';})()`);
  const ta = info(await A.eval(probe)).time;
  const tb = info(await B.eval(probe)).time;
  check('对局时间不冻结（主机模拟 + 客机快照）', ta - t0 >= 2 && tb - t0 >= 2,
    `t0=${t0} -> host=${ta} guest=${tb}`);

  // ---- 5) 客机位移平滑度：插值如果"一顿一顿"，相邻采样会出现大量 0 和大跳 ----
  await B.send('Page.bringToFront');
  await sleep(300);
  await B.eval(`(function(){var s=document.getElementById('stick'),r=s.getBoundingClientRect();
    var cx=r.left+r.width/2, cy=r.top+r.height/2;
    function pe(t,x,y){s.dispatchEvent(new PointerEvent(t,{pointerId:9,clientX:x,clientY:y,bubbles:true,cancelable:true}));}
    pe('pointerdown',cx,cy); pe('pointermove',cx,cy-60);
    window.__netHold2=setInterval(function(){pe('pointermove',cx,cy-60);},60);
    return 'ok';})()`);
  await sleep(700);
  const smooth = await B.eval(`new Promise(function(res){
    var M=window.__RIFT__.M, ys=[], fs=[], last=0, s0=(window.__snapN||0);
    function f(ts){ if(last) fs.push(ts-last); last=ts; ys.push(M._vr_debug(1)); requestAnimationFrame(f); }
    requestAnimationFrame(f);
    setTimeout(function(){
      res(JSON.stringify({ys:ys, fs:fs, snaps:(window.__snapN||0)-s0}));
    }, 1500);
  })`);
  await B.eval(`clearInterval(window.__netHold2);(function(){var s=document.getElementById('stick');
    s.dispatchEvent(new PointerEvent('pointerup',{pointerId:9,bubbles:true,cancelable:true}));return 'ok';})()`);
  let sample = {};
  try { sample = JSON.parse(smooth); } catch (e) { sample = {}; }
  const ys = Array.isArray(sample.ys) ? sample.ys : [];
  const fsArr = Array.isArray(sample.fs) ? sample.fs : [];
  const rafMs = fsArr.length ? fsArr.reduce((a, b) => a + b, 0) / fsArr.length : 0;
  const ds = [];
  for (let i = 1; i < ys.length; i++) ds.push(Math.abs(ys[i] - ys[i - 1]));
  const dmean = ds.length ? ds.reduce((a, b) => a + b, 0) / ds.length : 0;
  const dsd = ds.length
    ? Math.sqrt(ds.reduce((a, b) => a + (b - dmean) * (b - dmean), 0) / ds.length)
    : 0;
  const dcv = dmean > 0.01 ? dsd / dmean : 9;
  const still = ds.length ? ds.filter((d) => d < 0.6).length / ds.length : 1;
  const dbgHost = info(await A.eval(
    `JSON.stringify({try:window.__sendTry||0,ok:window.__sendOk||0,fail:window.__sendFail||0,thr:window.__sendThrow||0})`));
  const dbgGuest = info(await B.eval(
    `JSON.stringify({poll:window.__pollN||0,err:window.__pollErr||0,msg:window.__msgN||0,snap:window.__snapN||0,bytes:window.__snapBytes||0})`));
  console.log(`  诊断：rAF=${rafMs.toFixed(1)}ms 快照=${sample.snaps || 0} 包/1.5s`);
  // 主机侧帧率采样：联机主机也在实时模拟，卡顿会直接反映在这里
  let hostFrames = [];
  try {
    hostFrames = JSON.parse(await A.eval(`new Promise(function(res){
      var fs=[],last=0,n=0;
      function f(ts){ if(last) fs.push(ts-last); last=ts;
        if(++n<90) requestAnimationFrame(f); else res(JSON.stringify(fs)); }
      requestAnimationFrame(f);
    })`)) || [];
  } catch (e) { hostFrames = []; }
  const hf = hostFrames.slice(2);
  const hAvg = hf.length ? hf.reduce((a, b) => a + b, 0) / hf.length : 0;
  const hWorst = hf.length ? Math.max.apply(null, hf) : 0;
  console.log(`  主机帧：avg=${hAvg.toFixed(1)}ms worst=${hWorst.toFixed(1)}ms`);
  const hostNet = await A.eval(`window.__netDebug ? JSON.stringify(window.__netDebug()) : 'n/a'`);
  console.log('  主机发送：', JSON.stringify(dbgHost), ' 客机轮询：', JSON.stringify(dbgGuest));
  console.log('  主机联机状态：', hostNet);
  // 断流时把客机侧联机状态一起打出来，区分「房间被清 / 轮询卡住 / 网关报错」
  const guestNet = await B.eval(`window.__netDebug ? JSON.stringify(window.__netDebug()) : 'n/a'`);
  console.log('  客机联机状态：', guestNet);
  // 把 >=400 的响应正文打出来，区分「游戏服务房间失效」和「网关鉴权错误页」
  for (const [tag, C] of [['host', A], ['guest', B]]) {
    for (const e of C.badResponses.slice(-2)) {
      const rb = await C.send('Network.getResponseBody', { requestId: e.id });
      const body = (rb && rb.body) || '';
      console.log(`  ${tag} HTTP ${e.status} ${e.url.split('?')[0]} body=${body.slice(0, 160).replace(/\s+/g, ' ')}`);
    }
  }
  check('客机位移平滑（插值不一顿一顿）', dcv < 1.0 && still < 0.55,
    `样本=${ds.length} 帧位移均值=${dmean.toFixed(2)} CV=${dcv.toFixed(2)} 静止帧=${(still * 100).toFixed(0)}%`);

  // ---- 4) 画面稳定性：让客机前台，连续采样画布亮度，检查黑帧 / 剧烈跳变 ----
  await B.send('Page.bringToFront');
  await sleep(500);
  const lum = await B.eval(`new Promise(function(res){
    var c=document.getElementById('cv')||document.querySelector('canvas');
    var out=[]; function sample(){
      try{var d=c.getContext('2d').getImageData(0,0,c.width,c.height).data,s=0,n=0;
        for(var i=0;i<d.length;i+=4*101){s+=(d[i]+d[i+1]+d[i+2])/3;n++;}
        out.push(Math.round(s/n));}catch(e){out.push(-1);}
    }
    var k=0;var t=setInterval(function(){sample();if(++k>=6){clearInterval(t);res(JSON.stringify(out));}},140);
  })`);
  let vals = [];
  try { vals = JSON.parse(lum); } catch (e) { vals = []; }
  let maxJump = 0;
  for (let i = 1; i < vals.length; i++) maxJump = Math.max(maxJump, Math.abs(vals[i] - vals[i - 1]));
  const noBlack = vals.length === 6 && vals.every((v) => v > 8);
  check('客机画面无黑帧 / 无闪烁跳变', noBlack && maxJump < 26,
    `亮度=${JSON.stringify(vals)} 最大相邻差=${maxJump}`);

  // 存一张客机实拍，人工核对英雄不再被顶到屏幕最上方
  const shot = await B.send('Page.captureScreenshot', { format: 'png', fromSurface: true });
  if (shot && shot.data) {
    fs.mkdirSync(path.resolve('.cache'), { recursive: true });
    fs.writeFileSync(path.resolve('.cache/qa-guest.png'), Buffer.from(shot.data, 'base64'));
    console.log('guest screenshot -> .cache/qa-guest.png');
  }

  // ---- 5.5) 播报与经济：普通野怪不刷顶部播报；击杀英雄才有播报 + 赏金递减 ----
  await A.send('Page.bringToFront');
  const campFeed = await A.eval(`(function(){var R=window.__RIFT__,M=R.M;
    var s=Math.round(R.hud()[269]);
    // 单路地图的营地在 (620,3900)，多路在 (660,3450)
    M._vr_debug_warp(${ONLINE_MODE === 0 ? '620,3872' : '660,3422'});
    for(var k=0;k<900;k++){ if(k%18===0)M._vr_attack(); M._vr_update(1/60); }
    return JSON.stringify({before:s, after:Math.round(R.hud()[269]), type:Math.round(R.hud()[270])}); })()`);
  const cf = info(campFeed);
  // 多人局里队友可能在同时打团，播报序号本身可能变；只要不是"野怪"类型(2)就算过
  check('普通野怪击杀不再刷顶部播报', cf.after === cf.before || cf.type !== 2,
    `seq ${cf.before} -> ${cf.after}，最新类型=${cf.type}`);

  const bounty = await A.eval(`(function(){var R=window.__RIFT__,M=R.M;
    var g0=R.hud()[5], s0=Math.round(R.hud()[269]);
    M._vr_debug_kill_hero(${TEAM_SIZE},1);
    M._vr_update(1/60);   // HUD 是 writeHud() 刷的，不推一帧读到的还是旧值
    var g1=R.hud()[5], s1=Math.round(R.hud()[269]);
    M._vr_debug_kill_hero(${TEAM_SIZE},1);
    M._vr_update(1/60);
    var g2=R.hud()[5], s2=Math.round(R.hud()[269]);
    return JSON.stringify({d1:Math.round((g1-g0)*10)/10, d2:Math.round((g2-g1)*10)/10,
      s1:s1-s0, s2:s2-s1, left:Math.round(M._vr_hero_stat(${TEAM_SIZE},25))}); })()`);
  const bt = info(bounty);
  check('击杀赏金符合递减（200 → 144）', Math.abs(bt.d1 - 200) < 1 && Math.abs(bt.d2 - 144) < 1,
    `第一笔 ${bt.d1} / 第二笔 ${bt.d2}`);
  check('英雄击杀有播报（每次 +1 条）', bt.s1 === 1 && bt.s2 === 1,
    `seq +${bt.s1} / +${bt.s2}`);
  check('被连续击杀后赏金跌到 104 左右', bt.left >= 100 && bt.left <= 108, `剩余赏金 ${bt.left}`);

  // 客机在后台时轮询定时器会被节流到 ~1s，先切前台再等一包快照
  await B.send('Page.bringToFront');
  await sleep(900);
  // 手机流量 RTT + 后台节流都会让最后一包晚到，最多重试 3 秒再判失败
  let fa = info(await A.eval(probe)), fb = info(await B.eval(probe));
  for (let t = 0; t < 12 && !(fa.feedSeq === fb.feedSeq && fa.feedSeq > 0); t++) {
    await sleep(250);
    await B.eval(`(function(){var M=window.__RIFT__.M;for(var i=0;i<3;i++)M._vr_update(1/60);return 'ok';})()`);
    fb = info(await B.eval(probe));
  }
  check('击杀播报经快照同步到客机',
    fa.feedSeq > 0 && fa.feedSeq === fb.feedSeq && fa.feedType === fb.feedType,
    `host seq=${fa.feedSeq} type=${fa.feedType} / guest seq=${fb.feedSeq} type=${fb.feedType}`);

  // ---- 5.7) 手动加点经快照同步：主机给玩家英雄加点，客机摘要要一致 ----
  await A.send('Page.bringToFront');
  await A.eval(`(function(){var M=window.__RIFT__.M;
    for(var k=0;k<3;k++) M._vr_skill_upgrade(k);   // 尽量加点（有几点加几点）
    M._vr_update(1/60); return 'ok';})()`);
  await sleep(500);
  await B.send('Page.bringToFront');
  await sleep(1500);   // 等一包 v10 快照带过来
  await B.eval(`(function(){var M=window.__RIFT__.M;for(var i=0;i<4;i++)M._vr_update(1/60);return 'ok';})()`);
  const ska = info(await A.eval(probe));
  const skb = info(await B.eval(probe));
  // 主机/客机的英雄列表顺序互为镜像（各自玩家在前），排序后比较集合
  const rankA = (ska.skillRanks || '').split(',').sort().join(',');
  const rankB = (skb.skillRanks || '').split(',').sort().join(',');
  check('技能加点经快照同步到客机',
    rankA === rankB && /[1-9]/.test(rankA),
    `host=[${rankA}] guest=[${rankB}]`);

  // ---- 5.8) 客机主动加点 -> 主机权威生效（回归 BUG：客机技能点被主机当 AI 花光）----
  // 修复前：主机把 remoteHero 当 AI，开局就自动加满，客机点的「+」静默失败；
  // 修复后：remoteHero 留 1 点给客机，这里发加点请求，主机端 rank 应增加。
  await A.send('Page.bringToFront');
  await sleep(400);
  const beforeUp = info(await A.eval(probe));
  await B.send('Page.bringToFront');
  const sent = await B.eval(`window.__RIFT__.skillUp ? window.__RIFT__.skillUp(0) : 'no-probe'`);
  await sleep(1600);
  await A.send('Page.bringToFront');
  const afterUp = info(await A.eval(probe));
  check('客机主动加点经上行在主机生效',
    sent === 'sent' && (afterUp.skillRanks || '') !== (beforeUp.skillRanks || ''),
    `发送=${sent} 主机 host=[${beforeUp.skillRanks}] -> [${afterUp.skillRanks}]`);

  // ---- 5.9) 客机买/卖装备 -> 主机权威结算 + 快照同步（bit5/bit6）----
  // 客机不能直接改自己的镜像英雄，否则下一包快照就会把本地改动覆盖掉。
  // 客机 HUD 完全来自主机快照：客机本地不会结算买/卖，所以它的装备数变化
  // 就证明主机权威执行了请求并把结果同步回来（别去读主机玩家的装备格）。
  const itemProbe = `JSON.stringify({gold:window.__RIFT__.hud()[5],items:window.__RIFT__.hud()[189]})`;
  await B.send('Page.bringToFront');
  const guestBeforeBuy = info(await B.eval(itemProbe));
  const buyReq = await B.eval(`window.__RIFT__.shopBuy ? window.__RIFT__.shopBuy(0) : 'no-probe'`);
  await sleep(1700);
  const guestAfterBuy = info(await B.eval(itemProbe));
  check('客机买装备经上行在主机生效并同步回客机',
    buyReq === 'sent' && guestAfterBuy.items === guestBeforeBuy.items + 1 &&
    guestAfterBuy.gold < guestBeforeBuy.gold,
    `请求=${buyReq} 客机 ${guestBeforeBuy.items}->${guestAfterBuy.items} 金币 ${Math.round(guestBeforeBuy.gold)}->${Math.round(guestAfterBuy.gold)}`);

  const sellReq = await B.eval(`window.__RIFT__.shopSell ? window.__RIFT__.shopSell(0) : 'no-probe'`);
  await sleep(1700);
  const guestAfterSell = info(await B.eval(itemProbe));
  check('客机卖装备经上行在主机折价返还',
    sellReq === 'sent' && guestAfterSell.items === guestBeforeBuy.items &&
    guestAfterSell.gold >= guestAfterBuy.gold + 145,
    `请求=${sellReq} 客机 ${guestAfterBuy.items}->${guestAfterSell.items} 金币 ${Math.round(guestAfterBuy.gold)}->${Math.round(guestAfterSell.gold)}`);

  // ---- 6) 客机主动退出：主机要收到提示，而不是一直干等
  await B.eval(`document.getElementById('btn-quit').click(); 'ok'`);
  await sleep(1800);
  const hostMsg = await A.eval(`document.getElementById('host-status').textContent`);
  check('客机退出后主机有提示', /对手已离开|重新创建/.test(hostMsg || ''), hostMsg);

  const failed = results.filter((r) => !r.ok);
  console.log(`\nSUMMARY: ${results.length - failed.length}/${results.length} passed`);
  if (failed.length) process.exitCode = 1;
} finally {
  try { A && A.ws.close(); B && B.ws.close(); } catch (e) {}
  proc.kill();
  await sleep(200);
}
