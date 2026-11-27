'use strict';
// =============================================================================
//  VerticalRift 单端口服务：静态站 + 联机中转
//
//  为什么需要它：手机流量 / 对称 NAT 下 WebRTC 直连几乎不可能成功，公共 TURN
//  在国内网络也经常不可达。这里直接用同域名的 HTTPS 做消息转发，双方只要能
//  打开游戏页面就能联机，不需要同一 WiFi，也不需要交换一大串 SDP。
//
//  接口（全部同源，带 __wb_rsc cookie 即可）：
//    POST /api/net/join   {code}            -> {ok, code, side, token, peer}
//    POST /api/net/send   {code,side,token,m:{k,v}}
//    GET  /api/net/poll   ?code&side&token&after=N -> {ok,next,msgs,peer}
//    POST /api/net/leave  {code,side,token}
//    GET  /api/net/ping   -> {ok:1}
//    GET  /api/ws         （WebSocket Upgrade，同一套房间/令牌，优先于长轮询）
//
//  传输层策略：客户端优先连 WebSocket（真推送、零轮询延迟），
//  托管网关不支持 Upgrade 或中途断线时自动回退长轮询，两条路共用同一份 inbox，
//  所以掉线重连不会丢消息。
//
//  房间状态只在进程内存里（沙箱不提供数据库/缓存），重启即清空，对一局对战足够。
// =============================================================================
const http = require('http');
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');

const ROOT = __dirname;
const PORT = Number(process.env.PORT || 3000);
const MAX_BODY = 256 * 1024;
const MAX_INBOX = 200;          // 每侧最多缓存的消息数（字符串控制消息很小）
const MAX_SNAPSHOTS = 4;        // 二进制快照只留最近几包：客机永远只应用最新的一包
const MAX_POLL_MSGS = 48;       // 单次响应最多带 48 条，避免迟到客户端拉出几 MB JSON
const ROOM_TTL = 30 * 60 * 1000;

const MIME = {
  '.html': 'text/html; charset=utf-8',
  '.js': 'application/javascript; charset=utf-8',
  '.mjs': 'application/javascript; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.wasm': 'application/wasm',
  '.png': 'image/png',
  '.jpg': 'image/jpeg',
  '.jpeg': 'image/jpeg',
  '.gif': 'image/gif',
  '.svg': 'image/svg+xml',
  '.ico': 'image/x-icon',
  '.mp3': 'audio/mpeg',
  '.ogg': 'audio/ogg',
  '.woff2': 'font/woff2',
  '.txt': 'text/plain; charset=utf-8'
};

const CODE_CHARS = 'ABCDEFGHJKLMNPQRSTUVWXYZ23456789';  // 去掉易混淆的 0/O/1/I
const rooms = new Map();

