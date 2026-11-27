// 裸测：WS 双向 + 二进制帧转发是否可用（不经过游戏页面）
const BASE = process.argv[2] || 'http://127.0.0.1:8765';
const post = async (p, body) => {
  const r = await fetch(BASE + p, { method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify(body) });
  return r.json();
};
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

const host = await post('/api/net/join', { code: '', want: 'host' });
const guest = await post('/api/net/join', { code: host.code, want: 'guest' });
console.log('room', host.code, host.ok, guest.ok);
const wsBase = BASE.replace('http://', 'ws://').replace('https://', 'wss://');
const mk = (side, token) => new WebSocket(`${wsBase}/api/ws?code=${host.code}&side=${side}&token=${token}&after=0`);

const A = mk('host', host.token), B = mk('guest', guest.token);
B.binaryType = 'arraybuffer';
let openA = false, openB = false;
const got = [];
A.onopen = () => { openA = true; };
B.onopen = () => { openB = true; };
B.onmessage = (ev) => {
  got.push(typeof ev.data === 'string' ? 'text:' + ev.data.slice(0, 40)
                                       : 'bin:' + ev.data.byteLength + ':' + new Uint8Array(ev.data).slice(0, 5).join(','));
};
A.onclose = (e) => console.log('A close', e.code, e.reason);
B.onclose = (e) => console.log('B close', e.code, e.reason);
A.onerror = (e) => console.log('A err', e.message || e.type);
B.onerror = (e) => console.log('B err', e.message || e.type);
await sleep(600);
console.log('open', openA, openB);
A.send(JSON.stringify({ m: { k: 's', v: '{"t":"probe"}' } }));
const bin = new Uint8Array(64); bin[0] = 1; bin[1] = 2; bin[2] = 3; bin[3] = 4;
A.send(bin.buffer);
await sleep(800);
console.log('guest received', got);
await sleep(300);
console.log('still open', A.readyState, B.readyState);
A.close(); B.close();
