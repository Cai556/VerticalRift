// 手动技能加点 + 等级系统专项回归
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';

const EDGE = 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe';
const PORT = 9341;
const URL = process.argv[2] || 'http://127.0.0.1:8766/index.html';
const MODE = Number(process.env.MODE || 0);
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

fs.mkdirSync(path.resolve('.cache/edge-profile-skillpts'), { recursive: true });
const proc = spawn(EDGE, [
  '--headless=new', `--remote-debugging-port=${PORT}`,
  `--user-data-dir=${path.resolve('.cache/edge-profile-skillpts')}`,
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
  return new Promise((resolve) => {
    const id = ++msgId;
    pending.set(id, resolve);
    ws.send(JSON.stringify({ id, method, params }));
  });
}
async function evaluate(expression) {
  const r = await send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true });
  if (r && r.exceptionDetails) return 'EXCEPTION: ' + JSON.stringify(r.exceptionDetails);
  return r && r.result ? r.result.value : undefined;
}

const results = [];
function check(name, ok, detail) {
  results.push({ name, ok: !!ok });
  console.log((ok ? 'PASS  ' : 'FAIL  ') + name + '  ' + (detail || ''));
}

try {
  ws = new WebSocket(await findTarget());
  await new Promise((res, rej) => { ws.onopen = res; ws.onerror = rej; });
  ws.onmessage = (ev) => {
    const m = JSON.parse(ev.data);
    if (m.id && pending.has(m.id)) { pending.get(m.id)(m.result || m); pending.delete(m.id); }
  };
  await send('Page.enable');
  await send('Runtime.enable');
  await send('Emulation.setDeviceMetricsOverride', { width: 390, height: 844, deviceScaleFactor: 1, mobile: true });
  await send('Page.navigate', { url: URL });

  for (let i = 0; i < 80; i++) {
    if (await evaluate(`!!(window.__RIFT__ && window.__RIFT__.M)`)) break;
    await sleep(250);
  }
  await sleep(500);
  for (let i = 0; i < 40; i++) {
    const gone = await evaluate(`(function(){var s=document.getElementById('splash');
      if(!s) return true; var st=getComputedStyle(s);
      return st.display==='none'||st.opacity==='0'||s.classList.contains('gone');})()`);
    if (gone) break;
    await sleep(150);
  }
  await sleep(300);

  await evaluate(`document.querySelector('.mode[data-mode="${MODE}"]').click(); 'ok'`);
  await sleep(350);
  await evaluate(`document.getElementById('btn-to-hero').click(); 'ok'`);
  await sleep(350);
  await evaluate(`document.getElementById('btn-start').click(); 'ok'`);
  await sleep(700);
  await evaluate(`(function(){var M=window.__RIFT__.M;for(var i=0;i<260;i++)M._vr_update(1/60);return 'ok';})()`);
  await sleep(150);

  const init = JSON.parse(await evaluate(`(function(){var R=window.__RIFT__;
    return JSON.stringify({lv:R.hud()[2], pts:R.hud()[284], r0:R.hud()[281],r1:R.hud()[282],r2:R.hud()[283]});})()`));
  check('1 级开局有 1 技能点、三个技能都未点', init.lv === 1 && init.pts === 1 && init.r0 === 0 && init.r1 === 0 && init.r2 === 0,
    JSON.stringify(init));

  const ultEarly = await evaluate(`window.__RIFT__.M._vr_skill_upgrade(2)`);
  check('1 级不能给大招加点', ultEarly === 0, `返回 ${ultEarly}`);

  const up0 = await evaluate(`window.__RIFT__.M._vr_skill_upgrade(0)`);
  const after0 = JSON.parse(await evaluate(`(function(){var R=window.__RIFT__,M=R.M;M._vr_update(1/60);
    return JSON.stringify({pts:R.hud()[284], r0:R.hud()[281]});})()`));
  check('1 级加一个技能后点数归零', up0 === 1 && after0.pts === 0 && after0.r0 === 1, JSON.stringify(after0));

  const up1 = await evaluate(`window.__RIFT__.M._vr_skill_upgrade(1)`);
  check('1 级点数用完后不能再加第二个技能', up1 === 0, `返回 ${up1}`);

  await evaluate(`(function(){var M=window.__RIFT__.M;M._vr_debug_xp(9999);M._vr_update(1/60);return 'ok';})()`);
  const lv2 = JSON.parse(await evaluate(`(function(){var R=window.__RIFT__;
    return JSON.stringify({lv:R.hud()[2],pts:R.hud()[284]});})()`));
  check('升级给技能点', lv2.lv >= 2 && lv2.pts >= 1, JSON.stringify(lv2));
  const up1b = await evaluate(`window.__RIFT__.M._vr_skill_upgrade(1)`);
  const after1 = JSON.parse(await evaluate(`(function(){var R=window.__RIFT__,M=R.M;M._vr_update(1/60);
    return JSON.stringify({pts:R.hud()[284],r1:R.hud()[282]});})()`));
  check('2 级可以加第二个技能', up1b === 1 && after1.r1 === 1, JSON.stringify(after1));

  await evaluate(`(function(){var M=window.__RIFT__.M;var g=0;
    while(window.__RIFT__.hud()[2]<4 && g++<40){M._vr_debug_xp(9999);M._vr_update(1/60);}return 'ok';})()`);
  const upUlt = await evaluate(`window.__RIFT__.M._vr_skill_upgrade(2)`);
  const afterUlt = JSON.parse(await evaluate(`(function(){var R=window.__RIFT__,M=R.M;M._vr_update(1/60);
    return JSON.stringify({lv:R.hud()[2],r2:R.hud()[283]});})()`));
  check('4 级后可以加大招', upUlt === 1 && afterUlt.r2 === 1, JSON.stringify(afterUlt));

  await evaluate(`(function(){var M=window.__RIFT__.M;for(var k=0;k<40;k++){M._vr_debug_xp(99999);M._vr_update(1/60);}return 'ok';})()`);
  const maxLv = await evaluate(`window.__RIFT__.hud()[2]`);
  check('等级上限 15', maxLv <= 15 && maxLv >= 13, `当前 ${maxLv}`);

  const ranks = JSON.parse(await evaluate(`(function(){var R=window.__RIFT__;
    return JSON.stringify({r0:R.hud()[281],r1:R.hud()[282],r2:R.hud()[283]});})()`));
  check('三个技能等级都已正确加点', ranks.r0 >= 1 && ranks.r1 >= 1 && ranks.r2 >= 1, JSON.stringify(ranks));

  // ---- 8) 满级 15 级的技能点能全部花完（上限合计=15，不该剩点）----
  const spend = JSON.parse(await evaluate(`(function(){var M=window.__RIFT__.M;
    // 循环加点直到三个技能都无法再点
    for(var guard=0; guard<40; guard++){
      var did=false;
      for(var k=0;k<3;k++) if(M._vr_skill_upgrade(k)) did=true;
      if(!did) break;
    }
    M._vr_update(1/60);
    var R=window.__RIFT__;
    return JSON.stringify({pts:R.hud()[284], r0:R.hud()[281],r1:R.hud()[282],r2:R.hud()[283], lv:R.hud()[2]});})()`));
  check('满级技能点可全部花完（不剩废点）', spend.pts === 0,
    `等级 ${spend.lv} 剩余 ${spend.pts} 点，rank=${spend.r0}/${spend.r1}/${spend.r2}`);

  const passed = results.filter(r => r.ok).length;
  console.log(`SUMMARY: ${passed}/${results.length} passed`);
  process.exitCode = passed === results.length ? 0 : 1;
} catch (e) {
  console.error('ERROR', e);
  process.exitCode = 2;
} finally {
  try { ws && ws.close(); } catch (e) {}
  proc.kill('SIGKILL');
}
