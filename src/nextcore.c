// nextcore: the ZX Spectrum Next (see nextcore.h). "The original" in the comments is the JavaScript emulator this was
// first ported from, line for line; where it does something particular (a quirk kept on purpose), the comment says so.
#define _FILE_OFFSET_BITS 64                 // (an SD card's image past 2 GB, on 32-bit ARM too)
#include "nextcore.h"
#include "vfat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <stdint.h>

// ======================================================================================================================
// The machine's state
// ======================================================================================================================
#define RAM_SIZE (224 * 8192)
// The frame, as the machine timing in nextreg 0x03 has it (zxula_timing.vhd, 50 Hz): the 48K's 312 lines of 448 pixels,
// or the 128K's and +3's 311 of 456, the Next's own usual. Taken up as a frame begins. Weighty Decisions counts on it.
static int frameLines = 311, lineT = 228 * 8;
#define LINE_T lineT
#define LINES frameLines
#define IRQ_LINE 248

// (an MMU page past the RAM, 224 to 254, reads as 0 and drops writes, as the original's typed arrays do past their
// end; so does the "ROM" past 16K when 0xFF is put in a higher slot: the arrays are padded to cover every address)
static uint8_t ram[256 * 8192];
static uint8_t rom[65536];
// The ROMs (nx_load_rom: enNextZX.rom's four, or a 48K ROM): without one, all zeros, as the original. Which 16K is at
// 0x0000 is the +3's choice: 0x1FFD bit 2 and 0x7FFD bit 4 (ROM 3, the 48K BASIC ROM, as NextZXOS starts a .nex)
static uint8_t romImg[65536]; static int romHave;
static const uint8_t *romCur = rom;
static void romSelect(void);
static uint8_t mmu[8];
static uint8_t reg[256];
static uint8_t regSel;
static uint16_t pal[8][256];                // 0 ULA, 1 Layer 2, 2 sprites, 3 tilemap, 4-7 their second palettes: 9-bit colours
static int palIdx, pal9;
static int clipL2[4], clipSpr[4], clipUla[4], clipTm[4];
static int clipIL2, clipISpr, clipIUla, clipITm;
static int clipL2Set;                      // the game has set Layer 2's clip window (else 256x192 shows all of itself)
static int l2on, border;
static int l2port, l2off;                  // port 0x123B as written (the mapping bits), and its bank offset (bit 4 writes)
static int p7FFD, p1FFD, pDFFD;            // the 128K/+3 paging ports
static int pFF;                            // Timex's port 0xFF (and nextreg 0x69 bits 5-0): bits 2-0 the screen mode (0 the
                                           // first screen, 1 the second at 0x6000, 2 hi-colour, 6 hi-res 512x192), 5-3 hi-res's ink
static int divE3;                          // DivMMC control (port 0xE3): bit 7 maps its memory in, bits 3-0 its RAM bank
static int cfgMode;                        // config mode (nextreg 0x03 = x7): 0x0000-0x3FFF shows the SRAM's 16K bank nextreg 0x04
static int ovl;                            // an overlay is on (Layer 2 mapped in for reading or writing, or DivMMC)
static uint8_t spr[128 * 5], pat[16384];
static int sprN, sprB, patA, sprNR;
static uint8_t keys[8];
static int mouseX, mouseY, mouseB;
static double mAccX, mAccY; static int mWant, mUsed, mHold[3];   // (a real mouse, from the players: nx_mouse_rel/press)
static void mouseFrame(void);
static int joy;
static int line;
#define vline() ((line + reg[0x64]) % LINES)   // (the line as a program counts it: 0x64 moves where 0 is, for 0x1E/0x1F, the copper and the line interrupt)

typedef struct {
  uint8_t r[16]; int sel;
  double tc[3]; int to[3]; double nc; uint32_t ns; int no; double ec; int ev, eh, ea, fix, envReset;
  uint8_t sr[16];                          // the registers as the sound has got to them (the writes replayed in time)
} ay_t;
static ay_t ay[3];
// Each frame's AY writes, with their time in it, replayed by nx_sound as it makes the samples (NextSID changes the
// volumes some 15,000 times a second from the CTC's interrupt: the registers as the frame left them would lose that)
#define AY_LOG 32768
static struct { int32_t t; uint8_t chip, reg, val; } ayLog[AY_LOG];
static int ayN, ayDone;
#define DAC_LOG 8192
static uint8_t dac[4] = { 0x80, 0x80, 0x80, 0x80 };
static struct { int32_t t; float v; } dacLog[DAC_LOG];
static int beep;                           // the beeper (port 0xFE bit 4: Atic Atac clicks it from its NMIs, for footsteps and such)
static int dacN, dacUsed;                  // (dacUsed: a DAC has been written: until then they add nothing)
static float dacAtStart, dacLevel;          // the level as the frame began, and now
static int64_t frameT0;
static uint8_t line43[312], line4A[312];   // nextregs 0x43 and 0x4A as each line was drawn (lineShown)
static uint8_t lineR70[312];               // nextreg 0x70 as each line of the frame ended
static int ayChipN;

// esxDOS's files: kept in memory, and in savedir (if any) so they last
typedef struct file_s { char name[65]; uint8_t *data; size_t len; struct file_s *next; } file_t;
static file_t *files;
static char saveDir[512];
volatile unsigned nx_wrote;                  // (files written or removed for the game so far: see nextcore.h)
typedef struct { int used, hd; char name[65]; uint8_t *data; size_t len, cap, pos; int w; FILE *fp; char path[700]; } open_t;   // (fp, path: a file read from disk)
#define MAX_OPEN 32
static open_t openf[MAX_OPEN];
static int nextHandle;

static uint8_t rdOvl(uint16_t a);
static void page128(void);
static void ovlUpdate(void);
static void copperEvent(void);
static void copSchedule(void);
static int wrOvl(uint16_t a, uint8_t v);
static inline uint8_t rd(uint16_t a) { if (ovl && a < 0xC000) return rdOvl(a); int p = mmu[a >> 13]; return p == 0xFF ? (a < 0x4000 ? romCur[a] : rom[a]) : ram[(p << 13) | (a & 0x1FFF)]; }
static uint32_t outN;                      // (port writes: the fast loop in z80_run stops at one)
static uint32_t sideFx, epoch;             // (port reads and writes with an effect; epoch: something from outside: a new line,
                                           // the copper, the CTC, an interrupt. See idleLoop)
static uint32_t wN, wA[64]; static uint8_t wV[64];   // (the last 64 writes, memory and the nextreg select port: see idleLoop)
static inline void wr(uint16_t a, uint8_t v) { wA[wN & 63] = a; wV[wN & 63] = v; wN++; if (ovl && a < 0xC000 && wrOvl(a, v)) return; int p = mmu[a >> 13]; if (p < 224) ram[(p << 13) | (a & 0x1FFF)] = v; }
static const nx_wifi_t *wifi;               // (what's on UART 0)
static uint8_t inp(uint16_t port);
static void outp(uint16_t port, uint8_t v);
static void nextreg(int r, uint8_t v);
static int esx(void);
static int patStart, patVia, inDma; int sprTiming; static int patL0 = -1, patL1, patN, atrL0 = -1, atrL1, atrN;   // (debug: when sprites are written)
static uint8_t sdRead(void);
static void dacWrite(int mask, uint8_t v);
static void sdSelect(uint8_t v);
static void sdWrite(uint8_t v);
static void rgbInit(void);

// ---------- the debug log (nx_debug): the first time a game uses something the emulation hasn't got ----------
static FILE *dbg;
static int dbgFrame;
static long pcTrace;                       // instructions still to print (nx_trace)
void nx_trace(long n) { pcTrace = n; }
static uint8_t seenIn[8192], seenOut[8192], seenReg[256], seenEsx[256], seenRom[2048];
#define DBG(...) do { if (dbg) { fprintf(dbg, "[frame %d] ", dbgFrame); fprintf(dbg, __VA_ARGS__); fputc('\n', dbg); fflush(dbg); } } while (0)
static int once(uint8_t *bits, int n) { if (bits[n >> 3] & (1 << (n & 7))) return 0; bits[n >> 3] |= 1 << (n & 7); return 1; }
static void dbgRom(int pcv);
void nx_debug(FILE *f) {
  dbg = f; memset(seenIn, 0, sizeof seenIn); memset(seenOut, 0, sizeof seenOut);
  memset(seenReg, 0, sizeof seenReg); memset(seenEsx, 0, sizeof seenEsx); memset(seenRom, 0, sizeof seenRom);
}

// ======================================================================================================================
// The Z80
// ======================================================================================================================
#define FS 0x80
#define FZ 0x40
#define F5 0x20
#define FH 0x10
#define F3 0x08
#define FV 0x04
#define FN 0x02
#define FC 0x01
static uint8_t SZ[256], SZP[256], T[256];

static int a = 0xFF, f = 0xFF, b, c, d, e, h, l;
static int a_, f_, b_, c_, d_, e_, h_, l_;
static int ix = 0xFFFF, iy = 0xFFFF, sp = 0xFFFF, pc, ir, iff1, iff2, im, halted, eiwait;
static uint32_t rr; static int r7;          // (the R register: a count, its low 7 bits R's; and bit 7, which stays as LD R,A left it)
static int64_t t;
static int nmiStackless;                    // (the NMI being served kept its return address in 0xC2/0xC3)
static int nmiWant;                         // a DivMMC NMI asked for (nextreg 0x02 bit 3: the copper or a program)
static int divAuto;                         // DivMMC's memory paged in by itself (from the NMI at 0x0066, until RETN)
static int osMode;                          // NextZXOS booted from its ROMs (nx_boot_os): DivMMC's automap as the hardware has
                                            // it, and no esxDOS done here (NextZXOS's own, on the SD card's image)
static int automapAt(int p);
static uint8_t *altW;                       // the alternate ROM being written (nextreg 0x8C bit 6), or NULL
static void page128x(int ramChange);
static uint8_t copper[2048]; static int copIdx, copPC, copMode, copMsb = -1;   // the copper: its program, where writes go, where it is
// The copper runs at 28 MHz, the T-states' clock here: a MOVE takes 2, a WAIT or NOP 1. Most of a program is often
// time passing (Atic Atac's: 1023 MOVE 7F,00 and one MOVE 02,04, round and round: an NMI every 2048 cycles, for its
// sampled sound), so the copper goes from one instruction that does something to the next, at the time it would get
// there: copNext[pc] is the next such instruction from pc (round the end), copCost[pc] the cycles until it
static int16_t copNext[1024]; static int copCost[1024], copDirty = 1;
static int64_t copT, lineStartT;          // when the copper does its next thing; when this line began
// The CPU's speed: nextreg 0x07 bits 1-0 (3.5, 7, 14, 28 MHz; 3.5 as the Next starts), or one forced by the player
// (nx_set_speed). Time here is in 28 MHz cycles, so an instruction costs its T-states times 8, 4, 2 or 1; the copper,
// the CTC and the picture keep to their own clocks, as on the Next.
static int cpuForce = -1, cpuShift;        // (cpuShift: 3 - the speed, how far an instruction's T-states are shifted up)
static inline int cpuSpeed(void) { return cpuForce >= 0 ? cpuForce : (reg[0x07] & 3); }
static int wait28;                         // (1 at 28 MHz: rdt)
static void cpuShiftUpdate(void) { cpuShift = 3 - cpuSpeed(); wait28 = !cpuShift; }
static int irqWant, irqSource;            // (the source: 0 the line interrupt, 3-10 the CTC's, 11 the frame's)
// In the Next's own IM2 mode (0xC0 bit 0) the sources are a Z80 daisy chain (im2_device.vhd): one taken is "in
// service" until its RETI, and while it is, it and every source after it wait, EI or not; a source before it may
// come in. (NXModPlayer's line interrupt does EI early and counts on its CTC sample interrupts waiting.)
static int irqInService;                  // a bit a source
// The CTC (ctc.vhd, ctc_chan.vhd): 4 channels on ports 0x183B-0x1B3B, on the 28 MHz clock (the T-states' clock here).
// A timer counts 28 MHz / 16 or / 256 (control bit 5) down from its time constant (0: 256); a counter (bit 6) counts
// the previous channel's zero-crossings (channel 0 channel 3's). At zero it reloads, and with its interrupt on (bit 7,
// or nextreg 0xC5) asks for one: IM2 source 3 + its number, after the line interrupt and before the frame's.
enum { CTC_RESET, CTC_RESET_TC, CTC_RUN, CTC_RUN_TC };
typedef struct { int ctrl, tc, state, count; int64_t nextZ; } ctc_t;
static ctc_t ctc[4];
static int ctcPend, ctcStatus;             // interrupts asked for and not yet taken; nextreg 0xC9's status bits
static int64_t ctcNextT = INT64_MAX;       // the soonest zero-crossing of a running timer
// an interrupt that can be taken now, iff1 aside (one held back by the chain can't: the fast loop runs on past it)
static inline int irqReady(void) {
  if (!(irqWant || ctcPend)) return 0;
  if (!irqInService) return 1;
  int src = (irqWant && irqSource == 0) ? 0 : ctcPend ? 3 + __builtin_ctz(ctcPend) : irqSource;
  return !((reg[0xC0] & 1) && im == 2 && (irqInService & ((2 << src) - 1)));
}
static int ctcPeriod(const ctc_t *c) { return ((c->ctrl & 0x04) ? 256 : 16) * (c->tc ? c->tc : 256); }   // (ctrl: bits 7-3 of the control word)
static void ctcSchedule(void) {
  ctcNextT = INT64_MAX;
  for (int i = 0; i < 4; i++) if ((ctc[i].state == CTC_RUN || ctc[i].state == CTC_RUN_TC) && !(ctc[i].ctrl & 0x08) && ctc[i].nextZ < ctcNextT) ctcNextT = ctc[i].nextZ;
}
static void ctcZero(int i, int depth) {    // channel i reached zero: its interrupt, and the next channel's count if it counts these
  ctcStatus |= 1 << i;
  if (ctc[i].ctrl & 0x10) ctcPend |= 1 << i;
  int j = (i + 1) & 3; ctc_t *n = &ctc[j];
  if (depth < 4 && (n->ctrl & 0x08) && (n->state == CTC_RUN || n->state == CTC_RUN_TC)) {
    if (--n->count <= 0) { n->count = n->tc ? n->tc : 256; ctcZero(j, depth + 1); }
  }
}
static void ctcRun(void) {                 // the timers whose time has come
  epoch++;
  for (int i = 0; i < 4; i++) {
    ctc_t *c = &ctc[i];
    if ((c->state == CTC_RUN || c->state == CTC_RUN_TC) && !(c->ctrl & 0x08))
      while (c->nextZ <= t) { c->nextZ += ctcPeriod(c); ctcZero(i, 0); }
  }
  ctcSchedule();
}
static void ctcWrite(int i, uint8_t v) {
  if (i > 3) return;
  ctc_t *c = &ctc[i];
  if (c->state == CTC_RESET_TC || c->state == CTC_RUN_TC) {         // the time constant
    c->tc = v;
    if (c->state == CTC_RESET_TC) { c->count = v ? v : 256; c->nextZ = t + ctcPeriod(c); }
    c->state = CTC_RUN;
  } else if (v & 1) {                                                  // a control word
    c->ctrl = v >> 3;
    if (v & 2) c->state = (v & 4) ? CTC_RESET_TC : CTC_RESET;         // (software reset: stopped)
    else if (v & 4) c->state = c->state == CTC_RUN ? CTC_RUN_TC : CTC_RESET_TC;
  }                                                                    // (else an interrupt vector: the Next has none)
  if (dbg) { static int nw; if (nw++ < 40) DBG("CTC %d: %02X (state %d, time constant %d)", i, v, c->state, c->tc); }
  ctcSchedule();
}
static uint8_t ctcRead(int i) {            // the count now
  if (i > 3) return 0xFF;
  ctc_t *c = &ctc[i];
  if (c->ctrl & 0x08) return c->count & 0xFF;
  if (c->state != CTC_RUN && c->state != CTC_RUN_TC) return c->tc & 0xFF;
  int presc = (c->ctrl & 0x04) ? 256 : 16; int64_t left = c->nextZ - t;
  int n = (int)((left + presc - 1) / presc); if (n < 1) n = 1;
  return n & 0xFF;
}
// A loop that only waits (for a raster line, an interrupt to set a flag, a key): back at the same jump with the same
// registers and nothing written or read with an effect since, it will go round the same way until something from
// outside happens: the line's end, the copper's next move, a CTC tick (interrupts are only asked for then). So whole
// rounds are skipped, exactly: the time and R as running them would have left them. Atic Atac and NextSID spend most
// of each frame so; with it they cost a fraction of the time on a slow machine.
static struct {
  uint16_t pc, ix, iy, sp; uint8_t r[8], sel; uint32_t fx, ep; int64_t t; uint32_t rr; int set;
  uint32_t w0, pn, pA[64], miss; uint8_t pV[64];   // (miss: jumps back elsewhere since; where this round's writes began; the last round's writes, pn of them)
} idl;
int idleOff;                               // (testing: no skipping)
static void idleLoop(int64_t end) {
  if (idleOff) return;
  uint8_t now[8] = { a, f, b, c, d, e, h, l };
  // one loop head at a time: other jumps back in between (calls to lower addresses, inner loops) are part of the round,
  // unless the head isn't seen again for a while, when the next jump back becomes the head
  if (idl.set && pc != idl.pc && ++idl.miss < 64) return;
  if (pc != idl.pc) idl.set = 0;
  idl.miss = 0;
  // this round's writes (64 at most kept): a round that writes just what the last one did, where it did, leaves memory
  // as the last one left it, so with the registers the same too the next round starts as this one did
  uint32_t n = wN - idl.w0; int sameW = idl.set && n <= 64 && n == idl.pn;
  for (uint32_t i = 0; sameW && i < n; i++) { uint32_t j = (idl.w0 + i) & 63; if (wA[j] != idl.pA[i] || wV[j] != idl.pV[i]) sameW = 0; }
  if (sameW && idl.pc == pc && idl.fx == sideFx && idl.ep == epoch && idl.ix == ix && idl.iy == iy && idl.sp == sp && idl.sel == regSel && !memcmp(idl.r, now, 8)) {
    int64_t per = t - idl.t, to = end;
    if (copMode && copT < to) to = copT;
    if (ctcNextT < to) to = ctcNextT;
    if (per > 0 && to - t >= per) {
      int64_t k = (to - t) / per;
      rr += (uint32_t)(k * (int64_t)(rr - idl.rr)); t += k * per;
    }
  }
  idl.pn = n <= 64 ? n : 0xFFFFFFFF;
  for (uint32_t i = 0; i < n && i < 64; i++) { uint32_t j = (idl.w0 + i) & 63; idl.pA[i] = wA[j]; idl.pV[i] = wV[j]; }
  idl.w0 = wN;
  idl.set = 1; idl.pc = pc; idl.fx = sideFx; idl.ep = epoch; idl.ix = ix; idl.iy = iy; idl.sp = sp; idl.sel = regSel; memcpy(idl.r, now, 8); idl.t = t; idl.rr = rr;
}
static int xm, xa, xdone;                   // this instruction's index mode (0 HL, 1 IX, 2 IY), and the (IX+d) address

static void z80_tables(void) {
  for (int i = 0; i < 256; i++) {
    SZ[i] = (i & 0x80) | (i ? 0 : FZ) | (i & (F5 | F3));
    int p = i; p ^= p >> 4; p ^= p >> 2; p ^= p >> 1;
    SZP[i] = SZ[i] | ((p & 1) ? 0 : FV);
  }
  static const uint8_t t0[64] = {
    4, 10, 7, 6, 4, 4, 7, 4, 4, 11, 7, 6, 4, 4, 7, 4,
    8, 10, 7, 6, 4, 4, 7, 4, 12, 11, 7, 6, 4, 4, 7, 4,
    7, 10, 16, 6, 4, 4, 7, 4, 7, 11, 16, 6, 4, 4, 7, 4,
    7, 10, 13, 6, 11, 11, 10, 4, 7, 11, 13, 6, 4, 4, 7, 4 };
  static const uint8_t t3[64] = {
    5, 10, 10, 10, 10, 11, 7, 11, 5, 10, 10, 0, 10, 17, 7, 11,
    5, 10, 10, 11, 10, 11, 7, 11, 5, 4, 10, 11, 10, 0, 7, 11,
    5, 10, 10, 19, 10, 11, 7, 11, 5, 4, 10, 4, 10, 0, 7, 11,
    5, 10, 10, 4, 10, 11, 7, 11, 5, 6, 10, 4, 10, 0, 7, 11 };
  for (int i = 0; i < 64; i++) {
    T[i] = t0[i];
    T[64 + i] = ((i & 7) == 6 || (i >> 3) == 6) ? 7 : 4;
    T[128 + i] = (i & 7) == 6 ? 7 : 4;
    T[192 + i] = t3[i];
  }
  T[0x76] = 4;
}

// The Z80's reads. At 28 MHz the Next adds a wait to each (opcodes and operands too; zxnext.vhd's sram_wait_n), all but
// those of bank 7's first half, which is the FPGA's own memory. Weighty Decisions times itself by it.
static inline int rdt(uint16_t x) { t += wait28 & (mmu[x >> 13] != 0x0E); return rd(x); }
// (and the reads whose byte nobody uses: a few of the Z80N's instructions have some, t80n_mcode.vhd)
static inline void idleReads(int n) { if (wait28 && mmu[pc >> 13] != 0x0E) t += n; }
static inline int fetch(void) { int v = rdt(pc); pc = (pc + 1) & 0xFFFF; return v; }
static inline int fetch16(void) { int lo = fetch(); int hi = fetch(); return lo | (hi << 8); }
static inline int rd16(int x) { return rdt(x) | (rdt((x + 1) & 0xFFFF) << 8); }
static inline void wr16(int x, int v) { wr(x, v & 0xFF); wr((x + 1) & 0xFFFF, v >> 8); }
static inline void push(int v) { sp = (sp - 1) & 0xFFFF; wr(sp, v >> 8); sp = (sp - 1) & 0xFFFF; wr(sp, v & 0xFF); }
static inline int pop(void) { int v = rdt(sp) | (rdt((sp + 1) & 0xFFFF) << 8); sp = (sp + 2) & 0xFFFF; return v; }
static inline int sbyte(int v) { return v & 0x80 ? v - 256 : v; }

// ---------- arithmetic ----------
static inline void add8(int v, int cy) {
  int r = a + v + cy;
  f = SZ[r & 0xFF] | ((r >> 8) & FC) | ((a ^ v ^ r) & FH) | (((v ^ a ^ 0x80) & (v ^ r) & 0x80) >> 5);
  a = r & 0xFF;
}
static inline void sub8(int v, int cy) {
  int r = a - v - cy;
  f = SZ[r & 0xFF] | ((r >> 8) & FC) | FN | ((a ^ v ^ r) & FH) | (((v ^ a) & (a ^ r) & 0x80) >> 5);
  a = r & 0xFF;
}
static inline void cp8(int v) {
  int r = a - v;
  f = (SZ[r & 0xFF] & ~(F5 | F3)) | (v & (F5 | F3)) | ((r >> 8) & FC) | FN | ((a ^ v ^ r) & FH) | (((v ^ a) & (a ^ r) & 0x80) >> 5);
}
static inline void alu(int op, int v) {
  switch (op) {
    case 0: add8(v, 0); break;
    case 1: add8(v, f & FC); break;
    case 2: sub8(v, 0); break;
    case 3: sub8(v, f & FC); break;
    case 4: a &= v; f = SZP[a] | FH; break;
    case 5: a ^= v; f = SZP[a]; break;
    case 6: a |= v; f = SZP[a]; break;
    case 7: cp8(v); break;
  }
}
static inline int inc8(int v) { int r = (v + 1) & 0xFF; f = (f & FC) | SZ[r] | (r == 0x80 ? FV : 0) | ((r & 0xF) == 0 ? FH : 0); return r; }
static inline int dec8(int v) { int r = (v - 1) & 0xFF; f = (f & FC) | SZ[r] | FN | (r == 0x7F ? FV : 0) | ((r & 0xF) == 0xF ? FH : 0); return r; }
static inline int add16(int x, int y) {
  int r = x + y;
  f = (f & (FS | FZ | FV)) | ((r >> 16) & FC) | (((x ^ y ^ r) >> 8) & FH) | ((r >> 8) & (F5 | F3));
  return r & 0xFFFF;
}
static inline int adc16(int x, int y) {
  int r = x + y + (f & FC);
  f = ((r >> 16) & FC) | (((x ^ y ^ r) >> 8) & FH) | ((r >> 8) & (FS | F5 | F3)) | ((r & 0xFFFF) ? 0 : FZ) |
      (((y ^ x ^ 0x8000) & (y ^ r) & 0x8000) >> 13);
  return r & 0xFFFF;
}
static inline int sbc16(int x, int y) {
  int r = x - y - (f & FC);
  f = ((r >> 16) & FC) | FN | (((x ^ y ^ r) >> 8) & FH) | ((r >> 8) & (FS | F5 | F3)) | ((r & 0xFFFF) ? 0 : FZ) |
      (((y ^ x) & (x ^ r) & 0x8000) >> 13);
  return r & 0xFFFF;
}
// rotates and shifts (CB): op 0-7 rlc rrc rl rr sla sra sll srl
static inline int rot(int op, int v) {
  int r, cy;
  switch (op) {
    case 0: cy = v >> 7; r = ((v << 1) | cy) & 0xFF; break;
    case 1: cy = v & 1; r = (v >> 1) | (cy << 7); break;
    case 2: cy = v >> 7; r = ((v << 1) | (f & FC)) & 0xFF; break;
    case 3: cy = v & 1; r = (v >> 1) | ((f & FC) << 7); break;
    case 4: cy = v >> 7; r = (v << 1) & 0xFF; break;
    case 5: cy = v & 1; r = (v >> 1) | (v & 0x80); break;
    case 6: cy = v >> 7; r = ((v << 1) | 1) & 0xFF; break;
    default: cy = v & 1; r = v >> 1; break;
  }
  f = SZP[r] | cy;
  return r;
}
static inline int cond(int cc) {
  switch (cc) {
    case 0: return !(f & FZ); case 1: return f & FZ; case 2: return !(f & FC); case 3: return f & FC;
    case 4: return !(f & FV); case 5: return f & FV; case 6: return !(f & FS); default: return f & FS;
  }
}

