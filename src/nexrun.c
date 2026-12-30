// nexrun: nextcore with no window, for testing and timing it.
//   nexrun trace game.nex "steps"         a line a frame: its number, the registers, and CRCs of the picture and of
//                                         the frame's sound (882 samples at 44100 Hz), to compare one build
//                                         with another
//   nexrun shot game.nex out_dir "steps"  run it and save screenshots (out_dir/name.ppm)
//   nexrun bench game.nex frames          how fast it runs: frames a second, with and without drawing and sound
// Steps, comma separated: a number runs that many frames, "s:name" saves a screenshot, "k:key"
// taps a key (held 6 frames, then 6 more), "K:key" holds it, "U:key" lets it go.
#include "nextcore.h"
#include "nextpi.h"
#include "pishell.h"
#include "esp.h"
#include "vfat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint32_t crcT[256];
static uint32_t crc32(const void *p, size_t n) {
  if (!crcT[1]) for (uint32_t k = 0; k < 256; k++) { uint32_t c = k; for (int j = 0; j < 8; j++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; crcT[k] = c; }
  uint32_t c = 0xFFFFFFFFu; const uint8_t *b = p;
  for (size_t i = 0; i < n; i++) c = crcT[(c ^ b[i]) & 0xFF] ^ (c >> 8);
  return c ^ 0xFFFFFFFFu;
}

static uint8_t *readAll(const char *path, size_t *len) {
  FILE *fp = fopen(path, "rb"); if (!fp) { fprintf(stderr, "nexrun: can't open %s\n", path); exit(1); }
  fseek(fp, 0, SEEK_END); long n = ftell(fp); fseek(fp, 0, SEEK_SET);
  uint8_t *d = malloc(n); *len = fread(d, 1, n, fp); fclose(fp); return d;
}

static int tracing, frameNo;
static FILE *wav; static long wavN;       // ("w:file.wav": the sound from then on, 44.1 kHz mono 16-bit, to the end)
static void wavEnd(void) {
  if (!wav) return;
  uint32_t data = (uint32_t)wavN * 2, riff = 36 + data;
  uint8_t h[44] = { 0x52,0x49,0x46,0x46, 0,0,0,0, 0x57,0x41,0x56,0x45, 0x66,0x6D,0x74,0x20, 16,0,0,0, 1,0, 1,0,
                    0x44,0xAC,0,0, 0x88,0x58,1,0, 2,0, 16,0, 0x64,0x61,0x74,0x61, 0,0,0,0 };
  for (int i = 0; i < 4; i++) { h[4 + i] = (riff >> (8 * i)) & 0xFF; h[40 + i] = (data >> (8 * i)) & 0xFF; }
  fseek(wav, 0, SEEK_SET); fwrite(h, 1, 44, wav); fclose(wav); wav = NULL;
}
static char outDir[512];
static int pi;                             // (the Pi's program is running: a frame each 1/50 s, as it goes by the clock)
static double now(void);
static void piLog(const char *l) { fprintf(stderr, "[frame %d] %s\n", frameNo, l); }
static void oneFrame(void) {
  if (pi == 1 || (pi == 2 && pi_alive()) || esp_online()) { static double due; double n = now(); if (due < n - 0.1) due = n; while (now() < due) { struct timespec ts = { 0, 500000 }; nanosleep(&ts, NULL); } due += 0.02; }
  nx_frame(); frameNo++;
  static float snd[882];
  if (wav) {
    nx_sound(snd, 882, 44100); if (pi) pi_sound(snd, 882, 44100);
    for (int i = 0; i < 882; i++) { float v = snd[i] * 0.7f; if (v > 1) v = 1; if (v < -1) v = -1; int16_t q = (int16_t)(v * 32767); fwrite(&q, 2, 1, wav); }
    wavN += 882;
  }
  if (!tracing) return;
  if (!wav) nx_sound(snd, 882, 44100);
  const uint32_t *px = nx_render();
  nx_regs_t r; nx_get_regs(&r);
  printf("%d pc=%04X sp=%04X af=%02X%02X bc=%02X%02X de=%02X%02X hl=%02X%02X ix=%04X iy=%04X pix=%08X snd=%08X\n",
         frameNo, r.pc, r.sp, r.a, r.f, r.b, r.c, r.d, r.e, r.h, r.l, r.ix, r.iy,
         crc32(px, NX_W * NX_H * 4), crc32(snd, sizeof snd));
}
static void run(int n) { for (int i = 0; i < n; i++) oneFrame(); }

static void savePpm(const char *name) {
  char path[700]; snprintf(path, sizeof path, "%s/%s.ppm", outDir, name);
  FILE *fp = fopen(path, "wb"); if (!fp) { fprintf(stderr, "nexrun: can't write %s\n", path); return; }
  // (NEXRUN_WIDE=1: as the players draw, 640 across when the tilemap's 80 columns or Layer 2's 640x256 are on)
  int w = NX_W; const char *wide = getenv("NEXRUN_WIDE");
  const uint32_t *px = wide && *wide == '1' ? nx_render_wide(&w) : nx_render();
  fprintf(fp, "P6\n%d %d\n255\n", w, NX_H);
  for (int i = 0; i < w * NX_H; i++) { uint8_t rgbb[3] = { px[i] & 0xFF, (px[i] >> 8) & 0xFF, (px[i] >> 16) & 0xFF }; fwrite(rgbb, 1, 3, fp); }
  fclose(fp);
  fprintf(stderr, "%s\n", path);
}

static void steps(const char *s) {
  char buf[4096]; snprintf(buf, sizeof buf, "%s", s);
  for (char *st = strtok(buf, ","); st; st = strtok(NULL, ",")) {
    if (st[0] >= '0' && st[0] <= '9') { run(atoi(st)); continue; }
    char op = st[0]; const char *k = st + 2;
    if (op == 's') { savePpm(k); continue; }
    if (op == 'w') { wavEnd(); wav = fopen(k, "wb"); if (wav) { static const uint8_t z[44]; fwrite(z, 1, 44, wav); atexit(wavEnd); } wavN = 0; continue; }
    if (op == 'J' || op == 'N') {                        // "J:right" holds the joystick that way, "N:right" lets go
      int bit = !strcmp(k, "fire") ? NX_JOY_FIRE : !strcmp(k, "up") ? NX_JOY_UP : !strcmp(k, "down") ? NX_JOY_DOWN : !strcmp(k, "left") ? NX_JOY_LEFT : NX_JOY_RIGHT;
      nx_joy(bit, op == 'J'); continue;
    }
    if (op == 'A') { nx_tape_sound(atoi(k)); continue; }   // "A:1": the Pi's tape heard (as nexplay's F9)
    if (op == 'p') { nx_dump_sprites(stderr); continue; }
    if (op == 'g') { nx_dump_mem(stderr); continue; }   // "g:": the paging now
    if (op == 'v') { nx_dump_divmmc(k); continue; }   // "v:file.bin": DivMMC's 128K
    if (op == 'c') { nx_dump_copper(stderr); continue; }   // "c:": the copper's program (to stderr)
    if (op == 'd') {                                     // "d:file.bin": the 64K the CPU sees now, to a file
      FILE *fp = fopen(k, "wb"); if (!fp) { fprintf(stderr, "nexrun: can't write %s\n", k); exit(1); }
      for (int ad = 0; ad < 65536; ad++) fputc(nx_rd((uint16_t)ad), fp);
      fclose(fp); fprintf(stderr, "[frame %d] memory to %s\n", frameNo, k); continue;
    }   // "p:": the visible sprites' attributes (to stderr)
    if (op == 'j') { int bit = !strcmp(k, "fire") ? NX_JOY_FIRE : !strcmp(k, "up") ? NX_JOY_UP : !strcmp(k, "down") ? NX_JOY_DOWN : !strcmp(k, "left") ? NX_JOY_LEFT : NX_JOY_RIGHT;
      nx_joy(bit, 1); run(6); nx_joy(bit, 0); run(6); continue; }               // "j:fire": tap the Kempston joystick
    if (op == 't') { nx_trace(atol(k)); continue; }      // "t:500": print the next 500 instructions (to stderr)
    if (op == 'T') {                                     // "T:10 PRINT 1\n": typed (as nexplay's "type": \n ENTER, \c a comma)
      for (const char *q = k; *q; q++) {
        int ch = (unsigned char)*q;
        if (q[0] == '\\' && q[1] == 'n') { ch = '\n'; q++; } else if (q[0] == '\\' && q[1] == 'c') { ch = ','; q++; }
        int md, ky; if (nx_char_keys(ch, &md, &ky)) { fprintf(stderr, "nexrun: can't type '%c'\n", ch); continue; }
        if (md >= 0) nx_key(md, 1);
        nx_key(ky, 1); run(4); nx_key(ky, 0); if (md >= 0) nx_key(md, 0); run(ch == '\n' ? 36 : 4);
      }
      continue;
    }      // "t:500": print the next 500 instructions (to stderr)
    if (op == 'r') { nx_regs_t g; nx_get_regs(&g); fprintf(stderr, "[frame %d] pc=%04X sp=%04X I=%02X IM%d iff1=%d\n", frameNo, g.pc, g.sp, g.i, g.im, g.iff1); continue; }   // "r:": the CPU's state
    if (op == 'M') { double mx = atof(k), my = 0; const char *sl = strchr(k, '/'); if (sl) my = atof(sl + 1); nx_mouse_rel(mx, my); continue; }   // "M:10/-5": the mouse moved (Next pixels)
    if (op == 'B' || op == 'R') { nx_mouse_press(atoi(k), op == 'B'); continue; }   // "B:2" press, "R:2" let go (2 left, 1 right, 4 middle)
    if (op == 'n') {                                     // "n:12": a nextreg (to stderr)
      int rg = (int)strtoul(k, NULL, 16); fprintf(stderr, "[frame %d] nextreg %02X = %02X\n", frameNo, rg, nx_reg(rg)); continue;
    }
    if (op == 'P') {                                     // "P:F93F=1F": write a byte there (testing a game's states)
      unsigned ad = (unsigned)strtoul(k, NULL, 16), v = 0; const char *eq = strchr(k, '='); if (eq) v = (unsigned)strtoul(eq + 1, NULL, 16);
      nx_wr((uint16_t)ad, (uint8_t)v); continue;
    }
    if (op == 'm') {                                     // "m:F994": print 8 bytes of memory there (to stderr)
      unsigned ad = (unsigned)strtoul(k, NULL, 16);
      fprintf(stderr, "[frame %d] %04X:", frameNo, ad); for (int i = 0; i < 8; i++) fprintf(stderr, " %02X", nx_rd((ad + i) & 0xFFFF)); fprintf(stderr, "\n");
      continue;
    }
    int ki = nx_key_index(k);
    if (ki < 0) { fprintf(stderr, "nexrun: no key \"%s\"\n", k); exit(1); }
    if (op == 'k') { nx_key(ki, 1); run(6); nx_key(ki, 0); run(6); }
    else if (op == 'K') nx_key(ki, 1);
    else if (op == 'U') nx_key(ki, 0);
  }
}

static double now(void) { struct timespec ts; timespec_get(&ts, TIME_UTC); return ts.tv_sec + ts.tv_nsec / 1e9; }

int main(int argc, char **argv) {
  pi_aplay_main(argc, argv);
  if (argc < 4) {
    fprintf(stderr, "nexrun trace game.nex \"steps\" | nexrun shot game.nex out_dir \"steps\" | nexrun bench game.nex frames\n");
    return 1;
  }
  size_t len; uint8_t *nex = readAll(argv[2], &len);
  { extern int sprTint; sprTint = getenv("NEXRUN_SPRTINT") != NULL; }
  { extern int sprTiming; sprTiming = getenv("NEXRUN_SPRTIMING") != NULL; }   // (when patterns and attributes are written)   // (each sprite a flat colour by number)
  if (getenv("NEXRUN_SNAPLINE")) nx_snap_line(atoi(getenv("NEXRUN_SNAPLINE")));   // (the picture from that line)
  if (getenv("NEXRUN_DEBUG")) nx_debug(stderr);      // (what the game uses that isn't emulated, to stderr)
  { extern int idleOff; if (getenv("NEXRUN_NOIDLE")) idleOff = 1; }   // (testing: no skipping of waiting loops)
  if (getenv("NEXRUN_SPEED")) nx_set_speed(atoi(getenv("NEXRUN_SPEED")));   // (0 3.5 MHz ... 3 28 MHz: forced)
  if (getenv("NEXRUN_ROM") && nx_load_rom(getenv("NEXRUN_ROM"))) fprintf(stderr, "nexrun: can't read the ROM %s\n", getenv("NEXRUN_ROM"));   // (enNextZX.rom)
  if (getenv("NEXRUN_PCTRACE")) nx_trace(atol(getenv("NEXRUN_PCTRACE")));   // (its first n instructions, to stderr)
  // (with NEXRUN_DEBUG, the core reads two more: NEXRUN_RING=frame prints the last 32768 instructions, registers and
  // paging at the first port nothing answers, or the stack found in the ROM, from that frame on; NEXRUN_RINGAT=frame
  // prints them as that frame starts)
  // (trace: from memory, as the original does; the rest: from the file, with the game's own files beside it)
  // (NEXRUN_FILE=1: trace from the file too, for a game that needs its files or NextZXOS)
  // boot: NextZXOS from its ROMs (NEXRUN_ROM=enNextZX.rom), "nexrun boot enNxtmmc.rom card.img out_dir steps";
  // NEXRUN_SDWRITE=1 writes to the image (else NextZXOS's writes are dropped); NEXRUN_SD2=folder: the second card (NEXRUN_SD2WRITE=1: written back to)
  char piRam[600]; { const char *tmp = getenv("TEMP"); snprintf(piRam, sizeof piRam, "%s/nexplay-pi/ram", tmp ? tmp : "/tmp"); }   // (NEXRUN_PISHELL=1: the Pi's shell, pishell.c)
  if (!strcmp(argv[1], "boot")) {
    if (argc < 6) return 1;
    int r = nx_boot_os(argv[2], argv[3], getenv("NEXRUN_SDWRITE") != NULL, getenv("NEXRUN_SD2"));
    if (getenv("NEXRUN_SD2WRITE")) vfat_set_writeback(1);
    if (r) { fprintf(stderr, "nexrun: NextZXOS didn't start (%d: %s)\n", r, r == -1 ? "NEXRUN_ROM=enNextZX.rom first" : r == -2 ? "the DivMMC ROM" : "the card's image"); return 1; }
    if (!getenv("NEXRUN_NOWIFI")) { esp_start(piLog); atexit(esp_stop); }
    if (getenv("NEXRUN_PISHELL")) { pish_start(piRam, NULL, piLog); atexit(pish_stop); pi = 2; }
    snprintf(outDir, sizeof outDir, "%s", argv[4]); steps(argv[5]); return 0;
  }
  int bad = strcmp(argv[1], "trace") || getenv("NEXRUN_FILE") ? nx_load_file(argv[2], NULL) : nx_load(nex, len, NULL);
  if (bad) { fprintf(stderr, "nexrun: %s isn't a .nex\n", argv[2]); return 1; }
  if (!getenv("NEXRUN_NOWIFI")) { esp_start(piLog); atexit(esp_stop); }   // (the ESP-01, on this machine's network; NEXRUN_NOWIFI=1: none)
  // (NEXRUN_PI=program: the Raspberry Pi's, run with "spiserve", on Linux)
  if (getenv("NEXRUN_PI")) { pi = !pi_start(getenv("NEXRUN_PI"), "spiserve", piLog); atexit(pi_stop); }
  if (getenv("NEXRUN_PISHELL")) { pish_start(piRam, NULL, piLog); atexit(pish_stop); pi = 2; }
  if (!strcmp(argv[1], "trace")) { tracing = 1; steps(argv[3]); return 0; }
  if (!strcmp(argv[1], "shot")) { if (argc < 5) return 1; snprintf(outDir, sizeof outDir, "%s", argv[3]); steps(argv[4]); return 0; }
  if (!strcmp(argv[1], "bench")) {
    int n = atoi(argv[3]); static float snd[441];
    double t0 = now(); for (int i = 0; i < n; i++) nx_frame(); double t1 = now();
    if (argc > 4 && !strcmp(argv[4], "quick")) { printf("emulation only: %d frames in %.2f s = %.1f frames/s (%.0f%% of real time)\n", n, t1 - t0, n / (t1 - t0), 100.0 * n / 50 / (t1 - t0)); return 0; }   // ("bench game 500 quick": that alone)
    for (int i = 0; i < n; i++) { nx_frame(); nx_render(); nx_sound(snd, 441, 22050); } double t2 = now();
    printf("emulation only: %d frames in %.2f s = %.1f frames/s (%.0f%% of real time)\n", n, t1 - t0, n / (t1 - t0), 100.0 * n / 50 / (t1 - t0));
    printf("with picture and sound: %d frames in %.2f s = %.1f frames/s (%.0f%% of real time)\n", n, t2 - t1, n / (t2 - t1), 100.0 * n / 50 / (t2 - t1));
    // the main thread's part when the picture is drawn on another (nexplay's default): the frame, the copy, the sound
    nx_snap_t *sn = nx_snap_new(); static uint32_t px[NX_W * NX_H];
    double t3 = now(); for (int i = 0; i < n; i++) { nx_frame(); nx_snapshot(sn); nx_sound(snd, 441, 22050); } double t4 = now();
    for (int i = 0; i < n; i++) nx_render_snap(sn, px); double t5 = now();
    printf("main thread with drawing elsewhere: %.1f frames/s (%.0f%% of real time); drawing thread: %.1f pictures/s\n",
           n / (t4 - t3), 100.0 * n / 50 / (t4 - t3), n / (t5 - t4));
    return 0;
  }
  fprintf(stderr, "nexrun: no command \"%s\"\n", argv[1]); return 1;
}
