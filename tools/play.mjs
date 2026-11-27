// =============================================================================
//  tools/play.mjs —— 自动开局 + 截图 + 可选断言
//
//  用法：
//    MODE=2 ROLE=0 EVAL='...' node tools/play.mjs shots/x.png 414 896
//    CLIP=x,y,w,h  DSF=2  与 shot.mjs 一致
//
//  说明：直接调 _vr_start_mode 会绕过 startMatch()，画布不出画面，
//        所以这里走真实流程：.mode → #btn-to-hero → 英雄格 → #btn-start。
// =============================================================================
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';

const EDGE = 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe';
const PORT = 9338;
const URL = process.env.URL || 'http://127.0.0.1:8766/index.html';
const MODE = Number(process.env.MODE || 2);
const ROLE = Number(process.env.ROLE || 0);
const WAIT = Number(process.env.WAIT || 4200);
const [out, wArg, hArg] = process.argv.slice(2);
if (!out) { console.error('usage: MODE=2 node tools/play.mjs out.png [w] [h]'); process.exit(1); }
const W = Number(wArg || 414);
const H = Number(hArg || 896);
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

const profile = path.resolve('.cache/edge-profile-play');
fs.mkdirSync(profile, { recursive: true });
const proc = spawn(EDGE, [
  '--headless=new', `--remote-debugging-port=${PORT}`,
  `--user-data-dir=${profile}`,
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

try {
  ws = new WebSocket(await findTarget());
  await new Promise((res, rej) => { ws.onopen = res; ws.onerror = rej; });
  ws.onmessage = (ev) => {
    const m = JSON.parse(ev.data);
    if (m.id && pending.has(m.id)) {
      const p = pending.get(m.id);
      pending.delete(m.id);
      m.error ? p.reject(new Error(JSON.stringify(m.error))) : p.resolve(m.result);
    }
  };
  await send('Page.enable');
  await send('Runtime.enable');
  await send('Network.enable');
  // 样式表是 max-age=300 的，改 CSS 后不清缓存会看到旧布局
  await send('Network.setCacheDisabled', { cacheDisabled: true });
  await send('Emulation.setDeviceMetricsOverride', {
    width: W, height: H, deviceScaleFactor: Number(process.env.DSF || 2), mobile: true
  });
  await send('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 });
  await send('Page.navigate', { url: URL });

  for (let i = 0; i < 100; i++) {
    if (await evaluate(`!!(window.__RIFT__ && window.__RIFT__.M)`)) break;
    await sleep(250);
  }
  for (let i = 0; i < 40; i++) {
    if (await evaluate(`(function(){var s=document.getElementById('splash');
      if(!s) return true; var st=getComputedStyle(s);
      return s.classList.contains('out') || st.pointerEvents==='none' || st.display==='none' || +st.opacity < 0.05;})()`)) break;
    await sleep(200);
  }
  await evaluate(`document.querySelector('.mode[data-mode="${MODE}"]').click(); 'ok'`);
  await sleep(200);
  await evaluate(`document.getElementById('btn-to-hero').click(); 'ok'`);
  await sleep(500);
  await evaluate(`(function(){var t=document.querySelector('.hero-tile[data-role="${ROLE}"]');
    if(t) t.click(); return 'ok';})()`);
  await sleep(250);
  await evaluate(`document.getElementById('btn-start').click(); 'ok'`);
  for (let i = 0; i < 40; i++) {
    if (await evaluate(`document.getElementById('scr-game').classList.contains('active')`)) break;
    await sleep(150);
  }
  await sleep(WAIT);

  if (process.env.PRE_EVAL) console.log('PRE:', await evaluate(process.env.PRE_EVAL));
  if (process.env.EVAL) console.log('EVAL:', await evaluate(process.env.EVAL));

  // TOUCH_DRAG="x1,y1,x2,y2[,steps]"：真实触摸拖拽（测小地图取景框、摇杆）
  if (process.env.TOUCH_DRAG) {
    const p = process.env.TOUCH_DRAG.split(',').map(Number);
    const steps = p[4] || 6;
    const [x1, y1, x2, y2] = p;
    await send('Input.dispatchTouchEvent', {
      type: 'touchStart',
      touchPoints: [{ x: x1, y: y1, radiusX: 6, radiusY: 6, force: 1, id: 7 }]
    });
    for (let s = 1; s <= steps; s++) {
      const x = x1 + (x2 - x1) * s / steps;
      const y = y1 + (y2 - y1) * s / steps;
      await send('Input.dispatchTouchEvent', {
        type: 'touchMove',
        touchPoints: [{ x, y, radiusX: 6, radiusY: 6, force: 1, id: 7 }]
      });
      await sleep(40);
    }
    await send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
    // HOLD=1：拖到终点先别松手，跑 HOLD_EVAL / 拍 HOLD_SHOT，再抬手。
    // 用来验证"按住技能 → 拖进取消圆"这种中间态。
    if (process.env.HOLD) {
      if (process.env.HOLD_EVAL) console.log('HOLD:', await evaluate(process.env.HOLD_EVAL));
      if (process.env.HOLD_SHOT) {
        const hs = await send('Page.captureScreenshot', { format: 'png', fromSurface: true });
        fs.writeFileSync(process.env.HOLD_SHOT, Buffer.from(hs.data, 'base64'));
        console.log('HOLD SHOT:', process.env.HOLD_SHOT);
      }
    }
    // cd 的触摸序列有时候会被浏览器提前判成"已结束"，此时再发 touchEnd 会报
    // -32602（Must send a TouchStart first），这不是被测代码的问题，吞掉即可
    try { await send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] }); }
    catch (err) { /* 触摸已被系统终止 */ }
    await sleep(300);
    console.log('DRAG:', JSON.stringify({ from: [x1, y1], to: [x2, y2] }));
  }

  if (process.env.POST_WAIT) await sleep(Number(process.env.POST_WAIT));
  if (process.env.EVAL2) console.log('EVAL2:', await evaluate(process.env.EVAL2));
  if (process.env.FINAL_WAIT) await sleep(Number(process.env.FINAL_WAIT));

  let shotParams = { format: 'png', fromSurface: true };
  if (process.env.CLIP) {
    const [cx, cy, cw, ch] = process.env.CLIP.split(',').map(Number);
    shotParams.clip = { x: cx, y: cy, width: cw, height: ch, scale: 1 };
  }
  const shot = await send('Page.captureScreenshot', shotParams);
  fs.mkdirSync(path.dirname(out), { recursive: true });
  fs.writeFileSync(out, Buffer.from(shot.data, 'base64'));
  console.log('saved', out);
} finally {
  try { ws && ws.close(); } catch (e) { /* ignore */ }
  proc.kill();
  await sleep(200);
}