// ---------- registers by number (B C D E H L (HL) A) ----------
static inline int xaddr(void) {            // (HL), or (IX+d): d fetched the first time it's needed
  if (!xm) return (h << 8) | l;
  if (!xdone) { int dd = sbyte(fetch()); xa = ((xm == 1 ? ix : iy) + dd) & 0xFFFF; xdone = 1; t += 8; }
  return xa;
}
static inline int getr(int n, int plain) {
  switch (n) {
    case 0: return b; case 1: return c; case 2: return d; case 3: return e;
    case 4: return plain || !xm ? h : xm == 1 ? ix >> 8 : iy >> 8;
    case 5: return plain || !xm ? l : xm == 1 ? ix & 0xFF : iy & 0xFF;
    case 6: return rdt(xaddr());
    default: return a;
  }
}
static inline void setr(int n, int v, int plain) {
  switch (n) {
    case 0: b = v; break; case 1: c = v; break; case 2: d = v; break; case 3: e = v; break;
    case 4: if (plain || !xm) h = v; else if (xm == 1) ix = (ix & 0xFF) | (v << 8); else iy = (iy & 0xFF) | (v << 8); break;
    case 5: if (plain || !xm) l = v; else if (xm == 1) ix = (ix & 0xFF00) | v; else iy = (iy & 0xFF00) | v; break;
    case 6: wr(xaddr(), v); break;
    default: a = v;
  }
}
static inline int getHL(void) { return !xm ? (h << 8) | l : xm == 1 ? ix : iy; }
static inline void setHL(int v) { if (!xm) { h = v >> 8; l = v & 0xFF; } else if (xm == 1) ix = v; else iy = v; }
static inline int getrp(int n) { switch (n) { case 0: return (b << 8) | c; case 1: return (d << 8) | e; case 2: return getHL(); default: return sp; } }
static inline void setrp(int n, int v) {
  switch (n) { case 0: b = v >> 8; c = v & 0xFF; break; case 1: d = v >> 8; e = v & 0xFF; break; case 2: setHL(v); break; default: sp = v; }
}
static inline int getrpPlain(int n) { switch (n) { case 0: return (b << 8) | c; case 1: return (d << 8) | e; case 2: return (h << 8) | l; default: return sp; } }
static inline void setrpPlain(int n, int v) {
  switch (n) { case 0: b = v >> 8; c = v & 0xFF; break; case 1: d = v >> 8; e = v & 0xFF; break; case 2: h = v >> 8; l = v & 0xFF; break; default: sp = v; }
}

// ---------- CB ----------
static void cb(void) {
  int op, v, adr = -1;
  if (xm) { adr = xaddr(); op = fetch(); } else { op = fetch(); rr++; }
  int x = op >> 6, y = (op >> 3) & 7, z = op & 7;
  if (adr >= 0) v = rdt(adr); else v = getr(z, 1);
  t += adr >= 0 ? (x == 1 ? 8 : 11) : 8 + (z == 6 ? (x == 1 ? 4 : 7) : 0);   // (DD CB: 23 with the prefix and d, BIT 20)
  if (x == 0) { v = rot(y, v); }
  else if (x == 1) {
    int r = v & (1 << y);
    f = (f & FC) | FH | (r ? 0 : FZ | FV) | (r & FS) | (v & (F5 | F3));
    return;
  }
  else if (x == 2) v &= ~(1 << y);
  else v |= 1 << y;
  if (adr >= 0) { wr(adr, v); if (z != 6) setr(z, v, 1); }
  else setr(z, v, 1);
}

// ---------- ED ----------
static void ed(void) {
  int op = fetch(); rr++;
  int v, x, n;
  switch (op) {
    // the Next's own (Z80N)
    case 0x23: a = ((a << 4) | (a >> 4)) & 0xFF; t += 8; return;                          // swapnib
    case 0x24: { int r = 0; for (int i = 0; i < 8; i++) if (a & (1 << i)) r |= 0x80 >> i; a = r; t += 8; return; }   // mirror a
    case 0x27: v = fetch(); f = SZP[a & v] | FH; t += 11; return;                          // test n
    case 0x28: { uint32_t u = (uint32_t)((d << 8) | e) << (b & 31); d = (u >> 8) & 0xFF; e = u & 0xFF; t += 8; return; }   // bsla de,b
    case 0x29: { int32_t s = (int16_t)((d << 8) | e); s >>= (b & 31); d = (s >> 8) & 0xFF; e = s & 0xFF; t += 8; return; }   // bsra
    case 0x2A: { uint32_t u = (uint32_t)((d << 8) | e) >> (b & 31); d = (u >> 8) & 0xFF; e = u & 0xFF; t += 8; return; }   // bsrl
    case 0x2B: { int32_t s = (int32_t)((uint32_t)((d << 8) | e) | 0xFFFF0000u); s >>= (b & 31); d = (s >> 8) & 0xFF; e = s & 0xFF; t += 8; return; }   // bsrf
    case 0x2C: { n = b & 15; x = (d << 8) | e; x = ((x << n) | (x >> (16 - n))) & 0xFFFF; d = x >> 8; e = x & 0xFF; t += 8; return; }   // brlc
    case 0x30: x = d * e; d = (x >> 8) & 0xFF; e = x & 0xFF; t += 8; return;               // mul d,e
    case 0x31: x = (((h << 8) | l) + a) & 0xFFFF; h = x >> 8; l = x & 0xFF; t += 8; return;   // add hl,a
    case 0x32: x = (((d << 8) | e) + a) & 0xFFFF; d = x >> 8; e = x & 0xFF; t += 8; return;   // add de,a
    case 0x33: x = (((b << 8) | c) + a) & 0xFFFF; b = x >> 8; c = x & 0xFF; t += 8; return;   // add bc,a
    case 0x34: x = (((h << 8) | l) + fetch16()) & 0xFFFF; h = x >> 8; l = x & 0xFF; t += 16; return;
    case 0x35: x = (((d << 8) | e) + fetch16()) & 0xFFFF; d = x >> 8; e = x & 0xFF; t += 16; return;
    case 0x36: x = (((b << 8) | c) + fetch16()) & 0xFFFF; b = x >> 8; c = x & 0xFF; t += 16; return;
    case 0x8A: x = fetch() << 8; x |= fetch(); push(x); t += 23; idleReads(1); return;                  // push nn (high byte first)
    case 0x90: outp((b << 8) | c, rdt((h << 8) | l)); x = (((h << 8) | l) + 1) & 0xFFFF; h = x >> 8; l = x & 0xFF; t += 16; return;   // outinb
    case 0x91: x = fetch(); v = fetch(); t += 20; idleReads(2); nextreg(x, v); return;                  // nextreg n,n
    case 0x92: x = fetch(); t += 17; idleReads(2); nextreg(x, a); return;                               // nextreg n,a
    case 0x93:                                                                             // pixeldn
      x = (h << 8) | l;
      if ((x & 0x0700) != 0x0700) x += 0x100; else if ((x & 0xE0) != 0xE0) x = (x & 0xF8FF) + 0x20; else x = (x & 0xF81F) + 0x800;
      h = (x >> 8) & 0xFF; l = x & 0xFF; t += 8; return;
    case 0x94: x = 0x4000 | ((d & 0xC0) << 5) | ((d & 7) << 8) | ((d & 0x38) << 2) | (e >> 3); h = x >> 8; l = x & 0xFF; t += 8; return;   // pixelad
    case 0x95: a = 0x80 >> (e & 7); t += 8; return;                                       // setae
    case 0x98: pc = (pc & 0xC000) | (inp((b << 8) | c) << 6); t += 13; return;              // jp (c)
    case 0xA4: case 0xAC: case 0xB4: case 0xBC:                                            // ldix lddx ldirx lddrx
      v = rdt((h << 8) | l); if (v != a) wr((d << 8) | e, v); else idleReads(1);
      x = (((d << 8) | e) + 1) & 0xFFFF; d = x >> 8; e = x & 0xFF;
      x = (((h << 8) | l) + (op & 8 ? -1 : 1)) & 0xFFFF; h = x >> 8; l = x & 0xFF;
      x = (((b << 8) | c) - 1) & 0xFFFF; b = x >> 8; c = x & 0xFF;
      t += 16;
      if ((op & 0x10) && x) { pc = (pc - 2) & 0xFFFF; t += 5; }
      return;
    case 0xA5: v = rdt((h << 8) | l); wr((d << 8) | e, v); l = (l + 1) & 0xFF; d = (d + 1) & 0xFF; t += 14; return;   // ldws
    case 0xB7:                                                                             // ldpirx
      v = rdt((((h << 8) | l) & 0xFFF8) | (e & 7)); if (v != a) wr((d << 8) | e, v); else idleReads(1);
      x = (((d << 8) | e) + 1) & 0xFFFF; d = x >> 8; e = x & 0xFF;
      x = (((b << 8) | c) - 1) & 0xFFFF; b = x >> 8; c = x & 0xFF;
      t += 16; if (x) { pc = (pc - 2) & 0xFFFF; t += 5; }
      return;
  }
  int xx = op >> 6, y = (op >> 3) & 7, z = op & 7;
  if (xx == 1) {
    switch (z) {
      case 0: v = inp((b << 8) | c); f = (f & FC) | SZP[v]; if (y != 6) setr(y, v, 1); t += 12; return;
      case 1: outp((b << 8) | c, y == 6 ? 0 : getr(y, 1)); t += 12; return;
      case 2: { int hl = (h << 8) | l, v2 = getrpPlain(y >> 1), r = (y & 1) ? adc16(hl, v2) : sbc16(hl, v2); h = r >> 8; l = r & 0xFF; t += 15; return; }
      case 3: x = fetch16(); if (y & 1) setrpPlain(y >> 1, rd16(x)); else wr16(x, getrpPlain(y >> 1)); t += 20; return;
      case 4: v = a; a = 0; sub8(v, 0); t += 8; return;                                    // neg
      case 5:                                                                              // retn / reti
        if (y != 1 && (reg[0xC0] & 8) && nmiStackless) { nmiStackless = 0; pc = reg[0xC2] | (reg[0xC3] << 8); sp = (sp + 2) & 0xFFFF; }
        else pc = pop();
        // DivMMC's paging ends on RETN (y != 1), not RETI, and once the address is off the stack: an interrupt inside
        // NextZXOS's file calls (its stack in DivMMC's RAM: NXModPlayer's CTC sound) returns there, as on the Next
        if (y != 1 && divAuto) { divAuto = 0; ovlUpdate(); }
        if (y == 1 && irqInService) irqInService &= irqInService - 1;                     // (RETI: the chain's first in service done)
        iff1 = iff2; t += 14; return;
      case 6: { static const int IM[8] = { 0, 0, 1, 2, 0, 0, 1, 2 }; im = IM[y]; t += 8; return; }
      case 7:
        switch (y) {
          case 0: ir = a; t += 9; return;
          case 1: rr = a; r7 = a & 0x80; t += 9; return;
          case 2: a = ir; f = (f & FC) | SZ[a] | (iff2 ? FV : 0); t += 9; return;
          case 3: a = (rr & 0x7F) | r7; f = (f & FC) | SZ[a] | (iff2 ? FV : 0); t += 9; return;
          case 4: { int hl = (h << 8) | l, mv = rdt(hl); wr(hl, ((a << 4) | (mv >> 4)) & 0xFF); a = (a & 0xF0) | (mv & 0x0F); f = (f & FC) | SZP[a]; t += 18; return; }   // rrd
          case 5: { int hl = (h << 8) | l, mv = rdt(hl); wr(hl, ((mv << 4) | (a & 0x0F)) & 0xFF); a = (a & 0xF0) | (mv >> 4); f = (f & FC) | SZP[a]; t += 18; return; }   // rld
          default: t += 8; return;
        }
    }
  }
  if (xx == 2 && y >= 4 && z <= 3) {         // block instructions
    int inc = (y & 1) ? -1 : 1, rep = y >= 6;
    int hl = (h << 8) | l, bc = (b << 8) | c, de = (d << 8) | e;
    switch (z) {
      case 0:   // ldi ldd ldir lddr
        v = rdt(hl); wr(de, v);
        hl = (hl + inc) & 0xFFFF; de = (de + inc) & 0xFFFF; bc = (bc - 1) & 0xFFFF;
        n = (v + a) & 0xFF;
        f = (f & (FS | FZ | FC)) | (bc ? FV : 0) | (n & F3) | ((n << 4) & F5);
        t += 16;
        if (rep && bc) { pc = (pc - 2) & 0xFFFF; t += 5; }
        break;
      case 1:   // cpi cpd cpir cpdr
        v = rdt(hl); n = (a - v) & 0xFF;
        hl = (hl + inc) & 0xFFFF; bc = (bc - 1) & 0xFFFF;
        f = (f & FC) | FN | (SZ[n] & ~(F5 | F3)) | ((a ^ v ^ n) & FH) | (bc ? FV : 0);
        t += 16;
        if (rep && bc && n) { pc = (pc - 2) & 0xFFFF; t += 5; }
        break;
      case 2:   // ini ind inir indr
        v = inp(bc); wr(hl, v); hl = (hl + inc) & 0xFFFF; b = (b - 1) & 0xFF; bc = (b << 8) | c;
        f = SZ[b] | FN; t += 16;
        if (rep && b) { pc = (pc - 2) & 0xFFFF; t += 5; }
        break;
      case 3:   // outi outd otir otdr
        v = rdt(hl); b = (b - 1) & 0xFF; bc = (b << 8) | c; outp(bc, v); hl = (hl + inc) & 0xFFFF;
        f = SZ[b] | FN; t += 16;
        if (rep && b) { pc = (pc - 2) & 0xFFFF; t += 5; }
        break;
    }
    h = hl >> 8; l = hl & 0xFF; b = bc >> 8; c = bc & 0xFF; d = de >> 8; e = de & 0xFF;
    return;
  }
  t += 8;   // anything else: a no-op
}

// ---------- one instruction ----------
static void step(void) {
  int op = fetch(); rr++;
  xm = 0; xdone = 0;
  while (op == 0xDD || op == 0xFD) { xm = op == 0xDD ? 1 : 2; t += 4; op = fetch(); rr++; }
  if (op == 0xED) { xm = 0; ed(); return; }
  if (op == 0xCB) { cb(); return; }
  t += T[op];
  int x = op >> 6, y = (op >> 3) & 7, z = op & 7;
  if (x == 1) {
    if (op == 0x76) { halted = 1; pc = (pc - 1) & 0xFFFF; return; }
    int plain = y == 6 || z == 6;           // ld h,(ix+d) is the real h
    int v = getr(z, plain);
    setr(y, v, plain);
    return;
  }
  if (x == 2) { alu(y, getr(z, 0)); return; }
  int v, w;
  switch (op) {
    case 0x00: return;
    case 0x01: case 0x11: case 0x21: case 0x31: setrp(y >> 1, fetch16()); return;
    case 0x02: wr((b << 8) | c, a); return;
    case 0x12: wr((d << 8) | e, a); return;
    case 0x0A: a = rdt((b << 8) | c); return;
    case 0x1A: a = rdt((d << 8) | e); return;
    case 0x22: w = fetch16(); wr16(w, getHL()); return;
    case 0x2A: w = fetch16(); setHL(rd16(w)); return;
    case 0x32: w = fetch16(); wr(w, a); return;
    case 0x3A: w = fetch16(); a = rdt(w); return;
    case 0x03: case 0x13: case 0x23: case 0x33: setrp(y >> 1, (getrp(y >> 1) + 1) & 0xFFFF); return;
    case 0x0B: case 0x1B: case 0x2B: case 0x3B: setrp(y >> 1, (getrp(y >> 1) - 1) & 0xFFFF); return;
    case 0x09: case 0x19: case 0x29: case 0x39: setHL(add16(getHL(), getrp(y >> 1))); return;
    case 0x04: case 0x0C: case 0x14: case 0x1C: case 0x24: case 0x2C: case 0x34: case 0x3C:
      if (y == 6) { w = xaddr(); wr(w, inc8(rdt(w))); } else setr(y, inc8(getr(y, 0)), 0); return;
    case 0x05: case 0x0D: case 0x15: case 0x1D: case 0x25: case 0x2D: case 0x35: case 0x3D:
      if (y == 6) { w = xaddr(); wr(w, dec8(rdt(w))); } else setr(y, dec8(getr(y, 0)), 0); return;
    case 0x06: case 0x0E: case 0x16: case 0x1E: case 0x26: case 0x2E: case 0x36: case 0x3E:
      if (y == 6) { w = xaddr(); wr(w, fetch()); if (xm) t -= 3; } else setr(y, fetch(), 0); return;
    case 0x07: v = a >> 7; a = ((a << 1) | v) & 0xFF; f = (f & (FS | FZ | FV)) | (a & (F5 | F3)) | v; return;
    case 0x0F: v = a & 1; a = (a >> 1) | (v << 7); f = (f & (FS | FZ | FV)) | (a & (F5 | F3)) | v; return;
    case 0x17: v = a >> 7; a = ((a << 1) | (f & FC)) & 0xFF; f = (f & (FS | FZ | FV)) | (a & (F5 | F3)) | v; return;
    case 0x1F: v = a & 1; a = (a >> 1) | ((f & FC) << 7); f = (f & (FS | FZ | FV)) | (a & (F5 | F3)) | v; return;
    case 0x08: v = a; a = a_; a_ = v; v = f; f = f_; f_ = v; return;
    case 0x10: v = sbyte(fetch()); b = (b - 1) & 0xFF; if (b) { pc = (pc + v) & 0xFFFF; t += 5; } return;
    case 0x18: v = sbyte(fetch()); pc = (pc + v) & 0xFFFF; return;
    case 0x20: case 0x28: case 0x30: case 0x38: v = sbyte(fetch()); if (cond(y - 4)) { pc = (pc + v) & 0xFFFF; t += 5; } return;
    case 0x27: {   // daa
      int cor = 0, cy = f & FC;
      if ((f & FH) || (a & 0x0F) > 9) cor = 6;
      if (cy || a > 0x99) { cor |= 0x60; cy = FC; }
      int nn = f & FN;
      int r = (nn ? a - cor : a + cor) & 0xFF;
      f = SZP[r] | cy | nn | ((a ^ r) & FH);
      a = r; return;
    }
    case 0x2F: a ^= 0xFF; f = (f & (FS | FZ | FV | FC)) | FH | FN | (a & (F5 | F3)); return;
    case 0x37: f = (f & (FS | FZ | FV)) | FC | (a & (F5 | F3)); return;
    case 0x3F: f = ((f & (FS | FZ | FV | FC)) | ((f & FC) << 4) | (a & (F5 | F3))) ^ FC; return;
    // x = 3
    case 0xC0: case 0xC8: case 0xD0: case 0xD8: case 0xE0: case 0xE8: case 0xF0: case 0xF8:
      if (cond(y)) { pc = pop(); t += 6; } return;
    case 0xC1: case 0xD1: case 0xE1: setrp(y >> 1, pop()); return;
    case 0xF1: v = pop(); a = v >> 8; f = v & 0xFF; return;
    case 0xC5: case 0xD5: case 0xE5: push(getrp(y >> 1)); return;
    case 0xF5: push((a << 8) | f); return;
    case 0xC2: case 0xCA: case 0xD2: case 0xDA: case 0xE2: case 0xEA: case 0xF2: case 0xFA:
      v = fetch16(); if (cond(y)) pc = v; return;
    case 0xC3: pc = fetch16(); return;
    case 0xC4: case 0xCC: case 0xD4: case 0xDC: case 0xE4: case 0xEC: case 0xF4: case 0xFC:
      v = fetch16(); if (cond(y)) { push(pc); pc = v; t += 7; } return;
    case 0xCD: v = fetch16(); push(pc); pc = v; return;
    case 0xC6: case 0xCE: case 0xD6: case 0xDE: case 0xE6: case 0xEE: case 0xF6: case 0xFE: alu(y, fetch()); return;
    case 0xC7: case 0xCF: case 0xD7: case 0xDF: case 0xE7: case 0xEF: case 0xF7: case 0xFF:
      push(pc); pc = y * 8; return;
    case 0xC9: pc = pop(); return;
    case 0xD3: v = fetch(); outp((a << 8) | v, a); return;
    case 0xDB: v = fetch(); a = inp((a << 8) | v); return;
    case 0xD9: v = b; b = b_; b_ = v; v = c; c = c_; c_ = v; v = d; d = d_; d_ = v; v = e; e = e_; e_ = v;
      v = h; h = h_; h_ = v; v = l; l = l_; l_ = v; return;
    case 0xE3: v = rd16(sp); wr16(sp, getHL()); setHL(v); return;
    case 0xE9: pc = getHL(); return;
    case 0xEB: v = d; d = h; h = v; v = e; e = l; l = v; return;
    case 0xF3: iff1 = iff2 = 0; return;
    case 0xFB: iff1 = iff2 = 1; eiwait = 1; return;
    case 0xF9: sp = getHL(); return;
  }
}

// (debugging: the last instructions run, with their registers, printed by dbgRing at the first port nothing answers
// from NEXRUN_RING's frame on: how a program got where it went wrong)
#define RING 32768
static struct { uint16_t pc, sp, af, bc, de, hl; uint8_t m0, m1, m2, iff, frame, op[3]; } ring[RING]; static int ringI, ringFrom = -2;
static void dbgRing(void) {
  if (ringFrom == -2) { const char *e = getenv("NEXRUN_RING"); ringFrom = e ? atoi(e) : -1; }
  if (ringFrom < 0 || dbgFrame < ringFrom) return;
  ringFrom = -1;
  for (int k = 0; k < RING; k++) { int i = (ringI + k) & (RING - 1); if (!ring[i].pc && !ring[i].sp) continue;
    DBG("ring %04X  sp=%04X af=%04X bc=%04X de=%04X hl=%04X mmu0,6,7=%02X %02X %02X iff=%d f%d  %02X %02X %02X", ring[i].pc, ring[i].sp, ring[i].af, ring[i].bc, ring[i].de, ring[i].hl, ring[i].m0, ring[i].m1, ring[i].m2, ring[i].iff, ring[i].frame, ring[i].op[0], ring[i].op[1], ring[i].op[2]); }
}
static void dbgRom(int pcv) {
  if (once(seenRom, pcv)) DBG("running in the ROM at %04X, called from %04X (stack)", pcv, rd16(sp));
}

