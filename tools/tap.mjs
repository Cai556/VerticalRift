// =============================================================================
//  tools/tap.mjs —— 用真实触摸事件点一下页面元素，验证手机上到底能不能点
//
//  用法：
//    node tools/tap.mjs <url> "<selector>" [w] [h] [waitMs]
//
//  说明：Runtime.evaluate 里的 element.click() 走的是合成 click，绕过了
//        触摸→指针→click 的完整链路，测不出"手机上点不动"的问题。
//        这里用 CDP 的 Input.dispatchTouchEvent 真发一次 touchstart/touchend，
//        并且打开 touch 模拟，更接近真机。
// =============================================================================
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';

const EDGE = 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe';
const PORT = 9336;

const [url, selector, wArg, hArg, waitArg] = process.argv.slice(2);
if (!url || !selector) {
  console.error('usage: node tools/tap.mjs <url> <selector> [w] [h] [waitMs]');
  process.exit(1);
}
const W = Number(wArg || 414);
const H = Number(hArg || 896);
const WAIT = Number(waitArg || 4200);

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

const profile = path.resolve('.cache/edge-profile-tap');
fs.mkdirSync(profile, { recursive: true });

const proc = spawn(EDGE, [
  '--headless=new',
  `--remote-debugging-port=${PORT}`,
  `--user-data-dir=${profile}`,
  '--disable-gpu',
  '--no-first-run',
  '--no-default-browser-check',
  '--disable-extensions',
  '--mute-audio',
  '--hide-scrollbars',
  'about:blank'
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
  return r && r.result ? r.result.value : undefined;
}

try {
  const wsUrl = await findTarget();
  ws = new WebSocket(wsUrl);
  await new Promise((res, rej) => { ws.onopen = res; ws.onerror = rej; });
  ws.onmessage = (ev) => {
    const m = JSON.parse(ev.data);
    if (m.id && pending.has(m.id)) {
      const { resolve, reject } = pending.get(m.id);
      pending.delete(m.id);
      m.error ? reject(new Error(JSON.stringify(m.error))) : resolve(m.result);
    }
  };

  await send('Page.enable');
  await send('Runtime.enable');
  await send('Network.enable');
  await send('Network.setCacheDisabled', { cacheDisabled: true });
  await send('Emulation.setDeviceMetricsOverride', {
    width: W, height: H, deviceScaleFactor: 2, mobile: true
  });
  await send('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 });
  await send('Page.navigate', { url });
  await sleep(WAIT);

  const rect = await evaluate(
    `(function(){var e=document.querySelector(${JSON.stringify(selector)});` +
    `if(!e)return null;var r=e.getBoundingClientRect();` +
    `return [r.left+r.width/2, r.top+r.height/2];})()`
  );
  if (!rect) throw new Error('找不到元素: ' + selector);

  const [x, y] = rect;
  const hit = await evaluate(
    `(function(){var e=document.elementFromPoint(${x},${y});` +
    `return e?e.tagName+'#'+(e.id||'')+'.'+(e.className||''):'null';})()`
  );

  const touch = [{ x, y, radiusX: 8, radiusY: 8, force: 1, id: 1 }];
  await send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: touch });
  await sleep(60);
  await send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
  await sleep(450);

  // 可选的第二次点击：用来验证"打开面板后再点里面的东西"能不能生效
  if (process.env.TAP2) {
    const r2 = await evaluate(
      `(function(){var e=document.querySelector(${JSON.stringify(process.env.TAP2)});` +
      `if(!e)return null;var r=e.getBoundingClientRect();` +
      `return [r.left+r.width/2, r.top+r.height/2];})()`
    );
    if (r2) {
      // 第二步可能是切换后的新界面（带 240ms 入场动画），多等一会儿再点
      await sleep(900);
      const hit2 = await evaluate(
        `(function(){var e=document.elementFromPoint(${r2[0]},${r2[1]});` +
        `return e?e.tagName+'#'+(e.id||'')+'.'+(e.className||''):'null';})()`
      );
      const t2 = [{ x: r2[0], y: r2[1], radiusX: 8, radiusY: 8, force: 1, id: 2 }];
      await send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints: t2 });
      await sleep(60);
      await send('Input.dispatchTouchEvent', { type: 'touchEnd', touchPoints: [] });
      await sleep(450);
      process.stdout.write('TAP2: ' + JSON.stringify({ hit2, at: [Math.round(r2[0]), Math.round(r2[1])] }) + '\n');
    }
  }

  const state = await evaluate(`JSON.stringify(window.__TAP_STATE__ ? window.__TAP_STATE__() : null)`);
  const after = process.env.AFTER ? await evaluate(process.env.AFTER) : undefined;
  console.log('TAP:', JSON.stringify({ hit, at: [Math.round(x), Math.round(y)], state, after }));
} finally {
  try { ws && ws.close(); } catch (e) { /* ignore */ }
  proc.kill();
  await sleep(200);
}
