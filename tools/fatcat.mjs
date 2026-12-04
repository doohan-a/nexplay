// Copy a file out of a FAT16 or FAT32 SD card image (first partition, or a whole-disk volume), by its path.
//   node tools/fatcat.mjs card.img /TBBLUE.FW out.bin
import fs from 'node:fs';

const [img, want, outFile] = process.argv.slice(2);
const fd = fs.openSync(img, 'r');
const rd = (pos, n) => { const b = Buffer.alloc(n); fs.readSync(fd, b, 0, n, pos); return b; };
const mbr = rd(0, 512);
const part = mbr[0] === 0xEB || mbr[0] === 0xE9 ? 0 : mbr.readUInt32LE(446 + 8) * 512;     // (a volume with no partition table)
const v = rd(part, 512);
const bps = v.readUInt16LE(11), spc = v[13], res = v.readUInt16LE(14), nfats = v[16], rootEnt = v.readUInt16LE(17);
const fat16 = v.readUInt16LE(22) !== 0, fatSz = (fat16 ? v.readUInt16LE(22) : v.readUInt32LE(36)) * bps;
const fatPos = part + res * bps, rootPos = fatPos + nfats * fatSz, rootSz = rootEnt * 32;
const dataPos = rootPos + (fat16 ? rootSz : 0), cs = spc * bps, fat = rd(fatPos, fatSz);
const cp = c => dataPos + (c - 2) * cs;
const nextC = c => (fat16 ? fat.readUInt16LE(c * 2) : fat.readUInt32LE(c * 4) & 0x0FFFFFFF);
const end = c => (fat16 ? c >= 0xFFF8 : c >= 0x0FFFFFF8);
const chain = c => { const o = []; while (c >= 2 && !end(c)) { o.push(c); c = nextC(c); } return o; };
const dirBuf = clus => (clus === 0 ? rd(rootPos, rootSz) : Buffer.concat(chain(clus).map(c => rd(cp(c), cs))));
function find(buf, name) {                         // by long name or short name, any case
  let lfn = '';
  for (let o = 0; o < buf.length && buf[o]; o += 32) {
    if (buf[o] === 0xE5) { lfn = ''; continue; }
    if (buf[o + 11] === 0x0F) {
      const p = [...buf.subarray(o + 1, o + 11), ...buf.subarray(o + 14, o + 26), ...buf.subarray(o + 28, o + 32)];
      let s = ''; for (let i = 0; i < p.length; i += 2) { const ch = p[i] | (p[i + 1] << 8); if (ch === 0 || ch === 0xFFFF) break; s += String.fromCharCode(ch); }
      lfn = s + lfn; continue;
    }
    const sn = buf.toString('latin1', o, o + 8).trim() + (buf.toString('latin1', o + 8, o + 11).trim() ? '.' + buf.toString('latin1', o + 8, o + 11).trim() : '');
    if (lfn.toUpperCase() === name.toUpperCase() || sn.toUpperCase() === name.toUpperCase())
      return { clus: (fat16 ? 0 : buf.readUInt16LE(o + 20) << 16) | buf.readUInt16LE(o + 26), size: buf.readUInt32LE(o + 28), dir: buf[o + 11] & 0x10 };
    lfn = '';
  }
  return null;
}
let clus = fat16 ? 0 : v.readUInt32LE(44), ent = null;
for (const part2 of want.split('/').filter(Boolean)) {
  ent = find(dirBuf(clus), part2);
  if (!ent) throw new Error(`${want}: no ${part2}`);
  clus = ent.clus;
}
const data = Buffer.concat(chain(ent.clus).map(c => rd(cp(c), cs))).subarray(0, ent.size);
fs.writeFileSync(outFile, data);
console.log(`${want}: ${data.length} bytes (${fat16 ? 'FAT16' : 'FAT32'})`);