static int64_t lineAt;                     // when the next line begins: on the beat, wherever the last instruction ended
static void z80_run(int n) {
  int64_t end = lineAt + n;
  epoch++;                                 // (a new line: what a raster read gives has changed)
  lineStartT = lineAt; lineAt = end;
  if (copMode && copT < lineStartT) copT = lineStartT;
  while (t < end) {
    while (copMode && t >= copT) copperEvent();
    if (t >= ctcNextT) ctcRun();
    if (nmiWant) {                         // NMI: to 0x0066, DivMMC paging its memory in there (0xBB bit 1)
      nmiWant = 0;
      if (halted) { halted = 0; pc = (pc + 1) & 0xFFFF; }
      iff2 = iff1; iff1 = 0; rr++;
      // (stackless, 0xC0 bit 3: the address goes to 0xC2/0xC3; SP still goes down by 2 but nothing is written there,
      // and RETN takes 0xC2/0xC3, as they are by then, and puts SP back: zxnext.vhd, and JNext's GH #84 fix)
      if (reg[0xC0] & 8) { reg[0xC2] = pc & 0xFF; reg[0xC3] = pc >> 8; nmiStackless = 1; sp = (sp - 2) & 0xFFFF; }
      else push(pc);
      if (dbg) { static int nn; if (nn++ < 40) DBG("NMI (from %04X), E3=%02X, stackless %d", (reg[0xC0] & 8) ? reg[0xC2] | (reg[0xC3] << 8) : rd(sp) | (rd((sp + 1) & 0xFFFF) << 8), divE3, (reg[0xC0] & 8) != 0); }
      pc = 0x66; t += 11 << cpuShift; epoch++;
      // DivMMC pages itself in for its NMI (0xBB bits 0-1), over whatever slots 0 and 1 hold
      if (reg[0xBB] & 3) { divAuto = 1; ovlUpdate(); }
      continue;
    }
    int hwIm2 = (reg[0xC0] & 1) && im == 2;
    int nextSrc = (irqWant && irqSource == 0) ? 0 : ctcPend ? 3 + __builtin_ctz(ctcPend) : irqWant ? irqSource : 99;
    if (nextSrc < 99 && iff1 && !eiwait && !(hwIm2 && (irqInService & ((2 << nextSrc) - 1)))) {
      // (in the Next's order: the line interrupt, then the CTC's channels, then the frame's)
      int src;
      if (irqWant && irqSource == 0) { src = 0; irqWant = 0; }
      else if (ctcPend) { int k = 0; while (!(ctcPend & (1 << k))) k++; ctcPend &= ~(1 << k); src = 3 + k; }
      else { src = irqSource; irqWant = 0; }
      if (hwIm2) irqInService |= 1 << src;
      int irqSource = src; epoch++;
      if (halted) { halted = 0; pc = (pc + 1) & 0xFFFF; }
      iff1 = iff2 = 0; rr++;
      push(pc);
      if (im == 2) { pc = rd16((ir << 8) | ((reg[0xC0] & 1) ? (reg[0xC0] & 0xE0) | (irqSource << 1) : 0xFF)); t += 19 << cpuShift; } else { pc = 0x38; t += 13 << cpuShift; }
      continue;
    }
    eiwait = 0;
    if (halted) {
      // (the original goes round 4 T-states at a time; nothing changes until the line ends, so all at once: or
      // until the copper's next thing, which may be an NMI)
      int64_t until = (copMode && copT < end) ? copT : end;
      if (ctcNextT < until) until = ctcNextT;
      int per = 4 + wait28; int64_t k = (until - t + per - 1) / per; if (k < 1) k = 1;
      t += per * k; rr += (uint32_t)k;
      continue;
    }
    // esxDOS (RST 8 with the ROM in); with real ROMs, a code under 0x80 after it is a BASIC error report: the ROM's
    if (!osMode && pc == 0x0008 && mmu[0] == 0xFF && !(romHave && rd(rd(sp) | (rd((sp + 1) & 0xFFFF) << 8)) < 0x80) && esx()) continue;
    // (the off area: with NextZXOS as the hardware has it, 0xBB bit 6 on; a .nex's way kept as it was, for Atic Atac)
    int offArea = divAuto && pc >= 0x1FF8 && pc <= 0x1FFF && (osMode ? (reg[0xBB] & 0x40) : !(reg[0xBB] & 0x40));
    // DivMMC's entry points (NextZXOS): 1 pages it in for this fetch, 2 after it
    int autoOn = (osMode && pc < 0x4000 && !divAuto && (reg[0x0A] & 0x10)) ? automapAt(pc) : 0;
    if (autoOn == 1) { divAuto = 1; ovlUpdate(); }
    if (dbg && pc < 0x4000 && mmu[pc >> 13] == 0xFF && !divAuto) dbgRom(pc);
    if (dbg) { int i = ringI++ & (RING - 1); ring[i].pc = pc; ring[i].sp = sp; ring[i].af = (a << 8) | f; ring[i].bc = (b << 8) | c; ring[i].de = (d << 8) | e; ring[i].hl = (h << 8) | l;
      ring[i].m0 = divAuto ? 0xDD : mmu[0]; ring[i].m1 = mmu[6]; ring[i].m2 = mmu[7]; ring[i].iff = iff1; ring[i].frame = (uint8_t)dbgFrame; ring[i].op[0] = rd(pc); ring[i].op[1] = rd((pc + 1) & 0xFFFF); ring[i].op[2] = rd((pc + 2) & 0xFFFF); }
    if (dbg && divAuto && pc >= 0x4000 && sp < 0x2000 && ringFrom > 0 && dbgFrame >= ringFrom) { DBG("DivMMC in, running at %04X", pc); dbgRing(); }
    if (dbg && sp < 0x4000 && !divAuto && !ovl && mmu[(sp - 1) >> 13 & 7] == 0xFF && ringFrom > 0 && dbgFrame >= ringFrom) { DBG("the stack in the ROM: sp=%04X at %04X", sp, pc); dbgRing(); }
    if (pcTrace > 0) {
      pcTrace--;
      fprintf(dbg ? dbg : stderr, "%04X  %02X %02X %02X %02X  a=%02X f=%02X bc=%02X%02X de=%02X%02X hl=%02X%02X ix=%04X iy=%04X sp=%04X\n",
              pc, rd(pc), rd((pc + 1) & 0xFFFF), rd((pc + 2) & 0xFFFF), rd((pc + 3) & 0xFFFF), a, f, b, c, d, e, h, l, ix, iy, sp);
    }
    if (!cpuShift && !offArea && !divAuto && !dbg && !pcTrace && !autoOn) {
      // The plain case (28 MHz, no DivMMC paging, no debugging): instructions one after another, up to the line's end or
      // the copper's or CTC's next move, and back out at anything that may want the checks above: a port written, EI,
      // HALT, an interrupt that can be taken, DivMMC paged in, the esxDOS call's address
      int64_t lim = end; if (copMode && copT < lim) lim = copT; if (ctcNextT < lim) lim = ctcNextT;
      uint32_t o = outN;
      do { uint16_t pc0 = pc; int sp0 = sp; step(); if (pc < pc0 && sp == sp0) idleLoop(end); }
      while (t < lim && o == outN && !eiwait && !halted && !divAuto && pc != 0x0008 && !(iff1 && irqReady()) && !(osMode && pc < 0x4000));
      continue;
    }
    uint16_t pc0 = pc; int sp0 = sp;
    { int sh = cpuShift; int64_t t0 = t; step(); if (sh) t = t0 + ((t - t0) << sh); }   // (slower than 28 MHz: longer; at the speed it began at)
    if (pc < pc0 && sp == sp0) idleLoop(end);   // (a jump back, not a call or a return: perhaps a loop that waits)
    if (offArea) { divAuto = 0; ovlUpdate(); }    // (DivMMC's "off area": it lets go after this fetch)
    if (autoOn == 2 && !divAuto) { divAuto = 1; ovlUpdate(); }   // (a delayed entry point: from the next fetch)
  }
  while (copMode && copT < end) copperEvent();   // (the last instruction, or a DMA block, went past the line's end: the copper didn't)
}

// ======================================================================================================================
// The machine
// ======================================================================================================================
// ---------- zxnDMA (what the game asks of it: one block, memory to memory) ----------
// and core 3.03's zxnDDMA ("DMA+", the blitter: docs/zxnDDMA/zxnddma.gde in System/Next 26.11a), port 0x6B only:
// 0xD7/0xDB nn the ports' address bits 23:16 (22-bit SRAM addresses, no MMU, with 0xDF bit 0); 0xDF mm the flags
// (bit 0 physical, 1 2D, 2 transparent, 3 fill, 4 Layer 2 X,Y: 3 bytes follow and Port B's address is worked out,
// 5 the hidden screen); 0xE3/0xE7/0xEB/0xEF lo hi a rectangle's row length, rows, Port A's and Port B's strides;
// 0xF3 nn the transparent colour, 0xF7 nn the fill value. 0xC3 clears them; 0xCF takes the 0xD7/0xDB bytes too.
enum { Q_NOP, Q_ALO, Q_AHI, Q_LLO, Q_LHI, Q_BLO, Q_BHI, Q_TIMING, Q_EXTA, Q_EXTB, Q_FLAGS, Q_XLO, Q_XHI, Q_Y,
       Q_W16LO, Q_W16HI, Q_TRANSP, Q_FILL, Q_RDMASK };
static struct {
  int q[64], qh, qn; int a, bAddr, len, dir, aMode, bMode, aIO, bIO, ca, cb;
  int extA, extB, cextA, cextB, flags, w16[4], w16sel, transp, fillv, xlo, xhi;   // (the zxnDDMA's: w16 row length, rows, strides)
  int ended, moved, count, nowA, nowB, rdMask, rdAt;   // read back: the block done, a byte moved since a reset, how many, where the ports got to
} dma;
// What the DMA says when it's read (dma.vhd): the status, the count's low and high bytes, port A's address, port B's, one
// a read, round and round, those the mask (0xBB) has. A program may wait for the status's bit 5 to go low: the block's done.
static void dmaRdNext(int from) {
  for (int i = 0; i < 7; i++) if (dma.rdMask & (1 << ((from + i) % 7))) { dma.rdAt = (from + i) % 7; return; }
  dma.rdAt = 0;
}
static int dmaRead(void) {
  int at = dma.rdAt, v = 0;
  switch (at) {
    case 0: v = 0x1A | (dma.ended ? 0 : 0x20) | (dma.moved ? 1 : 0); break;
    case 1: v = dma.count; break;
    case 2: v = dma.count >> 8; break;
    case 3: v = dma.nowA; break;
    case 4: v = dma.nowA >> 8; break;
    case 5: v = dma.nowB; break;
    case 6: v = dma.nowB >> 8; break;
  }
  dmaRdNext(at + 1);
  return v & 0xFF;
}
static void dmaDone(int n, int a, int b) { dma.ended = 1; dma.moved = 1; dma.count = n; dma.nowA = a; dma.nowB = b; }
static uint8_t *sramPage(int p);
static void qpush(int act) { if (dma.qn < 64) { dma.q[(dma.qh + dma.qn) & 63] = act; dma.qn++; } }
static void qunshift(int act) { if (dma.qn < 64) { dma.qh = (dma.qh - 1) & 63; dma.q[dma.qh] = act; dma.qn++; } }
static int dmaPhysRd(int p) { uint8_t *q = sramPage((p >> 13) & 0x1FF); return q ? q[p & 0x1FFF] : 0xFF; }
static void dmaPhysWr(int p, int v) { if ((p >> 13) < 8) return; uint8_t *q = sramPage((p >> 13) & 0x1FF); if (q) q[p & 0x1FFF] = v; }   // (not the ROMs)
static void dmaL2xy(void) {               // Layer 2 X,Y: Port B's address from the bank (0x12, or 0x13 hidden) and 0x70's mode
  int bank = (dma.flags & 0x20) ? reg[0x13] : reg[0x12], base = 0x40000 + bank * 0x4000, y = dma.w16sel;   // (w16sel: Y, here)
  int adr = ((reg[0x70] >> 4) & 3) == 0 ? base + y * 256 + dma.xlo : base + (dma.xlo | ((dma.xhi & 1) << 8)) * 256 + y;
  dma.bAddr = adr & 0xFFFF; dma.extB = (adr >> 16) & 0xFF; dma.w16[3] = 256;
}
static void dmaByte(int v, int port) {
  if (dma.qn) {
    int act = dma.q[dma.qh]; dma.qh = (dma.qh + 1) & 63; dma.qn--;
    switch (act) {
      case Q_EXTA: dma.extA = v; break;
      case Q_EXTB: dma.extB = v; break;
      case Q_FLAGS: dma.flags = v; if (v & 0x10) { qpush(Q_XLO); qpush(Q_XHI); qpush(Q_Y); } break;
      case Q_XLO: dma.xlo = v; break;
      case Q_XHI: dma.xhi = v; break;
      case Q_Y: dma.w16sel = v; dmaL2xy(); break;
      case Q_W16LO: dma.w16[dma.w16sel] = (dma.w16[dma.w16sel] & 0xFF00) | v; break;
      case Q_W16HI: dma.w16[dma.w16sel] = (dma.w16[dma.w16sel] & 0xFF) | (v << 8); break;
      case Q_TRANSP: dma.transp = v; break;
      case Q_FILL: dma.fillv = v; break;
      case Q_RDMASK: dma.rdMask = v; dmaRdNext(0); break;
      case Q_ALO: dma.a = (dma.a & 0xFF00) | v; break;
      case Q_AHI: dma.a = (dma.a & 0xFF) | (v << 8); break;
      case Q_LLO: dma.len = (dma.len & 0xFF00) | v; break;
      case Q_LHI: dma.len = (dma.len & 0xFF) | (v << 8); break;
      case Q_BLO: dma.bAddr = (dma.bAddr & 0xFF00) | v; break;
      case Q_BHI: dma.bAddr = (dma.bAddr & 0xFF) | (v << 8); break;
      case Q_TIMING: if (v & 0x20) qunshift(Q_NOP); break;
      default: break;
    }
    return;
  }
  if (!(v & 0x80)) {
    if (v & 3) {                // WR0: direction, port A's address, the length
      dma.dir = (v >> 2) & 1;
      if (v & 0x08) qpush(Q_ALO);
      if (v & 0x10) qpush(Q_AHI);
      if (v & 0x20) qpush(Q_LLO);
      if (v & 0x40) qpush(Q_LHI);
    } else if ((v & 7) == 4) { // WR1: port A
      dma.aIO = (v >> 3) & 1; dma.aMode = (v >> 4) & 3;
      if (v & 0x40) qpush(Q_NOP);
    } else {                    // WR2: port B (its timing byte may bring a prescaler)
      dma.bIO = (v >> 3) & 1; dma.bMode = (v >> 4) & 3;
      if (v & 0x40) qpush(Q_TIMING);
    }
    return;
  }
  switch (v & 3) {
    case 0:                     // WR3
      if (v & 0x08) qpush(Q_NOP); if (v & 0x10) qpush(Q_NOP); return;
    case 1:                     // WR4: port B's address
      if (v & 0x04) qpush(Q_BLO);
      if (v & 0x08) qpush(Q_BHI);
      return;
    case 2: return;             // WR5
  }
  if (port == 0x6B) switch (v) {          // the zxnDDMA's
    case 0xD7: qpush(Q_EXTA); return;
    case 0xDB: qpush(Q_EXTB); return;
    case 0xDF: qpush(Q_FLAGS); return;
    case 0xE3: case 0xE7: case 0xEB: case 0xEF: dma.w16sel = (v - 0xE3) >> 2; qpush(Q_W16LO); qpush(Q_W16HI); return;
    case 0xF3: qpush(Q_TRANSP); return;
    case 0xF7: qpush(Q_FILL); return;
    case 0xFB: return;                    // (an earlier copy-the-hidden-screen: gone)
  }
  if (v == 0xC3) { dma.flags = dma.extA = dma.extB = dma.transp = dma.fillv = 0; memset(dma.w16, 0, sizeof dma.w16); dma.ended = dma.moved = 0; return; }   // reset
  if (v == 0xCF) { dma.ca = dma.a; dma.cb = dma.bAddr; dma.cextA = dma.extA; dma.cextB = dma.extB; dma.ended = dma.count = 0; dma.nowA = dma.ca; dma.nowB = dma.cb; return; }      // load
  if (v == 0xD3) { dma.ended = dma.count = 0; return; }               // continue
  if (v == 0x8B) { dma.ended = dma.moved = 0; return; }               // the status as after a reset
  if (v == 0xBF) { dma.rdAt = 0; return; }                            // read the status next
  if (v == 0xA7) { dmaRdNext(0); return; }                            // read from the mask's first
  if (v == 0xBB) { qpush(Q_RDMASK); return; }                         // read mask
  if (v == 0x87 && (dma.flags & 0x0F)) {                              // enable, the zxnDDMA's way
    int phys = dma.flags & 1, twoD = dma.flags & 2, transp = dma.flags & 4, fill = dma.flags & 8;
    int amask = phys ? 0x3FFFFF : 0xFFFF;
    int ra = phys ? ((dma.cextA & 0x3F) << 16) | dma.ca : dma.ca, rb = phys ? ((dma.cextB & 0x3F) << 16) | dma.cb : dma.cb;
    int rowLen = twoD ? (dma.w16[0] ? dma.w16[0] : 1) : (dma.len ? dma.len : 1), rows = twoD ? (dma.w16[1] ? dma.w16[1] : 1) : 1;
    #define STEP(mode) ((mode) == 0 ? -1 : (mode) == 1 ? 1 : 0)
    inDma = 1;
    if (dbg) { static int nd; if (nd++ < 30) DBG("zxnDDMA: flags %02X, %s %06X -> %06X, %d x %d, strides %d/%d", dma.flags, dma.dir ? "A->B" : "B->A", ra, rb, rowLen, rows, dma.w16[2], dma.w16[3]); }
    for (int r = 0; r < rows; r++) {
      int sa = ra, sb = rb;
      for (int i = 0; i < rowLen; i++) {
        int src = dma.dir ? sa : sb, dst = dma.dir ? sb : sa, srcIO = dma.dir ? dma.aIO : dma.bIO, dstIO = dma.dir ? dma.bIO : dma.aIO;
        int xv = fill ? dma.fillv : srcIO ? inp(src & 0xFFFF) : phys ? dmaPhysRd(src) : rd(src & 0xFFFF);
        if (!(transp && xv == dma.transp)) {
          if (dstIO) outp(dst & 0xFFFF, xv); else if (phys) dmaPhysWr(dst, xv); else wr(dst & 0xFFFF, xv);
        }
        sa = (sa + STEP(dma.aMode)) & amask; sb = (sb + STEP(dma.bMode)) & amask;
      }
      ra = (ra + dma.w16[2]) & amask; rb = (rb + dma.w16[3]) & amask;
    }
    #undef STEP
    inDma = 0; dmaDone(rowLen, ra & 0xFFFF, rb & 0xFFFF);
    return;
  }
  if (v == 0x87) {                                                     // enable: the whole block, at once
    int sa = dma.ca, sb = dma.cb; inDma = 1;
    if (sprTiming) fprintf(stderr, "  DMA: %d bytes, A %04X (%s, mode %d) %s B %04X (%s, mode %d)%c", dma.len, sa, dma.aIO ? "port" : "mem", dma.aMode, dma.dir ? "->" : "<-", sb, dma.bIO ? "port" : "mem", dma.bMode, 10);
    #define STEP(mode) ((mode) == 0 ? -1 : (mode) == 1 ? 1 : 0)
    for (int i = 0; i < dma.len; i++) {
      if (dma.dir) { int xv = dma.aIO ? inp(sa) : rd(sa); if (dma.bIO) outp(sb, xv); else wr(sb, xv); }
      else { int xv = dma.bIO ? inp(sb) : rd(sb); if (dma.aIO) outp(sa, xv); else wr(sa, xv); }
      sa = (sa + STEP(dma.aMode)) & 0xFFFF; sb = (sb + STEP(dma.bMode)) & 0xFFFF;
    }
    #undef STEP
    inDma = 0; dmaDone(dma.len, sa, sb);
  }
}

