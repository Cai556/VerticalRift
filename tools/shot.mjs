// =============================================================================
//  tools/shot.mjs —— 用 DevTools 协议精确控制视口并截图
//
//  用法：
//    node tools/shot.mjs "http://127.0.0.1:8765/_shot.html?fast=20" shots/a.png 414 896 2500
//
//  说明：headless 模式下的 --window-size 与真实 CSS 视口并不一致，
//        所以这里用 Emulation.setDeviceMetricsOverride 强制设定，保证截图可信。
// =============================================================================
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';

const EDGE = 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe';
const PORT = 9335;

const [url, out, wArg, hArg, waitArg] = process.argv.slice(2);
if (!url || !out) {
  console.error('usage: node tools/shot.mjs <url> <out.png> [w] [h] [waitMs]');
  process.exit(1);
}
const W = Number(wArg || 414);
const H = Number(hArg || 896);
const WAIT = Number(waitArg || 2200);

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

const profile = path.resolve('.cache/edge-profile');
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
    width: W, height: H, deviceScaleFactor: Number(process.env.DSF || 2), mobile: true
  });
  await send('Page.navigate', { url });
  await sleep(WAIT);

  // 收集页面报错，避免"截图好看但控制台在报错"
  const errs = await send('Runtime.evaluate', {
    expression: 'window.__errs ? JSON.stringify(window.__errs) : "[]"',
    returnByValue: true
  });
  const logs = errs && errs.result && errs.result.value;
  if (logs && logs !== '[]') console.log('PAGE ERRORS:', logs);

  if (process.env.EVAL) {
    const r = await send('Runtime.evaluate', {
      expression: process.env.EVAL, returnByValue: true, awaitPromise: true
    });
    console.log('EVAL:', r && r.result ? r.result.value : JSON.stringify(r));
  }

  // CLIP=x,y,w,h（CSS 像素）可只截局部，配合 DSF=8 放大细节做视觉核对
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