function genCode() {
  const b = crypto.randomBytes(6);
  let s = '';
  for (let i = 0; i < 6; i++) s += CODE_CHARS[b[i] % CODE_CHARS.length];
  return s;
}
function normCode(c) {
  return String(c || '').toUpperCase().replace(/[^A-Z0-9]/g, '').slice(0, 8);
}
function other(side) { return side === 'host' ? 'guest' : 'host'; }
function newSide() {
  return { token: crypto.randomBytes(8).toString('hex'), inbox: [] };
}
function json(res, code, obj) {
  if (res.writableEnded) return;
  const body = JSON.stringify(obj);
  res.writeHead(code, {
    'Content-Type': 'application/json; charset=utf-8',
    'Content-Length': Buffer.byteLength(body),
    'Cache-Control': 'no-store, no-cache, must-revalidate',
    'X-Accel-Buffering': 'no'
  });
  res.end(body);
}
function readBody(req) {
  return new Promise((resolve) => {
    let n = 0, done = false;
    const chunks = [];
    req.on('data', (c) => {
      n += c.length;
      if (n > MAX_BODY) { if (!done) { done = true; resolve(null); req.destroy(); } return; }
      chunks.push(c);
    });
    req.on('end', () => {
      if (done) return;
      done = true;
      try { resolve(JSON.parse(Buffer.concat(chunks).toString('utf8') || '{}')); }
      catch (e) { resolve(null); }
    });
    req.on('error', () => { if (!done) { done = true; resolve(null); } });
  });
}
function touch(room) { room.last = Date.now(); }
function pushMsg(room, side, m) {
  const s = room[side];
  if (!s) return;
  touch(room);
  m.id = ++room.seq;
  // 关键：快照是"状态"不是"消息"，旧包对客机毫无价值（applySnapshot 只认最新）。
  // 以前客机一切后台就攒到 600 包 × 十几 KB ≈ 10MB，下一次 poll 直接
  // JSON.stringify 出十兆响应，Node 事件循环被卡死，托管平台就报"负载过高"。
  // 这里只保留最近 MAX_SNAPSHOTS 包，剩下的空间留给 hello/left 这类小消息。
  if (m.k === 'b') {
    let bins = 0;
    for (let i = s.inbox.length - 1; i >= 0; i--) {
      if (s.inbox[i].k !== 'b') continue;
      if (bins >= MAX_SNAPSHOTS - 1) s.inbox.splice(i, 1);
      else bins++;
    }
  }
  s.inbox.push(m);
  if (s.inbox.length > MAX_INBOX) s.inbox.splice(0, s.inbox.length - MAX_INBOX);
  // 对端连着 WebSocket 就直接推过去，不用等下一次 poll
  wsFlush(room, side);
}
function push(room, side, m) { pushMsg(room, side, m); }
// 二进制快照：inbox 里存 Buffer，只有真的走长轮询时才转 base64
function pushBinary(room, side, buf) { pushMsg(room, side, { k: 'b', buf }); }
function messagesFor(room, side, after) {
  const s = room[side];
  const a = Number(after) || 0;
  if (!s) return { next: a, msgs: [] };
  let msgs = s.inbox.filter((m) => m.id > a);
  // 兜底：即使外部原因导致积压，也不让一次响应无限膨胀
  if (msgs.length > MAX_POLL_MSGS) msgs = msgs.slice(msgs.length - MAX_POLL_MSGS);
  // WS 侧存的是 Buffer（省一次 base64），走长轮询兜底时才编码
  msgs = msgs.map((m) => (m.buf ? { id: m.id, k: m.k, v: m.buf.toString('base64') } : m));
  const next = msgs.length ? msgs[msgs.length - 1].id : Math.max(a, room.seq);
  return { next, msgs };
}
function sideOf(room, side, token) {
  const s = room[side];
  if (!s || !token || s.token !== token) return null;
  return s;
}

// -----------------------------------------------------------------------------
//  WebSocket：手写 RFC6455（不引第三方依赖，部署目录里不需要 node_modules）
//  握手只要 SHA1 + base64；帧解析支持掩码 / 分片 / ping / pong / close。
//  每条消息仍然是 {k,v} 的 JSON，和 HTTP 那条路完全同构，服务端只多一个"直接推"。
// -----------------------------------------------------------------------------
const WS_GUID = '258EAFA5-E914-47DA-95CA-C5AB0DC85B11';

function wsAccept(key) {
  return crypto.createHash('sha1').update(key + WS_GUID).digest('base64');
}
function wsFrame(payload, opcode) {
  const data = Buffer.isBuffer(payload) ? payload : Buffer.from(String(payload), 'utf8');
  const len = data.length;
  let head;
  if (len < 126) {
    head = Buffer.allocUnsafe(2);
    head[1] = len;
  } else if (len < 65536) {
    head = Buffer.allocUnsafe(4);
    head[1] = 126;
    head.writeUInt16BE(len, 2);
  } else {
    head = Buffer.allocUnsafe(10);
    head[1] = 127;
    head.writeUInt32BE(0, 2);
    head.writeUInt32BE(len, 6);
  }
  head[0] = 0x80 | (opcode === undefined ? 1 : opcode);
  return Buffer.concat([head, data]);
}
// 从缓冲区切一帧；数据不完整返回 null（等下一个 chunk）
function wsRead(buf) {
  if (buf.length < 2) return null;
  const b0 = buf[0], b1 = buf[1];
  const fin = (b0 & 0x80) !== 0;
  const opcode = b0 & 0x0f;
  const masked = (b1 & 0x80) !== 0;
  let len = b1 & 0x7f;
  let off = 2;
  if (len === 126) {
    if (buf.length < 4) return null;
    len = buf.readUInt16BE(2); off = 4;
  } else if (len === 127) {
    if (buf.length < 10) return null;
    if (buf.readUInt32BE(2) !== 0) return null;   // 单帧 >4GB，直接丢弃
    len = buf.readUInt32BE(6); off = 10;
  }
  if (len > 2 * 1024 * 1024) return null;
  let mask = null;
  if (masked) {
    if (buf.length < off + 4) return null;
    mask = buf.subarray(off, off + 4);
    off += 4;
  }
  if (buf.length < off + len) return null;
  let payload = buf.subarray(off, off + len);
  if (mask) {
    const out = Buffer.allocUnsafe(len);
    for (let i = 0; i < len; i++) out[i] = payload[i] ^ mask[i & 3];
    payload = out;
  }
  return { fin, opcode, payload, consumed: off + len };
}

