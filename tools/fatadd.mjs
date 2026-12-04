// Put files into the root folder of a FAT32 SD card image (as the Next's emulator images are), for trying a game
// under real NextZXOS in an emulator. Only 8.3 names (ATICATAC.NEX); a file of the same name is replaced.
//   node tools/fatadd.mjs card.img GAME.NEX [MORE.CFG ...]
import fs from 'node:fs';
import path from 'node:path';

const [img, ...files] = process.argv.slice(2);
const fd = fs.openSync(img, 'r+');
const rd = (pos, n) => { const b = Buffer.alloc(n); fs.readSync(fd, b, 0, n, pos); return b; };
const wr = (pos, b) => fs.writeSync(fd, b, 0, b.length, pos);

const mbr = rd(0, 512);
const part = mbr.readUInt32LE(446 + 8) * 512;                          // (the first partition)
const vbr = rd(part, 512);
const bps = vbr.readUInt16LE(11), spc = vbr[13], reserved = vbr.readUInt16LE(14), nfats = vbr[16];
const fatSz = vbr.readUInt32LE(36) * bps, rootClus = vbr.readUInt32LE(44);
if (vbr.toString('latin1', 82, 90).trim() !== 'FAT32') throw new Error('not FAT32');
const fatPos = part + reserved * bps, dataPos = fatPos + nfats * fatSz, clusSz = spc * bps;
const fat = rd(fatPos, fatSz);
const nclus = Math.floor((vbr.readUInt32LE(32) - reserved - nfats * (fatSz / bps)) / spc) + 2;
const clusPos = c => dataPos + (c - 2) * clusSz;
const next = c => fat.readUInt32LE(c * 4) & 0x0FFFFFFF;
const chain = c => { const out = []; while (c >= 2 && c < 0x0FFFFFF8) { out.push(c); c = next(c); } return out; };
let hint = 3;
function alloc(n) {                                                    // n free clusters, linked, ending the chain
  const got = [];
  for (let c = hint; c < nclus && got.length < n; c++) if (!next(c)) got.push(c);
  if (got.length < n) throw new Error('the card is full');
  got.forEach((c, i) => fat.writeUInt32LE(i + 1 < n ? got[i + 1] : 0x0FFFFFFF, c * 4));
  hint = got[got.length - 1] + 1;
  return got;
}
const name83 = n => {
  const [b, e = ''] = n.toUpperCase().split('.');
  if (b.length > 8 || e.length > 3 || !/^[A-Z0-9_\-~!#$%&]+$/.test(b + e)) throw new Error(`${n}: not an 8.3 name`);
  return Buffer.from(b.padEnd(8) + e.padEnd(3), 'latin1');
};

for (const file of files) {
  const data = fs.readFileSync(file), nm = name83(path.basename(file));
  // the root folder: an entry of this name (to replace), or a free one (extending the folder if it's full)
  let slot = null, old = null;
  for (const c of chain(rootClus)) {
    const d = rd(clusPos(c), clusSz);
    for (let o = 0; o < clusSz; o += 32) {
      if (d[o] !== 0 && d[o] !== 0xE5 && d.subarray(o, o + 11).equals(nm)) old = { pos: clusPos(c) + o, clus: (d.readUInt16LE(o + 20) << 16) | d.readUInt16LE(o + 26) };
      if (!slot && (d[o] === 0 || d[o] === 0xE5)) slot = clusPos(c) + o;
    }
  }
  if (old) { for (const c of chain(old.clus)) fat.writeUInt32LE(0, c * 4); slot = old.pos; }
  if (!slot) { const [c] = alloc(1); const last = chain(rootClus).pop(); fat.writeUInt32LE(c, last * 4); wr(clusPos(c), Buffer.alloc(clusSz)); slot = clusPos(c); }
  const n = Math.max(1, Math.ceil(data.length / clusSz)), cl = alloc(n);
  cl.forEach((c, i) => wr(clusPos(c), data.subarray(i * clusSz, (i + 1) * clusSz)));
  const e = Buffer.alloc(32); nm.copy(e, 0); e[11] = 0x20;              // (archive)
  e.writeUInt16LE(0x5000, 14); e.writeUInt16LE(0x5A61, 16); e.writeUInt16LE(0x5A61, 24);   // (a time, 2025-03-01)
  e.writeUInt16LE(cl[0] >> 16, 20); e.writeUInt16LE(cl[0] & 0xFFFF, 26); e.writeUInt32LE(data.length, 28);
  wr(slot, e);
  console.log(`${path.basename(file)}: ${data.length} bytes in ${n} clusters from ${cl[0]}${old ? ' (replaced)' : ''}`);
}
for (let i = 0; i < nfats; i++) wr(fatPos + i * fatSz, fat);
fs.closeSync(fd);
