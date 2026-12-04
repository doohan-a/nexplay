// bmp2png file.bmp...: a 24- or 32-bit BMP (as ZEsarUX's save-screen writes) as file.png beside it
import fs from 'node:fs'; import zlib from 'node:zlib';
const T = new Int32Array(256).map((_, n) => { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1; return c; });
const crc = b => { let c = -1; for (const x of b) c = T[(c ^ x) & 0xFF] ^ (c >>> 8); return (c ^ -1) >>> 0; };
const chunk = (t, d) => { const l = Buffer.alloc(4); l.writeUInt32BE(d.length); const td = Buffer.concat([Buffer.from(t), d]); const c = Buffer.alloc(4); c.writeUInt32BE(crc(td)); return Buffer.concat([l, td, c]); };
for (const f of process.argv.slice(2)) {
  const b = fs.readFileSync(f), off = b.readUInt32LE(10), W = b.readInt32LE(18), Hs = b.readInt32LE(22), H = Math.abs(Hs), bpp = b.readUInt16LE(28) / 8;
  const stride = Math.ceil(W * bpp / 4) * 4, raw = Buffer.alloc((W * 3 + 1) * H);
  for (let y = 0; y < H; y++) { const sy = Hs > 0 ? H - 1 - y : y; for (let x = 0; x < W; x++) { const si = off + sy * stride + x * bpp, di = y * (W * 3 + 1) + 1 + x * 3; raw[di] = b[si + 2]; raw[di + 1] = b[si + 1]; raw[di + 2] = b[si]; } }
  const ih = Buffer.alloc(13); ih.writeUInt32BE(W, 0); ih.writeUInt32BE(H, 4); ih[8] = 8; ih[9] = 2;
  fs.writeFileSync(f.replace(/\.bmp$/i, '.png'), Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', ih), chunk('IDAT', zlib.deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]));
}
