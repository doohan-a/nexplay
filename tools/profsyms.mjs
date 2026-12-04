// nexplay's profile ("prof start", then "prof /tmp/file.txt" to /tmp/nexplay-cmd), named by an unstripped build's
// symbols: which functions the emulation's thread was in, the most first.
//   node tools/profsyms.mjs build/arm/nexplay-prof profile.txt [top]
// (the unstripped build is the one that ran: build it as build.sh does, without -s. Static inline functions are part of
// whatever they were put into.)
import fs from 'node:fs';

const [elfPath, profPath, topArg] = process.argv.slice(2);
const top = +topArg || 30;
const elf = fs.readFileSync(elfPath);
if (elf.readUInt32BE(0) !== 0x7F454C46 || elf[4] !== 1) throw new Error('not a 32-bit ELF');
const shoff = elf.readUInt32LE(32), shentsize = elf.readUInt16LE(46), shnum = elf.readUInt16LE(48);
const sec = i => { const o = shoff + i * shentsize; return { type: elf.readUInt32LE(o + 4), off: elf.readUInt32LE(o + 16), size: elf.readUInt32LE(o + 20), link: elf.readUInt32LE(o + 24) }; };
const syms = [];
for (let i = 0; i < shnum; i++) {
  const s = sec(i); if (s.type !== 2) continue;                 // SHT_SYMTAB
  const str = sec(s.link);
  for (let o = s.off; o < s.off + s.size; o += 16) {
    const nameOff = elf.readUInt32LE(o), value = elf.readUInt32LE(o + 4) & ~1, size = elf.readUInt32LE(o + 8), info = elf[o + 12];
    if ((info & 15) !== 2 || !value) continue;                  // STT_FUNC
    let e = str.off + nameOff; while (elf[e]) e++;
    syms.push({ name: elf.toString('latin1', str.off + nameOff, e), value, size });
  }
}
syms.sort((a, b) => a.value - b.value);
const mainSym = syms.find(s => s.name === 'main'); if (!mainSym) throw new Error('no main in the symbols');

const lines = fs.readFileSync(profPath, 'utf8').trim().split(/\r?\n/);
const mainAt = parseInt(lines[0].split(/\s+/)[1], 16) & ~1, shift = mainAt - mainSym.value;
const count = new Map(), addr = new Map(); let n = 0, outside = 0;
for (const l of lines.slice(1)) {
  const pc = parseInt(l, 16) - shift; n++;
  let lo = 0, hi = syms.length - 1, f = null;
  while (lo <= hi) { const m = (lo + hi) >> 1; if (syms[m].value <= pc) { f = syms[m]; lo = m + 1; } else hi = m - 1; }
  if (!f || (f.size && pc >= f.value + f.size)) { outside++; continue; }
  count.set(f.name, (count.get(f.name) || 0) + 1);
  const k = f.name + '+' + (pc - f.value).toString(16); addr.set(k, (addr.get(k) || 0) + 1);
}
console.log(`${n} samples (${outside} outside nexplay: the C library, SDL, the kernel)`);
for (const [name, c] of [...count].sort((a, b) => b[1] - a[1]).slice(0, top)) console.log(`${(100 * c / n).toFixed(1).padStart(5)}%  ${name}`);
console.log('\nthe busiest places:');
for (const [k, c] of [...addr].sort((a, b) => b[1] - a[1]).slice(0, top)) console.log(`${(100 * c / n).toFixed(1).padStart(5)}%  ${k}`);