// ---------- Next registers ----------
static int palSel(void) { return (reg[0x43] >> 4) & 7; }   // (bits 6-4: 0-3 a layer's first palette, 4-7 its second)
static void palWrite(int hi, int lo) {      // lo < 0: the 8-bit write (0x41)
  uint16_t *p = pal[palSel()];
  if (dbg && getenv("NEXRUN_PALLOG")) DBG("palette %d [%02X] = %02X%s (%04X)", palSel(), palIdx, hi, lo < 0 ? "" : (lo & 1 ? "+1" : "+0"), pc);
  p[palIdx] = lo < 0 ? (hi << 1) | ((hi >> 1) & 1) : (hi << 1) | (lo & 1);
  if (!(reg[0x43] & 0x80)) palIdx = (palIdx + 1) & 0xFF;
}
static int regEmulated(int r) {
  static const uint8_t R[] = { 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x22, 0x23, 0x26, 0x27, 0x2F, 0x30, 0x31,
    0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x40, 0x41, 0x43, 0x44, 0x4A, 0x4B, 0x4C, 0x68, 0x69, 0x6B, 0x6C, 0x6E, 0x6F, 0x70, 0x71,
    0x75, 0x76, 0x77, 0x78, 0x79, 0x8E, 0xC0, 0x02, 0x60, 0x61, 0x62, 0x63, 0xBB,
    0x64, 0xA0, 0xA2, 0x07, 0x08, 0x06, 0x05, 0x09, 0x0A, 0x7F, 0x80, 0x82, 0x83, 0x84, 0x85 };     // (the last line: settings with nothing to emulate)
  if (r >= 0x50 && r <= 0x57) return 1;
  for (size_t i = 0; i < sizeof R; i++) if (R[i] == r) return 1;
  return 0;
}
// Which palette a layer shows, and the colour behind them all, may change down the picture (Get Out of Dodge: the copper
// swaps Layer 2's palette below its 3D window). A line has what was set by the end of its 256 pixels and border; what's
// set after that is the next line's
static int inCopper;
static void lineShown(int r, uint8_t v) { if ((inCopper ? copT : t) - lineStartT < 288 * 4) (r == 0x43 ? line43 : line4A)[line < 312 ? line : 0] = v; }
static void nextreg(int r, uint8_t v) {
  if (dbg && once(seenReg, r)) DBG("nextreg %02X = %02X (first write)%s", r, v, regEmulated(r) ? "" : "  << not emulated");
  if (dbg) { static const char *rl; static int rlInit; if (!rlInit) { rlInit = 1; rl = getenv("NEXRUN_REGLOG"); }   // ("1A,1C": every write to those)
    if (rl) { char hx[4]; snprintf(hx, sizeof hx, "%02X", r); if (strstr(rl, hx)) DBG("nextreg %02X = %02X at %04X", r, v, pc); } }
  int old = reg[r];
  if (r == 0x43 || r == 0x4A) lineShown(r, v);
  reg[r] = v;
  if (r == 0x07) cpuShiftUpdate();
  if (((r >= 0xB8 && r <= 0xBB) || r == 0x0A || r == 0x06 || r == 0x03 || r == 0x05) && dbg) { static int nb; if (nb++ < 20) DBG("nextreg %02X = %02X at %04X", r, v, pc); }
  if (r == 0x50 && dbg) { static int n50; if (dbgFrame >= 104 && n50++ < 20) DBG("nextreg 50 = %02X at %04X (sp %04X, DivMMC NMI paging %d)", v, pc, sp, divAuto); }
  if ((r == 0x15 || r == 0x43 || r == 0x6B || r == 0x12 || r == 0x13 || r == 0x70) && dbg && v != old) { static int n15; if (n15++ < 100000) DBG("nextreg %02X = %02X (was %02X) at %04X", r, v, old, pc); }
  if (r >= 0x50 && r <= 0x57) { mmu[r - 0x50] = v; return; }
  switch (r) {
    case 0x18: clipL2[clipIL2++ & 3] = v; clipL2Set = 1; break;
    case 0x19: clipSpr[clipISpr++ & 3] = v; break;
    case 0x1A: clipUla[clipIUla++ & 3] = v; break;
    case 0x1B: clipTm[clipITm++ & 3] = v; break;
    case 0xC4: reg[0x22] = (reg[0x22] & ~6) | ((v & 1) ? 0 : 4) | (v & 2); break;   // (the frame and line interrupts on, as 0x22)
    case 0xC5: for (int i = 0; i < 4; i++) ctc[i].ctrl = (ctc[i].ctrl & ~0x10) | (((v >> i) & 1) << 4); break;  // (the CTC's interrupts on)
    case 0xC8: case 0xCA: break;
    case 0xC9: ctcStatus &= ~v; ctcPend &= ~v; break;                    // (the CTC's status, cleared)
    case 0x8C: if (osMode) romSelect(); break;                           // the alternate ROM (NextZXOS)
    case 0x03:
      // the display timing (bits 6-4 with bit 7, unless bit 3 has locked it; bit 3 turns the lock on and off) and, in
      // config mode, the machine (bits 2-0). Read back so: a program may insist on the +3's, 3, as NextZXOS has it
      if ((v & 0x80) && !(v & 8) && !(old & 8)) { int tm = (v >> 4) & 7; old = (old & ~0x70) | ((tm == 0 ? 1 : tm > 4 ? 3 : tm) << 4); }
      old ^= v & 8;
      if (cfgMode && (v & 7) >= 1 && (v & 7) <= 4) old = (old & ~7) | (v & 7);
      reg[3] = old & 0x7F;
      if ((v & 7) == 7) cfgMode = 1; else if (v & 7) cfgMode = 0; ovlUpdate(); break;
    case 0x02:
      if (dbg && (v & 4)) { static int nr; if (nr++ < 40) DBG("nextreg 02 = %02X (was %02X), DivMMC %s, at %04X", v, old, divAuto ? "paged in: NMI refused" : "out", pc); }
      if (!(v & 0x80) && (old & 0x80) && wifi) wifi->restart();         // (bit 7: the ESP held in reset, then let go)
      if ((v & 4) && !(old & 4)) { if (divAuto) reg[2] &= ~4; else nmiWant = 1; }
      break;   // a DivMMC NMI, by software (bit 2, as it rises)
    case 0x60: copper[copIdx] = v; copIdx = (copIdx + 1) & 0x7FF; copDirty = 1; break;               // the copper's program, a byte at a time
    case 0x63:                                                                         // ... or two (the high byte first)
      if (copMsb < 0) copMsb = v; else { copper[copIdx & 0x7FE] = copMsb; copper[(copIdx & 0x7FE) + 1] = v; copIdx = ((copIdx & 0x7FE) + 2) & 0x7FF; copMsb = -1; copDirty = 1; }
      break;
    case 0x61: if (dbg) { static int n61; if (n61++ < 20) DBG("nextreg 61 = %02X at %04X", v, pc); } copIdx = (copIdx & 0x700) | v; copMsb = -1; break;
    case 0x62: {
      if (dbg) { static int n62; if (n62++ < 20) DBG("nextreg 62 = %02X at %04X (copper mode %d, at %d)", v, pc, copMode, copPC); }
      copIdx = (copIdx & 0xFF) | ((v & 7) << 8); copMsb = -1;
      int mode = v >> 6;                   // 0 stop, 1 from the start, 2 on from where it was, 3 from the start each frame
      if (mode != copMode) { if (mode == 1 || mode == 3) copPC = 0; copMode = mode; copT = t; copDirty = 1; if (mode) copSchedule(); }
      if (dbg && mode) {
        char buf[600]; int k = 0;
        for (int i = 0; i < 24 && k < 560; i++) {
          int ins = (copper[i * 2] << 8) | copper[i * 2 + 1];
          k += snprintf(buf + k, sizeof buf - k, (ins & 0x8000) ? " WAIT %d,%d" : (ins ? " MOVE %02X,%02X" : " NOP"), (ins & 0x8000) ? (ins & 0x1FF) : (ins >> 8) & 0x7F, (ins & 0x8000) ? (ins >> 9) & 0x3F : ins & 0xFF);
        }
        DBG("copper mode %d, from %d:%s", mode, copPC, buf);
      }
      break;
    }
    case 0x69: l2on = v >> 7; l2port = (l2port & ~2) | (l2on << 1); p7FFD = (p7FFD & ~8) | ((v >> 3) & 8); pFF = (pFF & 0xC0) | (v & 0x3F); break;   // display: Layer 2 on, ULA shadow screen
    case 0x8E:                             // 128K paging, at once
      if (!osMode) { p7FFD = (p7FFD & ~7) | ((v >> 4) & 7); pDFFD = (v >> 7) & 1; if (v & 8) page128(); break; }   // (as the original)
      // (zxnext.vhd: bit 3 the RAM bank too, bits 6-4 and 7; bit 2 special, else bit 0 is 0x7FFD's ROM bit; and
      // 0x1FFD's bits 2, 1, 0 from bits 1, 0, 2. NextZXOS goes from ROM to ROM so)
      if (v & 8) { p7FFD = (p7FFD & ~7) | ((v >> 4) & 7); pDFFD = (pDFFD & ~0x0F) | ((v >> 7) & 1); }
      if (!(v & 4)) p7FFD = (p7FFD & ~0x10) | ((v & 1) << 4);
      p1FFD = (p1FFD & ~7) | (((v >> 1) & 1) << 2) | ((v & 1) << 1) | ((v >> 2) & 1);
      page128x(v & 8); break;
    case 0x1C: if (v & 1) clipIL2 = 0; if (v & 2) clipISpr = 0; if (v & 4) clipIUla = 0; if (v & 8) clipITm = 0; break;
    case 0x40: palIdx = v; pal9 = -1; break;
    case 0x41: palWrite(v, -1); break;
    case 0x44:
      if (pal9 < 0) pal9 = v; else { palWrite(pal9, v); pal9 = -1; }
      break;
    // a sprite's attributes through the nextregs: 0x34 picks the sprite, 0x35-0x39 set its attributes 0-4, and
    // 0x75-0x79 the same, then move on to the next sprite
    case 0x34: sprNR = v & 0x7F;
      // lockstep (0x09 bit 4): picking the sprite here also picks it for port 0x57 and the pattern for port 0x5B, as
      // port 0x303B does (Aliens Neoplasma uploads its player's patterns so, each frame)
      if (reg[0x09] & 0x10) { sprN = v & 0x7F; sprB = 0; patA = ((v & 0x3F) << 8) | (v & 0x80 ? 128 : 0); } if (sprTiming) { if (atrL0 < 0) atrL0 = line; atrL1 = line; atrN++; } break;
    case 0x35: case 0x36: case 0x37: case 0x38: case 0x39: if (sprTiming) { if (atrL0 < 0) atrL0 = line; atrL1 = line; atrN++; } spr[sprNR * 5 + r - 0x35] = v; break;
    case 0x75: case 0x76: case 0x77: case 0x78: case 0x79: if (sprTiming) { if (atrL0 < 0) atrL0 = line; atrL1 = line; atrN++; } spr[sprNR * 5 + r - 0x75] = v; sprNR = (sprNR + 1) & 0x7F; break;
  }
}
static uint8_t nextreg_rd(int r) {
  if (r >= 0x50 && r <= 0x57) return mmu[r - 0x50];
  if (r == 0x1E) return (vline() >> 8) & 1;
  if (r == 0x1F) return vline() & 0xFF;
  // which machine and firmware this is: a Spectrum Next (0x0A) with core 3.03.00 (games check: Atic Atac needs 3.02,
  // Vortex 3.03 for its zxnDMA)
  if (r == 0x00) return 0x0A;
  if (r == 0x01) return 0x33;
  if (r == 0x03) return reg[3] | (pal9 >= 0 ? 0x80 : 0);   // (bit 7: half way through a 0x44 pair)
  if (r == 0x0E) return 0x00;
  if (r == 0x07) return (cpuSpeed() << 4) | (cpuForce >= 0 ? cpuForce : reg[0x07] & 3);   // (bits 5-4: the speed in force; 1-0 the one asked for, or the players' forced one: NextZXOS shows it)
  if (r == 0xC4) return ((reg[0x22] & 4) ? 0 : 1) | (reg[0x22] & 2);
  if (r == 0xC5) { int v = 0; for (int i = 0; i < 4; i++) v |= ((ctc[i].ctrl >> 4) & 1) << i; return v; }
  if (r == 0xC9) return ctcStatus;
  // the palette read back: the entry 0x40 points at, in the palette 0x43 picks for writes (0x41 its 8 high bits, 0x44
  // its 9th; NextZXOS saves the palette so before it fades its menu in)
  // the clip windows read back: the coordinate each one's index is at (reading doesn't move it); 0x1C the indices
  if (r == 0x18) return clipL2[clipIL2 & 3];
  if (r == 0x19) return clipSpr[clipISpr & 3];
  if (r == 0x1A) return clipUla[clipIUla & 3];
  if (r == 0x1B) return clipTm[clipITm & 3];
  if (r == 0x1C) return ((clipITm & 3) << 6) | ((clipIUla & 3) << 4) | ((clipISpr & 3) << 2) | (clipIL2 & 3);
  if (r == 0x40) return palIdx;
  if (r == 0x41) return (pal[palSel()][palIdx] >> 1) & 0xFF;
  if (r == 0x44) return pal[palSel()][palIdx] & 1;
  return reg[r];
}

// ---------- memory: 128K paging, Layer 2 mapped in, DivMMC ----------
static void ovlUpdate(void) { ovl = (l2port & 5) || (divE3 & 0x80) || divAuto || cfgMode || altW; }
static int special;                        // +3 all-RAM paging is on
// The ROM in slots 0-1: 0x1FFD bit 2 and 0x7FFD bit 4, or (NextZXOS) nextreg 0x8C's locks (bits 5-4); and the
// alternate ROM (0x8C bit 7, SRAM pages 0x0C-0x0D for a 128K ROM, 0x0E-0x0F for a 48K one, by the ROM's bit 0 or the
// lock's bit 5): read in place of the ROM, or with bit 6 written to while the ROM is read (zxnext.vhd's sram_altrom_en)
static int romIdx, altOn, alt48;            // the ROM selected; the alternate ROM on, and which
static uint8_t sramMisc[7 * 8192];          // SRAM pages 0x09-0x0F (the alternate ROMs, 0x0C-0x0F; Multiface's)
static void ovlUpdate(void);
static void romSelect(void) {
  int alt = osMode ? reg[0x8C] : 0;
  romIdx = (alt & 0x30) ? (alt >> 4) & 3 : (((p1FFD >> 1) & 2) | ((p7FFD >> 4) & 1));
  romCur = rom + (romIdx << 14);
  altOn = (alt & 0x80) != 0; alt48 = (alt & 0x30) ? (alt >> 5) & 1 : romIdx & 1; altW = NULL;
  if (altOn) { uint8_t *ap = sramMisc + ((alt48 ? 0x0E : 0x0C) - 9) * 8192; if (alt & 0x40) altW = ap; else romCur = ap; }
  ovlUpdate();
}
// DivMMC's automap entry points (zxnext.vhd, the master core's): RST n at 0x00-0x38 when 0xB8 bit n, everywhere when
// 0xB9 bit n, else only with ROM 3 (48K BASIC) in; 0xBA bit n instant (this fetch from DivMMC) or delayed (the next);
// 0xBB: bit 2 0x04C6, bit 3 0x0562, bit 4 0x04D7, bit 5 0x056A (ROM 3, delayed), bit 7 0x3Dxx (ROM 3, instant); its
// bits 0-1 the NMI's (in z80_run) and bit 6 the off area 0x1FF8-0x1FFF. 0 none, 1 instant, 2 delayed
static int automapAt(int p) {
  // (ROM 3 in: 48K BASIC, or the alternate ROM in place of a 48K one)
  // (the alternate ROM counts only when it's read: not with 0x8C bit 6, writes to it, on)
  int rom3 = mmu[0] == 0xFF && !(l2port & 4) && !cfgMode && ((altOn && !altW) ? alt48 : romIdx == 3);
  if (p < 0x40) {
    if (p & 7) return 0;
    int m = 1 << (p >> 3);
    if (!(reg[0xB8] & m) || (!(reg[0xB9] & m) && !rom3)) return 0;
    return (reg[0xBA] & m) ? 1 : 2;
  }
  if (!rom3) return 0;
  if ((p >> 8) == 0x3D) return (reg[0xBB] & 0x80) ? 1 : 0;
  if (p == 0x04C6) return (reg[0xBB] & 0x04) ? 2 : 0;
  if (p == 0x0562) return (reg[0xBB] & 0x08) ? 2 : 0;
  if (p == 0x04D7) return (reg[0xBB] & 0x10) ? 2 : 0;
  if (p == 0x056A) return (reg[0xBB] & 0x20) ? 2 : 0;
  return 0;
}
static void page128x(int ramChange);
static void page128(void) { page128x(1); }
static void page128x(int ramChange) {     // (ramChange 0: nextreg 0x8E without its bit 3, slots 6 and 7 as they are)
  romSelect();
  if (p1FFD & 1) {
    special = 1;                         // +3 all-RAM: four banks
    static const int CFG[4][4] = { { 0, 1, 2, 3 }, { 4, 5, 6, 7 }, { 4, 5, 6, 3 }, { 4, 7, 6, 3 } };
    const int *c = CFG[(p1FFD >> 1) & 3];
    for (int i = 0; i < 4; i++) { mmu[i * 2] = c[i] * 2; mmu[i * 2 + 1] = c[i] * 2 + 1; }
    return;
  }
  if (special) {                           // (back from all-RAM: the ROM, banks 5 and 2, as the +3 has them)
    special = 0; mmu[0] = mmu[1] = 0xFF; mmu[2] = 10; mmu[3] = 11; mmu[4] = 4; mmu[5] = 5;
  }
  if (osMode) mmu[0] = mmu[1] = 0xFF;      // (the hardware's: any 128K paging puts the ROM back in slots 0 and 1)
  if (!ramChange) return;
  int bank = (p7FFD & 7) | ((pDFFD & 0x0F) << 3);    // (writing 0x7FFD sets slots 6 and 7 only, as the Next does)
  mmu[6] = bank * 2; mmu[7] = bank * 2 + 1;
}
static int l2mapBank(uint16_t a) {         // the 16K bank Layer 2 shows at a (0x0000-0xBFFF), or -1
  int seg = l2port >> 6;
  if (seg != 3 && a >= 0x4000) return -1;
  int base = ((l2port & 8) ? reg[0x13] : reg[0x12]) + l2off;
  return base + (seg == 3 ? a >> 14 : seg);
}
// What is at 0x0000-0xBFFF when something is laid over the MMU. DivMMC has its own memory, apart from the RAM the MMU
// reaches (in the Next's SRAM its ROM is page 0x08 and its banks pages 0x10-0x1F, below the MMU's pages, which start
// at 0x20): 0x0000-0x1FFF its ROM (read-only), or with MAPRAM bank 3 (read-only too); 0x2000-0x3FFF the bank in 0xE3's
// low bits. As zxnext.vhd has it, DivMMC comes first, over slots 0 and 1 whatever the MMU has there; config mode
// (nextreg 0x03) only where the MMU has the ROM
static uint8_t divRam[16 * 8192];
static uint8_t divRom[8192];               // DivMMC's ROM: SRAM page 0x08 (Atic Atac writes its own JP (IY) at 0x0066)
static uint8_t *sramPage(int p) {          // an 8K page of the Next's SRAM: ROMs, DivMMC's ROM and RAM, then the MMU's
  if (p < 8) return rom + (p << 13);
  if (p == 8) return divRom;
  if (p < 0x10) return sramMisc + ((p - 9) << 13);
  if (p < 0x20) return divRam + ((p - 0x10) << 13);
  return p - 0x20 < 224 ? ram + ((p - 0x20) << 13) : NULL;
}
static uint8_t rdOvl(uint16_t a) {
  if ((divAuto || (divE3 & 0x80)) && a < 0x4000) {
    if (a >= 0x2000) return divRam[((divE3 & 0x0F) << 13) | (a & 0x1FFF)];
    return (divE3 & 0x40) ? divRam[(3 << 13) | a] : divRom[a];
  }
  if (l2port & 4) { int bk = l2mapBank(a); if (bk >= 0 && bk < 112) return ram[(bk << 14) | (a & 0x3FFF)]; }
  int p = mmu[a >> 13];
  if (p == 0xFF && cfgMode && a < 0x4000) { uint8_t *q = sramPage((reg[0x04] << 1) | (a >> 13)); return q ? q[a & 0x1FFF] : 0xFF; }
  return p == 0xFF ? (a < 0x4000 ? romCur[a] : rom[a]) : ram[(p << 13) | (a & 0x1FFF)];
}
static int wrOvl(uint16_t a, uint8_t v) {  // 1 if it went to an overlay
  if ((divAuto || (divE3 & 0x80)) && a < 0x4000) {   // (0x0000-0x1FFF read-only; bank 3 too, with MAPRAM)
    int bk = divE3 & 0x0F;
    if (a >= 0x2000 && !((divE3 & 0x40) && bk == 3)) divRam[(bk << 13) | (a & 0x1FFF)] = v;
    return 1;
  }
  if (cfgMode && a < 0x4000 && mmu[a >> 13] == 0xFF && !((l2port & 1) && l2mapBank(a) >= 0)) {
    uint8_t *q = sramPage((reg[0x04] << 1) | (a >> 13)); if (q) q[a & 0x1FFF] = v; return 1;
  }
  if (l2port & 1) { int bk = l2mapBank(a); if (bk >= 0 && bk < 112) { ram[(bk << 14) | (a & 0x3FFF)] = v; return 1; } }
  if (altW && a < 0x4000 && mmu[a >> 13] == 0xFF) { altW[a] = v; return 1; }   // (the alternate ROM, written: nextreg 0x8C bit 6)
  return 0;
}

// ---------- the Raspberry Pi's side: its UART, and the Next's SPI slave ----------
// What a program sends the Pi's shell down the UART, a line at a time (nx_pi_line takes it). Nothing answers, unless
// there's a shell (nx_pi_uart).
static int uartSel; static char piBuf[256], piLn[256]; static int piN; static volatile int piLnReady;
static void piByte(uint8_t v) {
  if (v != 10 && v != 13) { if (piN < (int)sizeof piBuf - 1) piBuf[piN++] = v; return; }
  piBuf[piN] = 0; if (!piN) return;
  piN = 0; DBG("to the Pi: %s", piBuf);
  if (!piLnReady) { memcpy(piLn, piBuf, sizeof piLn); __sync_synchronize(); piLnReady = 1; }
}
int nx_pi_line(char *out, size_t n) { if (!piLnReady) return 0; snprintf(out, n, "%s", piLn); __sync_synchronize(); piLnReady = 0; return 1; }
// The UARTs: 0 the ESP-01's, 1 the Pi's, each when there's something on it. 512 bytes in and 64 out, a byte each 10 bits'
// time (8N1) at the speed the prescaler sets. What comes with 512 waiting is lost, as on the Next; at a speed not the
// other end's own (within 5%), what's heard is rubbish.
// (Not emulated: their interrupts, nextreg 0xC6, and their flow control and framing, port 0x163B.)
typedef struct { uint8_t in[512], out[64]; unsigned inI, inO, outI, outO; int64_t inT, outT, msT; int presc, lost, frame; const nx_wifi_t *dev; } uart_t;
static uart_t ua[2];
static void uartOn(int i, const nx_wifi_t *dev) { uart_t *u = &ua[i]; memset(u, 0, sizeof *u); u->dev = dev; u->presc = 243; u->frame = 0x18; u->inT = u->msT = t; }   // (115200 baud, as NextZXOS leaves it)
void nx_wifi(const nx_wifi_t *dev) { wifi = dev; uartOn(0, dev); }
void nx_pi_uart(const nx_wifi_t *dev) { uartOn(1, dev); }
static int uartClash(const uart_t *u) {    // are the two ends at different speeds?
  static const int F[8] = { 28000000, 28571429, 29464286, 30000000, 31000000, 32000000, 33000000, 27000000 };
  int64_t mine = F[reg[0x11] & 7] / (u->presc ? u->presc : 1), its = u->dev->speed(), d = mine > its ? mine - its : its - mine;
  return d * 20 > its;
}
// (nx_debug, with NEXRUN_UARTLOG set: what goes each way, a line at a time, with the Next's own time)
static void uartLog(int i, int in, uint8_t v) {
  static int on = -1; static char ln[4][200]; static int n[4]; if (on < 0) on = getenv("NEXRUN_UARTLOG") != NULL;
  if (!on) return;
  int k = i * 2 + in;
  if (v >= 32 && v < 127) ln[k][n[k]++] = (char)v; else n[k] += snprintf(ln[k] + n[k], 8, v == 13 ? "\\r" : v == 10 ? "\\n" : "<%02X>", v);
  if (v == 10 || n[k] > 180) { ln[k][n[k]] = 0; n[k] = 0; DBG("%9.2f ms  %s %s  %s", (double)t / 28000, i ? "Pi " : "ESP", in ? "-> Next" : "<- Next", ln[k]); }
}
static void uartRun(void) {                // up to now: at each line, and when the program looks
  for (int i = 0; i < 2; i++) {
    uart_t *u = &ua[i]; if (!u->dev) continue;
    int64_t bt = (u->presc > 8 ? u->presc : 8) * 10;
    while (u->outI != u->outO && u->outT <= t) { uint8_t v = u->out[u->outO++ & 63]; if (dbg) uartLog(i, 0, v); u->dev->put(uartClash(u) ? v ^ 0xA5 : v); u->outT += bt; }
    while (u->msT <= t) { u->dev->tick(); u->msT += 28000; }
    while (u->inT <= t) {
      int v = u->dev->get(); if (v < 0) { u->inT = t; break; }
      if (uartClash(u)) v ^= 0xA5;
      if (dbg) uartLog(i, 1, (uint8_t)v);
      if (u->inI - u->inO < 512) u->in[u->inI++ & 511] = (uint8_t)v; else { if (!u->lost) DBG("the %s's UART: a byte lost (512 waiting, not read)", i ? "Pi" : "ESP"); u->lost = 1; }
      u->inT += bt;
    }
  }
}
static uint8_t uartStatus(void) {
  uart_t *u = &ua[uartSel != 0];
  if (!u->dev) return 0x10;                // (nothing come in, its way out empty)
  uartRun();
  unsigned in = u->inI - u->inO, out = u->outI - u->outO;
  uint8_t v = (in ? 1 : 0) | (out >= 64 ? 2 : 0) | (u->lost ? 4 : 0) | (in >= 384 ? 8 : 0) | (out ? 0 : 0x10);
  u->lost = 0; return v;
}
static uint8_t uartIn(void) { uart_t *u = &ua[uartSel != 0]; if (!u->dev) return 0; uartRun(); return u->inI != u->inO ? u->in[u->inO++ & 511] : 0; }
static void uartOut(uint8_t v) {
  uart_t *u = &ua[uartSel != 0];
  if (!u->dev) { if (uartSel) piByte(v); return; }
  uartRun();
  if (u->outI - u->outO >= 64) return;     // (full: lost)
  if (u->outI == u->outO) u->outT = t + (u->presc > 8 ? u->presc : 8) * 10;
  u->out[u->outI++ & 63] = v;
}
static void uartSpeed(int mask, int v) { uartRun(); int *p = &ua[uartSel != 0].presc; *p = (*p & ~mask) | v; }
// The SPI slave of the KS2's and KS3's cores (pi_debug_control): the Pi reads and writes the Next's memory and nextregs
// through it while the Z80 runs. It is on with nextreg 0xA0 bit 1. One call is one transaction, chip select low from its
// first byte to its last; the answers come as many bytes late as the hardware's. Called from another thread, and, as on
// the Next, the Z80 sees the bytes as they land. Nextreg writes wait for the emulation's thread (piRegs, each line).
#define PIQ 64
static volatile uint16_t piQ[PIQ]; static volatile unsigned piQIn, piQOut;
static void piRegs(void) { while (piQOut != piQIn) { __sync_synchronize(); int w = piQ[piQOut % PIQ]; piQOut++; nextreg(w >> 8, w & 0xFF); } }
static uint8_t *piMem(uint32_t a, int bram) {        // the byte at an SRAM address (8K page p at 0x40000 + p * 0x2000), or a block RAM one
  if (bram) return &ram[a & 0x8000 ? 14 * 0x2000 + (a & 0x1FFF) : 10 * 0x2000 + (a & 0x3FFF)];
  if (a < 0x40000) return NULL;                      // (the ROMs and DivMMC's memory: not for the Pi here)
  uint32_t o = a - 0x40000, p = o >> 13;
  return p < 224 && p != 10 && p != 11 && p != 14 ? &ram[o] : NULL;   // (banks 5 and 7's first half live in block RAM: their SRAM is nobody's)
}
void nx_spi_slave(const uint8_t *tx, uint8_t *rx, size_t n) {
  memset(rx, reg[0xA0] & 2 ? 0 : 0xFF, n);
  if (!(reg[0xA0] & 2) || !n) return;
  __sync_synchronize();
  int cmd = tx[0];
  #define TX(i) ((size_t)(i) < n ? tx[i] : 0)
  #define RX(i, v) do { if ((size_t)(i) < n) rx[i] = (v); } while (0)
  switch (cmd) {
    case 0xA0: break;
    case 0xA1: RX(2, 0x10); RX(3, 0x3E); break;      // version 1; what it can do: nextregs, SRAM, block RAM
    case 0xA2: RX(2, 0x18); break;                   // status: running, no DMA, no reset since
    case 0xA7: case 0xA8: case 0xA9: case 0xAA: {    // memory: the address (3 bytes, 2 for block RAM), the length (2), then the bytes
      int bram = cmd >= 0xA9, rdg = cmd == 0xA7 || cmd == 0xA9; size_t i = 1;
      uint32_t a = 0; if (!bram) { a = TX(1) & 0x1F; i = 2; }
      a = a << 8 | TX(i); a = a << 8 | TX(i + 1); size_t l = TX(i + 2) << 8 | TX(i + 3); i += 4;
      if (rdg) i++;                                  // (a byte's wait while the first is fetched)
      for (; l && i < n; l--, i++, a++) { uint8_t *m = piMem(a, bram); if (rdg) rx[i] = m ? *m : 0xFF; else if (m) *m = tx[i]; }
      break;
    }
    case 0xAB: RX(3, nextreg_rd(TX(1))); break;
    case 0xAC: if (n >= 3 && piQIn - piQOut < PIQ) { piQ[piQIn % PIQ] = tx[1] << 8 | tx[2]; __sync_synchronize(); piQIn++; } break;
    default: { static int said[256]; if (!said[cmd]++) DBG("the Pi's SPI command %02X: not emulated", cmd); }   // (resets, NMIs, pausing the Z80, its registers)
  }
  __sync_synchronize();
}

