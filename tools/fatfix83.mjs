// Give every file and folder in a FAT32 SD card image whose long name already fits 8.3 that name as its short name
// (machines -> MACHINES, not MACHIN~1), and set the long-name entries' checksums to match. Some images (the CSpect one in
// the Next's emulator distribution) have generated short names everywhere, which the Next's firmware (TBBLUE.FW), looking
// files up by their short names, can't find.
//   node tools/fatfix83.mjs card.img
import fs from 'node:fs';

const [img] = process.argv.slice(2);
const fd = fs.openSync(img, 'r+');
const rd = (pos, n) => { const b = Buffer.alloc(n); fs.readSync(fd, b, 0, n, pos); return b; };
const wr = (pos, b) => fs.writeSync(fd, b, 0, b.length, pos);
const part = rd(0, 512).readUInt32LE(446 + 8) * 512, v = rd(part, 512);
const bps = v.readUInt16LE(11), spc = v[13], res = v.readUInt16LE(14), nfats = v[16], fatSz = v.readUInt32LE(36) * bps;
const fatPos = part + res * bps, dataPos = fatPos + nfats * fatSz, cs = spc * bps, fat = rd(fatPos, fatSz);
const cp = c => dataPos + (c - 2) * cs;
const chain = c => { const o = []; while (c >= 2 && c < 0x0FFFFFF8) { o.push(c); c = fat.readUInt32LE(c * 4) & 0x0FFFFFFF; } return o; };
const sum = n => { let s = 0; for (let i = 0; i < 11; i++) s = (((s & 1) << 7) | (s >> 1)) + n[i] & 0xFF; return s; };
const fits83 = name => /^[A-Za-z0-9_\-!#$%&'(){}@^`~]{1,8}(\.[A-Za-z0-9_\-!#$%&'(){}@^`~]{1,3})?$/.test(name);
let fixed = 0, dirs = 0;
const seen = new Set();
function walk(clus) {
  if (seen.has(clus)) return; seen.add(clus); dirs++;
  const clusters = chain(clus);
  const buf = Buffer.concat(clusters.map(c => rd(cp(c), cs)));
  const shorts = new Set();
  for (let o = 0; o < buf.length && buf[o]; o += 32) if (buf[o] !== 0xE5 && buf[o + 11] !== 0x0F) shorts.add(buf.toString('latin1', o, o + 11));
  let lfn = '', lfnAt = [];
  const subdirs = [];
  for (let o = 0; o < buf.length && buf[o]; o += 32) {
    if (buf[o] === 0xE5) { lfn = ''; lfnAt = []; continue; }
    if (buf[o + 11] === 0x0F) {
      const p = [...buf.subarray(o + 1, o + 11), ...buf.subarray(o + 14, o + 26), ...buf.subarray(o + 28, o + 32)];
      let s = ''; for (let i = 0; i < p.length; i += 2) { const ch = p[i] | (p[i + 1] << 8); if (ch === 0 || ch === 0xFFFF) break; s += String.fromCharCode(ch); }
      lfn = s + lfn; lfnAt.push(o); continue;
    }
    const isDir = buf[o + 11] & 0x10, start = (buf.readUInt16LE(o + 20) << 16) | buf.readUInt16LE(o + 26);
    if (lfn && fits83(lfn) && lfn !== '.' && lfn !== '..') {
      const [b, e = ''] = lfn.toUpperCase().split('.');
      const n = Buffer.from(b.padEnd(8) + e.padEnd(3), 'latin1');
      const cur = buf.toString('latin1', o, o + 11), want = n.toString('latin1');
      if (cur !== want && !shorts.has(want)) {
        n.copy(buf, o); shorts.add(want); const s = sum(n);
        for (const at of lfnAt) buf[at + 13] = s;
        fixed++;
      }
    }
    if (isDir && buf[o] !== 0x2E && start >= 2) subdirs.push(start);
    lfn = ''; lfnAt = [];
  }
  clusters.forEach((c, i) => wr(cp(c), buf.subarray(i * cs, (i + 1) * cs)));
  for (const d of subdirs) walk(d);
}
walk(v.readUInt32LE(44));
fs.closeSync(fd);
console.log(`${fixed} short names set from their long names, in ${dirs} folders`);
