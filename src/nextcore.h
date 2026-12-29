// nextcore: a ZX Spectrum Next in C, for running a .nex on small machines (THESpectrum first of all). It began as a
// line for line port of a JavaScript emulator ("the original" in the comments). One machine per process.
//   nx_load(nex, len, savedir); then each 1/50 s: nx_frame(); nx_sound(buf, n, rate); nx_render() -> 320x256 pixels,
//   0xAABBGGRR (SDL_PIXELFORMAT_ABGR8888). Keys by name (nx_key_index("space")), the Kempston joystick by JOY_* bits.
#ifndef NEXTCORE_H
#define NEXTCORE_H
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

#define NX_W 320
#define NX_H 256
#define NX_W2 640                                    // (the widest picture: nx_render_wide)

// the Kempston joystick's bits (1: held)
enum { NX_JOY_RIGHT = 1, NX_JOY_LEFT = 2, NX_JOY_DOWN = 4, NX_JOY_UP = 8, NX_JOY_FIRE = 16 };

// load a .nex (0 on success). savedir: where esxDOS's files (the game's saves) are kept; NULL for none (kept in memory)
int nx_load(const uint8_t *nex, size_t len, const char *savedir);
// the same from a file, for real games: their files are the real ones, from the .nex's folder (./DATA/X.BIN), and
// a .nex that asks to be kept open (to stream its data, as Atic Atac's 111 MB) is
int nx_load_file(const char *path, const char *savedir);
// NextZXOS (after nx_load_rom of enNextZX.rom): 0 if started. writable: NextZXOS's writes go to the image (else they're
// dropped). folder (or NULL): a folder as its second SD card; what NextZXOS writes to it is kept in memory, and if
// writable, new and changed files are written to the folder too (vfat.c)
int nx_boot_os(const char *mmcRom, const char *image, int writable, const char *folder);
int nx_load_rom(const char *path);                   // the ROMs (enNextZX.rom, or a 48K ROM), before nx_load: 0 if read
void nx_frame(void);                                 // one frame: 312 lines, the frame interrupt on line 248
const uint32_t *nx_render(void);                     // the picture as the frame left it

// The picture on another thread: nx_snapshot copies what drawing needs (the registers, palettes, sprites, patterns,
// and the RAM that Layer 2 and the tilemap show: about 130K), quickly, on the emulation's thread; nx_render_snap then
// draws from that copy alone, on any thread, while the emulation goes on. (nx_render is the two together.)
typedef struct nx_snap nx_snap_t;
nx_snap_t *nx_snap_new(void);
void nx_snapshot(nx_snap_t *s);
void nx_render_snap(const nx_snap_t *s, uint32_t *out);      // out: NX_W * NX_H pixels
// the same, but 640 across when the tilemap's 80 columns or Layer 2's 640x256 are on (out: NX_W2 * NX_H): the width
int nx_render_snap_wide(const nx_snap_t *s, uint32_t *out);
int nx_render_snap_rows(const nx_snap_t *s, uint32_t *out, int y0, int y1);   // the same, rows y0 to y1 - 1 alone: several threads can share a picture
// Counts up as a game's files are written (its saves, NextZXOS's card): the player has them put on the disk soon after
extern volatile unsigned nx_wrote;
const uint32_t *nx_render_wide(int *w);              // nx_render so: *w the width (320 or 640)
// when to take the picture: at line l of each frame (248, as the frame interrupt comes: what the screen showed before
// the game changes it for the next), or -1 at the frame's end (as the original). nx_snapshot_taken gives it (or one now).
void nx_snap_line(int l);
void nx_snapshot_taken(nx_snap_t *s);
void nx_sound(float *buf, int n, int rate);          // the next n samples of the three AY chips, mixed to mono
int nx_key_index(const char *name);                  // a key's number by its name, -1 if none
const char *nx_key_name(int i);                      // and back (NULL past the last)
int nx_char_keys(int ch, int *mod, int *key);        // a character's keys (mod: CAPS or SYMBOL SHIFT, -1 none): -1 if none
void nx_key(int index, int down);
void nx_joy(int bits, int down);
void nx_mouse_move(int dx, int dy);                  // the Kempston mouse's counters
void nx_mouse_button(int bit, int down);             // its buttons' bits: 1 right, 2 left, 4 middle
// A real mouse, for the players: movement in the Next's own pixels (320 across, y down), taken into the counters at
// most 127 a frame (the game looks once a frame); a press held 3 frames at least, so a quick click isn't missed
void nx_mouse_rel(double dx, double dy);
void nx_mouse_press(int bit, int down);
void nx_wr(uint16_t addr, uint8_t v);                 // (and a byte written so: for testing a game's states)
uint8_t nx_rd(uint16_t addr);                        // memory through the MMU (for tests and a game's pointer)
void nx_set_speed(int speed);                        // force the CPU's speed: 0 3.5 MHz, 1 7, 2 14, 3 28; -1 as the program sets it
int nx_speed(void);                                  // the speed in force (0-3)
uint8_t nx_reg(int r);                               // (a nextreg, as a read of it gives: for tests)
// The Raspberry Pi's end of the Next (nextpi.c runs its programs). nx_spi_slave: a transaction as the Pi's SPI makes it
// (the KS2's and KS3's pi_debug_control: memory and nextregs), from any thread. nx_pi_line: a line the program sent the
// Pi's shell down the UART, if there's one (call it from the emulation's thread)
void nx_spi_slave(const uint8_t *tx, uint8_t *rx, size_t n);
int nx_pi_line(char *out, size_t n);
// What's on UART 0, the ESP-01's (esp.c is one; NULL: nothing, as nx_load leaves it). put: a byte from the program; get:
// the next one for it, or -1; speed: the baud rate it has now; tick: each millisecond of the Next's time; restart: its
// reset line was let go. All called as the emulation runs, on its thread.
typedef struct { void (*put)(uint8_t c); int (*get)(void); int (*speed)(void); void (*tick)(void); void (*restart)(void); } nx_wifi_t;
void nx_wifi(const nx_wifi_t *dev);
// A tape, played by the Pi into the Next's EAR (nextreg 0xA2 bit 0 joins them): the signal, as tape_signal gives it (tape.h;
// the core frees it), and how many of its T-states go by in one of 3.5 MHz's. It starts when a program listens (port 0xFE
// read over and over). NULL: stopped. nx_tape_on: is it going, and was it listened to in the last frame?
void nx_tape(uint32_t *signal, size_t n, double speed);
int nx_tape_on(void);
void nx_tape_sound(int on);                          // is the tape heard, in nx_sound? (off until asked)
void nx_pi_uart(const nx_wifi_t *dev);                // the same for UART 1, the Pi's (pishell.c): then nx_pi_line gets nothing
// a log of the first time a game uses something not emulated (a port, a Next register, an esxDOS call, the ROM);
// NULL to stop. Call before nx_load to see the .nex's header too.
void nx_debug(FILE *f);
void nx_trace(long n);                               // print the next n instructions (to the debug log, or stderr)

// for tests: the registers
typedef struct { uint8_t a, f, b, c, d, e, h, l; uint16_t ix, iy, sp, pc; uint8_t i, im, iff1; } nx_regs_t;
void nx_get_regs(nx_regs_t *r);
void nx_dump_sprites(FILE *f);
void nx_dump_copper(FILE *f);
void nx_dump_mem(FILE *f);                           // the memory paging: MMU slots, DivMMC, Layer 2 mapping
void nx_dump_divmmc(const char *path);                // DivMMC's 128K, to a file                        // its mode, where it is, its first 64 instructions                       // the visible sprites' five attribute bytes, for tests
#endif