// ---------- the tape in the Pi (nx_tape) ----------
#define EAR_READS 300                      // (reads of port 0xFE in a frame that mean listening: a loader's are 1000 or more, the keyboard's 8)
static uint32_t *tape; static size_t tapeN, tapeI; static double tapeEnd, tapePer; static int tapeGo, earReads, earHeard;
void nx_tape(uint32_t *signal, size_t n, double speed) {
  if (tape != signal) free(tape);
  tape = n ? signal : NULL; tapeN = n; tapeI = 0; tapeGo = 0; earReads = earHeard = 0; tapePer = 8 / (speed > 0 ? speed : 1);   // (t is in 28ths of a microsecond)
}
static size_t tapeI0; static double tapeEnd0; static int tapeGo0, tapeHeard;   // (where it was as the frame began, for its sound)
void nx_tape_sound(int on) { tapeHeard = on; }
// a T-state of it, in the core's time. NextZXOS has the tape made for the speed it set; with another forced (nx_set_speed), it's as much faster
static double tapeT(void) {
  static const double F[] = { 1, 2, 4, 6.57 };          // (how much faster code runs: 28 MHz waits for the memory)
  return cpuForce >= 0 ? tapePer * F[reg[0x07] & 3] / F[cpuForce] : tapePer;
}
int nx_tape_on(void) { return tape && tapeGo && earHeard >= EAR_READS; }
static int ear(void) {
  if (!tape || !(reg[0xA2] & 1)) return 1;
  earReads++;
  if (!tapeGo) { if (earReads < EAR_READS) return 0; tapeGo = 1; tapeEnd = (double)t + (tape[tapeI] & 0x3FFFFFFF) * tapeT(); DBG("the tape: started"); }
  while (tapeEnd <= (double)t) {
    if (++tapeI >= tapeN) { DBG("the tape: its end"); nx_tape(NULL, 0, 1); return 1; }
    if (tape[tapeI] & 0x40000000) { if (tapeI + 1 < tapeN) { tapeI++; tapeGo = 0; earReads = 0; DBG("the tape: stopped"); return 0; } continue; }
    tapeEnd += (tape[tapeI] & 0x3FFFFFFF) * tapeT();
  }
  return tape[tapeI] >> 31;
}

// its sound, for the frame just run: the signal, evened out over each sample (at 28 MHz it changes faster than they go by)
static void tapeSound(float *buf, int n, double from, double len) {
  if (!tapeHeard || !tape || !tapeGo || !tapeGo0 || (earReads < EAR_READS && earHeard < EAR_READS)) return;
  size_t i = tapeI0; double end = tapeEnd0, at = from;
  for (int k = 0; k < n; k++) {
    double to = from + (k + 1) * len / n, sum = 0;
    while (at < to) {
      while (end <= at) { if (++i >= tapeN || (tape[i] & 0x40000000)) return; end += (tape[i] & 0x3FFFFFFF) * tapeT(); }
      double e = end < to ? end : to; sum += (e - at) * (tape[i] >> 31 ? 1 : -1); at = e;
    }
    buf[k] += (float)(sum * n / len * 0.15);
  }
}

// ---------- ports ----------
static uint8_t inp(uint16_t port) {
  int lo = port & 0xFF;
  if (!((lo == 0xFE && !tape) || port == 0x253B || port == 0x243B || lo == 0x1F || lo == 0x37 || port == 0xFBDF || port == 0xFFDF || port == 0xFADF)) sideFx++;
  if (port == 0x253B) return nextreg_rd(regSel);
  if (port == 0x243B) return regSel;       // (the register selected: an interrupt saves it so, and puts it back)
  if (lo == 0xFE) { int v = 0xFF, hi = port >> 8; for (int i = 0; i < 8; i++) if (!(hi & (1 << i))) v &= keys[i]; return (v & 0x1F) | 0xA0 | ear() << 6; }
  if (port == 0xFBDF) return mouseX & 0xFF;
  if (port == 0xFFDF) return mouseY & 0xFF;
  if (port == 0xFADF) return mouseB;
  if (lo == 0x1F) return joy;
  if (lo == 0x37) return 0;                // (the second Kempston joystick: nothing held)
  if (lo == 0x6B || lo == 0x0B) return dmaRead();
  if (lo == 0xEB) return sdRead();
  if ((port & 0xF8FF) == 0x183B) return ctcRead((port >> 8) & 7);
  if (port == 0xFFFD || (lo == 0xFD && (port & 0xC002) == 0xC000)) return ay[ayChipN].r[ay[ayChipN].sel];
  if (port == 0x123B) return (l2port & ~2) | (l2on << 1);
  if (lo == 0xE3) return divE3;
  if (port == 0x133B) return uartStatus();
  if (port == 0x143B) return uartIn();
  if (port == 0x153B) return uartSel | ((ua[uartSel != 0].presc >> 14) & 7);
  if (port == 0x163B) return ua[uartSel != 0].frame;
  if (dbg && once(seenIn, port)) DBG("IN from port %04X: not emulated (0xFF), at %04X", port, pc);
  return 0xFF;
}
static void outp(uint16_t port, uint8_t v) {
  int lo = port & 0xFF;
  if (port == 0x243B) { wA[wN & 63] = 0x10000 | port; wV[wN & 63] = v; wN++; }   // (selecting a nextreg: a write like memory's,
  else { sideFx++; outN++; }                                                         //  and nothing the fast loop must stop for)   // (selecting a nextreg: a write like memory's)
  if (port == 0x243B) { regSel = v; return; }
  if (port == 0x253B) { nextreg(regSel, v); return; }
  if (port == 0x123B) {
    if (dbg) { static int on = -1; if (on < 0) on = getenv("NEXRUN_L2LOG") != NULL; if (on) DBG("port 123B = %02X at %04X", v, pc); }
    if (v & 0x10) l2off = v & 7;           // (bit 4: the mapping's bank offset)
    else { l2port = v; l2on = (v >> 1) & 1; reg[0x69] = (reg[0x69] & 0x7F) | (l2on << 7); }
    ovlUpdate(); return;
  }
  if (lo == 0xE3) { divE3 = v | (divE3 & 0x40); ovlUpdate(); return; }   // (MAPRAM, once on, stays on)
  if (lo == 0xFF) { pFF = v; reg[0x69] = (reg[0x69] & 0xC0) | (v & 0x3F); return; }   // (Timex's screen modes: NextZXOS's 64/85 columns)
  if ((port & 0xF8FF) == 0x183B) { ctcWrite((port >> 8) & 7, v); return; }
  if (port == 0x153B) { uartSel = v & 0x40; if (v & 0x10) uartSpeed(7 << 14, (v & 7) << 14); return; }   // (bit 6: the Pi's UART, else the ESP's; bit 4: the prescaler's top 3 bits)
  if (port == 0x143B) { if (v & 0x80) uartSpeed(0x7F << 7, (v & 0x7F) << 7); else uartSpeed(0x7F, v); return; }
  if (port == 0x163B) { uart_t *u = &ua[uartSel != 0]; if (v & 0x80) u->inO = u->inI, u->outO = u->outI; u->frame = v & 0x7F; return; }   // (bit 7: its buffers emptied)
  if (port == 0x133B) { uartOut(v); return; }
  if (lo == 0xFE) { border = v & 7; if (((v >> 4) & 1) != beep) { beep = (v >> 4) & 1; dacWrite(0, 0); } return; }   // (bit 4: the beeper)
  if (reg[0x08] & 8) {                     // the four 8-bit DACs (nextreg 0x08 bit 3): Soundrive's ports, Specdrum's, Covox's
    int m = 0;
    switch (lo) { case 0x1F: case 0xF1: case 0x3F: m = 1; break;   // (0x3F and 0x5F: the stereo Covox's left and right)
                  case 0x0F: case 0xF3: m = 2; break; case 0x4F: case 0xF9: m = 4; break;
                  case 0x5F: m = 8; break; case 0xDF: case 0xFB: m = 9; break; case 0xB3: m = 6; break; }
    if (m) { dacWrite(m, v); return; }
  }
  if (port == 0x303B) { sprN = v & 0x7F; sprB = 0; patA = ((v & 0x3F) << 8) | (v & 0x80 ? 128 : 0); if (reg[0x09] & 0x10) sprNR = v & 0x7F; return; }
  if (lo == 0x57) {
    if (sprTiming) { if (atrL0 < 0) atrL0 = line; atrL1 = line; atrN++; }
    spr[sprN * 5 + sprB] = v;
    if (sprB == 3 && !(v & 0x40)) { spr[sprN * 5 + 4] = 0; sprB = 0; sprN = (sprN + 1) & 0x7F; return; }
    if (++sprB == 5) { sprB = 0; sprN = (sprN + 1) & 0x7F; }
    return;
  }
  if (lo == 0x5B) { pat[patA] = v; patA = (patA + 1) & 0x3FFF; if (sprTiming) { if (patL0 < 0) { patL0 = line; patStart = (patA - 1) & 0x3FFF; patVia = inDma; } patL1 = line; patN++; } return; }
  if (lo == 0x6B || lo == 0x0B) { dmaByte(v, lo); return; }
  if (lo == 0xE7) { sdSelect(v); return; }
  if (lo == 0xEB) { sdWrite(v); return; }
  // the 128K and +3 paging ports (decoded as the hardware does: A1 low, and the top bits)
  if (lo == 0xFD && port != 0xFFFD && port != 0xBFFD) {
    if ((port & 0xC002) == 0xC000) port = 0xFFFD;                   // (the AY ports, by their bits)
    else if ((port & 0xC002) == 0x8000) port = 0xBFFD;
    else if (port == 0xDFFD) { pDFFD = v; page128(); return; }
    else if ((port & 0xF002) == 0x1000) { if (!(p7FFD & 0x20)) { p1FFD = v; page128(); } return; }
    else if ((port & 0xC002) == 0x4000) { if (!(p7FFD & 0x20)) { p7FFD = v; page128(); } return; }
  }
  if (port == 0xFFFD) {
    if ((v & 0x9C) == 0x9C) { static const int N[4] = { 0, 2, 1, 0 }; ayChipN = N[v & 3]; return; }   // 0xFF the first chip, 0xFE the second, 0xFD the third
    ay[ayChipN].sel = v & 0x0F; return;
  }
  if (port == 0xBFFD) {
    ay_t *ch = &ay[ayChipN]; ch->r[ch->sel] = v;
    if (ayN < AY_LOG) { ayLog[ayN].t = (int32_t)(t - frameT0); ayLog[ayN].chip = ayChipN; ayLog[ayN].reg = ch->sel; ayLog[ayN].val = v; ayN++; }
    else { ch->sr[ch->sel] = v; if (ch->sel == 13) ch->envReset = 1; }   // (too many: straight in)
    return;
  }
  if (dbg && once(seenOut, port)) { DBG("OUT %02X to port %04X: not emulated, at %04X", v, port, pc); dbgRing(); }
}

// ---------- esxDOS (RST 8 with the ROM in) ----------
// Two ways: with no game folder (nx_load, as the original and its tests), the files are kept in memory by name, and
// the name and buffer are taken from HL, as the original does. With one (nx_load_file), the files are the real ones: a name
// is a path from the game's folder (./DATA/DATA0.BIN, any case), a file the game writes goes to savedir (and is read
// from there first after), and the name and buffer come from IX, as NextZXOS has it for a program (z88dk's calls put
// the same address in HL and IX, so a program can use either).
static char gameDir[512];
static int nexHeader;                     // (the .nex header's file handle address: 0 to close it)
static file_t *file_find(const char *name) {
  for (file_t *p = files; p; p = p->next) if (!strcmp(p->name, name)) return p;
  return NULL;
}
static void file_path(char *out, size_t n, const char *name) {
  char safe[65]; size_t i;
  for (i = 0; name[i] && i < 64; i++) { char ch = name[i]; safe[i] = (ch == '/' || ch == '\\' || ch == ':') ? '_' : ch; }
  safe[i] = 0;
  snprintf(out, n, "%s/%s", saveDir, safe);
}
static file_t *file_get(const char *name) {         // in memory, or from savedir the first time
  file_t *p = file_find(name);
  if (p || !saveDir[0]) return p;
  char path[600]; file_path(path, sizeof path, name);
  FILE *fp = fopen(path, "rb"); if (!fp) return NULL;
  fseek(fp, 0, SEEK_END); long n = ftell(fp); fseek(fp, 0, SEEK_SET);
  p = calloc(1, sizeof *p); snprintf(p->name, sizeof p->name, "%s", name);
  p->data = malloc(n > 0 ? n : 1); p->len = fread(p->data, 1, n > 0 ? n : 0, fp); fclose(fp);
  p->next = files; files = p;
  return p;
}
static void file_set(const char *name, const uint8_t *data, size_t len) {
  file_t *p = file_find(name);
  if (!p) { p = calloc(1, sizeof *p); snprintf(p->name, sizeof p->name, "%s", name); p->next = files; files = p; }
  free(p->data); p->data = malloc(len ? len : 1); memcpy(p->data, data, len); p->len = len;
  if (saveDir[0]) {
    char path[600]; file_path(path, sizeof path, name);
    FILE *fp = fopen(path, "wb"); if (fp) { fwrite(data, 1, len, fp); fclose(fp); nx_wrote++; }
  }
}
static void file_unlink(const char *name) {
  for (file_t **pp = &files; *pp; pp = &(*pp)->next)
    if (!strcmp((*pp)->name, name)) { file_t *p = *pp; *pp = p->next; free(p->data); free(p); break; }
  if (saveDir[0]) { char path[600]; file_path(path, sizeof path, name); remove(path); nx_wrote++; }
}
static void str(int adr, char *s) {
  int i;
  for (i = 0; i < 64; i++) { int ch = rd((adr + i) & 0xFFFF); if (!ch) break; s[i] = (ch >= 'a' && ch <= 'z') ? ch - 32 : ch; }
  s[i] = 0;
}
// a game's path (./DATA/X.BIN, /DATA/X.BIN, C:\DATA\X.BIN) as a file in the game's folder, each part matched
// whatever its case (the SD card's FAT doesn't care; Linux does)
static char cwd[400];                      // the current folder, from the game's folder (the SD card's root): "" or "pt3/x"
static int resolve(const char *name, char *out, size_t n) {
  char rel[700]; size_t k = 0;
  const char *s = name;
  if (s[0] && s[1] == ':') s += 2;
  int fromRoot = s[0] == '/' || s[0] == '\\';
  if (!fromRoot && cwd[0]) k = (size_t)snprintf(rel, sizeof rel, "%s/", cwd);
  for (; *s && k < sizeof rel - 1; s++) rel[k++] = *s == '\\' ? '/' : *s;
  rel[k] = 0;
  // the parts, with "." dropped and ".." taking the one before off (never above the root)
  char *parts[64]; int np = 0;
  for (char *part = rel, *next; part && *part; part = next) {
    next = strchr(part, '/'); if (next) *next++ = 0;
    if (!*part || !strcmp(part, ".")) continue;
    if (!strcmp(part, "..")) { if (np) np--; continue; }
    if (np < 64) parts[np++] = part;
  }
  snprintf(out, n, "%s", gameDir);
  for (int pi = 0; pi < np; pi++) {
    char *part = parts[pi];
    char cand[700]; snprintf(cand, sizeof cand, "%s/%s", out, part);
    FILE *t = fopen(cand, "rb");                       // (as given: a file, or on Windows a folder too)
    if (t) { fclose(t); snprintf(out, n, "%s", cand); continue; }
    DIR *dd = opendir(out); int found = 0;
    if (dd) {
      struct dirent *de;
      while ((de = readdir(dd))) if (!strcasecmp(de->d_name, part)) { snprintf(cand, sizeof cand, "%s/%s", out, de->d_name); found = 1; break; }
      closedir(dd);
    }
    if (!found) snprintf(cand, sizeof cand, "%s/%s", out, part);
    snprintf(out, n, "%s", cand);
  }
  return 0;
}
// the folders (F_OPENDIR...): a listing taken when opened, read an entry at a time; handles 0xF0-0xF7
typedef struct { char name[256]; uint8_t attr; uint32_t size; } dirent_t;
typedef struct { int used; dirent_t *e; int n, pos; } dirh_t;
static dirh_t dirs[8];
static int samePath(const char *x, const char *y) {   // (the same path, whichever slashes and case)
  for (; *x && *y; x++, y++) { int p = *x == '\\' ? '/' : *x, q = *y == '\\' ? '/' : *y; if (p >= 'A' && p <= 'Z') p += 32; if (q >= 'A' && q <= 'Z') q += 32; if (p != q) return 0; }
  while (*x == '/' || *x == '\\') x++; while (*y == '/' || *y == '\\') y++;
  return !*x && !*y;
}
static int isDir(const char *path) { DIR *d = opendir(path); if (d) { closedir(d); return 1; } return 0; }
static int entCmp(const void *x, const void *y) { return strcasecmp(((const dirent_t *)x)->name, ((const dirent_t *)y)->name); }
static int dirOpen(const char *path, int root) {
  DIR *d = opendir(path); if (!d) return -1;
  int i = 0; while (i < 8 && dirs[i].used) i++;
  if (i == 8) { closedir(d); return -1; }
  dirh_t *h = &dirs[i]; memset(h, 0, sizeof *h); h->used = 1;
  int cap = 64; h->e = calloc(cap, sizeof *h->e);
  if (!root) { strcpy(h->e[0].name, "."); h->e[0].attr = 0x10; strcpy(h->e[1].name, ".."); h->e[1].attr = 0x10; h->n = 2; }
  int first = h->n;
  struct dirent *de;
  while ((de = readdir(d))) {
    if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
    { char full[1200]; snprintf(full, sizeof full, "%s/%s", path, de->d_name);   // (the player's own saves folder isn't the card's)
      if (saveDir[0] && samePath(full, saveDir)) continue; }
    if (h->n == cap) { cap *= 2; h->e = realloc(h->e, cap * sizeof *h->e); }
    dirent_t *e = &h->e[h->n]; memset(e, 0, sizeof *e);
    snprintf(e->name, sizeof e->name, "%s", de->d_name);
    char full[1200]; snprintf(full, sizeof full, "%s/%s", path, de->d_name);
    if (isDir(full)) e->attr = 0x10;
    else { FILE *fp = fopen(full, "rb"); e->attr = 0x20; if (fp) { fseek(fp, 0, SEEK_END); long z = ftell(fp); e->size = z > 0 ? (uint32_t)z : 0; fclose(fp); } }
    h->n++;
  }
  closedir(d);
  qsort(h->e + first, h->n - first, sizeof *h->e, entCmp);
  return i;
}
static void dirClose(int i) { if (i >= 0 && i < 8 && dirs[i].used) { free(dirs[i].e); dirs[i].used = 0; } }
static dirh_t *dirOf(int hd) { int i = hd - 0xF0; return i >= 0 && i < 8 && dirs[i].used ? &dirs[i] : NULL; }
static open_t *open_of(int hd) { for (int i = 0; i < MAX_OPEN; i++) if (openf[i].used && openf[i].hd == hd) return &openf[i]; return NULL; }
static open_t *open_new(void) {
  for (int i = 0; i < MAX_OPEN; i++) if (!openf[i].used) { memset(&openf[i], 0, sizeof openf[i]); openf[i].used = 1; do openf[i].hd = (nextHandle++) & 0xFF; while (openf[i].hd == 0 || openf[i].hd >= 0xF0); return &openf[i]; }
  return NULL;
}
static void open_close(open_t *o) {
  if (o->w & 2) file_set(o->name, o->data, o->len);
  if (o->fp) fclose(o->fp);
  free(o->data); o->used = 0;
}
static long open_size(open_t *o) {
  if (!o->fp) return (long)o->len;
  long cur = ftell(o->fp); fseek(o->fp, 0, SEEK_END); long n = ftell(o->fp); fseek(o->fp, cur, SEEK_SET); return n;
}
static void stat11(int adr, long size) {             // the 11 bytes F_STAT/F_FSTAT fill: drive, device, attributes,
  uint8_t s[11] = { 'C', 0, 0x20, 0, 0, 0x21, 0x00 }; // time, date (1 Jan 1980), size
  s[7] = size & 0xFF; s[8] = (size >> 8) & 0xFF; s[9] = (size >> 16) & 0xFF; s[10] = (size >> 24) & 0xFF;
  for (int i = 0; i < 11; i++) wr((adr + i) & 0xFFFF, s[i]);
}
// ---------- an SD card on the SPI ports (E7 selects it, EB carries the bytes), for DISK_FILEMAP ----------
// A game that streams a big file straight from the card (Atic Atac) asks DISK_FILEMAP where the file is on it, then
// sends the card its commands itself. Here the card is the file: DISK_FILEMAP says it starts at block 0 and runs on
// unbroken, and the card answers reads from the file (an SDHC card: addresses in 512-byte blocks).
static FILE *sdFile;                       // the file the card holds (opened again, apart from the game's handle)
static int sdSel;                          // card 0 selected (port E7's bit 0 low)
static uint8_t sdCmd[6]; static int sdCmdN;
static uint8_t sdOut[1100]; static int sdOutN, sdOutI;      // bytes the card has to send
static long sdStreamBlock = -1;            // CMD18: the next block to send, until CMD12
static int64_t sdSize;                     // the image's size (NextZXOS's card: the CSD says it)
static int sdWritable;                     // writes go to the file (nx_boot_os with writes on), else they're dropped
static int sdWState, sdWMulti, sdWN; static long sdWBlock; static uint8_t sdWBuf[514];   // a write: token, data, CRC
static void sdSeek(long blk) { fseeko(sdFile, (off_t)blk * 512, SEEK_SET); }
// two cards, as the Next has: card 0 the image (E7's bit 0 low), card 1 a folder made into a card (bit 1: vfat.c)
static int sdCard;
static void sdGet(long blk, uint8_t *buf) {
  memset(buf, 0, 512);
  if (sdCard) { if (blk >= 0) vfat_read((uint32_t)blk, buf); }
  else if (sdFile && blk >= 0) { sdSeek(blk); size_t got = fread(buf, 1, 512, sdFile); (void)got; }
}
static int sdStrm;                         // the stream is DISK_STRMSTART's: blocks as data, 2 CRC bytes, the next token
static void sdPush(uint8_t v) { if (sdOutN < (int)sizeof sdOut) sdOut[sdOutN++] = v; }
static void sdBlock(long blk) {            // a data packet: the token, 512 bytes from the file, the CRC
  uint8_t buf[512]; sdGet(blk, buf);
  sdPush(0xFF); sdPush(0xFE);
  for (int i = 0; i < 512; i++) sdPush(buf[i]);
  sdPush(0xFF); sdPush(0xFF);
}
static void sdCommand(void) {
  int cmd = sdCmd[0] & 0x3F; long arg = ((long)sdCmd[1] << 24) | (sdCmd[2] << 16) | (sdCmd[3] << 8) | sdCmd[4];
  static int nLogged, all = -1; if (all < 0) all = getenv("NEXRUN_SDLOG") != NULL;   // (NEXRUN_SDLOG: every command)
  if (dbg && (all || nLogged < 300)) { nLogged++; DBG("SD card %d: CMD%d (%08lX)%s", sdCard, cmd, arg, !all && nLogged == 300 ? " (no more of these logged)" : ""); }
  sdOutN = sdOutI = 0;
  sdPush(0xFF);                            // (a byte's wait before the answer)
  switch (cmd) {
    case 0: sdPush(0x01); sdStreamBlock = -1; break;                         // reset: idle
    case 8: sdPush(0x01); sdPush(0); sdPush(0); sdPush(0x01); sdPush(0xAA); break;   // voltage check
    case 55: sdPush(0x00); break;
    case 41: sdPush(0x00); break;                                            // (ACMD41) ready
    case 58: sdPush(0x00); sdPush(0xC0); sdPush(0xFF); sdPush(0x80); sdPush(0x00); break;   // OCR: SDHC
    case 9: {                                                                // CSD (version 2: the size in 512K units)
      int64_t sz = sdCard ? (int64_t)vfat_size() : sdSize;
      long cs = sz >= 524288 ? (long)(sz / 524288) - 1 : 0;
      uint8_t csd[16] = { 0x40, 0x0E, 0x00, 0x32, 0x5B, 0x59, 0x00, (cs >> 16) & 0x3F, (cs >> 8) & 0xFF, cs & 0xFF, 0x7F, 0x80, 0x0A, 0x40, 0x00, 0x01 };
      sdPush(0x00); sdPush(0xFF); sdPush(0xFE); for (int i = 0; i < 16; i++) sdPush(csd[i]); sdPush(0xFF); sdPush(0xFF); break;
    }
    case 10: sdPush(0x00); sdPush(0xFF); sdPush(0xFE); for (int i = 0; i < 18; i++) sdPush(0); break;   // CID
    case 13: sdPush(0x00); sdPush(0x00); break;                              // status (R2: two bytes, no errors)
    case 16: sdPush(0x00); break;                                            // block length
    case 17: sdPush(0x00); sdBlock(arg); break;                              // read a block
    case 18: sdPush(0x00); sdStreamBlock = arg; break;                       // read blocks until CMD12
    case 12: sdStreamBlock = -1; sdStrm = 0; sdPush(0xFF); sdPush(0x00); break;          // stop
    case 24: case 25: sdPush(0x00); sdWState = 1; sdWMulti = cmd == 25; sdWBlock = arg; break;   // writes: the data follows
    default: sdPush(0x00); break;
  }
}
static uint8_t sdRead(void) {
  if (!sdSel) return 0xFF;
  if (sdOutI >= sdOutN && sdStreamBlock >= 0) {
    sdOutN = sdOutI = 0;
    if (sdStrm) {                          // (DISK_STRMSTART: 512 bytes, CRC, and straight on to the next block's token)
      uint8_t buf[512]; sdGet(sdStreamBlock, buf);
      for (int i = 0; i < 512; i++) sdPush(buf[i]);
      sdPush(0x00); sdPush(0x00); sdPush(0xFE);
      sdStreamBlock++;
    } else sdBlock(sdStreamBlock++);
  }
  return sdOutI < sdOutN ? sdOut[sdOutI++] : 0xFF;
}
static void sdWrite(uint8_t v) {
  if (!sdSel) return;
  if (sdWState == 1) {                     // waiting for the data's token (0xFE, or 0xFC each block of CMD25; 0xFD ends it)
    if (v == 0xFE || v == 0xFC) { sdWState = 2; sdWN = 0; }
    else if (v == 0xFD) { sdWState = 0; sdOutN = sdOutI = 0; sdPush(0xFF); sdPush(0xFF); }
    return;
  }
  if (sdWState == 2) {                     // 512 bytes and 2 of CRC; then "accepted", and not busy
    sdWBuf[sdWN++] = v;
    if (sdWN == 514) {
      if (sdCard) vfat_write((uint32_t)sdWBlock, sdWBuf);
      else if (sdFile && sdWritable) { sdSeek(sdWBlock); fwrite(sdWBuf, 1, 512, sdFile); fflush(sdFile); nx_wrote++; }
      if (dbg) { static int nw; if (nw++ < 50) DBG("SD card %d: block %ld written%s", sdCard, sdWBlock, sdCard ? " (in memory)" : sdWritable ? "" : " (dropped: read-only)"); }
      sdWBlock++; sdWState = sdWMulti ? 1 : 0;
      sdOutN = sdOutI = 0; sdPush(0xE5); sdPush(0xFF);
    }
    return;
  }
  if (!sdCmdN && (v & 0xC0) != 0x40) return;          // (0xFF and data between commands)
  sdCmd[sdCmdN++] = v;
  if (sdCmdN == 6) { sdCmdN = 0; sdCommand(); }
}
static void sdSelect(uint8_t v) {
  int was = sdSel, wasCard = sdCard;
  sdSel = !(v & 1) || (!(v & 2) && vfat_is_open()); sdCard = (v & 1) && sdSel;   // (no card 1: nothing answers)
  if (was != sdSel || wasCard != sdCard) { sdCmdN = 0; if (!sdSel) { sdOutN = sdOutI = 0; sdWState = 0; } }
}
// DISK_FILEMAP: A the handle, IX the buffer, DE the most entries (each a 4-byte address and a 2-byte block count)
static void diskFilemap(int *ok, int *outA) {
  open_t *o = open_of(a);
  if (!o || !o->path[0]) { *ok = 0; *outA = 7; return; }
  if (sdFile) fclose(sdFile);
  sdFile = fopen(o->path, "rb");
  if (!sdFile) { *ok = 0; *outA = 7; return; }
  fseek(sdFile, 0, SEEK_END); long size = ftell(sdFile);
  long blocks = (size + 511) / 512, at = 0; int buf = ix, max = (d << 8) | e;
  while (blocks > 0 && max > 0) {
    long n = blocks > 65535 ? 65535 : blocks;
    uint8_t ent[6] = { at & 0xFF, (at >> 8) & 0xFF, (at >> 16) & 0xFF, (at >> 24) & 0xFF, n & 0xFF, (n >> 8) & 0xFF };
    for (int i = 0; i < 6; i++) wr((buf + i) & 0xFFFF, ent[i]);
    buf += 6; at += n; blocks -= n; max--;
  }
  d = max >> 8; e = max & 0xFF; h = (buf >> 8) & 0xFF; l = buf & 0xFF;
  *outA = 0x02;                           // card 0, block addressing
  if (dbg) DBG("  DISK_FILEMAP: %s, %ld bytes, as the SD card from block 0", o->path, size);
}