function wsSend(side, payload) {
  const s = side;
  if (!s || !s.ws || s.ws.dead) return false;
  try {
    // Buffer = 二进制帧（opcode 2），字符串 = 文本帧（opcode 1）。
    // 之前一律按文本发，快照字节被当成 UTF-8 解码，客机收到乱码后直接丢弃，
    // 表现为"WS 连上却收不到包、3.5 秒后被看门狗判死重连"。
    s.ws.sock.write(wsFrame(payload, Buffer.isBuffer(payload) ? 2 : 1));
    return true;
  } catch (e) {
    s.ws.dead = true;
    return false;
  }
}

// 新消息一到就推给已经连着 WS 的那一侧；长轮询那条路继续靠 inbox 取。
function wsFlush(room, side) {
  const s = room[side];
  if (!s || !s.ws) return;
  if (s.wsSent === undefined) s.wsSent = 0;
  const msgs = s.inbox.filter((m) => m.id > s.wsSent);
  if (!msgs.length) return;
  s.wsSent = msgs[msgs.length - 1].id;
  // 一次推太多（客机刚重连）就只推最近 8 条，多余的交给轮询兜底
  const list = msgs.length > 8 ? msgs.slice(msgs.length - 8) : msgs;
  for (let i = 0; i < list.length; i++) {
    const m = list[i];
    if (m.buf) {
      // 首字节 1 = 二进制快照，后面原样是 4 字节序号 + 浮点快照
      if (!wsSend(s, Buffer.concat([Buffer.from([1]), m.buf]))) return;
    } else if (!wsSend(s, JSON.stringify({ t: 'm', m: { k: m.k, v: m.v } }))) {
      return;
    }
  }
}

function attachWs(sock, room, side, after) {
  const s = room[side];
  const state = { sock, dead: false, alive: Date.now() };
  s.ws = state;
  // 客户端带上长轮询已经消费到的游标：升级瞬间只补它还没拿到的消息，
  // 不会把旧的 hello/left 重放一遍。
  s.wsSent = Math.max(0, Number(after) || 0);
  touch(room);
  sock.setNoDelay(true);
  let buf = Buffer.alloc(0);
  let frag = [];

  sock.on('data', (chunk) => {
    buf = Buffer.concat([buf, chunk]);
    for (;;) {
      const f = wsRead(buf);
      if (!f) break;
      buf = buf.subarray(f.consumed);
      state.alive = Date.now();
      if (f.opcode === 8) {           // close
        try { sock.write(wsFrame('', 8)); } catch (e) {}
        sock.end();
        return;
      }
      if (f.opcode === 9) {           // ping -> pong（原样回 payload）
        try { sock.write(wsFrame(f.payload, 10)); } catch (e) {}
        continue;
      }
      if (f.opcode === 10) continue;  // pong
      if (f.opcode === 2) {           // 二进制：主机快照直传，不转 base64
        pushBinary(room, other(side), Buffer.from(f.payload));
        continue;
      }
      if (f.opcode === 1 || f.opcode === 0) {
        if (f.opcode === 1) frag = [];
        frag.push(f.payload);
        if (!f.fin) continue;
        const text = Buffer.concat(frag).toString('utf8');
        frag = [];
        handleWsText(room, side, text);
      }
    }
  });
  const bye = () => {
    state.dead = true;
    if (s.ws === state) { s.ws = null; s.wsSent = 0; }
    touch(room);
  };
  sock.on('close', bye);
  sock.on('error', bye);
  sock.on('end', bye);
}

function handleWsText(room, side, text) {
  let obj = null;
  try { obj = JSON.parse(text); } catch (e) { return; }
  if (!obj) return;
  if (obj.t === 'ping') {
    // 原样回时间戳：客机用差值算 RTT（显示在顶部中间那行）
    wsSend(room[side], JSON.stringify({ t: 'pong', ts: obj.ts || 0 }));
    return;
  }
  const m = obj.m;
  if (!m || (m.k !== 's' && m.k !== 'b') || typeof m.v !== 'string' || m.v.length > 200000) return;
  push(room, other(side), { k: m.k, v: m.v });
  wsFlush(room, other(side));
}

