// A Z80 (and Z80N) disassembler for looking at a game's code in a 64K dump (nexrun's "d:file.bin").
//   node tools/z80dis.mjs dump.bin C900 [40]      40 instructions from 0xC900 (default 30)
//   node tools/z80dis.mjs dump.bin refs C90F      every JP/CALL/JR/DJNZ to 0xC90F and every 16-bit operand
//                                                        equal to it (LD HL,C90F, LD A,(C90F)...), found by
//                                                        disassembling from each byte
import fs from 'node:fs';

const R = ['b', 'c', 'd', 'e', 'h', 'l', '(hl)', 'a'], RP = ['bc', 'de', 'hl', 'sp'], RP2 = ['bc', 'de', 'hl', 'af'];
const CC = ['nz', 'z', 'nc', 'c', 'po', 'pe', 'p', 'm'], ALU = ['add a,', 'adc a,', 'sub ', 'sbc a,', 'and ', 'xor ', 'or ', 'cp '];
const ROT = ['rlc', 'rrc', 'rl', 'rr', 'sla', 'sra', 'sll', 'srl'];
const hex = (v, n = 2) => v.toString(16).toUpperCase().padStart(n, '0');

// one instruction at a: { len, text, target (a jump/call address), word (a 16-bit operand) }
export function dis(m, a) {
  const rd = o => m[(a + o) & 0xFFFF];
  let o = 0, ix = null;
  let op = rd(o++);
  while (op === 0xDD || op === 0xFD) { ix = op === 0xDD ? 'ix' : 'iy'; op = rd(o++); }
  const n = () => rd(o++), nn = () => { const v = rd(o) | (rd(o + 1) << 8); o += 2; return v; };
  const d8 = () => { const v = rd(o++); return v & 0x80 ? v - 256 : v; };
  let disp = null;
  const r = i => { if (!ix) return R[i]; if (i === 6) { if (disp === null) disp = d8(); return `(${ix}${disp < 0 ? '-' : '+'}${hex(Math.abs(disp))}h)`; } return i === 4 ? ix + 'h' : i === 5 ? ix + 'l' : R[i]; };
  const rp = i => (i === 2 && ix ? ix : RP[i]), rp2 = i => (i === 2 && ix ? ix : RP2[i]);
  let text, target = null, word = null;
  if (op === 0xCB) {
    if (ix) { disp = d8(); }
    const c = rd(o++), x = c >> 6, y = (c >> 3) & 7, z = c & 7;
    const t = ix ? `(${ix}${disp < 0 ? '-' : '+'}${hex(Math.abs(disp))}h)` : R[z];
    text = x === 0 ? `${ROT[y]} ${t}` : x === 1 ? `bit ${y},${t}` : x === 2 ? `res ${y},${t}` : `set ${y},${t}`;
  } else if (op === 0xED) {
    const c = rd(o++), x = c >> 6, y = (c >> 3) & 7, z = c & 7;
    const N = { 0x23: 'swapnib', 0x24: 'mirror a', 0x28: 'bsla de,b', 0x29: 'bsra de,b', 0x2A: 'bsrl de,b', 0x2B: 'bsrf de,b',
      0x2C: 'brlc de,b', 0x30: 'mul d,e', 0x31: 'add hl,a', 0x32: 'add de,a', 0x33: 'add bc,a', 0x90: 'outinb', 0x93: 'pixeldn',
      0x94: 'pixelad', 0x95: 'setae', 0x98: 'jp (c)', 0xA4: 'ldix', 0xA5: 'ldws', 0xAC: 'lddx', 0xB4: 'ldirx', 0xB7: 'ldpirx', 0xBC: 'lddrx' };
    if (N[c]) text = N[c];
    else if (c === 0x27) text = `test ${hex(n())}h`;
    else if (c >= 0x34 && c <= 0x36) { word = nn(); text = `add ${['hl', 'de', 'bc'][c - 0x34]},${hex(word, 4)}h`; }
    else if (c === 0x8A) { const hi = n(), lo = n(); word = (hi << 8) | lo; text = `push ${hex(word, 4)}h`; }
    else if (c === 0x91) { const rg = n(), v = n(); text = `nextreg ${hex(rg)}h,${hex(v)}h`; }
    else if (c === 0x92) text = `nextreg ${hex(n())}h,a`;
    else if (x === 1) {
      if (z === 0) text = y === 6 ? 'in (c)' : `in ${R[y]},(c)`;
      else if (z === 1) text = y === 6 ? 'out (c),0' : `out (c),${R[y]}`;
      else if (z === 2) text = `${y & 1 ? 'adc' : 'sbc'} hl,${RP[y >> 1]}`;
      else if (z === 3) { word = nn(); text = y & 1 ? `ld ${RP[y >> 1]},(${hex(word, 4)}h)` : `ld (${hex(word, 4)}h),${RP[y >> 1]}`; }
      else if (z === 4) text = 'neg';
      else if (z === 5) text = y === 1 ? 'reti' : 'retn';
      else if (z === 6) text = `im ${[0, 0, 1, 2, 0, 0, 1, 2][y]}`;
      else text = ['ld i,a', 'ld r,a', 'ld a,i', 'ld a,r', 'rrd', 'rld', 'nop', 'nop'][y];
    } else if (x === 2 && y >= 4 && z <= 3) text = [['ldi', 'cpi', 'ini', 'outi'], ['ldd', 'cpd', 'ind', 'outd'], ['ldir', 'cpir', 'inir', 'otir'], ['lddr', 'cpdr', 'indr', 'otdr']][y - 4][z];
    else text = `db EDh,${hex(c)}h`;
  } else {
    const x = op >> 6, y = (op >> 3) & 7, z = op & 7, p = y >> 1, q = y & 1;
    if (x === 0) {
      if (z === 0) {
        if (y === 0) text = 'nop'; else if (y === 1) text = "ex af,af'";
        else { const e = d8(); target = (a + o + e) & 0xFFFF; text = y === 2 ? `djnz ${hex(target, 4)}h` : y === 3 ? `jr ${hex(target, 4)}h` : `jr ${CC[y - 4]},${hex(target, 4)}h`; }
      } else if (z === 1) { if (q) text = `add ${rp(2)},${rp(p)}`; else { word = nn(); text = `ld ${rp(p)},${hex(word, 4)}h`; } }
      else if (z === 2) {
        if (p < 2) text = q ? `ld a,(${RP[p]})` : `ld (${RP[p]}),a`;
        else { word = nn(); const w = `(${hex(word, 4)}h)`; text = p === 2 ? (q ? `ld ${rp(2)},${w}` : `ld ${w},${rp(2)}`) : (q ? `ld a,${w}` : `ld ${w},a`); }
      } else if (z === 3) text = `${q ? 'dec' : 'inc'} ${rp(p)}`;
      else if (z === 4) text = `inc ${r(y)}`; else if (z === 5) text = `dec ${r(y)}`;
      else if (z === 6) { const t = r(y); text = `ld ${t},${hex(n())}h`; }
      else text = ['rlca', 'rrca', 'rla', 'rra', 'daa', 'cpl', 'scf', 'ccf'][y];
    } else if (x === 1) {
      if (op === 0x76) text = 'halt';
      else if (ix && (y === 6 || z === 6)) { const mem = r(6); text = `ld ${y === 6 ? mem : R[y]},${z === 6 ? mem : R[z]}`; }   // (ld h,(ix+d) is the real h)
      else text = `ld ${r(y)},${r(z)}`;
    }
    else if (x === 2) text = ALU[y] + r(z);
    else {
      if (z === 0) text = `ret ${CC[y]}`;
      else if (z === 1) text = q ? ['ret', 'exx', `jp (${rp(2)})`, `ld sp,${rp(2)}`][p] : `pop ${rp2(p)}`;
      else if (z === 2) { target = word = nn(); text = `jp ${CC[y]},${hex(target, 4)}h`; }
      else if (z === 3) {
        if (y === 0) { target = word = nn(); text = `jp ${hex(target, 4)}h`; }
        else if (y === 2) text = `out (${hex(n())}h),a`; else if (y === 3) text = `in a,(${hex(n())}h)`;
        else text = ['', '', '', '', `ex (sp),${rp(2)}`, 'ex de,hl', 'di', 'ei'][y];
      } else if (z === 4) { target = word = nn(); text = `call ${CC[y]},${hex(target, 4)}h`; }
      else if (z === 5) { if (q) { if (p === 0) { target = word = nn(); text = `call ${hex(target, 4)}h`; } else text = 'db ?'; } else text = `push ${rp2(p)}`; }
      else if (z === 6) text = ALU[y] + hex(n()) + 'h';
      else { target = y * 8; text = `rst ${hex(target)}h`; }
    }
  }
  return { len: o, text, target, word };
}

if (process.argv[1] && process.argv[1].endsWith('z80dis.mjs')) {
  const [file, a1, a2] = process.argv.slice(2);
  const m = fs.readFileSync(file);
  const bytes = (a, len) => Array.from({ length: len }, (_, i) => hex(m[(a + i) & 0xFFFF])).join(' ');
  if (a1 === 'refs') {
    const want = parseInt(a2, 16);
    for (let a = 0; a < 65536; a++) {
      const d = dis(m, a);
      if (d.target === want || d.word === want) console.log(`${hex(a, 4)}  ${bytes(a, d.len).padEnd(12)}  ${d.text}`);
    }
  } else {
    let a = parseInt(a1, 16);
    for (let i = 0; i < (a2 ? parseInt(a2, 10) : 30); i++) { const d = dis(m, a); console.log(`${hex(a, 4)}  ${bytes(a, d.len).padEnd(12)}  ${d.text}`); a = (a + d.len) & 0xFFFF; }
  }
}