static int esx(void) {
  int ret = rd(sp) | (rd((sp + 1) & 0xFFFF) << 8), fn = rd(ret);
  int disk = gameDir[0] != 0;
  int hl = disk ? ix : (h << 8) | l, bc = (b << 8) | c;      // (the name or buffer: IX for a real program, HL as the original)
  int ok = 1, outA = -1, outB = -1, outC = -1, outD = -1, outE = -1;
  char name[65];
  if (dbg) {
    char nh[65], nx[65]; str((h << 8) | l, nh); str(ix, nx);
    static const uint8_t done[] = { 0x85, 0x86, 0x87, 0x88, 0x89, 0x9A, 0x9B, 0x9C, 0x9D, 0x9E, 0x9F, 0xA0, 0xA1, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAC, 0xAD };
    int handled = memchr(done, fn, sizeof done) != NULL;
    if (once(seenEsx, fn) || fn == 0x9A)
      DBG("esxDOS %02X from %04X: A=%02X BC=%04X DE=%02X%02X HL=%02X%02X (\"%.20s\") IX=%04X (\"%.20s\")%s", fn, ret - 1, a, bc, d, e, h, l, nh, ix, nx,
          handled ? "" : "  << not emulated (returns OK, does nothing)");
  }
  // (without a game folder, only what the original does: the rest returns OK and does nothing, as there)
  if (!disk && fn != 0x9A && fn != 0x9B && fn != 0x9D && fn != 0x9E && fn != 0xAD) fn = -1;
  switch (fn) {
    case 0x85: diskFilemap(&ok, &outA); break;                                   // DISK_FILEMAP
    case 0x86:                             // DISK_STRMSTART: A the card flags, IXDE the block; the card left selected and
                                           // streaming, the first token taken already (unless flag bit 7), BC = 00EB
      if (!sdFile) { ok = 0; outA = 14; break; }
      sdSel = 1; sdCmdN = 0; sdOutN = sdOutI = 0; sdStrm = 1; sdStreamBlock = ((long)ix << 16) | (d << 8) | e;
      if (a & 0x80) sdPush(0xFE);
      outA = a; outB = 0x00; outC = 0xEB;
      if (dbg) DBG("  DISK_STRMSTART: from block %ld", sdStreamBlock);
      break;
    case 0x87:                             // DISK_STRMEND: the stream stopped, the card let go
      sdStreamBlock = -1; sdStrm = 0; sdOutN = sdOutI = 0; sdSel = 0; outA = a;
      break;
    case 0x88: outA = 0; outB = 'N'; outC = 'X'; outD = 0x02; outE = 0x07; break;   // M_DOSVERSION: NextZXOS 2.07
    case 0x89: if (a == 0) outA = 'C'; break;                                      // M_GETSETDRV: the drive is C:
    case 0x9A: {   // F_OPEN: the name, B the mode
      str(hl, name); int mode = b;
      open_t *o;
      if (disk && !(mode & 0x0E) && !file_find(name)) {        // only reading: the file itself (savedir's copy first)
        char path[700]; FILE *fp = NULL;
        if (saveDir[0]) { file_path(path, sizeof path, name); fp = fopen(path, "rb"); }
        if (!fp) { resolve(name, path, sizeof path); fp = fopen(path, "rb"); }
        if (!fp) { ok = 0; outA = 5; if (dbg) DBG("  F_OPEN %s: not found (%s)", name, path); break; }
        if (!(o = open_new())) { fclose(fp); ok = 0; outA = 5; break; }
        snprintf(o->name, sizeof o->name, "%s", name); o->fp = fp; snprintf(o->path, sizeof o->path, "%s", path);
        outA = o->hd; break;
      }
      file_t *fl = file_get(name);
      const uint8_t *data = fl ? fl->data : NULL; size_t len = fl ? fl->len : 0; int have = fl != NULL;
      uint8_t *gameCopy = NULL;
      if (!have && disk) {                                     // writing to one of the game's own: start from it
        char path[700]; resolve(name, path, sizeof path); FILE *fp = fopen(path, "rb");
        if (fp) { fseek(fp, 0, SEEK_END); long n = ftell(fp); fseek(fp, 0, SEEK_SET); gameCopy = malloc(n > 0 ? n : 1); len = fread(gameCopy, 1, n > 0 ? n : 0, fp); fclose(fp); data = gameCopy; have = 1; }
      }
      if ((mode & 0x0C) == 0x0C || (mode & 0x0C) == 0x04) { have = 1; len = 0; }      // create (and truncate)
      else if ((mode & 0x0C) == 0x08 && !have) { have = 1; len = 0; }
      if (!have) { ok = 0; outA = 5; free(gameCopy); break; }
      if (!(o = open_new())) { ok = 0; outA = 5; free(gameCopy); break; }
      snprintf(o->name, sizeof o->name, "%s", name);
      o->cap = len > 16 ? len : 16; o->data = malloc(o->cap); if (len) memcpy(o->data, data, len);
      o->len = len; o->pos = 0; o->w = mode & 2;
      free(gameCopy);
      outA = o->hd; break;
    }
    case 0x9B: { if (dirOf(a)) { dirClose(a - 0xF0); break; } open_t *o = open_of(a); if (o) open_close(o); break; }   // F_CLOSE (a file or a folder)
    case 0xA3: {   // F_OPENDIR: the folder (IX), from the current one or the root
      str(hl, name); char path[700]; resolve(name, path, sizeof path);
      int root = !strcmp(path, gameDir);
      int i = isDir(path) ? dirOpen(path, root) : -1;
      if (i < 0) { ok = 0; outA = 5; if (dbg) DBG("  F_OPENDIR %s: no folder (%s)", name, path); break; }
      if (dbg) DBG("  F_OPENDIR %s: %d entries (%s)", name, dirs[i].n, path);
      outA = 0xF0 + i; break;
    }
    case 0xA4: {   // F_READDIR: the next entry to IX: <attributes> <name, 0> <date: 4> <size: 4>; A = 1, or 0 at the end
      dirh_t *dh = dirOf(a); if (!dh) { ok = 0; outA = 13; break; }
      if (dh->pos >= dh->n) { outA = 0; break; }
      dirent_t *en = &dh->e[dh->pos++]; int p = hl;
      wr(p++ & 0xFFFF, en->attr);
      for (const char *q = en->name; *q; q++) wr(p++ & 0xFFFF, (uint8_t)*q);
      wr(p++ & 0xFFFF, 0);
      for (int i = 0; i < 4; i++) wr(p++ & 0xFFFF, 0);                          // (the date and time: none)
      for (int i = 0; i < 4; i++) wr(p++ & 0xFFFF, (en->size >> (8 * i)) & 0xFF);
      outA = 1; break;
    }
    case 0xA5: { dirh_t *dh = dirOf(a); if (!dh) { ok = 0; outA = 13; break; } outB = 0; outC = 0; outD = dh->pos >> 8; outE = dh->pos & 0xFF; break; }   // F_TELLDIR: BCDE
    case 0xA6: { dirh_t *dh = dirOf(a); if (!dh) { ok = 0; outA = 13; break; } dh->pos = (d << 8) | e; break; }   // F_SEEKDIR: BCDE
    case 0xA7: { dirh_t *dh = dirOf(a); if (!dh) { ok = 0; outA = 13; break; } dh->pos = 0; break; }               // F_REWINDDIR
    case 0xA8: {   // F_GETCWD: the current folder to IX, "/" first and last, as NextZXOS gives it ("/MODS/": a name added
      int p = hl; wr(p++ & 0xFFFF, '/');           //  to it is a path, as NXModPlayer does)
      for (const char *q = cwd; *q; q++) wr(p++ & 0xFFFF, (uint8_t)*q);
      if (*cwd) wr(p++ & 0xFFFF, '/');
      wr(p & 0xFFFF, 0); break;
    }
    case 0xA9: {   // F_CHDIR: to the folder at IX
      str(hl, name); char path[700]; resolve(name, path, sizeof path);
      if (!isDir(path)) { ok = 0; outA = 5; if (dbg) DBG("  F_CHDIR %s: no folder", name); break; }
      size_t gl = strlen(gameDir);
      snprintf(cwd, sizeof cwd, "%s", path[gl] == '/' ? path + gl + 1 : path + gl);
      if (dbg) DBG("  F_CHDIR %s: now /%s", name, cwd);
      break;
    }
    case 0x9C: { open_t *o = open_of(a); if (o && (o->w & 2)) file_set(o->name, o->data, o->len); break; }   // F_SYNC
    case 0x9D: {   // F_READ: the buffer, BC bytes
      open_t *o = open_of(a); if (!o) { ok = 0; outA = 7; break; }
      int n;
      if (o->fp) {
        static uint8_t buf[65536];
        n = (int)fread(buf, 1, bc, o->fp);
        for (int i = 0; i < n; i++) wr((hl + i) & 0xFFFF, buf[i]);
      } else {
        n = bc < (int)(o->len - o->pos) ? bc : (int)(o->len - o->pos);
        for (int i = 0; i < n; i++) wr((hl + i) & 0xFFFF, o->data[o->pos + i]);
        o->pos += n;
      }
      outB = n >> 8; outC = n & 0xFF; break;
    }
    case 0x9E: {   // F_WRITE
      open_t *o = open_of(a); if (!o || o->fp) { ok = 0; outA = 7; break; }
      size_t need = o->pos + bc;
      if (need > o->cap) { o->cap = need * 2; o->data = realloc(o->data, o->cap); }
      if (need > o->len) { memset(o->data + o->len, 0, need - o->len); o->len = need; }
      for (int i = 0; i < bc; i++) o->data[o->pos + i] = rd((hl + i) & 0xFFFF);
      o->pos += bc; outB = bc >> 8; outC = bc & 0xFF; break;
    }
    case 0x9F: case 0xA0: {   // F_SEEK (BCDE bytes; IXL: 0 from the start, 1 on, 2 back) and F_FGETPOS: BCDE where
      open_t *o = open_of(a); if (!o) { ok = 0; outA = 7; break; }
      long cur = o->fp ? ftell(o->fp) : (long)o->pos;
      if (fn == 0x9F) {
        long off = ((long)bc << 16) | (d << 8) | e, mode = disk ? (ix & 0xFF) : l;
        long to = mode == 1 ? cur + off : mode == 2 ? cur - off : off;
        if (to < 0) to = 0;
        if (o->fp) fseek(o->fp, to, SEEK_SET); else o->pos = (size_t)to;
        cur = to;
      }
      outB = (cur >> 24) & 0xFF; outC = (cur >> 16) & 0xFF; outD = (cur >> 8) & 0xFF; outE = cur & 0xFF;
      break;
    }
    case 0xA1: { open_t *o = open_of(a); if (!o) { ok = 0; outA = 7; break; } stat11(hl, open_size(o)); break; }   // F_FSTAT
    case 0xAC: {   // F_STAT: the name (IX), the 11 bytes at DE
      str(hl, name); long size = -1;
      file_t *fl = file_get(name); if (fl) size = (long)fl->len;
      else if (disk) { char path[700]; resolve(name, path, sizeof path); FILE *fp = fopen(path, "rb"); if (fp) { fseek(fp, 0, SEEK_END); size = ftell(fp); fclose(fp); } }
      if (size < 0) { ok = 0; outA = 5; break; }
      stat11((d << 8) | e, size); break;
    }
    case 0xAD: str(hl, name); file_unlink(name); break;   // F_UNLINK
    default: break;   // anything else: done
  }
  if (outA >= 0) a = outA; if (outB >= 0) b = outB; if (outC >= 0) c = outC; if (outD >= 0) d = outD; if (outE >= 0) e = outE;
  f = ok ? (f & ~1) : (f | 1);
  sp = (sp + 2) & 0xFFFF; pc = (ret + 1) & 0xFFFF;
  return 1;
}

// ---------- loading the .nex ----------
static void ay_reset(void) {
  memset(ay, 0, sizeof ay);
  for (int i = 0; i < 3; i++) ay[i].ns = 1;
  ayChipN = 0; ayN = ayDone = 0;
}
int nx_load(const uint8_t *nex, size_t len, const char *savedir) {
  if (len < 512) return -1;
  z80_tables(); rgbInit();
  memset(ram, 0, sizeof ram); memset(rom, 0, sizeof rom); memset(reg, 0, sizeof reg); cpuShiftUpdate();
  static const uint8_t mmu0[8] = { 0xFF, 0xFF, 10, 11, 4, 5, 0, 1 };
  memcpy(mmu, mmu0, 8);
  for (int p = 0; p < 8; p++) for (int i = 0; i < 256; i++) pal[p][i] = (i << 1) | ((i >> 1) & 1);
  // the ULA's own default palette: ink 0-7, bright ink 8-15, paper 16-31 the same, as the Next starts
  { static const uint8_t U[16] = { 0x00, 0x02, 0xA0, 0xA2, 0x14, 0x16, 0xB4, 0xB6, 0x00, 0x03, 0xE0, 0xE7, 0x1C, 0x1F, 0xFC, 0xFF };
    for (int i = 0; i < 256; i++) { int c = U[i & 15]; pal[0][i] = pal[4][i] = (c << 1) | ((c >> 1) & 1); } }
  l2port = l2off = p7FFD = p1FFD = pDFFD = pFF = divE3 = ovl = special = osMode = 0; memset(divRam, 0, sizeof divRam);
  if (romHave) { memcpy(rom, romImg, sizeof rom); p7FFD = 0x10; p1FFD = 0x04; }   // (with ROMs: the 48K BASIC ROM in)
  romSelect();
  nmiWant = divAuto = nmiStackless = 0; memset(copper, 0, sizeof copper); copIdx = copPC = copMode = 0; copMsb = -1; copDirty = 1; copT = 0;
  // (MAPRAM off, as a real NextZXOS 2.06 boot leaves it; DivMMC's ROM is NextZXOS's enNxtmmc.rom, whose NMI at 0x0066 is
  // push af / pop af / retn: esxDOS itself is done here at RST 8, not by that ROM)
  reg[3] = 0x33;                           // (the +3's timing, and the machine: as the Next starts)
  divE3 = 0; cfgMode = 0; memset(divRom, 0, sizeof divRom); memset(sramMisc, 0, sizeof sramMisc);
  divRom[0x66] = 0xF5; divRom[0x67] = 0xF1; divRom[0x68] = 0xED; divRom[0x69] = 0x45;
  palIdx = 0; pal9 = -1; regSel = 0;
  int cl2[4] = { 0, 159, 0, 255 }, csp[4] = { 0, 255, 0, 191 }, cul[4] = { 0, 255, 0, 191 }, ctm[4] = { 0, 159, 0, 255 };
  memcpy(clipL2, cl2, sizeof cl2); memcpy(clipSpr, csp, sizeof csp); memcpy(clipUla, cul, sizeof cul); memcpy(clipTm, ctm, sizeof ctm);
  clipIL2 = clipISpr = clipIUla = clipITm = 0; clipL2Set = 0;
  l2on = 0; sprN = sprB = patA = sprNR = 0; memset(spr, 0, sizeof spr); memset(pat, 0, sizeof pat);
  nx_wifi(NULL); nx_pi_uart(NULL); nx_tape(NULL, 0, 1);
  uartSel = piN = 0; piLnReady = 0; piQOut = piQIn;
  memset(keys, 0xFF, sizeof keys); mouseX = mouseY = 0; mouseB = 0xFF; mAccX = mAccY = 0; mWant = mUsed = 0; memset(mHold, 0, sizeof mHold); joy = 0;
  ay_reset(); memset(dac, 0x80, sizeof dac); dacUsed = dacN = beep = 0; dacLevel = dacAtStart = 0;
  memset(&dma, 0, sizeof dma); dma.dir = 1; dma.aMode = 1; dma.bMode = 1; dma.rdMask = 0x7F;
  // (a second game in the same process: the last one's files and open handles go)
  while (files) { file_t *p = files; files = p->next; free(p->data); free(p); }
  for (int i = 0; i < MAX_OPEN; i++) if (openf[i].used) { free(openf[i].data); if (openf[i].fp) fclose(openf[i].fp); }
  nextHandle = 1; memset(openf, 0, sizeof openf);
  for (int i = 0; i < 8; i++) dirClose(i); cwd[0] = 0;
  snprintf(saveDir, sizeof saveDir, "%s", savedir ? savedir : "");
  gameDir[0] = 0;
  if (sdFile) { fclose(sdFile); sdFile = NULL; } vfat_close(); sdCard = 0; sdSel = sdCmdN = sdOutN = sdOutI = 0; sdStreamBlock = -1; sdStrm = 0;
  a = f = 0xFF; b = c = d = e = h = l = 0; a_ = f_ = b_ = c_ = d_ = e_ = h_ = l_ = 0;
  ix = iy = sp = 0xFFFF; pc = ir = iff1 = iff2 = im = halted = eiwait = 0; rr = 0; r7 = 0; t = lineAt = 0; irqWant = 0;
  memset(ctc, 0, sizeof ctc); ctcPend = ctcStatus = 0; ctcNextT = INT64_MAX; irqInService = 0;

  const uint8_t *hd = nex;
  static int order[112];
  int k = 0; int first[6] = { 5, 2, 0, 1, 3, 4 };
  for (int i = 0; i < 6; i++) order[k++] = first[i];
  for (int i = 6; i < 112; i++) order[k++] = i;
  size_t off = 512;
  int scr = hd[10];
  if (scr & 1) off += (scr & 0x80 ? 0 : 512) + 49152;
  if (scr & 2) off += 6912;
  for (int i = 0; i < 112; i++) {
    int bank = order[i];
    if (hd[18 + bank]) {
      if (off < len) { size_t n = len - off < 16384 ? len - off : 16384; memcpy(ram + bank * 16384, nex + off, n); }
      off += 16384;
    }
  }
  border = hd[11] & 7;
  sp = hd[12] | (hd[13] << 8);
  pc = hd[14] | (hd[15] << 8);
  if (romHave) { iy = 0x5C3A; im = 1; }     // (with the ROMs: as BASIC leaves it, the 48K ROM finding its system variables)
  if (hd[139]) { mmu[6] = hd[139] * 2; mmu[7] = hd[139] * 2 + 1; }
  reg[0x15] = 0; reg[0x14] = 0xE3; reg[0x4B] = 0xE3; reg[0x4C] = 0x0F;
  dbgFrame = 0;
  nexHeader = hd[140] | (hd[141] << 8);
  if (dbg) {
    DBG(".nex %.4s: SP %04X PC %04X, entry bank %d, screens %02X, core %d.%d.%d, file handle %04X, preserve regs %d, %zu bytes (%zu past the banks)",
        hd + 4, sp, pc, hd[139], hd[10], hd[135], hd[136], hd[137], hd[140] | (hd[141] << 8), hd[134], len, len > off ? len - off : 0);
    if (hd[10]) DBG("  << loading screen(s) not shown");
  }
  return 0;
}

// the .nex from a file: only its header, screens and banks are read (Atic Atac's is 111 MB, nearly all data the game
// reads as it goes); the file's folder is where the game's own files are; and if the header asks, the file is kept
// open for the game, its handle in BC (an address under 0x4000 in the header) or written to the address it gives
int nx_load_rom(const char *path) {         // enNextZX.rom (64K: four ROMs) or a 48K ROM (16K: as all four)
  FILE *fp = fopen(path, "rb"); if (!fp) return -1;
  size_t n = fread(romImg, 1, sizeof romImg, fp); fclose(fp);
  if (n == 16384) for (int i = 1; i < 4; i++) memcpy(romImg + i * 16384, romImg, 16384);
  else if (n != 65536) { romHave = 0; return -1; }
  romHave = 1; return 0;
}
// NextZXOS from its ROMs, as an emulator boots it (System/Next's sn-emulator: enNextZX.rom, enNxtmmc.rom and an SD
// card's image), without the FPGA's own boot firmware: the machine as that firmware leaves it, ROM 0 in, from 0x0000.
// DivMMC's ROM is enNxtmmc.rom, its automap the hardware's (nextregs 0xB8-0xBB as they reset, on through 0x0A bit 4),
// and the card the image (written to when writable; else writes are dropped and NextZXOS sees them done)
int nx_boot_os(const char *mmcRom, const char *image, int writable, const char *folder) {
  if (!romHave) return -1;
  static uint8_t hdr[512]; memset(hdr, 0, sizeof hdr); memcpy(hdr, "Next", 4); hdr[12] = 0xFF; hdr[13] = 0xFF;   // (SP, PC 0)
  nx_load(hdr, sizeof hdr, NULL);
  FILE *fp = fopen(mmcRom, "rb"); if (!fp) return -2;
  size_t n = fread(divRom, 1, sizeof divRom, fp); fclose(fp); if (n != sizeof divRom) return -2;
  sdFile = fopen(image, writable ? "r+b" : "rb"); if (!sdFile) return -3;
  if (folder && folder[0]) {
    int r = vfat_open(folder); vfat_set_writeback(writable);
    if (dbg) DBG("NextZXOS: the second card is %s (%s: %d files and folders, %llu MB)", folder, r ? "can't be read" : writable ? "new and changed files written back to it" : "changes kept in memory", vfat_files(), (unsigned long long)(vfat_size() >> 20));
  }
  fseeko(sdFile, 0, SEEK_END); sdSize = ftello(sdFile); sdWritable = writable;
  osMode = 1;
  p7FFD = p1FFD = pDFFD = 0; romSelect();
  iy = 0xFFFF; im = 0; iff1 = iff2 = 0; pc = 0; sp = 0xFFFF;
  reg[0x0A] = 0x10;                        // DivMMC's automap on
  reg[0xB8] = 0x83; reg[0xB9] = 0x01; reg[0xBA] = 0x00; reg[0xBB] = 0xCD;
  for (int r = 0x82; r <= 0x85; r++) reg[r] = 0xFF;   // (every port on)
  if (dbg) DBG("NextZXOS: DivMMC ROM %s, SD card %s (%lld MB, %s)", mmcRom, image, (long long)(sdSize >> 20), writable ? "writable" : "read-only");
  return 0;
}
int nx_load_file(const char *path, const char *savedir) {
  FILE *fp = fopen(path, "rb"); if (!fp) return -1;
  uint8_t h[512];
  if (fread(h, 1, 512, fp) != 512 || memcmp(h, "Next", 4)) { fclose(fp); return -1; }
  size_t off = 512;
  int scr = h[10];
  if (scr & 1) off += (scr & 0x80 ? 0 : 512) + 49152;
  if (scr & 2) off += 6912;
  int nb = 0; for (int i = 0; i < 112; i++) if (h[18 + i]) nb++;
  size_t total = off + (size_t)nb * 16384;
  uint8_t *buf = malloc(total); memcpy(buf, h, 512);
  size_t got = 512 + fread(buf + 512, 1, total - 512, fp);
  int r = nx_load(buf, got, savedir);
  free(buf);
  if (r) { fclose(fp); return r; }
  snprintf(gameDir, sizeof gameDir, "%s", path);
  char *sl = strrchr(gameDir, '/'), *bs = strrchr(gameDir, '\\'); if (bs > sl) sl = bs;
  if (sl) *sl = 0; else strcpy(gameDir, ".");
  if (nexHeader) {
    open_t *o = open_new();
    if (!o) { fclose(fp); return 0; }
    const char *base = strrchr(path, '/'); base = base ? base + 1 : path;
    snprintf(o->name, sizeof o->name, "%s", base); o->fp = fp; snprintf(o->path, sizeof o->path, "%s", path);
    fseek(fp, (long)total, SEEK_SET);
    if (nexHeader < 0x4000) { b = 0; c = o->hd; } else wr(nexHeader, o->hd);
    if (dbg) DBG("  the .nex kept open as handle %d (%s), at %zu", o->hd, nexHeader < 0x4000 ? "in BC" : "written to memory", total);
  } else fclose(fp);
  return 0;
}

