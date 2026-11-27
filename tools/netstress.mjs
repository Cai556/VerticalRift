// 联机流畅度压力测试：多模式 × 多轮 × 延迟，汇总关键指标，观察劣化趋势
import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';

const URL = process.argv[2] || 'http://127.0.0.1:8766/index.html';
const ROUNDS = (process.env.ROUNDS || '2') | 0;
const delays = (process.env.DELAYS || '0,100').split(',').map(Number);
const modes = (process.env.MODES || '0,1,2').split(',').map(Number);
const modeName = { 0: '1v1', 1: '3v3', 2: '5v5' };

const rows = [];
for (const m of modes) {
  for (const lat of delays) {
    for (let r = 1; r <= ROUNDS; r++) {
      const env = { ...process.env, MODE: String(m), LATENCY: String(lat) };
      const t0 = Date.now();
      const out = spawnSync(process.execPath, ['tools/net2.mjs', URL], {
        cwd: process.cwd(), env, encoding: 'utf8', timeout: 320000
      });
      const text = (out.stdout || '') + (out.stderr || '');
      const summary = (text.match(/SUMMARY:\s*(\d+)\/(\d+)/) || [])[0] || 'n/a';
      const diag = (text.match(/诊断：[^\n]*/) || [])[0] || '';
      const send = (text.match(/主机发送：[^\n]*/) || [])[0] || '';
      const smooth = (text.match(/客机位移平滑[^\n]*/) || [])[0] || '';
      const fails = (text.match(/^FAIL[^\n]*/gm) || []);
      const cv = (smooth.match(/CV=([\d.]+)/) || [])[1] || '-';
      const still = (smooth.match(/静止帧=(\d+)%/) || [])[1] || '-';
      const snaps = (diag.match(/快照=(\d+)/) || [])[1] || '-';
      const raf = (diag.match(/rAF=([\d.]+)ms/) || [])[1] || '-';
      const sendFail = (send.match(/"fail":(\d+)/) || [])[1] || '-';
      const row = {
        mode: modeName[m], lat, r, sec: ((Date.now() - t0) / 1000).toFixed(0),
        summary, cv, still, snaps, raf, sendFail, failNames: fails.map(s => s.replace('FAIL  ', '').split('  ')[0]).join('|')
      };
      rows.push(row);
      console.log(`${row.mode.padEnd(4)} ${String(lat).padStart(3)}ms #${r}  ${row.summary.padEnd(12)} CV=${cv} 静止=${still}% 快照=${snaps}/1.5s rAF=${raf}ms 发送失败=${sendFail} ${row.failNames ? ' FAIL:' + row.failNames : ''}`);
    }
  }
}

// 汇总
console.log('\n========== 汇总 ==========');
// 断言数量会随回归项增加（30→32…），别写死总数，按"通过数 == 总数"判断
const allPass = rows.filter(r => {
  const m = r.summary.match(/(\d+)\/(\d+)/);
  return m && +m[1] === +m[2] && !r.failNames;
}).length;
console.log(`总轮次 ${rows.length}，全通过 ${allPass} 轮`);
for (const name of ['1v1', '3v3', '5v5']) {
  const sub = rows.filter(r => r.mode === name);
  if (!sub.length) continue;
  const cvs = sub.map(r => Number(r.cv)).filter(n => !isNaN(n));
  const avgCv = cvs.length ? (cvs.reduce((a, b) => a + b, 0) / cvs.length).toFixed(2) : '-';
  const maxCv = cvs.length ? Math.max(...cvs).toFixed(2) : '-';
  console.log(`${name}: ${sub.length} 轮，CV 平均 ${avgCv} / 最大 ${maxCv}，快照 ${sub.map(r => r.snaps).join(',')} 包/1.5s，失败 ${sub.filter(r => r.failNames).length} 轮`);
}

fs.mkdirSync(path.resolve('.cache'), { recursive: true });
fs.writeFileSync(path.resolve('.cache/netstress-result.json'), JSON.stringify(rows, null, 2));
console.log('明细已存 .cache/netstress-result.json');