// 心跳：30s 一发 ping，90s 没有任何回包就判死，让客户端回退长轮询重连
setInterval(() => {
  const now = Date.now();
  for (const room of rooms.values()) {
    for (const side of ['host', 'guest']) {
      const s = room[side];
      if (!s || !s.ws) continue;
      if (now - s.ws.alive > 90000) {
        try { s.ws.sock.destroy(); } catch (e) {}
        s.ws = null;
        continue;
      }
      try { s.ws.sock.write(wsFrame('', 9)); } catch (e) { s.ws = null; }
    }
  }
}, 30000).unref();


function handleApi(req, res, u) {
  const p = u.pathname;
  const q = u.searchParams;

  if (p === '/api/net/ping') {
    return json(res, 200, { ok: 1, rooms: rooms.size });
  }

  if (p === '/api/net/join' && req.method === 'POST') {
    return readBody(req).then((b) => {
      if (!b) return json(res, 400, { ok: false, error: '请求格式错误' });
      const want = b.want === 'guest' ? 'guest' : 'host';
      let code = normCode(b.code);
      let room = code ? rooms.get(code) : null;

      if (want === 'guest') {
        if (!room || !room.host) {
          return json(res, 404, { ok: false, error: '房间不存在或已失效，请让开房方重新创建' });
        }
        if (room.guest) {
          return json(res, 409, { ok: false, error: '房间已满（最多 2 人）' });
        }
      } else {
        // 开房总是拿一个全新的码，避免误连到别人正在用的房间
        do { code = genCode(); } while (rooms.has(code));
        room = { code, host: null, guest: null, seq: 0, last: Date.now() };
        rooms.set(code, room);
      }
      const side = want;

      room[side] = newSide();
      touch(room);
      const peer = (room.host && room.guest) ? 1 : 0;
      if (peer) {
        const notice = { k: 's', v: '{"t":"peer"}' };
        push(room, 'host', Object.assign({}, notice));
        push(room, 'guest', Object.assign({}, notice));
      }
      return json(res, 200, {
        ok: true, code, side, token: room[side].token, peer
      });
    });
  }

  if (p === '/api/net/send' && req.method === 'POST') {
    return readBody(req).then((b) => {
      if (!b) return json(res, 400, { ok: false });
      const code = normCode(b.code);
      const room = rooms.get(code);
      if (!room || !sideOf(room, b.side, b.token)) return json(res, 403, { ok: false });
      const m = b.m;
      if (!m || (m.k !== 's' && m.k !== 'b') || typeof m.v !== 'string' || m.v.length > 200000) {
        return json(res, 400, { ok: false });
      }
      push(room, other(b.side), { k: m.k, v: m.v });
      return json(res, 200, { ok: true });
    });
  }

  if (p === '/api/net/poll' && req.method === 'GET') {
    const code = normCode(q.get('code'));
    const side = q.get('side') === 'guest' ? 'guest' : 'host';
    const room = rooms.get(code);
    if (!room || !sideOf(room, side, q.get('token'))) return json(res, 403, { ok: false });
    touch(room);

    const after = q.get('after');
    const wait = Math.max(0, Math.min(2000, Number(q.get('wait')) || 0));
    const reply = () => {
      if (res.writableEnded) return;
      const out = messagesFor(room, side, after);
      json(res, 200, {
        ok: true,
        next: out.next,
        msgs: out.msgs,
        peer: (room.host && room.guest) ? 1 : 0
      });
    };

    // 不带 wait：立刻返回（旧客户端 / 开房方兼容）
    if (wait <= 0) return reply();

    // 长轮询：没消息就先挂起，最多 wait 毫秒，新消息一到立刻回。
    // 以前客机每 55ms 空拉一次，等于给每个快照再叠半拍延迟；
    // 改成挂起后快照几乎是"推"到客户端的，延迟更低、到达也更均匀。
    const seen = Number(after) || 0;
    const t0 = Date.now();
    const timer = setInterval(() => {
      if (res.writableEnded) { clearInterval(timer); return; }
      const s = room[side];
      if (!s) { clearInterval(timer); reply(); return; }
      const last = s.inbox.length ? s.inbox[s.inbox.length - 1].id : 0;
      if (last > seen || Date.now() - t0 >= wait) {
        clearInterval(timer);
        reply();
      }
    }, 15);
    res.on('close', () => clearInterval(timer));
    return;
  }

  if (p === '/api/net/leave' && req.method === 'POST') {
    return readBody(req).then((b) => {
      if (!b) return json(res, 400, { ok: false });
      const room = rooms.get(normCode(b.code));
      if (!room || !sideOf(room, b.side, b.token)) return json(res, 200, { ok: true });
      // 退房同时断掉 WS，避免对端以为还连着
      const s = room[b.side];
      if (s && s.ws) {
        try { s.ws.sock.destroy(); } catch (e) {}
        s.ws = null;
      }
      room[b.side] = null;
      touch(room);
      if (!room.host && !room.guest) {
        rooms.delete(room.code);
      } else {
        const notice = { k: 's', v: '{"t":"left"}' };
        push(room, other(b.side), notice);
      }
      return json(res, 200, { ok: true });
    });
  }

  return json(res, 404, { ok: false, error: 'not found' });
}