// ---------- the picture ----------
static const int C3[8] = { 0, 36, 73, 109, 146, 182, 219, 255 };
static uint32_t rgb[512];
static void rgbInit(void) {
  for (int v = 0; v < 512; v++) rgb[v] = 0xFF000000u | ((uint32_t)C3[v & 7] << 16) | ((uint32_t)C3[(v >> 3) & 7] << 8) | (uint32_t)C3[v >> 6];
}

// what drawing reads, copied: Layer 2's 80K (from its bank on), and the tilemap's map and tiles, which are always in
// banks 5 and 6 (from 0x14000: the map at most 0x3F00 + 2560 bytes in, the tiles at most 0x3F00 + 8192)
#define TM_BASE (5 << 14)
#define TM_LEN 49152                       // (banks 5, 6 and 7: the map and tiles may be in bank 7, nextregs 0x6E/0x6F bit 7)
#define L2_LEN (NX_W * 256)
struct nx_snap {
  uint8_t reg[256]; uint16_t pal[8][256]; int clipL2[4], clipTm[4], clipUla[4], clipSpr[4], l2on, clipL2Set;
  uint8_t spr[128 * 5], pat[16384];
  uint8_t l2[L2_LEN]; int l2len;          // (l2len: how much of Layer 2's 80K is inside the RAM)
  uint8_t tm[TM_LEN];
  uint8_t r43[NX_H], r4A[NX_H];           // nextregs 0x43 and 0x4A on each row
  uint8_t r70[NX_H];                      // nextreg 0x70 on each row (Atic Atac fades its story text by changing the palette offset line by line)
  uint8_t ula[2][6912], ula1[6912]; int border, shadow, frame, timex;   // (ula1: 0x6000 on, Timex's second screen)   // the ULA screens (banks 5 and 7), which one, the border, for FLASH
};
nx_snap_t *nx_snap_new(void) { return calloc(1, sizeof(nx_snap_t)); }
void nx_snapshot(nx_snap_t *s) {
  memcpy(s->reg, reg, sizeof reg); memcpy(s->pal, pal, sizeof pal);
  memcpy(s->clipL2, clipL2, sizeof clipL2); memcpy(s->clipTm, clipTm, sizeof clipTm); memcpy(s->clipUla, clipUla, sizeof clipUla); memcpy(s->clipSpr, clipSpr, sizeof clipSpr); s->l2on = l2on; s->clipL2Set = clipL2Set;
  memcpy(s->spr, spr, sizeof spr); memcpy(s->pat, pat, sizeof pat);
  int l2base = reg[0x12] << 14;
  s->l2len = l2base >= RAM_SIZE ? 0 : RAM_SIZE - l2base < L2_LEN ? RAM_SIZE - l2base : L2_LEN;
  if (s->l2len) memcpy(s->l2, ram + l2base, s->l2len);
  memcpy(s->tm, ram + TM_BASE, TM_LEN);
  memcpy(s->ula[0], ram + 5 * 16384, 6912); memcpy(s->ula[1], ram + 7 * 16384, 6912);
  s->border = border; s->shadow = (p7FFD >> 3) & 1; s->frame = dbgFrame; s->timex = pFF;
  if (pFF & 7) memcpy(s->ula1, ram + (s->shadow ? 7 : 5) * 16384 + 0x2000, sizeof s->ula1);
  for (int y = 0; y < NX_H; y++) { int l = (y - 32 + LINES) % LINES; s->r70[y] = lineR70[l]; s->r43[y] = line43[l]; s->r4A[y] = line4A[l]; }
}

static uint32_t out[NX_W * NX_H];
static nx_snap_t *own;
int sprTint;                               // (debug: each sprite drawn in a flat colour by its number, to see where it went)
// (nx_snap_line: the snapshot taken as the frame reaches that line, not at its end; -1, the end, as the original draws)
static nx_snap_t *atLine; static int snapLine = -1;
void nx_snap_line(int l) { snapLine = l; if (l >= 0 && !atLine) atLine = nx_snap_new(); }
void nx_snapshot_taken(nx_snap_t *s) { if (snapLine >= 0) memcpy(s, atLine, sizeof *s); else nx_snapshot(s); }
const uint32_t *nx_render(void) {
  if (!own) own = nx_snap_new();
  nx_snapshot_taken(own);
  nx_render_snap(own, out);
  return out;
}

extern int sprTint;
static int renderSnap(const nx_snap_t *S, uint32_t *out, int wideOk, int yFrom, int yTo);
void nx_render_snap(const nx_snap_t *S, uint32_t *out) { renderSnap(S, out, 0, 0, NX_H); }
int nx_render_snap_wide(const nx_snap_t *S, uint32_t *out) { return renderSnap(S, out, 1, 0, NX_H); }
int nx_render_snap_rows(const nx_snap_t *S, uint32_t *out, int y0, int y1) { return renderSnap(S, out, 1, y0, y1); }
static uint32_t outWide[NX_W2 * NX_H];
const uint32_t *nx_render_wide(int *w) {
  if (!own) own = nx_snap_new();
  nx_snapshot_taken(own);
  *w = renderSnap(own, outWide, 1, 0, NX_H);
  return outWide;
}
// wideOk: when the tilemap's 80 columns or Layer 2's 640x256 are on, the picture 640 across (each pixel of the other
// layers twice), so they show every pixel; otherwise (and always without wideOk, as the original) 320, those two at half
// width. Returns the width drawn.
static int renderSnap(const nx_snap_t *S, uint32_t *out, int wideOk, int yFrom, int yTo) {   // (the rows from yFrom to before yTo: each is on its own)
  // (the same names as the machine's own, so what follows reads as the original's render())
  const uint8_t *reg = S->reg, *spr = S->spr, *pat = S->pat;
  const int *clipL2 = S->clipL2, *clipTm = S->clipTm, l2on = S->l2on;
  const uint16_t (*pal)[256] = S->pal;
  int16_t sprLine[NX_W];
  int l2bank = reg[0x12], sx0 = reg[0x16] | ((reg[0x71] & 1) << 8), sy0 = reg[0x17];
  int order = (reg[0x15] >> 2) & 7, sprOn = reg[0x15] & 1, sprZeroTop = reg[0x15] & 0x40;
  int trans = reg[0x14], sprT = reg[0x4B] & 15, tmT = reg[0x4C] & 15;
  int tmOn = reg[0x6B] & 0x80, tmMap = (((reg[0x6E] & 0x80) ? 7 : 5) << 14) + ((reg[0x6E] & 0x3F) << 8), tmTiles = (((reg[0x6F] & 0x80) ? 7 : 5) << 14) + ((reg[0x6F] & 0x3F) << 8);   // (bit 7: bank 7, not 5)
  int lx1 = clipL2[0], lx2 = clipL2[1], ly1 = clipL2[2], ly2 = clipL2[3];
  int tx1 = clipTm[0], tx2 = clipTm[1], ty1 = clipTm[2], ty2 = clipTm[3];
  // each layer's palette in use: the first or the second (0x43 bits 1-3: ULA, Layer 2, sprites; 0x6B bit 4: tilemap)
  // (0x43's are each row's own, as is the colour behind them)
  const uint16_t *pT = pal[(reg[0x6B] & 0x10) ? 7 : 3];
  int l2mode = (reg[0x70] >> 4) & 3;
  int tmsx = ((reg[0x2F] & 3) << 8) | reg[0x30], tmsy = reg[0x31];
  int ulaOn = !(reg[0x68] & 0x80), ulaSx = reg[0x26], ulaSy = reg[0x27];
  const int *cu = S->clipUla; const uint8_t *um = S->ula[S->shadow];
  // Timex's modes (port 0xFF): the second screen; hi-colour (the bitmap's, an attribute a byte from the second screen);
  // hi-res, 512 across (the columns' bytes from each screen in turn), in one ink and its opposite as paper
  int tmxMode = S->timex & 7, tmxHi = tmxMode & 4, tmxHc = !tmxHi && (tmxMode & 2), tmxS1 = !tmxHi && !tmxHc && (tmxMode & 1);
  const uint8_t *um1 = S->ula1;
  int hw = wideOk && ((tmOn && (reg[0x6B] & 0x40)) || (S->l2on && l2mode == 2) || (ulaOn && tmxHi)) ? 2 : 1;   // (2: 640 across)
  (void)l2bank;      // (Layer 2's bank: the snapshot has its 80K already)
  // the visible sprites, nearest-numbered last when sprite 0 is on top (so they're drawn over the rest)
  // each sprite worked out first: an anchor as itself; a relative sprite (attribute 4 bits 7-6 = 01) from the anchor
  // before it: placed at the anchor plus its offsets, shown only if the anchor is, 4-bit if the anchor is, its pattern
  // and palette added to the anchor's if it says so; a unified one (anchor attribute 4 bit 5) also mirrored, rotated and
  // scaled with the anchor
  struct { int x, y, xs, ys, four, base, xm, ym, rot, po, vis; } rs[128];
  {
    int ax = 0, ay = 0, avis = 0, afour = 0, an7 = 0, apal = 0, aunified = 0, axm = 0, aym = 0, arot = 0, axs = 0, ays = 0;
    for (int n = 0; n < 128; n++) {
      int o = n * 5, a0 = spr[o], a1 = spr[o + 1], a2 = spr[o + 2], a3 = spr[o + 3], a4 = (a3 & 0x40) ? spr[o + 4] : 0;
      if ((a4 >> 6) != 1) {              // an anchor (as the original draws every sprite)
        rs[n].x = a0 | ((a2 & 1) << 8); rs[n].y = a1 | ((a4 & 1) << 8);
        rs[n].xs = (a4 >> 3) & 3; rs[n].ys = (a4 >> 1) & 3;
        rs[n].four = (a3 & 0x40) && (a4 & 0x80);
        rs[n].base = rs[n].four ? ((a3 & 0x3F) << 8) | (a4 & 0x40 ? 128 : 0) : (a3 & 0x3F) << 8;
        rs[n].xm = a2 & 8; rs[n].ym = a2 & 4; rs[n].rot = a2 & 2; rs[n].po = a2 & 0xF0; rs[n].vis = a3 & 0x80;
        ax = rs[n].x; ay = rs[n].y; avis = rs[n].vis; afour = rs[n].four; an7 = ((a3 & 0x3F) << 1) | ((a4 >> 6) & 1);
        apal = a2 & 0xF0; aunified = a4 & 0x20; axm = rs[n].xm; aym = rs[n].ym; arot = rs[n].rot; axs = rs[n].xs; ays = rs[n].ys;
        continue;
      }
      int ox = (int8_t)a0, oy = (int8_t)a1;
      int n7 = ((a3 & 0x3F) << 1) | ((a4 >> 5) & 1);
      if (a4 & 1) n7 = (n7 + (afour ? an7 : an7 & 0x7E)) & 0x7F;      // (pattern relative to the anchor's)
      rs[n].four = afour;
      rs[n].base = afour ? n7 << 7 : (n7 >> 1) << 8;
      rs[n].po = (a2 & 1) ? (apal + (a2 & 0xF0)) & 0xF0 : a2 & 0xF0;   // (palette offset relative to the anchor's)
      rs[n].vis = avis && (a3 & 0x80);
      if (aunified) {
        if (arot) { int t2 = ox; ox = -oy; oy = t2; }
        if (axm) ox = -ox; if (aym) oy = -oy;
        ox <<= axs; oy <<= ays;
        rs[n].xm = (a2 & 8) ^ axm; rs[n].ym = (a2 & 4) ^ aym; rs[n].rot = (a2 & 2) ^ arot; rs[n].xs = axs; rs[n].ys = ays;
      } else {
        rs[n].xm = a2 & 8; rs[n].ym = a2 & 4; rs[n].rot = a2 & 2; rs[n].xs = (a4 >> 3) & 3; rs[n].ys = (a4 >> 1) & 3;
      }
      rs[n].x = (ax + ox) & 0x1FF; rs[n].y = (ay + oy) & 0x1FF;
    }
  }
  int vis[128], nv = 0;
  if (sprOn) for (int n = 0; n < 128; n++) if (rs[n].vis) vis[nv++] = n;
  if (sprZeroTop) for (int i = 0; i < nv / 2; i++) { int tmp = vis[i]; vis[i] = vis[nv - 1 - i]; vis[nv - 1 - i] = tmp; }
  // Layer 2's columns: x -> column in the layer (its scroll), and whether the clip window lets x through
  int l2x0 = lx1 * 2, l2x1 = lx2 * 2 + 1, tmx0 = tx1 * 2, tmx1 = tx2 * 2 + 1;
  // where sprites show: with "over the border" (0x15 bit 1) everywhere, or in the clip window doubled across if bit 5
  // asks; without it, only inside the border, in the clip window (0x19) there
  int sx1 = 0, sx2 = NX_W - 1, sy1 = 0, sy2 = NX_H - 1;
  if (!(reg[0x15] & 2)) { sx1 = S->clipSpr[0] + 32; sx2 = S->clipSpr[1] + 32; sy1 = S->clipSpr[2] + 32; sy2 = S->clipSpr[3] + 32; }
  else if (reg[0x15] & 0x20) { sx1 = S->clipSpr[0] * 2; sx2 = S->clipSpr[1] * 2 + 1; sy1 = S->clipSpr[2]; sy2 = S->clipSpr[3]; }
  int fast = hw == 1 && order < 6 && !sprTint && (l2mode < 2 || !l2on) && !(tmOn && (reg[0x6B] & 0x40)) && !(ulaOn && tmxHi);
  for (int y = yFrom; y < yTo; y++) {
    const int r43 = S->r43[y], r4A = S->r4A[y];
    const uint16_t *pU = pal[(r43 & 2) ? 4 : 0], *pL2 = pal[(r43 & 4) ? 5 : 1], *pS = pal[(r43 & 8) ? 6 : 2];
    const uint32_t fall = rgb[(r4A << 1) | ((r4A >> 1) & 1)];
    const int tmxInk = pU[(S->timex >> 3) & 7], tmxPaper = pU[16 + (~S->timex >> 3 & 7)];
    for (int x = 0; x < NX_W; x++) sprLine[x] = -1;
    for (int i = 0; i < nv && y >= sy1 && y <= sy2; i++) {
      int n = vis[i];
      int x = rs[n].x, sy = rs[n].y;
      // scaling (attribute 4: bits 4-3 across, 2-1 down): each pixel drawn that many times
      int xs = rs[n].xs, ys = rs[n].ys;
      int dyS = (y - sy) & 0x1FF; if (dyS >= 16 << ys) continue;
      int dy = dyS >> ys;
      int four = rs[n].four;
      int xm_ = rs[n].xm, ym_ = rs[n].ym, rotf = rs[n].rot, po = rs[n].po;
      for (int dxS = 0; dxS < 16 << xs; dxS++) {
        int px = (x + dxS) & 0x1FF; if (px >= NX_W || px < sx1 || px > sx2) continue;
        int dx = dxS >> xs;
        int u = xm_ ? 15 - dx : dx, v = ym_ ? 15 - dy : dy;
        if (rotf) { int tt = u; u = v; v = 15 - tt; }
        int ci;
        if (four) {
          int byte = pat[(rs[n].base + v * 8 + (u >> 1)) & 0x3FFF];
          int nib = (u & 1) ? byte & 15 : byte >> 4;
          if (nib == sprT) continue;
          ci = (po | nib) & 0xFF;
        } else {
          int byte = pat[(rs[n].base + v * 16 + u) & 0x3FFF];
          if (byte == reg[0x4B]) continue;
          ci = (byte + po) & 0xFF;
        }
        sprLine[px] = sprTint ? 0x4000 | (n & 7) : pS[ci];
      }
    }
    int l2yOk = l2on && y >= ly1 && y <= ly2, ly = (y + sy0) & 0xFF, l2pal = (S->r70[y] & 0x0F) << 4;
    int tmyOk = tmOn && y >= ty1 && y <= ty2;
    // The usual case (320 across, no blending, nothing odd): a layer's whole row at a time, then the rows put together.
    // The same picture as the general way below, pixel for pixel, in a fraction of the time
    if (fast) {
      int16_t Lr[NX_W], Ur[NX_W], tabL[256]; uint8_t below[NX_W]; int anyL = 0, anyU = 0, anyS = 0;
      if (l2mode == 1 ? l2yOk && l2x0 < NX_W : l2on && y >= 32 && y < 224) {
        for (int i = 0; i < NX_W; i++) Lr[i] = -1;
        for (int i = 0; i < 256; i++) { int c9 = pL2[(i + l2pal) & 0xFF]; tabL[i] = (c9 >> 1) != trans ? c9 : -1; }
        anyL = 1;
        if (l2mode == 1) {
          int x1 = l2x1 < NX_W - 1 ? l2x1 : NX_W - 1, lx = (l2x0 + sx0) % 320;
          for (int x = l2x0; x <= x1; x++) { int li = lx * 256 + ly; if (li < S->l2len) Lr[x] = tabL[S->l2[li]]; if (++lx == 320) lx = 0; }
        } else {
          int py = y - 32, x0 = 0, x1 = 255;
          if (S->clipL2Set) { x0 = lx1; x1 = lx2 < 255 ? lx2 : 255; if (py < ly1 || py > ly2) x1 = -1; }
          int li0 = ((py + sy0) % 192) * 256;
          for (int px = x0; px <= x1; px++) { int li = li0 + ((px + sx0) & 0xFF); if (li < S->l2len) Lr[px + 32] = tabL[S->l2[li]]; }
        }
      }
      if (tmyOk && tmx0 < NX_W) {
        for (int i = 0; i < NX_W; i++) Ur[i] = -1;
        memset(below, 0, sizeof below); anyU = 1;
        int noAttr = reg[0x6B] & 0x20, t512 = reg[0x6B] & 2, text = reg[0x6B] & 8, over = reg[0x6B] & 1, x1 = tmx1 < NX_W - 1 ? tmx1 : NX_W - 1;
        int tx = (tmx0 + tmsx) % 320, ty = (y + tmsy) & 0xFF, rowE = tmMap - TM_BASE + (ty >> 3) * 40 * (noAttr ? 1 : 2);
        for (int x = tmx0; x <= x1; ) {
          int col = tx >> 3, ent = rowE + col * (noAttr ? 1 : 2), tile = S->tm[ent], at = noAttr ? reg[0x6C] : S->tm[ent + 1], bl = 0;
          if (t512) tile |= (at & 1) << 8; else bl = (at & 1) && !over;
          int n = 8 - (tx & 7), u0 = tx & 7; if (n > x1 - x + 1) n = x1 - x + 1;
          if (text) {
            int ti = tmTiles - TM_BASE + tile * 8 + (ty & 7), row8 = ti < TM_LEN ? S->tm[ti] : 0;
            for (int k = 0; k < n; k++) { int c9 = pT[(at & 0xFE) | ((row8 >> (7 - u0 - k)) & 1)]; if ((c9 >> 1) != trans) Ur[x + k] = c9; }
          } else {
            int base = tmTiles - TM_BASE + tile * 32;
            for (int k = 0; k < n; k++) {
              int u = u0 + k, v = ty & 7;
              if (at & 8) u = 7 - u; if (at & 4) v = 7 - v;
              if (at & 2) { int tt = u; u = v; v = 7 - tt; }
              int ti = base + v * 4 + (u >> 1), byte = ti < TM_LEN ? S->tm[ti] : 0, nib = (u & 1) ? byte & 15 : byte >> 4;
              if (nib != tmT) Ur[x + k] = pT[(at & 0xF0) | nib];
            }
          }
          if (bl) memset(below + x, 1, n);
          x += n; tx += n; if (tx >= 320) tx = 0;
        }
      }
      if (ulaOn) {
        if (!anyU) { for (int i = 0; i < NX_W; i++) Ur[i] = -1; anyU = 1; memset(below, 0, sizeof below); }
        int bc = pU[16 + S->border]; if ((bc >> 1) == trans) bc = -1;
        int in = y >= 32 && y < 224, py = y - 32, inY = in && py >= cu[2] && py <= cu[3];
        if (bc >= 0) for (int x = 0; x < NX_W; x++) { if (in && x == 32) x = 288; if (Ur[x] < 0 || below[x]) Ur[x] = bc; }
        if (inY) {
          int uy = (py + ulaSy) % 192, ba = ((uy & 0xC0) << 5) | ((uy & 7) << 8) | ((uy & 0x38) << 2);
          const uint8_t *bm = tmxS1 ? um1 : um, *bits = bm + ba, *ats = tmxHc ? um1 + ba : bm + 0x1800 + (uy >> 3) * 32;
          int x0 = cu[0], x1 = cu[1] < 255 ? cu[1] : 255, last = -1, ink = -1, pap = -1, by = 0;
          for (int px = x0; px <= x1; px++) {
            int ux = (px + ulaSx) & 0xFF, c = ux >> 3;
            if (c != last) {                             // (a new character: its two colours)
              int at = ats[c], br = (at & 0x40) ? 8 : 0; last = c; by = bits[c];
              if ((at & 0x80) && (S->frame & 16)) by ^= 0xFF;
              ink = pU[(at & 7) | br]; pap = pU[16 + (((at >> 3) & 7) | br)];
              if ((ink >> 1) == trans) ink = -1; if ((pap >> 1) == trans) pap = -1;
            }
            int c9 = (by >> (7 - (ux & 7))) & 1 ? ink : pap;
            if (c9 >= 0 && (Ur[px + 32] < 0 || below[px + 32])) Ur[px + 32] = c9;
          }
        }
      }
      anyS = nv > 0;
      // the layers there are, the top one first
      static const uint8_t ORD[6][3] = { { 0, 1, 2 }, { 1, 0, 2 }, { 0, 2, 1 }, { 1, 2, 0 }, { 2, 0, 1 }, { 2, 1, 0 } };
      const int16_t *ly3[3] = { anyS ? sprLine : NULL, anyL ? Lr : NULL, anyU ? Ur : NULL }, *q[3]; int nq = 0;
      for (int k = 0; k < 3; k++) if (ly3[ORD[order][k]]) q[nq++] = ly3[ORD[order][k]];
      uint32_t *row = out + y * NX_W;
      const int16_t *a = q[0], *b = q[1], *c = q[2];
      if (nq == 3) for (int x = 0; x < NX_W; x++) { int cc = a[x]; if (cc < 0) cc = b[x]; if (cc < 0) cc = c[x]; row[x] = cc >= 0 ? rgb[cc] : fall; }
      else if (nq == 2) for (int x = 0; x < NX_W; x++) { int cc = a[x]; if (cc < 0) cc = b[x]; row[x] = cc >= 0 ? rgb[cc] : fall; }
      else if (nq == 1) for (int x = 0; x < NX_W; x++) { int cc = a[x]; row[x] = cc >= 0 ? rgb[cc] : fall; }
      else for (int x = 0; x < NX_W; x++) row[x] = fall;
      continue;
    }
    uint32_t *row = out + y * NX_W * hw;
    for (int x = 0; x < NX_W; x++) for (int hh = 0; hh < hw; hh++) {   // (hh: the right half of a pixel, at 640 across)
      // Layer 2
      int L = -1;
      if (l2mode == 1) {                   // 320x256, 8 bits, by columns
        if (l2yOk && x >= l2x0 && x <= l2x1) {
          int lx = (x + sx0) % 320;
          int li = lx * 256 + ly;
          // (past the end of RAM the original reads undefined, which comes out as no pixel)
          if (li < S->l2len) { int c9 = pL2[(S->l2[li] + l2pal) & 0xFF]; if ((c9 >> 1) != trans) L = c9; }
        }
      } else if (l2mode == 0) {           // 256x192, 8 bits, by rows, inside the border; the clip window in its pixels
        if (l2on && x >= 32 && x < 288 && y >= 32 && y < 224) {
          int px = x - 32, py = y - 32;
          if (!S->clipL2Set || (px >= lx1 && px <= lx2 && py >= ly1 && py <= ly2)) {
            int li = ((py + sy0) % 192) * 256 + ((px + sx0) & 0xFF);
            if (li < S->l2len) { int c9 = pL2[(S->l2[li] + l2pal) & 0xFF]; if ((c9 >> 1) != trans) L = c9; }
          }
        }
      } else {                             // 640x256, 4 bits, by columns: at half width, the left pixel of each pair
        if (l2yOk && x >= l2x0 && x <= l2x1) {
          int li = ((x + sx0) % 320) * 256 + ly;
          if (li < S->l2len) { int c9 = pL2[((hh ? S->l2[li] & 15 : S->l2[li] >> 4) | l2pal) & 0xFF]; if ((c9 >> 1) != trans) L = c9; }
        }
      }
      // the tilemap
      int U = -1, tmBelow = 0;
      if (tmyOk && x >= tmx0 && x <= tmx1) {
        // 40 or 80 columns (80: at half width), attributes or 0x6C's for all, 256 or 512 tiles, scrolled
        int wide = reg[0x6B] & 0x40, noAttr = reg[0x6B] & 0x20, t512 = reg[0x6B] & 2;
        int tx = wide ? (x * 2 + hh + tmsx) % 640 : (x + tmsx) % 320, ty = (y + tmsy) & 0xFF;
        int col = tx >> 3, rw = ty >> 3, ent = tmMap - TM_BASE + (rw * (wide ? 80 : 40) + col) * (noAttr ? 1 : 2);
        int tile = S->tm[ent], at = noAttr ? reg[0x6C] : S->tm[ent + 1];
        if (t512) tile |= (at & 1) << 8; else tmBelow = (at & 1) && !(reg[0x6B] & 1);   // (bit 0: the ULA over this tile)
        int u = tx & 7, v = ty & 7;
        if (reg[0x6B] & 8) {               // text mode: 8 bytes a tile, a bit a pixel; the attribute's bits 7-1 the palette
          int ti = tmTiles - TM_BASE + tile * 8 + v;          // offset; transparent by colour (0x14), as the ULA
          int row8 = ti < TM_LEN ? S->tm[ti] : 0, bit = (row8 >> (7 - u)) & 1;
          if (wide && hw == 1 && bit != ((row8 >> (6 - u)) & 1)) {   // (80 columns at half width: of a differing pair, the ink, the
            int ones = 0; for (int q = row8; q; q &= q - 1) ones++;   //  rarer of the two in the glyph's row: so inverse text
            bit = ones > 4 ? 0 : 1;                          //  reads as well as plain)
          }
          int c9 = pT[(at & 0xFE) | bit];
          if ((c9 >> 1) != trans) U = c9;
        } else {
          if (at & 8) u = 7 - u; if (at & 4) v = 7 - v;
          if (at & 2) { int tt = u; u = v; v = 7 - tt; }
          int ti = tmTiles - TM_BASE + tile * 32 + v * 4 + (u >> 1);
          int byte = ti < TM_LEN ? S->tm[ti] : 0, nib = (u & 1) ? byte & 15 : byte >> 4;
          if (nib != tmT) U = pT[(at & 0xF0) | nib];
        }
      }
      // the ULA: the Spectrum's own screen, inside its border (scrolled, clipped), and the border round it
      int Tm = U, Ula = -1, UlaMix = -1;                // (the tilemap alone, and the ULA alone: modes 6 and 7 blend them)
      if (ulaOn || order >= 6) {
        if (x >= 32 && x < 288 && y >= 32 && y < 224) {
          int px = x - 32, py = y - 32;
          if (px >= cu[0] && px <= cu[1] && py >= cu[2] && py <= cu[3]) {
            int ux = (px + ulaSx) & 0xFF, uy = (py + ulaSy) % 192;
            int ba = ((uy & 0xC0) << 5) | ((uy & 7) << 8) | ((uy & 0x38) << 2);   // (the row's bytes in the bitmap)
            int c9;
            if (tmxHi) {                       // 512 across: the 64 columns' bytes from the two screens in turn
              int hx = ux * 2 + hh, c = hx >> 3, by = (c & 1 ? um1 : um)[ba | (c >> 1)], bit = (by >> (7 - (hx & 7))) & 1;
              if (hw == 1) bit |= (by >> (6 - (hx & 7))) & 1;   // (320 across: a pair a pixel, ink if either is)
              c9 = bit ? tmxInk : tmxPaper;
            } else {
              const uint8_t *bm = tmxS1 ? um1 : um;
              int at = tmxHc ? um1[ba | (ux >> 3)] : bm[0x1800 + (uy >> 3) * 32 + (ux >> 3)];
              int bit = (bm[ba | (ux >> 3)] >> (7 - (ux & 7))) & 1;
              if ((at & 0x80) && (S->frame & 16)) bit ^= 1;
              int br = (at & 0x40) ? 8 : 0; c9 = pU[bit ? (at & 7) | br : 16 + (((at >> 3) & 7) | br)];
            }
            if ((c9 >> 1) != trans) Ula = c9;
          }
        } else { int c9 = pU[16 + S->border]; if ((c9 >> 1) != trans) Ula = c9; }
        if (!ulaOn) { UlaMix = Ula; Ula = -1; } else UlaMix = Ula;   // (the ULA blends even when it isn't shown)
        if (Ula >= 0 && (U < 0 || tmBelow)) U = Ula;     // (the tilemap over the ULA, but where a tile says otherwise)
      }
      int S = sprLine[x];
      int cc;
      switch (order) {
        case 0: cc = S >= 0 ? S : L >= 0 ? L : U; break;      // S L U
        case 1: cc = L >= 0 ? L : S >= 0 ? S : U; break;      // L S U
        case 2: cc = S >= 0 ? S : U >= 0 ? U : L; break;      // S U L
        case 3: cc = L >= 0 ? L : U >= 0 ? U : S; break;      // L U S
        case 4: cc = U >= 0 ? U : S >= 0 ? S : L; break;      // U S L
        case 5: cc = U >= 0 ? U : L >= 0 ? L : S; break;      // U L S
        default: {                         // 6, 7: Layer 2 plus a blend colour (zxnext.vhd), sprites, tilemap or ULA above or below
          int mix, top = -1, bot = -1;
          switch ((reg[0x68] >> 5) & 3) {  // (0x68 bits 6-5: what Layer 2 is blended with)
            case 0: mix = UlaMix; if (Tm >= 0) { if (tmBelow) bot = Tm; else top = Tm; } break;
            case 2: mix = U; break;
            case 3: mix = Tm; if (Ula >= 0) { if (tmBelow) top = Ula; else bot = Ula; } break;
            default: mix = -1; if (tmBelow) { top = Ula; bot = Tm; } else { top = Tm; bot = Ula; } break;
          }
          if (top >= 0) cc = top;
          else if (S >= 0) cc = S;
          else if (bot >= 0) cc = bot;
          else if (L >= 0) {
            int m = mix >= 0 ? mix : 0, ch[3];
            for (int k = 0; k < 3; k++) {
              int v = ((L >> (6 - 3 * k)) & 7) + ((m >> (6 - 3 * k)) & 7);
              if (order == 6) { if (v > 7) v = 7; }
              else if (mix >= 0) v = v <= 4 ? 0 : v >= 12 ? 7 : v - 5;   // (7: minus 5, unless there's nothing to blend)
              ch[k] = v;
            }
            cc = (ch[0] << 6) | (ch[1] << 3) | ch[2];
          } else cc = -1;
          break;
        }
      }
      if (cc >= 0 && (cc & 0x4000)) { static const uint32_t TINT[8] = { 0xFF0B01FB, 0xFF1D01FB, 0xFF2F01FB, 0xFF4101FB, 0xFF5301FB, 0xFF6501FB, 0xFF7701FB, 0xFF8901FB }; row[x * hw + hh] = TINT[cc & 7]; }
      else row[x * hw + hh] = cc >= 0 ? rgb[cc] : fall;
    }
  }
  return NX_W * hw;
}

