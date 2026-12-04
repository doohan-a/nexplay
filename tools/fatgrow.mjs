// A bigger copy of a FAT16 SD card image (as ZEsarUX's tbblue.mmc), with every file and folder in it, long names and
// all, and more files added to its root: for a game too big for the original (Atic Atac's .nex is 111 MB).
//   node tools/fatgrow.mjs small.mmc big.mmc 512 [EXTRA.NEX ...]      (512: the new size in MB, up to 1024)
import fs from 'node:fs';
import path from 'node:path';

const [srcPath, dstPath, mbStr, ...extra] = process.argv.slice(2);
const sfd = fs.openSync(srcPath, 'r');
const srd = (pos, n) => { const b = Buffer.alloc(n); fs.readSync(sfd, b, 0, n, pos); return b; };
const smbr = srd(0, 512);
const spart = smbr.readUInt32LE(446 + 8);
const sv = srd(spart * 512, 512);
if (!sv.readUInt16LE(22)) throw new Error('the source is not FAT16');
const S = { bps: sv.readUInt16LE(11), spc: sv[13], res: sv.readUInt16LE(14), nfats: sv[16], rootEnt: sv.readUInt16LE(17), fatSec: sv.readUInt16LE(22) };
const sFat = srd(spart * 512 + S.res * 512, S.fatSec * 512);
const sRootPos = spart * 512 + (S.res + S.nfats * S.fatSec) * 512, sData = sRootPos + S.rootEnt * 32, sCs = S.spc * 512;
const sChain = c => { const o = []; while (c >= 2 && c < 0xFFF8) { o.push(c); c = sFat.readUInt16LE(c * 2); } return o; };
const sRead = clus => Buffer.concat(sChain(clus).map(c => srd(sData + (c - 2) * sCs, sCs)));

// the new volume: the same partition start, FAT16, 16K clusters (32 sectors), 512 root entries
const totalSec = Math.floor(+mbStr * 1024 * 1024 / 512), part = spart, volSec = totalSec - part;
const spc = 32, res = 1, nfats = 2, rootEnt = 512, rootSec = rootEnt * 32 / 512;
let fatSec = 1; for (;;) { const clus = Math.floor((volSec - res - nfats * fatSec - rootSec) / spc); if (Math.ceil((clus + 2) * 2 / 512) <= fatSec) break; fatSec++; }
const nclus = Math.floor((volSec - res - nfats * fatSec - rootSec) / spc);
if (nclus > 65524) throw new Error('too big for FAT16 with 16K clusters (1 GB at most)');
const dfd = fs.openSync(dstPath, 'w+');
fs.ftruncateSync(dfd, totalSec * 512);
const dwr = (pos, b) => fs.writeSync(dfd, b, 0, b.length, pos);
const mbr = Buffer.from(smbr); const pe = 446;
mbr.writeUInt32LE(volSec, pe + 12); mbr[pe + 4] = 0x06;                 // (FAT16, the one partition, bigger)
dwr(0, mbr);
const vbr = Buffer.from(sv);
vbr[13] = spc; vbr.writeUInt16LE(res, 14); vbr[16] = nfats; vbr.writeUInt16LE(rootEnt, 17);
vbr.writeUInt16LE(volSec < 65536 ? volSec : 0, 19); vbr.writeUInt32LE(volSec >= 65536 ? volSec : 0, 32);
vbr.writeUInt16LE(fatSec, 22); vbr.writeUInt32LE(part, 28);
dwr(part * 512, vbr);
const fatPos = (part + res) * 512, rootPos = fatPos + nfats * fatSec * 512, dataPos = rootPos + rootSec * 512, cs = spc * 512;
const fat = Buffer.alloc(fatSec * 512); fat.writeUInt16LE(0xFFF8, 0); fat.writeUInt16LE(0xFFFF, 2);
let nextFree = 2;
function store(data) {                                                  // a run of clusters holding data; its first
  if (!data.length) return 0;
  const n = Math.ceil(data.length / cs), first = nextFree;
  if (first + n > nclus + 2) throw new Error('the new card is full');
  for (let i = 0; i < n; i++) { fat.writeUInt16LE(i + 1 < n ? first + i + 1 : 0xFFFF, (first + i) * 2); dwr(dataPos + (first + i - 2) * cs, data.subarray(i * cs, (i + 1) * cs)); }
  nextFree += n;
  return first;
}
// a folder copied: each entry as it was (long names too), files stored again, folders copied the same way
function copyDir(buf, parentNew, selfNew) {
  const out = Buffer.from(buf);
  for (let o = 0; o < out.length && out[o]; o += 32) {
    if (out[o] === 0xE5 || out[o + 11] === 0x0F || (out[o + 11] & 0x08)) continue;      // (deleted, long name part, label)
    const isDir = out[o + 11] & 0x10, clus = out.readUInt16LE(o + 26), name = out.toString('latin1', o, o + 11);
    let nc = 0;
    if (name === '.          ') nc = selfNew;
    else if (name === '..         ') nc = parentNew;
    else if (isDir) {
      const sub = sRead(clus), n = Math.ceil(sub.length / cs), first = nextFree;
      for (let i = 0; i < n; i++) fat.writeUInt16LE(i + 1 < n ? first + i + 1 : 0xFFFF, (first + i) * 2);
      nextFree += n;
      const copied = copyDir(sub, selfNew, first);
      for (let i = 0; i < n; i++) dwr(dataPos + (first + i - 2) * cs, copied.subarray(i * cs, (i + 1) * cs));
      nc = first;
    } else nc = store(sRead(clus).subarray(0, out.readUInt32LE(o + 28)));
    out.writeUInt16LE(nc, o + 26);
  }
  return out;
}
let root = copyDir(srd(sRootPos, S.rootEnt * 32), 0, 0);
root = Buffer.concat([root, Buffer.alloc(rootEnt * 32 - root.length)]);
for (const f of extra) {                                                // the extra files, at the first free root entries
  const data = fs.readFileSync(f), [b, e = ''] = path.basename(f).toUpperCase().split('.');
  let o = 0; while (root[o] && root[o] !== 0xE5) o += 32;
  const ent = Buffer.alloc(32); Buffer.from(b.padEnd(8) + e.padEnd(3), 'latin1').copy(ent, 0); ent[11] = 0x20;
  ent.writeUInt16LE(0x5A61, 16); ent.writeUInt16LE(0x5A61, 24); ent.writeUInt16LE(store(data), 26); ent.writeUInt32LE(data.length, 28);
  ent.copy(root, o);
  console.log(`${path.basename(f)}: ${data.length} bytes`);
}
dwr(rootPos, root);
for (let i = 0; i < nfats; i++) dwr(fatPos + i * fatSec * 512, fat);
fs.closeSync(dfd); fs.closeSync(sfd);
console.log(`${dstPath}: ${mbStr} MB, FAT16, ${nclus} clusters of ${cs / 1024}K, ${nextFree - 2} used`);