function serveStatic(req, res, u) {
  let rel;
  try { rel = decodeURIComponent(u.pathname); } catch (e) { rel = '/'; }
  if (rel === '/' || rel === '') rel = '/index.html';
  const file = path.resolve(ROOT, '.' + rel);
  if (file !== ROOT && !file.startsWith(ROOT + path.sep)) {
    res.writeHead(403); res.end('forbidden'); return;
  }
  fs.stat(file, (err, st) => {
    if (err || !st.isFile()) { res.writeHead(404); res.end('not found'); return; }
    const ext = path.extname(file).toLowerCase();
    const headers = {
      'Content-Type': MIME[ext] || 'application/octet-stream',
      'Content-Length': st.size,
      // 游戏脚本必须与服务端快照格式同版本：手机浏览器缓存旧 game.js / rift.js
      // 会让两端协议错配（表现就是"一个人动不了"），所以脚本一律不缓存。
      'Cache-Control': (ext === '.html' || ext === '.js') ? 'no-cache' : 'public, max-age=300'
    };
    res.writeHead(200, headers);
    if (req.method === 'HEAD') { res.end(); return; }
    fs.createReadStream(file).pipe(res);
  });
}

const server = http.createServer((req, res) => {
  let u;
  try { u = new URL(req.url, 'http://localhost'); } catch (e) { res.writeHead(400); res.end(); return; }
  if (u.pathname.startsWith('/api/net/')) {
    handleApi(req, res, u);
  } else if (req.method === 'GET' || req.method === 'HEAD') {
    serveStatic(req, res, u);
  } else {
    res.writeHead(405); res.end();
  }
});

server.listen(PORT, '0.0.0.0', () => {
  console.log('[VerticalRift] listening on 0.0.0.0:' + PORT);
});

// WebSocket 升级：同一个房间 / 同一个令牌，校验通过就直接挂在 socket 上。
// 托管网关若不支持 Upgrade，这里根本不会被调用，客户端会自动回退长轮询。
server.on('upgrade', (req, sock) => {
  let u = null;
  try { u = new URL(req.url, 'http://localhost'); } catch (e) { u = null; }
  const reject = (code, msg) => {
    try { sock.write('HTTP/1.1 ' + code + ' ' + msg + '\r\nConnection: close\r\n\r\n'); } catch (e) {}
    try { sock.destroy(); } catch (e) {}
  };
  if (!u || !u.pathname.endsWith('/api/ws')) return reject(404, 'Not Found');
  const key = req.headers['sec-websocket-key'];
  const ver = req.headers['sec-websocket-version'];
  if (!key || String(ver) !== '13') return reject(400, 'Bad Request');
  const code = normCode(u.searchParams.get('code'));
  const side = u.searchParams.get('side') === 'guest' ? 'guest' : 'host';
  const room = rooms.get(code);
  if (!room || !sideOf(room, side, u.searchParams.get('token'))) return reject(403, 'Forbidden');

  try {
    sock.write(
      'HTTP/1.1 101 Switching Protocols\r\n' +
      'Upgrade: websocket\r\n' +
      'Connection: Upgrade\r\n' +
      'Sec-WebSocket-Accept: ' + wsAccept(key) + '\r\n\r\n'
    );
  } catch (e) { return reject(500, 'Internal Server Error'); }
  attachWs(sock, room, side, u.searchParams.get('after'));
  wsFlush(room, side);
});
// 长轮询会长期占着连接：把 keep-alive 放到 65 秒，减少手机流量下
// 反复建 TCP/TLS 的开销（也是"卡顿"和网关限流的一部分来源）。
server.keepAliveTimeout = 65000;
server.headersTimeout = 70000;

setInterval(() => {
  const cutoff = Date.now() - ROOM_TTL;
  for (const [k, r] of rooms) if (r.last < cutoff) rooms.delete(k);
}, 60000).unref();
