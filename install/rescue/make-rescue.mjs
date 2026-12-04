// nexplay's rescue system for THESpectrum, made from the console's own boot image:
//   node install/rescue/make-rescue.mjs nanda.img out.img
// nanda.img: THESpectrum's boot partition (an Android boot image: its kernel, and a ramdisk whose /init loads the NAND
// driver and starts the system partition), read from a console (dd if=/dev/nanda). out.img: the same kernel and
// ramdisk, with install/rescue/init as /init (a root shell over USB serial instead of the system), laid out as
// the FEL loader expects (Install-TheSpectrum.ps1 writes it at 0x40007800: the kernel at 0x40008000).
import fs from 'node:fs'; import zlib from 'node:zlib'; import path from 'node:path'; import crypto from 'node:crypto';
import { fileURLToPath } from 'node:url';

const [inImg, outImg] = process.argv.slice(2);
if (!inImg || !outImg) { console.error('node make-rescue.mjs nanda.img out.img'); process.exit(1); }
const here = path.dirname(fileURLToPath(import.meta.url));
const init = Buffer.from(fs.readFileSync(path.join(here, 'init'), 'latin1').replace(/\r\n/g, '\n'), 'latin1');

const b = fs.readFileSync(inImg);
if (b.subarray(0, 8).toString() !== 'ANDROID!') throw new Error('not an Android boot image');
const ks = b.readUInt32LE(8), rs = b.readUInt32LE(16), ss = b.readUInt32LE(24), page = b.readUInt32LE(36);
const up = n => Math.ceil(n / page) * page;
const kernel = b.subarray(page, page + ks);
let cpio = zlib.gunzipSync(b.subarray(page + up(ks), page + up(ks) + rs));
if (!/Linux version 3\.4\.39/.test(kernel.toString('latin1')) && !kernel.includes(Buffer.from('Linux'))) console.warn('(no Linux version string seen in the kernel: it may be compressed; going on)');

// the ramdisk (cpio "newc"): every entry as it was, but /init's contents
const entries = []; let p = 0, replaced = false;
while (p < cpio.length) {
  const h = cpio.subarray(p, p + 110).toString('latin1');
  if (!h.startsWith('070701')) throw new Error('ramdisk: not a newc cpio at ' + p);
  const nsz = parseInt(h.substr(94, 8), 16), fsz = parseInt(h.substr(54, 8), 16);
  const name = cpio.subarray(p + 110, p + 110 + nsz - 1).toString('latin1');
  const q = (p + 110 + nsz + 3) & ~3;
  let data = cpio.subarray(q, q + fsz);
  if (name === 'init') { data = init; replaced = true; }
  entries.push({ h, name, data });
  p = (q + fsz + 3) & ~3;
  if (name === 'TRAILER!!!') break;
}
if (!replaced) throw new Error('ramdisk has no /init');
const parts = [];
for (const e of entries) {
  const nameZ = Buffer.from(e.name + '\0', 'latin1');
  // the header: as it was, but the size (and the init's mode: 0755)
  let h = e.h.substring(0, 54) + e.data.length.toString(16).toUpperCase().padStart(8, '0') + e.h.substring(62);
  if (e.name === 'init') h = h.substring(0, 14) + (0o100755).toString(16).toUpperCase().padStart(8, '0') + h.substring(22);
  const head = Buffer.concat([Buffer.from(h, 'latin1'), nameZ]);
  parts.push(head, Buffer.alloc(((head.length + 3) & ~3) - head.length));
  parts.push(e.data, Buffer.alloc(((e.data.length + 3) & ~3) - e.data.length));
}
let newCpio = Buffer.concat(parts);
newCpio = Buffer.concat([newCpio, Buffer.alloc((512 - (newCpio.length % 512)) % 512)]);
const ramdisk = zlib.gzipSync(newCpio, { level: 9 });

// the boot image: the same header (addresses, page size, name, command line), the new ramdisk, its SHA-1 id
const hdr = Buffer.from(b.subarray(0, page));
hdr.writeUInt32LE(ramdisk.length, 16);
hdr.writeUInt32LE(0, 24);                                   // (no second stage)
const sha = crypto.createHash('sha1');
const u32 = v => { const x = Buffer.alloc(4); x.writeUInt32LE(v); return x; };
sha.update(kernel); sha.update(u32(kernel.length)); sha.update(ramdisk); sha.update(u32(ramdisk.length)); sha.update(u32(0));
hdr.fill(0, 576, 608); sha.digest().copy(hdr, 576);
const pad = n => Buffer.alloc(up(n) - n);
const out = Buffer.concat([hdr, kernel, pad(kernel.length), ramdisk, pad(ramdisk.length)]);
fs.writeFileSync(outImg, out);
console.log(`${outImg}: ${out.length} bytes (kernel ${kernel.length}, ramdisk ${ramdisk.length} from ${rs}, ${entries.length - 1} files; second stage dropped: ${ss})`);