// ---------- sound: the DACs and the beeper (Atic Atac's samples, played from its NMIs), as set through the frame ----------
static void dacWrite(int mask, uint8_t v) {
  for (int k = 0; k < 4; k++) if (mask & (1 << k)) dac[k] = v;
  dacLevel = (float)((dac[0] + dac[1] + dac[2] + dac[3]) - 512) / 512.0f + (beep ? 0.4f : 0.0f);
  dacUsed = 1;
  if (dacN < DAC_LOG) { dacLog[dacN].t = (int32_t)(t - frameT0); dacLog[dacN].v = dacLevel; dacN++; }
}

// ---------- sound: three AY chips, mixed to mono ----------
#define AY_CLOCK 1750000.0
static const double VOL[16] = { 0, 0.0137, 0.0205, 0.0291, 0.0423, 0.0618, 0.0847, 0.1369, 0.1691, 0.2647, 0.3527, 0.4499, 0.5704, 0.6873, 0.8482, 1 };
// the envelope: a ramp of 16 steps, up (attack) or down; then it holds, repeats, or turns round (register 13's shape)
static void envStep(ay_t *ch) {
  if (ch->eh) return;
  if (++ch->ev <= 15) return;
  int sh = ch->r[13];
  if (!(sh & 8)) { ch->eh = 1; ch->fix = 0; return; }
  if (sh & 1) { ch->eh = 1; ch->fix = (ch->ea ^ ((sh >> 1) & 1)) ? 15 : 0; return; }
  if (sh & 2) ch->ea ^= 1;
  ch->ev = 0;
}
static void ayApply(int j) { ay_t *ch = &ay[ayLog[j].chip]; ch->sr[ayLog[j].reg] = ayLog[j].val; if (ayLog[j].reg == 13) ch->envReset = 1; }
void nx_sound(float *buf, int n, int rate) {
  double stp = AY_CLOCK / 8 / rate;      // tone counters tick at clock/8 (a period is 16 clock ticks: two flips)
  double frameLenA = (double)LINES * LINE_T;
  for (int i = 0; i < n; i++) {
    double s = 0, tsA = i * frameLenA / n;
    while (ayDone < ayN && ayLog[ayDone].t <= tsA) ayApply(ayDone++);
    for (int k = 0; k < 3; k++) {
      ay_t *ch = &ay[k];
      const uint8_t *r = ch->sr;
      if (ch->envReset) { ch->envReset = 0; ch->ec = 0; ch->ev = 0; ch->ea = (r[13] & 4) ? 1 : 0; ch->eh = 0; }
      for (int cn = 0; cn < 3; cn++) {
        int per = (r[cn * 2] | ((r[cn * 2 + 1] & 15) << 8)); if (!per) per = 1;
        ch->tc[cn] += stp; while (ch->tc[cn] >= per) { ch->tc[cn] -= per; ch->to[cn] ^= 1; }
      }
      int np = r[6] & 31; if (!np) np = 1;
      ch->nc += stp / 2; while (ch->nc >= np) { ch->nc -= np; ch->ns = ((ch->ns >> 1) | (((ch->ns ^ (ch->ns >> 3)) & 1) << 16)); ch->no = ch->ns & 1; }
      int ep = r[11] | (r[12] << 8); if (!ep) ep = 1;
      ch->ec += stp / 32;
      while (ch->ec >= ep) { ch->ec -= ep; envStep(ch); }
      int env = ch->eh ? ch->fix : ch->ea ? ch->ev : 15 - ch->ev;
      for (int cn = 0; cn < 3; cn++) {
        int tOff = (r[7] >> cn) & 1, nOff = (r[7] >> (cn + 3)) & 1;
        int on = (ch->to[cn] | tOff) & (ch->no | nOff);
        int v = r[8 + cn] & 0x10 ? env : r[8 + cn] & 15;
        if (on) s += VOL[v];
      }
    }
    buf[i] = (float)(s * 0.3);        // (a beep at volume 12 comes out near half of full)
  }
  while (ayDone < ayN) ayApply(ayDone++);
  if (dacUsed) {                           // the DACs: each sample at its time in the frame just run
    double frameLen = (double)LINES * LINE_T; float lv = dacAtStart; int j = 0;
    for (int i = 0; i < n; i++) {
      double ts = i * frameLen / n;
      while (j < dacN && dacLog[j].t <= ts) lv = dacLog[j++].v;
      buf[i] += lv;
    }
  }
  tapeSound(buf, n, (double)frameT0, (double)LINES * LINE_T);
}

// ---------- a frame ----------
// the copper: which instructions do something, and the time to the next of them, from each place (round the end)
static int copTrivial(int pc, int *cost) {
  int ins = (copper[pc * 2] << 8) | copper[pc * 2 + 1];
  if (!ins) { *cost = 1; return 1; }                                // NOP
  if (!(ins & 0x8000) && ((ins >> 8) & 0x7F) == 0x7F) { *cost = 2; return 1; }   // MOVE to 0x7F (the spare register)
  return 0;
}
static void copRebuild(void) {
  int next = -1, cost = 0;
  for (int pass = 0; pass < 2; pass++)                              // (twice: the second round carries past the end)
    for (int pc = 1023; pc >= 0; pc--) {
      int c;
      if (!copTrivial(pc, &c)) { next = pc; cost = 0; }
      else cost += c;
      copNext[pc] = next; copCost[pc] = next < 0 ? 0 : cost;
    }
  copDirty = 0;
}
// on to the next instruction that does something, from copPC (time copT): -1 if there is none
static void copSchedule(void) {
  if (copDirty) copRebuild();
  if (copNext[copPC] < 0) { copT = INT64_MAX; return; }        // (nothing in it does anything)
  copT += copCost[copPC]; copPC = copNext[copPC];
}
// what the copper does at copT: a MOVE, or a WAIT (met when the line is reached and the beam is that far along it:
// 8 pixels, 32 cycles, a step)
static void copperEvent(void) {
  epoch++;
  int ins = (copper[copPC * 2] << 8) | copper[copPC * 2 + 1];
  if (ins & 0x8000) {
    int v = ins & 0x1FF, hT = ((ins >> 9) & 0x3F) * 32;
    int64_t into = copT - lineStartT;
    if (v == vline() && into >= hT) { copT += 1; copPC = (copPC + 1) & 0x3FF; copSchedule(); }
    else copT = (v == vline()) ? lineStartT + hT : lineStartT + LINE_T;           // (look again then)
    return;
  }
  inCopper = 1; nextreg((ins >> 8) & 0x7F, ins & 0xFF); inCopper = 0;
  copT += 2; copPC = (copPC + 1) & 0x3FF;
  copSchedule();
}
void nx_frame(void) {
  if (sprTiming && (patN || atrN)) fprintf(stderr, "[frame %d] patterns: %d bytes from %04X%s, lines %d-%d; attributes: %d bytes, lines %d-%d\n", dbgFrame, patN, patStart, patVia ? " by DMA" : "", patL0, patL1, atrN, atrL0, atrL1);
  patL0 = atrL0 = -1; patN = atrN = 0;
  mouseFrame();
  if (osMode) vfat_tick();                 // (NextZXOS's second card: written back once it's quiet)
  while (ayDone < ayN) ayApply(ayDone++);
  ayN = ayDone = 0;
  dacAtStart = dacLevel; dacN = 0; frameT0 = t; earHeard = earReads; earReads = 0; tapeI0 = tapeI; tapeEnd0 = tapeEnd; tapeGo0 = tapeGo;   // (the DACs: what this frame sets them to, for nx_sound after it)
  dbgFrame++;
  if (dbg) { static int at = -2; if (at == -2) { const char *e = getenv("NEXRUN_RINGAT"); at = e ? atoi(e) : -1; } if (at >= 0 && dbgFrame == at) { ringFrom = 0; dbgRing(); } }
  { int tm = (reg[3] >> 4) & 7; if (tm == 2 || tm == 3) { frameLines = 311; lineT = 228 * 8; } else { frameLines = 312; lineT = 224 * 8; } }
  for (line = 0; line < LINES; line++) {
    // the frame interrupt on line 248 (unless 0x22 bit 2 turns it off), and the line interrupt (0x22 bit 1, its line
    // in 0x22 bit 0 and 0x23), each for that line; the source picks the vector in the Next's own IM2 mode (0xC0 bit 0)
    int lineInt = (reg[0x22] & 2) ? ((reg[0x22] & 1) << 8) | reg[0x23] : -1;
    if (lineInt >= 0) lineInt = lineInt < LINES ? (lineInt + LINES - reg[0x64]) % LINES : -1;
    if (line == lineInt) { irqWant = 1; irqSource = 0; }
    else if (line == IRQ_LINE && !(reg[0x22] & 4)) { irqWant = 1; irqSource = 11; }
    else if (line == IRQ_LINE + 1 || line == lineInt + 1) irqWant = 0;
    line43[line] = reg[0x43]; line4A[line] = reg[0x4A];
    if (line == snapLine) nx_snapshot(atLine);
    if (copMode == 3 && line == 0) { copPC = 0; copT = lineAt; copSchedule(); }   // (mode 3: from the start each frame)
    if (piQIn != piQOut) piRegs();
    uartRun();
    z80_run(LINE_T);
    lineR70[line] = reg[0x70];           // (as the line ends: what it was drawn with, near enough)
  }
}

// ---------- input ----------
// the Spectrum's keys, by name: [half-row 0-7 (FE FD FB F7 EF DF BF 7F), bit]
static const struct { const char *name; int row, bit; } KEYS[] = {
  { "caps", 0, 0 }, { "z", 0, 1 }, { "x", 0, 2 }, { "c", 0, 3 }, { "v", 0, 4 },
  { "a", 1, 0 }, { "s", 1, 1 }, { "d", 1, 2 }, { "f", 1, 3 }, { "g", 1, 4 },
  { "q", 2, 0 }, { "w", 2, 1 }, { "e", 2, 2 }, { "r", 2, 3 }, { "t", 2, 4 },
  { "1", 3, 0 }, { "2", 3, 1 }, { "3", 3, 2 }, { "4", 3, 3 }, { "5", 3, 4 },
  { "0", 4, 0 }, { "9", 4, 1 }, { "8", 4, 2 }, { "7", 4, 3 }, { "6", 4, 4 },
  { "p", 5, 0 }, { "o", 5, 1 }, { "i", 5, 2 }, { "u", 5, 3 }, { "y", 5, 4 },
  { "enter", 6, 0 }, { "l", 6, 1 }, { "k", 6, 2 }, { "j", 6, 3 }, { "h", 6, 4 },
  { "space", 7, 0 }, { "symbol", 7, 1 }, { "m", 7, 2 }, { "n", 7, 3 }, { "b", 7, 4 },
};
#define NKEYS ((int)(sizeof KEYS / sizeof KEYS[0]))
int nx_key_index(const char *name) { for (int i = 0; i < NKEYS; i++) if (!strcmp(KEYS[i].name, name)) return i; return -1; }
const char *nx_key_name(int i) { return i >= 0 && i < NKEYS ? KEYS[i].name : NULL; }
// a character as the Spectrum's keys type it: capitals with CAPS SHIFT, punctuation with SYMBOL SHIFT ('\n' ENTER)
int nx_char_keys(int ch, int *mod, int *key) {
  static const char *SYM = "\"p=l+k-j*b/v;o:z<r>t(8)9$4,n.m!1@2#3%5&6'7_0?c^h[y]u{f}g|s~a\\d";
  char n[2] = { 0, 0 }; *mod = -1; *key = -1;
  if (ch == '\n') { *key = nx_key_index("enter"); return 0; }
  if (ch == ' ') { *key = nx_key_index("space"); return 0; }
  if (ch >= 'A' && ch <= 'Z') { *mod = nx_key_index("caps"); ch += 32; }
  if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) { n[0] = (char)ch; *key = nx_key_index(n); return 0; }
  for (const char *s = SYM; *s; s += 2) if (*s == ch) { *mod = nx_key_index("symbol"); n[0] = s[1]; *key = nx_key_index(n); return 0; }
  return -1;
}
void nx_key(int i, int down) {
  if (i < 0 || i >= NKEYS) return;
  if (down) keys[KEYS[i].row] &= ~(1 << KEYS[i].bit); else keys[KEYS[i].row] |= 1 << KEYS[i].bit;
}
void nx_joy(int bits, int down) { if (down) joy |= bits; else joy &= ~bits; }
void nx_mouse_move(int dx, int dy) { mouseX = (mouseX + dx) & 0xFF; mouseY = (mouseY + dy) & 0xFF; }
void nx_mouse_button(int bit, int down) { if (down) mouseB &= ~bit; else mouseB |= bit; }
void nx_mouse_rel(double dx, double dy) { mAccX += dx; mAccY += dy; }
void nx_mouse_press(int bit, int down) {
  for (int k = 0; k < 3; k++) if (bit & (1 << k)) { mUsed |= 1 << k; if (down) { mWant |= 1 << k; mHold[k] = 3; } else mWant &= ~(1 << k); }
}
static void mouseFrame(void) {           // (each frame: the real mouse into the Kempston's counters and buttons)
  int dx = (int)mAccX, dy = (int)mAccY;
  if (dx > 127) dx = 127; if (dx < -127) dx = -127; if (dy > 127) dy = 127; if (dy < -127) dy = -127;
  mAccX -= dx; mAccY -= dy;
  mouseX = (mouseX + dx) & 0xFF; mouseY = (mouseY - dy) & 0xFF;   // (the Kempston's y counts up the way)
  for (int k = 0; k < 3; k++) {
    if (!(mUsed & (1 << k))) continue;
    if ((mWant & (1 << k)) || mHold[k] > 0) { mouseB &= ~(1 << k); if (mHold[k] > 0) mHold[k]--; }
    else mouseB |= 1 << k;
  }
}
uint8_t nx_rd(uint16_t addr) { return rd(addr); }
void nx_wr(uint16_t addr, uint8_t v) { wr(addr, v); }
void nx_set_speed(int s) { cpuForce = s >= 0 && s <= 3 ? s : -1; cpuShiftUpdate(); }   // -1: as the program says (nextreg 0x07)
int nx_speed(void) { return cpuSpeed(); }
uint8_t nx_reg(int r) { return nextreg_rd(r & 0xFF); }
void nx_dump_divmmc(const char *path) { FILE *fp = fopen(path, "wb"); if (fp) { fwrite(divRam, 1, sizeof divRam, fp); fclose(fp); } }
void nx_dump_mem(FILE *f) { fprintf(f, "[frame %d] MMU %02X %02X %02X %02X %02X %02X %02X %02X, E3=%02X, DivMMC NMI paging %d, 0x123B=%02X, 7FFD=%02X\n", dbgFrame, mmu[0], mmu[1], mmu[2], mmu[3], mmu[4], mmu[5], mmu[6], mmu[7], divE3, divAuto, l2port, p7FFD); }
void nx_dump_copper(FILE *f) {
  fprintf(f, "[frame %d] copper mode %d, at %d:", dbgFrame, copMode, copPC);
  int shown = 0;                            // (the instructions that do something, numbered; NOPs left out)
  for (int i = 0; i < 1024 && shown < 120; i++) {
    int ins = (copper[i * 2] << 8) | copper[i * 2 + 1];
    if (!ins || ins == 0x7F00) continue;      // (MOVE 7F,00: a write to the spare register, to pass time)
    shown++;
    if (ins & 0x8000) fprintf(f, " %d:W%d,%d", i, ins & 0x1FF, (ins >> 9) & 0x3F); else fprintf(f, " %d:M%02X=%02X", i, (ins >> 8) & 0x7F, ins & 0xFF);
  }
  fputc(10, f);
}
void nx_dump_sprites(FILE *f) {
  fprintf(f, "[frame %d] sprites (0x15=%02X):", dbgFrame, reg[0x15]);
  for (int n = 0; n < 128; n++) {
    const uint8_t *o = spr + n * 5;
    if (!(o[3] & 0x80) && !((o[3] & 0x40) && (o[4] >> 6) == 1)) continue;
    fprintf(f, " #%d:%02X %02X %02X %02X %02X%s", n, o[0], o[1], o[2], o[3], (o[3] & 0x40) ? o[4] : 0, ((o[3] & 0x40) && (o[4] >> 6) == 1) ? "(rel)" : "");
  }
  fputc(10, f);
}
void nx_get_regs(nx_regs_t *r) {
  r->a = a; r->f = f; r->b = b; r->c = c; r->d = d; r->e = e; r->h = h; r->l = l;
  r->ix = ix; r->iy = iy; r->sp = sp; r->pc = pc; r->i = ir; r->im = im; r->iff1 = iff1;
}
