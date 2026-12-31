// nexplay: plays a .nex full screen with SDL2 (nextcore underneath), for THESpectrum and other small Linux
// boxes, and Windows. SDL2 is opened at run time (dlopen) from the system's own libSDL2-2.0.so.0, so the program needs nothing of
// its own beyond libc, and only SDL 2.0.0's calls are used.
//   nexplay [options] game.nex      play it; Esc, Home or F5 quits
//   nexplay [options] folder        a menu of the .nex files in the folder and its folders; Esc, Home or F5 in a game goes back to it
// Options:
//   --log file      what it found (video, sound, joysticks), unknown keys and buttons, and the speed every 5 seconds
//   --saves dir     where the games' files (their saves) go (default: a "saves" folder beside each game)
//   --window, --full   a window, or the full screen (Windows: a window unless it was left full; else full). F11 changes it
//   --scale fit|integer|smooth   fit the screen with sharp pixels (default), whole steps only, or smoothed
//   --video auto|sdl|mali|fb     how to reach the screen: SDL's window, and without OpenGL there (THESpectrum's later
//                   firmware) the Mali library directly, then the framebuffer (fbout.c); or only the one named. Also
//                   the first word of nexplay-video.txt beside nexplay
//   --one-thread    draw on the emulation's own thread (by default the picture is drawn on a second core)
// A game's own keys: game.keys beside game.nex, lines "name = binding" (see docs/PLAYING.md); "speed = 3.5"
// (or 7, 14, 28) runs the CPU at that speed whatever the game asks for (one made for an older Next's speed).
// The Spectrum's 48K ROM, for a program that calls it (NextBuild's, as NextSIDplayer): 48.rom in $NEXT_ROM, beside
// nexplay, or beside the game (the Sinclair ROM, as ZEsarUX has it; NextZXOS's own ROM 3 needs NextZXOS round it).
// A mouse is the Kempston mouse (SDL's relative mode: its movement, in the Next's pixels as the picture is scaled).
#include "nextcore.h"
#include "nextpi.h"
#include "pishell.h"
#include "nextmp3.h"
#include "esp.h"
#include "crt.h"
#include "fbout.h"
#include "stick.h"
#ifdef _WIN32
#include "winport.h"
#else
#include <dlfcn.h>
#include <sys/reboot.h>
#endif
#include <dirent.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ctype.h>
#include <math.h>
#if defined(__arm__)
#include <signal.h>
#include <sys/time.h>
#include <ucontext.h>
#endif

// ---------------------------------------------------------------------------------------------------------------------
// SDL2, by hand (its headers aren't needed: just these types and calls, all from SDL 2.0.0)
// ---------------------------------------------------------------------------------------------------------------------
typedef struct SDL_Window SDL_Window;
typedef struct SDL_Renderer SDL_Renderer;
typedef struct SDL_Texture SDL_Texture;
typedef struct SDL_Joystick SDL_Joystick;
typedef struct { int x, y, w, h; } SDL_Rect;
typedef struct {
  int freq; uint16_t format; uint8_t channels; uint8_t silence; uint16_t samples; uint16_t padding; uint32_t size;
  void (*callback)(void *userdata, uint8_t *stream, int len); void *userdata;
} SDL_AudioSpec;
typedef struct { const char *name; uint32_t flags; uint32_t num_texture_formats; uint32_t texture_formats[16]; int max_w, max_h; } SDL_RendererInfo;
typedef union { uint32_t type; uint8_t raw[56]; } SDL_Event;
#define EV_U8(ev, off) ((ev)->raw[off])
static int32_t EV_I32(const SDL_Event *ev, int off) { int32_t v; memcpy(&v, ev->raw + off, 4); return v; }
static int16_t EV_I16(const SDL_Event *ev, int off) { int16_t v; memcpy(&v, ev->raw + off, 2); return v; }

#define SDL_INIT_AUDIO 0x10u
#define SDL_INIT_VIDEO 0x20u
#define SDL_INIT_JOYSTICK 0x200u
#define SDL_WINDOW_FULLSCREEN_DESKTOP 0x1001u
#define SDL_WINDOW_OPENGL 0x2u
#define SDL_GL_CONTEXT_MAJOR_VERSION 17
#define SDL_GL_CONTEXT_MINOR_VERSION 18
#define SDL_GL_CONTEXT_PROFILE_MASK 21
#define SDL_GL_CONTEXT_PROFILE_ES 4
#define SDL_WINDOWPOS_CENTERED 0x2FFF0000u
#define SDL_RENDERER_ACCELERATED 2u
#define SDL_RENDERER_PRESENTVSYNC 4u
#define SDL_PIXELFORMAT_ABGR8888 0x16762004u      // (bytes R G B A: nextcore's 0xAABBGGRR)
#define SDL_TEXTUREACCESS_STREAMING 1
#define AUDIO_S16SYS 0x8010
#define SDL_QUIT_EV 0x100
#define SDL_KEYDOWN 0x300
#define SDL_TEXTINPUT 0x303
#define SDL_KEYUP 0x301
#define SDL_MOUSEMOTION 0x400
#define SDL_MOUSEBUTTONDOWN 0x401
#define SDL_MOUSEBUTTONUP 0x402
#define SDL_WINDOWEVENT 0x200
#define SDL_WINDOW_RESIZABLE 0x20u
#define SDL_TOUCH_MOUSEID 0xFFFFFFFFu
#define SDL_JOYAXISMOTION 0x600
#define SDL_JOYHATMOTION 0x602
#define SDL_JOYBUTTONDOWN 0x603
#define SDL_JOYBUTTONUP 0x604

#define SDL_FUNCS \
  X(int, SDL_Init, (uint32_t)) \
  X(void, SDL_Quit, (void)) \
  X(const char *, SDL_GetError, (void)) \
  X(int, SDL_SetHint, (const char *, const char *)) \
  X(const char *, SDL_GetCurrentVideoDriver, (void)) \
  X(const char *, SDL_GetCurrentAudioDriver, (void)) \
  X(SDL_Window *, SDL_CreateWindow, (const char *, int, int, int, int, uint32_t)) \
  X(void, SDL_DestroyWindow, (SDL_Window *)) \
  X(SDL_Renderer *, SDL_CreateRenderer, (SDL_Window *, int, uint32_t)) \
  X(int, SDL_GetRendererInfo, (SDL_Renderer *, SDL_RendererInfo *)) \
  X(int, SDL_GetRendererOutputSize, (SDL_Renderer *, int *, int *)) \
  X(SDL_Texture *, SDL_CreateTexture, (SDL_Renderer *, uint32_t, int, int, int)) \
  X(int, SDL_UpdateTexture, (SDL_Texture *, const SDL_Rect *, const void *, int)) \
  X(int, SDL_SetTextureBlendMode, (SDL_Texture *, int)) \
  X(void, SDL_DestroyTexture, (SDL_Texture *)) \
  X(int, SDL_GL_SetAttribute, (int, int)) \
  X(void *, SDL_GL_CreateContext, (SDL_Window *)) \
  X(void, SDL_GL_DeleteContext, (void *)) \
  X(int, SDL_GL_MakeCurrent, (SDL_Window *, void *)) \
  X(int, SDL_GL_SetSwapInterval, (int)) \
  X(void *, SDL_GL_GetProcAddress, (const char *)) \
  X(int, SDL_SetWindowFullscreen, (SDL_Window *, uint32_t)) \
  X(void, SDL_SetWindowTitle, (SDL_Window *, const char *)) \
  X(void, SDL_GL_SwapWindow, (SDL_Window *)) \
  X(void, SDL_GL_GetDrawableSize, (SDL_Window *, int *, int *)) \
  X(int, SDL_SetRenderDrawColor, (SDL_Renderer *, uint8_t, uint8_t, uint8_t, uint8_t)) \
  X(int, SDL_RenderClear, (SDL_Renderer *)) \
  X(int, SDL_RenderCopy, (SDL_Renderer *, SDL_Texture *, const SDL_Rect *, const SDL_Rect *)) \
  X(void, SDL_RenderPresent, (SDL_Renderer *)) \
  X(int, SDL_ShowCursor, (int)) \
  X(int, SDL_SetRelativeMouseMode, (int)) \
  X(int, SDL_PollEvent, (SDL_Event *)) \
  X(uint64_t, SDL_GetPerformanceCounter, (void)) \
  X(uint64_t, SDL_GetPerformanceFrequency, (void)) \
  X(void, SDL_Delay, (uint32_t)) \
  X(uint32_t, SDL_OpenAudioDevice, (const char *, int, const SDL_AudioSpec *, SDL_AudioSpec *, int)) \
  X(void, SDL_PauseAudioDevice, (uint32_t, int)) \
  X(void, SDL_LockAudioDevice, (uint32_t)) \
  X(void, SDL_UnlockAudioDevice, (uint32_t)) \
  X(int, SDL_NumJoysticks, (void)) \
  X(SDL_Joystick *, SDL_JoystickOpen, (int)) \
  X(const char *, SDL_JoystickNameForIndex, (int)) \
  X(int, SDL_JoystickNumAxes, (SDL_Joystick *)) \
  X(int, SDL_JoystickNumButtons, (SDL_Joystick *)) \
  X(int, SDL_JoystickNumHats, (SDL_Joystick *))
#define X(ret, name, args) static ret (*name) args;
SDL_FUNCS
#undef X

static FILE *logf_;
static char logLast[4096]; static unsigned logN;   // (the last of the log, for when the stick it's on drops out: stick.h)
static pthread_mutex_t logMu = PTHREAD_MUTEX_INITIALIZER;
static void logm(const char *fmt, ...) {
  if (!logf_) return;
  char b[1200]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b - 1, fmt, ap); va_end(ap); strcat(b, "\n");
  pthread_mutex_lock(&logMu);
  for (char *p = b; *p; p++) logLast[logN++ % sizeof logLast] = *p;
  fputs(b, logf_); fflush(logf_);
  pthread_mutex_unlock(&logMu);
}
static const char *logPath_;
#ifndef _WIN32
static void logAgain(void) {               // the stick is mounted again: the log goes on, from what was said last
  if (!logPath_) return;
  FILE *f = fopen(logPath_, "a"); if (!f) return;
  pthread_mutex_lock(&logMu);
  fprintf(f, "\n--- the stick dropped out: the last lines again, those that may not have reached it too\n");
  for (unsigned i = logN > 3000 ? logN - 3000 : 0; i != logN; i++) fputc(logLast[i % sizeof logLast], f);
  fflush(f); fsync(fileno(f)); logf_ = f;  // (the old one is left as it is: its file has gone)
  pthread_mutex_unlock(&logMu);
}
#endif
// nexplay's own path, as it was when it started (asked again after the stick has dropped out, the system says another)
static char self_[900];
static void slashes(char *p) {             // (Windows takes / too: the rest of this file knows no other)
#ifdef _WIN32
  for (; *p; p++) if (*p == '\\') *p = '/';
#else
  (void)p;
#endif
}
static ssize_t selfPath(char *out, size_t n) {
#ifdef _WIN32
  if (!self_[0]) { DWORD k = GetModuleFileNameA(NULL, self_, sizeof self_); if (!k || k >= sizeof self_) { self_[0] = 0; return -1; } slashes(self_); }
#else
  if (!self_[0]) { ssize_t k = readlink("/proc/self/exe", self_, sizeof self_ - 1); if (k <= 0) return -1; self_[k] = 0; }
#endif
  size_t k = strlen(self_); if (k > n) return -1;
  memcpy(out, self_, k); return (ssize_t)k;
}

// the log onto the stick now: it's switched off without warning, and what was said last is what's wanted
static void logKeep(void) { if (logf_) { fflush(logf_); fsync(fileno(logf_)); } }

// a file that comes and goes ("nexplay-cmd"): in /tmp, or Windows' folder for them
static const char *tempFile(const char *name) {
  static char p[4][1100]; static int i; char *o = p[i++ & 3];
#ifdef _WIN32
  char t[900]; DWORD k = GetTempPathA(sizeof t, t); if (!k || k >= sizeof t) strcpy(t, "./");
  slashes(t); snprintf(o, 1100, "%s%s", t, name);
#else
  snprintf(o, 1100, "/tmp/%s", name);
#endif
  return o;
}
// what can't be said on a screen of our own, there being none yet
static void sayWhy(const char *what) {
#ifdef _WIN32
  MessageBoxA(NULL, what, "nexplay", MB_ICONERROR);
#else
  fprintf(stderr, "nexplay: %s\n", what);
#endif
}

static int loadSDL(void) {
#ifdef _WIN32
  const char *names[] = { "SDL2.dll", NULL };      // (the one beside nexplay.exe is looked for first)
#else
  const char *names[] = { "libSDL2-2.0.so.0", "libSDL2-2.0.so", "libSDL2.so", NULL };
#endif
  void *lib = NULL;
  for (int i = 0; names[i] && !lib; i++) lib = dlopen(names[i], RTLD_NOW);
  if (!lib) {                                      // (none in the system: the one beside nexplay, from its Linux zip)
    char p[1100]; ssize_t k = selfPath(p, sizeof p - 40);
    if (k > 0) { p[k] = 0; char *sl = strrchr(p, '/'); if (sl) { strcpy(sl + 1, "libSDL2-2.0.so.0"); lib = dlopen(p, RTLD_NOW); } }
  }
  if (!lib) { const char *e = dlerror(); char m[400]; snprintf(m, sizeof m, "no SDL2 here (%.300s)", e); sayWhy(m); logm("%s", m); return -1; }
#define X(ret, name, args) \
  name = (ret (*) args)dlsym(lib, #name); \
  if (!name) { fprintf(stderr, "nexplay: SDL2 has no %s\n", #name); logm("SDL2 has no %s", #name); return -1; }
  SDL_FUNCS
#undef X
  return 0;
}

// ---------------------------------------------------------------------------------------------------------------------
// Bindings: a PC key (SDL scancode) or a joystick input -> Spectrum keys and Kempston joystick bits
// ---------------------------------------------------------------------------------------------------------------------
typedef struct { int8_t keys[3]; uint8_t joy; uint8_t set; } binding_t;
#define NSC 512
static binding_t keyBind[NSC];
enum { J_UP, J_DOWN, J_LEFT, J_RIGHT, J_BUTTON0 };       // joystick inputs: 4 directions, then buttons 0-31
#define NJIN (J_BUTTON0 + 32)
static binding_t joyBind[NJIN];
static int joyHeld[NJIN];
static int quitKey[NSC];

// SDL scancodes by name (the ones a config file may name)
static const struct { const char *name; int sc; } SC[] = {
  { "a", 4 }, { "b", 5 }, { "c", 6 }, { "d", 7 }, { "e", 8 }, { "f", 9 }, { "g", 10 }, { "h", 11 }, { "i", 12 },
  { "j", 13 }, { "k", 14 }, { "l", 15 }, { "m", 16 }, { "n", 17 }, { "o", 18 }, { "p", 19 }, { "q", 20 }, { "r", 21 },
  { "s", 22 }, { "t", 23 }, { "u", 24 }, { "v", 25 }, { "w", 26 }, { "x", 27 }, { "y", 28 }, { "z", 29 },
  { "1", 30 }, { "2", 31 }, { "3", 32 }, { "4", 33 }, { "5", 34 }, { "6", 35 }, { "7", 36 }, { "8", 37 }, { "9", 38 }, { "0", 39 },
  { "enter", 40 }, { "escape", 41 }, { "backspace", 42 }, { "tab", 43 }, { "space", 44 }, { "minus", 45 }, { "equals", 46 },
  { "comma", 54 }, { "period", 55 }, { "slash", 56 }, { "f1", 58 }, { "f2", 59 }, { "f3", 60 }, { "f4", 61 }, { "f5", 62 },
  { "f6", 63 }, { "f7", 64 }, { "f8", 65 }, { "f9", 66 }, { "f10", 67 }, { "home", 74 }, { "end", 77 },
  { "right", 79 }, { "left", 80 }, { "down", 81 }, { "up", 82 },
  { "lctrl", 224 }, { "lshift", 225 }, { "lalt", 226 }, { "rctrl", 228 }, { "rshift", 229 }, { "ralt", 230 },
};
static int scByName(const char *n) { for (size_t i = 0; i < sizeof SC / sizeof SC[0]; i++) if (!strcasecmp(SC[i].name, n)) return SC[i].sc; return -1; }

// "q", "caps+5", "space", "kempston:fire" (or "joy:fire"), several joined with '+'
static int parseBinding(const char *s, binding_t *b) {
  memset(b, 0, sizeof *b); memset(b->keys, -1, sizeof b->keys);
  char buf[128]; snprintf(buf, sizeof buf, "%s", s);
  int nk = 0;
  for (char *p = strtok(buf, "+ \t"); p; p = strtok(NULL, "+ \t")) {
    for (char *q = p; *q; q++) *q = tolower((unsigned char)*q);
    const char *dir = !strncmp(p, "kempston:", 9) ? p + 9 : !strncmp(p, "joy:", 4) ? p + 4 : NULL;
    if (dir) {
      if (!strcmp(dir, "up")) b->joy |= NX_JOY_UP; else if (!strcmp(dir, "down")) b->joy |= NX_JOY_DOWN;
      else if (!strcmp(dir, "left")) b->joy |= NX_JOY_LEFT; else if (!strcmp(dir, "right")) b->joy |= NX_JOY_RIGHT;
      else if (!strcmp(dir, "fire")) b->joy |= NX_JOY_FIRE; else return -1;
    } else {
      int k = nx_key_index(p); if (k < 0 || nk >= 3) return -1;
      b->keys[nk++] = k;
    }
  }
  b->set = 1;
  return 0;
}
static void bindKey(const char *pcKey, const char *binding) { int sc = scByName(pcKey); if (sc >= 0) parseBinding(binding, &keyBind[sc]); }

static void defaultBindings(void) {
  memset(keyBind, 0, sizeof keyBind); memset(joyBind, 0, sizeof joyBind); memset(quitKey, 0, sizeof quitKey);
  // as the web player: letters and digits, space, Enter, Shift as CAPS SHIFT, Ctrl as SYMBOL SHIFT (THESpectrum's own
  // SYMBOL SHIFT key comes through as Ctrl), Backspace as delete, and the arrows as the Spectrum's cursor keys
  for (size_t i = 0; i < sizeof SC / sizeof SC[0]; i++)
    if (strlen(SC[i].name) == 1) parseBinding(SC[i].name, &keyBind[SC[i].sc]);
  bindKey("space", "space"); bindKey("enter", "enter");
  bindKey("lshift", "caps"); bindKey("rshift", "caps"); bindKey("lctrl", "symbol"); bindKey("rctrl", "symbol");
  bindKey("backspace", "caps+0");
  for (int i = 0; i < 10; i++) { char n[2] = { (char)('0' + i), 0 }; parseBinding(n, &keyBind[i ? 88 + i : 98]); }   // (the number pad)
  parseBinding("enter", &keyBind[88]);
  bindKey("left", "caps+5"); bindKey("down", "caps+6"); bindKey("up", "caps+7"); bindKey("right", "caps+8");
  quitKey[41] = quitKey[74] = quitKey[62] = 1;     // Esc, Home (THESpectrum's key on the back), F5
  // a joystick: the Kempston, as most Spectrum games take it (a game.keys can make it keys: Q A O P and SPACE for
  // games played with Q A O P, say)
  parseBinding("kempston:up", &joyBind[J_UP]); parseBinding("kempston:down", &joyBind[J_DOWN]);
  parseBinding("kempston:left", &joyBind[J_LEFT]); parseBinding("kempston:right", &joyBind[J_RIGHT]);
  for (int i = 0; i < 32; i++) parseBinding("kempston:fire", &joyBind[J_BUTTON0 + i]);
}

// game.keys: "pckey = binding", "joy_up = binding" (up down left right), "joy_button3 = binding", "quit = pckey"
static int speedByName(const char *v) {      // "3.5", "7", "14", "28" (MHz): 0-3; "game": as the program says (-1)
  if (!strcmp(v, "3.5") || !strcmp(v, "3")) return 0;
  if (!strcmp(v, "7")) return 1;
  if (!strcmp(v, "14")) return 2;
  if (!strcmp(v, "28")) return 3;
  return -1;
}
static char piOpt[256];                      // "pi = program arguments", "pi = shell", or "pi = none"
static int piShell;                        // (--pi-shell: the Pi's shell, for every game that has no other "pi =")
static int espOff;                         // ("wifi = off" in the .keys file)
static void loadConfig(const char *nexPath) {
  piOpt[0] = 0; espOff = 0;
  char path[1024]; snprintf(path, sizeof path, "%s", nexPath);
  char *dot = strrchr(path, '.'); if (dot) strcpy(dot, ".keys"); else strcat(path, ".keys");    // (.cfg: a game may have its own)
  FILE *fp = fopen(path, "r"); if (!fp) return;
  logm("config: %s", path);
  char ln[256];
  while (fgets(ln, sizeof ln, fp)) {
    char *hash = strchr(ln, '#'); if (hash) *hash = 0;
    char *eq = strchr(ln, '='); if (!eq) continue;
    *eq = 0; char *k = ln, *v = eq + 1;
    while (isspace((unsigned char)*k)) k++; for (char *e = k + strlen(k); e > k && isspace((unsigned char)e[-1]); ) *--e = 0;
    while (isspace((unsigned char)*v)) v++; for (char *e = v + strlen(v); e > v && isspace((unsigned char)e[-1]); ) *--e = 0;
    binding_t b; int ok = 0;
    if (!strcasecmp(k, "pi")) { snprintf(piOpt, sizeof piOpt, "%s", v); ok = 1; }     // (the Raspberry Pi's program: piStart)
    else if (!strcasecmp(k, "wifi")) { if (!strcasecmp(v, "off") || !strcasecmp(v, "none")) { espOff = 1; ok = 1; } else ok = !strcasecmp(v, "on"); }   // (the ESP-01: esp.c)
    else if (!strcasecmp(k, "quit")) { int sc = scByName(v); if (sc >= 0) { quitKey[sc] = 1; ok = 1; } }
    else if (!strcasecmp(k, "speed")) { nx_set_speed(speedByName(v)); logm("speed: %s", v); ok = 1; }   // (the CPU: 3.5, 7, 14, 28, game)
    else if (!strncasecmp(k, "joy_", 4)) {
      const char *w = k + 4; int idx = -1;
      if (!strcasecmp(w, "up")) idx = J_UP; else if (!strcasecmp(w, "down")) idx = J_DOWN;
      else if (!strcasecmp(w, "left")) idx = J_LEFT; else if (!strcasecmp(w, "right")) idx = J_RIGHT;
      else if (!strncasecmp(w, "button", 6)) { int n = atoi(w + 6); if (n >= 0 && n < 32) idx = J_BUTTON0 + n; }
      if (idx >= 0 && (!strcasecmp(v, "none") ? (memset(&joyBind[idx], 0, sizeof joyBind[idx]), 1) : !parseBinding(v, &b) && (joyBind[idx] = b, 1))) ok = 1;
    } else {
      int sc = scByName(k);
      if (sc >= 0 && (!strcasecmp(v, "none") ? (parseBinding("", &keyBind[sc]), 1) : !parseBinding(v, &b) && (keyBind[sc] = b, 1))) ok = 1;
    }
    if (!ok) logm("config: didn't understand \"%s = %s\"", k, v);
  }
  fclose(fp);
}

// held counts, so two PC keys on one Spectrum key (Shift and an arrow's CAPS) don't let go of it too soon
static int specHeld[64], joyBitHeld[5];
static void press(const binding_t *b, int down) {
  for (int i = 0; i < 3; i++) if (b->keys[i] >= 0) {
    int k = b->keys[i];
    if (down) { if (specHeld[k]++ == 0) nx_key(k, 1); } else if (specHeld[k] > 0 && --specHeld[k] == 0) nx_key(k, 0);
  }
  for (int i = 0; i < 5; i++) if (b->joy & (1 << i)) {
    if (down) { if (joyBitHeld[i]++ == 0) nx_joy(1 << i, 1); } else if (joyBitHeld[i] > 0 && --joyBitHeld[i] == 0) nx_joy(1 << i, 0);
  }
}
static int keyDown[NSC];
// The PC's punctuation keys with nothing bound to them (and the number pad's): the character the key types, as SYMBOL
// SHIFT and the Spectrum's key for it. SDL says which character in a text event just after the key's (the keyboard's
// layout, Shift and all); with none, it's the key's own character, and with Shift the US layout's. While Shift is held
// (? is Shift and /), CAPS SHIFT is let go: both shifts together are EXTEND MODE. One at a time: the next key down lets
// it go first, so quick typing isn't taken as SYMBOL SHIFT and that key.
static int symSc = -1, symMod, symKey;     // the one down, and its Spectrum keys
static int symWait = -1, symCh;            // one down whose text hasn't come yet, and the key's own character
static int isPunct(int sc) { return (sc >= 45 && sc <= 56) || (sc >= 84 && sc <= 87) || sc == 99 || sc == 100; }
static void symUp(void) {
  if (symSc < 0) return;
  symSc = -1;
  if (!specHeld[symKey]) nx_key(symKey, 0);
  if (!specHeld[symMod]) nx_key(symMod, 0);
  int caps = nx_key_index("caps"); if (specHeld[caps]) nx_key(caps, 1);
}
static void symType(int ch) {              // the waiting key's character is known
  int sc = symWait, mod, key; symWait = -1;
  if (sc < 0 || ch <= ' ' || ch > 126 || nx_char_keys(ch, &mod, &key) || mod != nx_key_index("symbol")) return;
  symSc = sc; symMod = mod; symKey = key;
  nx_key(nx_key_index("caps"), 0); nx_key(mod, 1); nx_key(key, 1);
}
static void symNoText(void) {              // no text came for it
  if (symWait < 0) return;
  static const char PAD[] = "/*-+", US[] = "-_=+[{]}\\|;:'\",<.>/?`~";
  int ch = symWait >= 84 && symWait <= 87 ? PAD[symWait - 84] : symWait == 99 ? '.' : symCh;
  if (symWait < 84 && (keyDown[225] || keyDown[229])) for (const char *u = US; *u; u += 2) if (*u == ch) { ch = u[1]; break; }
  symType(ch);
}
static void symPress(int sc, int ch, int down) {   // every key, before its binding
  if (down) symNoText();                   // (one still waiting: before this key)
  if (down || sc == symSc) symUp();
  if (!isPunct(sc) || keyBind[sc].set) return;
  if (down) { if (!keyDown[224] && !keyDown[228]) { symWait = sc; symCh = ch; } }
  else if (sc == symWait) symWait = -1;
}
static void releaseAll(void) {
  symWait = -1; symUp();
  for (int k = 0; k < 64; k++) if (specHeld[k]) { specHeld[k] = 0; nx_key(k, 0); }
  for (int i = 0; i < 5; i++) if (joyBitHeld[i]) { joyBitHeld[i] = 0; nx_joy(1 << i, 0); }
  memset(keyDown, 0, sizeof keyDown); memset(joyHeld, 0, sizeof joyHeld);
}
static void joyInput(int idx, int down) {
  if (idx < 0 || idx >= NJIN || joyHeld[idx] == down) return;
  joyHeld[idx] = down;
  if (joyBind[idx].set) press(&joyBind[idx], down);
}

// ---------------------------------------------------------------------------------------------------------------------
// Sound: each frame's samples into a ring the audio callback plays from (as the web player)
// ---------------------------------------------------------------------------------------------------------------------
static uint32_t audioDev; static int rate;
#define RING 16384
static int16_t ring[RING]; static int rIn, rOut;
static int queued(void) { return (rIn - rOut + RING) % RING; }
static void audioCallback(void *u, uint8_t *stream, int len) {
  (void)u; int16_t *o = (int16_t *)stream; int n = len / 2;
  for (int i = 0; i < n; i++) if (rOut != rIn) { o[i] = ring[rOut]; rOut = (rOut + 1) % RING; } else o[i] = 0;
}
static double owedSamples;
static void frameSound(void) {
  if (!audioDev) return;
  owedSamples += rate / 50.0;
  int n = (int)owedSamples; owedSamples -= n;
  static float buf[4096]; if (n > 4096) n = 4096;
  nx_sound(buf, n, rate); pi_sound(buf, n, rate); mp3_sound(buf, n, rate);
  SDL_LockAudioDevice(audioDev);
  if (queued() > rate / 50 * 8) rOut = (rIn - rate / 50 * 3 + RING) % RING;     // (too far behind: catch up)
  for (int i = 0; i < n; i++) {
    float s = buf[i] * 32767.0f; if (s > 32767) s = 32767; if (s < -32768) s = -32768;
    ring[rIn] = (int16_t)s; rIn = (rIn + 1) % RING;
  }
  SDL_UnlockAudioDevice(audioDev);
}

// ---------------------------------------------------------------------------------------------------------------------
// The screen
// ---------------------------------------------------------------------------------------------------------------------
static SDL_Window *win; static SDL_Renderer *ren; static SDL_Texture *tex;
static int scaleMode;          // 0 fit (sharp), 1 whole steps, 2 smooth
static int scanlines;          // 0 off, 1 light, 2 medium, 3 strong
static int crtCurve, rfNoise;  // (OpenGL only) the screen's curve: 0 flat, 1 light, 2 strong; RF noise: 0 off, 1 light, 2 heavy
static int useGL;              // the picture through OpenGL ES (crt.c's shader), not SDL's renderer
static enum { OUT_SDL, OUT_EGL, OUT_FB } outBy;    // whose screen: SDL's window, or fbout.c's EGL or framebuffer
static const char *SCALE_NAME[] = { "FIT", "WHOLE STEPS", "SMOOTH" }, *SCAN_NAME[] = { "OFF", "LIGHT", "MEDIUM", "STRONG" };
static const char *CURVE_NAME[] = { "FLAT", "LIGHT", "STRONG" }, *NOISE_NAME[] = { "OFF", "LIGHT", "HEAVY" };
// the first key, mouse and joystick event, in the log: that SDL's input works without a window of its own (fbout.c)
static void logInput(const SDL_Event *ev) {
  static int seen; int k = ev->type >> 8, bit = k == 3 ? 1 : k == 4 ? 2 : k == 6 ? 4 : 0;
  if (!bit || (seen & bit) || ev->type == 0x605 || ev->type == 0x606) return;      // (0x605, 0x606: a joystick plugged in, out)
  seen |= bit; logm("input: the first %s event (0x%x)", k == 3 ? "key" : k == 4 ? "mouse" : "joystick", ev->type);
}
static void showTexture(void);
static void outputSize(int *ow, int *oh) { *ow = *oh = 0; if (outBy != OUT_SDL) fbout_size(ow, oh); else if (useGL) SDL_GL_GetDrawableSize(win, ow, oh); else SDL_GetRendererOutputSize(ren, ow, oh); }
// the picture: 320 across, or 640 (the tilemap's 80 columns, Layer 2's 640x256: nx_render_wide), shown the same size
static int texW = NX_W;
static int makeTexture(void);
static void uploadPx(const uint32_t *px, int w) {
  if (useGL) { crt_upload(px, w, NX_H); return; }
  if (outBy == OUT_FB) { fb_upload(px, w, NX_H); return; }
  if (w != texW) { texW = w; makeTexture(); }
  SDL_UpdateTexture(tex, NULL, px, w * 4);
}
static void present(const uint32_t *px) { uploadPx(px, NX_W); showTexture(); }
// the game's texture, made again when the scaling changes (smooth or sharp is fixed when a texture is made)
static int makeTexture(void) {
  if (useGL || outBy == OUT_FB) return 0;              // (GL: the shader's texture, its filtering set as it draws)
  SDL_SetHint("SDL_RENDER_SCALE_QUALITY", scaleMode == 2 ? "1" : "0");
  SDL_Texture *t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, texW, NX_H);
  if (!t) { logm("SDL_CreateTexture: %s", SDL_GetError()); return -1; }
  if (tex) SDL_DestroyTexture(tex);
  tex = t; return 0;
}
// Scanlines: no shaders in SDL 2.0's renderer, so a second texture over the picture, one pixel wide and as tall as the
// picture is on the screen, black with each screen row's alpha from where that row falls in the Next's 256 lines:
// clear in a line's middle, dark at its edges (1 - sin^2, averaged over the row), so the lines stay even at any scale
static SDL_Texture *slTex; static int slH = -1, slLevel = -1;
static void scanlineTexture(int dh) {
  if (slH == dh && slLevel == scanlines) return;
  if (slTex) { SDL_DestroyTexture(slTex); slTex = NULL; }
  slH = dh; slLevel = scanlines;
  if (!scanlines || dh <= 0) return;
  static const double STRENGTH[] = { 0, 0.3, 0.5, 0.75 };
  uint32_t *px = malloc(sizeof *px * dh); if (!px) return;
  for (int y = 0; y < dh; y++) {
    double a = 0;
    for (int k = 0; k < 8; k++) {
      double f = (y + (k + 0.5) / 8) * NX_H / dh; f -= floor(f);      // (where in its Next line: 0 to 1)
      double b = sin(M_PI * f); a += 1 - b * b;
    }
    int al = (int)(STRENGTH[scanlines] * a / 8 * 255 + 0.5); if (al > 255) al = 255;
    px[y] = (uint32_t)al << 24;                                         // (ABGR8888: black, that alpha)
  }
  slTex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888, 0 /* static */, 1, dh);
  if (slTex) { SDL_UpdateTexture(slTex, NULL, px, 4); SDL_SetTextureBlendMode(slTex, 1 /* SDL_BLENDMODE_BLEND */); }
  else logm("scanlines: SDL_CreateTexture: %s", SDL_GetError());
  free(px);
}
static void showTexture(void) {
  int ow = 0, oh = 0; outputSize(&ow, &oh);
  double s = (double)ow / NX_W < (double)oh / NX_H ? (double)ow / NX_W : (double)oh / NX_H;
  if (scaleMode == 1 && s >= 1) s = (int)s;
  SDL_Rect dst = { (int)((ow - NX_W * s) / 2), (int)((oh - NX_H * s) / 2), (int)(NX_W * s), (int)(NX_H * s) };
  if (useGL) {
    crt_look look = { crtCurve, scanlines, rfNoise, scaleMode == 2 };
    crt_draw(ow, oh, dst.x, dst.y, dst.w, dst.h, &look);
    if (outBy == OUT_EGL) egl_swap(); else SDL_GL_SwapWindow(win);
    return;
  }
  if (outBy == OUT_FB) { fb_show(dst.x, dst.y, dst.w, dst.h, scanlines, scaleMode == 2); return; }
  SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
  SDL_RenderClear(ren);
  SDL_RenderCopy(ren, tex, NULL, &dst);
  if (scanlines) { scanlineTexture(dst.h); if (slTex) SDL_RenderCopy(ren, slTex, NULL, &dst); }
  SDL_RenderPresent(ren);
}
// ---------- the window: full screen or not (F11), and whose the mouse is ----------
// In a window the mouse is taken with a click on the picture, and let go with F1, in the pause menu, and when another
// window is chosen; full screen it's always the game's.
static int full, mouseOurs;
static void mouseTake(int on) {
  if (outBy != OUT_SDL || on == mouseOurs) return;
  mouseOurs = on; SDL_SetRelativeMouseMode(on); SDL_ShowCursor(!on && !full);
  if (!on) nx_mouse_press(7, 0);
}
static void saveSettings(void);
static void fullScreen(int on) {
  if (outBy != OUT_SDL || on == full) return;
  if (SDL_SetWindowFullscreen(win, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0) < 0) { logm("full screen: %s", SDL_GetError()); return; }
  full = on; mouseTake(on); if (!on) SDL_ShowCursor(1);
  saveSettings();
}
static int tapeHeard;                       // (F9: the Pi's tape is heard as it loads)
static void title(const char *nexPath) {   // the window's: the game, and its CPU's speed
  if (outBy != OUT_SDL || !win) return;
  static const char *N[] = { "3.5 MHz", "7 MHz", "14 MHz", "28 MHz" };
  char t[400] = "nexplay"; const char *b = nexPath ? strrchr(nexPath, '/') : NULL;
  if (nexPath) snprintf(t, sizeof t, "nexplay - %.300s - %s%s", b ? b + 1 : nexPath, N[nx_speed() & 3], tapeHeard ? " - tape sound on" : "");
  SDL_SetWindowTitle(win, t);
}
// the display settings, kept beside nexplay (nexplay-settings.txt: "scanlines = medium", "scale = fit")
static int scaleFromArgs;
static void settingsPath(char *out, size_t n) {
  char exe[900]; ssize_t k = selfPath(exe, sizeof exe - 1);
  if (k > 0) { exe[k] = 0; char *sl = strrchr(exe, '/'); if (sl) *sl = 0; snprintf(out, n, "%s/nexplay-settings.txt", exe); }
  else snprintf(out, n, "nexplay-settings.txt");
}
static int nameIndex(const char *v, const char **names, int count) {
  for (int i = 0; i < count; i++) if (!strcasecmp(v, names[i])) return i;
  if (count == 3 && (!strcasecmp(v, "integer") || !strcasecmp(v, "whole"))) return 1;     // (scale's other names)
  return -1;
}
static int wantFull, fullFromArgs;          // (how to open: --window, --full, or as it was left)
static void loadSettings(void) {
  char path[1000]; settingsPath(path, sizeof path);
  FILE *fp = fopen(path, "r"); if (!fp) return;
  char ln[256];
  while (fgets(ln, sizeof ln, fp)) {
    char *eq = strchr(ln, '='); if (!eq) continue; *eq = 0;
    char *k = ln, *v = eq + 1;
    while (isspace((unsigned char)*k)) k++; for (char *e = k + strlen(k); e > k && isspace((unsigned char)e[-1]); ) *--e = 0;
    while (isspace((unsigned char)*v)) v++; for (char *e = v + strlen(v); e > v && isspace((unsigned char)e[-1]); ) *--e = 0;
    int i;
    if (!strcasecmp(k, "scanlines") && (i = nameIndex(v, SCAN_NAME, 4)) >= 0) scanlines = i;
    if (!strcasecmp(k, "curve") && (i = nameIndex(v, CURVE_NAME, 3)) >= 0) crtCurve = i;
    if (!strcasecmp(k, "noise") && (i = nameIndex(v, NOISE_NAME, 3)) >= 0) rfNoise = i;
    if (!strcasecmp(k, "scale") && !scaleFromArgs && (i = nameIndex(v, SCALE_NAME, 3)) >= 0) scaleMode = i;
    if (!strcasecmp(k, "window") && !fullFromArgs) wantFull = !strcasecmp(v, "full");
  }
  fclose(fp);
}
static void saveSettings(void) {
  char path[1000]; settingsPath(path, sizeof path);
  FILE *fp = fopen(path, "w"); if (!fp) { logm("can't write %s", path); return; }
  static const char *SC[] = { "fit", "whole steps", "smooth" }, *SL[] = { "off", "light", "medium", "strong" };
  static const char *CV[] = { "flat", "light", "strong" }, *NZ[] = { "off", "light", "heavy" };
  fprintf(fp, "scanlines = %s\nscale = %s\ncurve = %s\nnoise = %s\n", SL[scanlines], SC[scaleMode], CV[crtCurve], NZ[rfNoise]);
#if !defined(__arm__)                      // (THESpectrum is always full)
  fprintf(fp, "window = %s\n", full ? "full" : "window");
#endif
  fclose(fp); sync();
  logm("display: scanlines %s, scale %s, curve %s, noise %s", SL[scanlines], SC[scaleMode], CV[crtCurve], NZ[rfNoise]);
}

// a 5x7 font for the menu (rows top to bottom, bit 4 the leftmost column)
static const char FONT_CH[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-._>:()/!,'?";
static const uint8_t FONT[][7] = {
  {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E},{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},{0x0E,0x11,0x01,0x02,0x04,0x08,0x1F},
  {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},{0x02,0x06,0x0A,0x12,0x1F,0x02,0x02},{0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
  {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E},{0x1F,0x01,0x02,0x04,0x08,0x08,0x08},{0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},
  {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},
  {0x0E,0x11,0x11,0x11,0x1F,0x11,0x11},{0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},{0x0E,0x11,0x10,0x10,0x10,0x11,0x0E},
  {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C},{0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F},{0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},
  {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F},{0x11,0x11,0x11,0x1F,0x11,0x11,0x11},{0x0E,0x04,0x04,0x04,0x04,0x04,0x0E},
  {0x07,0x02,0x02,0x02,0x02,0x12,0x0C},{0x11,0x12,0x14,0x18,0x14,0x12,0x11},{0x10,0x10,0x10,0x10,0x10,0x10,0x1F},
  {0x11,0x1B,0x15,0x15,0x11,0x11,0x11},{0x11,0x11,0x19,0x15,0x13,0x11,0x11},{0x0E,0x11,0x11,0x11,0x11,0x11,0x0E},
  {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},{0x0E,0x11,0x11,0x11,0x15,0x12,0x0D},{0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},
  {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E},{0x1F,0x04,0x04,0x04,0x04,0x04,0x04},{0x11,0x11,0x11,0x11,0x11,0x11,0x0E},
  {0x11,0x11,0x11,0x11,0x11,0x0A,0x04},{0x11,0x11,0x11,0x15,0x15,0x15,0x0A},{0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},
  {0x11,0x11,0x11,0x0A,0x04,0x04,0x04},{0x1F,0x01,0x02,0x04,0x08,0x10,0x1F},
  {0x00,0x00,0x00,0x1F,0x00,0x00,0x00},{0x00,0x00,0x00,0x00,0x00,0x0C,0x0C},{0x00,0x00,0x00,0x00,0x00,0x00,0x1F},
  {0x08,0x04,0x02,0x01,0x02,0x04,0x08},{0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00},{0x02,0x04,0x08,0x08,0x08,0x04,0x02},
  {0x08,0x04,0x02,0x02,0x02,0x04,0x08},{0x00,0x01,0x02,0x04,0x08,0x10,0x00},{0x04,0x04,0x04,0x04,0x04,0x00,0x04},
  {0x00,0x00,0x00,0x00,0x0C,0x04,0x08},{0x0C,0x04,0x08,0x00,0x00,0x00,0x00},{0x0E,0x11,0x01,0x02,0x04,0x00,0x04},
};
static uint32_t menuPx[NX_W * NX_H];
static void text(int x, int y, const char *s, uint32_t col, int sc) {
  for (; *s; s++, x += 6 * sc) {
    const char *p = strchr(FONT_CH, toupper((unsigned char)*s)); if (!p || *s == 0) continue;
    const uint8_t *g = FONT[p - FONT_CH];
    for (int r = 0; r < 7; r++) for (int cx = 0; cx < 5; cx++) if (g[r] & (0x10 >> cx))
      for (int yy = 0; yy < sc; yy++) for (int xx = 0; xx < sc; xx++) {
        int px = x + cx * sc + xx, py = y + r * sc + yy;
        if (px >= 0 && px < NX_W && py >= 0 && py < NX_H) menuPx[py * NX_W + px] = col;
      }
  }
}

// ---------------------------------------------------------------------------------------------------------------------
// Playing one game, and the menu
// ---------------------------------------------------------------------------------------------------------------------
static double nowS(void) { return (double)SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency(); }
static char savesOpt[1024];
static int seenKey[NSC], seenBtn[64];

// ---------- drawing on a second core, showing on a third ----------
// After each frame the main thread copies what drawing needs (nx_snapshot) and the drawing thread draws it while the
// next frames run. While the drawing thread is still busy, a new frame isn't handed over: the emulation never waits
// for it. With OpenGL a third thread puts each finished picture on the screen, since that waits for the screen: the
// OpenGL context is its own while a game plays (screenToThread) and the main thread's for the menus (screenToMain).
// Without OpenGL the main thread shows them (SDL's renderer stays on it; the framebuffer has a thread of its own).
static pthread_mutex_t rMu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t rCv = PTHREAD_COND_INITIALIZER;
static nx_snap_t *snap;
static uint32_t picPx[3][NX_W2 * NX_H];
static uint32_t *workPx = picPx[0], *readyPx = picPx[1], *showPx = picPx[2];   // (being drawn; finished; being shown: they change places)
static int readyW, showW, rBusy, rReady, rCount, threaded;
static double rTime;
static void *glCtx;                        // (SDL's context; with OUT_EGL fbout.c has its own)
static int showThr, showWant, showHas, showBad, sCount;   // showWant: the thread is to have the context; showHas: it has; showBad: it couldn't
static double sTime;
static int glTake(void) { return outBy == OUT_EGL ? egl_take() : SDL_GL_MakeCurrent(win, glCtx); }
static void glGive(void) { if (outBy == OUT_EGL) egl_give(); else SDL_GL_MakeCurrent(win, NULL); }
// A picture's rows, in bands: the drawing thread and a helper on another core each take the next one going, so whichever
// has its core more to itself draws more of them
#define BAND 16
static int bandNext, bandLeft, helper, picN;   // (bandNext: the next band's first row; bandLeft: bands not finished; picN: the pictures so far)
static int drawBands(void) {              // returns the picture's width (0: there were none left)
  int w = 0, y;
  while ((y = __atomic_fetch_add(&bandNext, BAND, __ATOMIC_ACQ_REL)) < NX_H) {
    w = nx_render_snap_rows(snap, workPx, y, y + BAND);
    __atomic_sub_fetch(&bandLeft, 1, __ATOMIC_ACQ_REL);
  }
  return w;
}
static pthread_mutex_t hMu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t hCv = PTHREAD_COND_INITIALIZER;
static int hBusy;
static void *helperThread(void *u) {
  (void)u;
  pthread_mutex_lock(&hMu);
  for (int seen = 0;;) {
    while (picN == seen) pthread_cond_wait(&hCv, &hMu);
    seen = picN; hBusy = 1;
    pthread_mutex_unlock(&hMu);
    drawBands();
    pthread_mutex_lock(&hMu);
    hBusy = 0; pthread_cond_broadcast(&hCv);
  }
  return NULL;
}
static int drawPicture(void) {
  if (!helper) return nx_render_snap_wide(snap, workPx);
  pthread_mutex_lock(&hMu);
  while (hBusy) pthread_cond_wait(&hCv, &hMu);
  bandLeft = NX_H / BAND; __atomic_store_n(&bandNext, 0, __ATOMIC_RELEASE);
  picN++; pthread_cond_broadcast(&hCv);
  pthread_mutex_unlock(&hMu);
  int w = drawBands();
  pthread_mutex_lock(&hMu);               // (the helper's last band; one it never woke for needs no waiting)
  while (__atomic_load_n(&bandLeft, __ATOMIC_ACQUIRE) > 0) pthread_cond_wait(&hCv, &hMu);
  pthread_mutex_unlock(&hMu);
  return w ? w : nx_render_snap_rows(snap, workPx, 0, 0);
}
static void *renderThread(void *u) {
  (void)u;
  for (;;) {
    pthread_mutex_lock(&rMu);
    while (!rBusy) pthread_cond_wait(&rCv, &rMu);
    pthread_mutex_unlock(&rMu);
    double t0 = nowS(); int w = drawPicture(); double t1 = nowS();
    pthread_mutex_lock(&rMu);
    uint32_t *p = workPx; workPx = readyPx; readyPx = p; readyW = w;
    rReady = 1; rBusy = 0; rTime += t1 - t0; rCount++;
    pthread_cond_broadcast(&rCv);
    pthread_mutex_unlock(&rMu);
  }
  return NULL;
}
static void renderStart(void) {           // hand the frame over, if the drawing thread is free
  pthread_mutex_lock(&rMu);
  if (!rBusy) { nx_snapshot(snap); rBusy = 1; pthread_cond_broadcast(&rCv); }
  pthread_mutex_unlock(&rMu);
}
static int takeReady(void) {              // (rMu held) the finished picture, if there is one, to be shown
  if (!rReady) return 0;
  uint32_t *p = showPx; showPx = readyPx; readyPx = p; showW = readyW; rReady = 0;
  return 1;
}
static int renderShow(void) {             // a finished picture to the screen, if there is one
  pthread_mutex_lock(&rMu); int got = takeReady(); pthread_mutex_unlock(&rMu);
  if (got) { uploadPx(showPx, showW); showTexture(); }
  return got;
}
static void *showThread(void *u) {
  (void)u;
  pthread_mutex_lock(&rMu);
  for (;;) {
    if (showWant && !showHas && !showBad) { if (glTake()) showBad = 1; else showHas = 1; pthread_cond_broadcast(&rCv); }
    else if (!showWant && showHas) { glGive(); showHas = 0; pthread_cond_broadcast(&rCv); }
    else if (showHas && takeReady()) {
      pthread_mutex_unlock(&rMu);
      double t0 = nowS(); uploadPx(showPx, showW); showTexture(); double t1 = nowS();
      pthread_mutex_lock(&rMu); sTime += t1 - t0; sCount++;
    } else pthread_cond_wait(&rCv, &rMu);
  }
  return NULL;
}
static void screenToThread(void) {        // a game plays: the context to the showing thread
  if (!showThr || showBad || showHas) return;
  glGive();
  pthread_mutex_lock(&rMu);
  showWant = 1; pthread_cond_broadcast(&rCv);
  while (!showHas && !showBad) pthread_cond_wait(&rCv, &rMu);
  int bad = showBad; if (bad) showWant = 0;
  pthread_mutex_unlock(&rMu);
  if (bad) { logm("showing: the third thread can't have OpenGL: on the main thread"); if (glTake()) logm("OpenGL can't be had back"); }
}
static void screenToMain(void) {          // the menus: back to the main thread
  pthread_mutex_lock(&rMu);
  int had = showHas; showWant = 0; pthread_cond_broadcast(&rCv);
  while (showHas) pthread_cond_wait(&rCv, &rMu);
  pthread_mutex_unlock(&rMu);
  if (had && glTake()) logm("OpenGL can't be had back from the third thread");
}
// What a game writes (its saves, NextZXOS's card) is put on the stick soon after: once it's been quiet for a second, or
// after three at most; on a thread of its own, since a stick can take a while. Left to the system it can be half a minute, and
// a console switched off in between can lose the file, or leave the stick's file system damaged.
// A Pi program writes files of its own (Encounters' save and log), which nx_wrote doesn't count: its folder is looked at
static pthread_mutex_t kMu = PTHREAD_MUTEX_INITIALIZER;
static char piDir[1300];                   // (the Pi program's folder while it runs, else empty)
static void keepWatch(const char *prog) {  // NULL: no more
  pthread_mutex_lock(&kMu);
  snprintf(piDir, sizeof piDir, "%s", prog ? prog : ""); char *sl = strrchr(piDir, '/'); if (sl) *sl = 0; else if (prog) strcpy(piDir, ".");
  pthread_mutex_unlock(&kMu);
}
static unsigned folderMark(const char *dir) {   // a number that changes when a file in it is written, made or removed
  DIR *d = opendir(dir); if (!d) return 0;
  struct dirent *de; unsigned m = 0;
  while ((de = readdir(d))) {
    char path[1600]; struct stat st; snprintf(path, sizeof path, "%s/%s", dir, de->d_name);
    if (!stat(path, &st) && S_ISREG(st.st_mode)) m += ((unsigned)st.st_size * 31u + (unsigned)st.st_mtime + 1) * 2654435761u ^ (unsigned)st.st_ino;
  }
  closedir(d); return m;
}
static void *keepThread(void *u) {
  (void)u;
  unsigned kept = nx_wrote, last = kept, mark = 0, extra = 0; int waited = 0; char dir[1300] = "", was[1300] = "";
  for (;;) {
    SDL_Delay(500);
    pthread_mutex_lock(&kMu); strcpy(dir, piDir); pthread_mutex_unlock(&kMu);
    unsigned m = dir[0] ? folderMark(dir) : 0;
    if (dir[0] && !strcmp(dir, was) && m != mark) extra++;       // (something new there)
    mark = m; strcpy(was, dir);
    unsigned now = nx_wrote + extra;
    if (now == kept) { last = now; waited = 0; continue; }
    waited++;
    if ((now != last || waited < 2) && waited < 6) { last = now; continue; }
    if (stick_lost()) continue;                                  // (there's nowhere to put it: again when it's back)
    double t0 = nowS(); sync(); if (stick_lost()) continue;
    kept = now; last = now; waited = 0;
    static int n; if (n++ < 20) logm("saved to the stick (%.0f ms)", (nowS() - t0) * 1000);
  }
  return NULL;
}
static void renderIdle(void) {            // wait for the drawing thread, and forget its picture; the screen is the main thread's
  pthread_mutex_lock(&rMu);
  while (rBusy) pthread_cond_wait(&rCv, &rMu);
  rReady = 0;
  pthread_mutex_unlock(&rMu);
  screenToMain();
}

// ---------------------------------------------------------------------------------------------------------------------
// Remote control: lines written to /tmp/nexplay-cmd (by the USB serial link's shell, tools/specdeploy.ps1), read
// twice a second and the file removed: "play /path/game.nex", "menu", "restart" (exit 42: nexplay-start.sh starts
// nexplay again, a new build), "shot /path/file.ppm" (the picture now), "key enter" (a Spectrum key tapped), "type text"
// (typed on the keys: \n is ENTER), "home" (as the Home key: the pause menu, or out of it), "nav up" (down, left,
// right, enter: the pause menu's keys)
// ---------------------------------------------------------------------------------------------------------------------
#define CMD_FILE tempFile("nexplay-cmd")
static char pendingPlay[1100], pendingShot[1100];
static int wantRestart, tapKey = -1, tapFrames;
static int remoteHome, remoteNav;          // "home": as the Home key; "nav up|down|left|right|enter": the menus' keys
static void typeStart(const char *t);
static double cmdCheckedAt;
// A profile (the PC's "prof start", then "prof /path/file.txt"): where the emulation's thread is, 500 times a second
// of its CPU time, as addresses in nexplay (with main's, for where it was loaded); an unstripped build's symbols name them (tools/profsyms.mjs)
#if defined(__arm__)
#define PROF_MAX 400000
static uint32_t *profPc; static volatile int profN; static pthread_t profThread;
static void profSig(int sig, siginfo_t *si, void *ctx) {
  (void)sig; (void)si;
  if (pthread_equal(pthread_self(), profThread) && profN < PROF_MAX) profPc[profN++] = (uint32_t)((ucontext_t *)ctx)->uc_mcontext.arm_pc;
}
int main(int argc, char **argv);
static void profCmd(const char *arg) {
  struct itimerval it = { { 0, 0 }, { 0, 0 } };
  if (!strcmp(arg, "start")) {
    if (!profPc) profPc = malloc(sizeof *profPc * PROF_MAX);
    profN = 0; profThread = pthread_self();
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = profSig; sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGPROF, &sa, NULL);
    it.it_interval.tv_usec = it.it_value.tv_usec = 2000; setitimer(ITIMER_PROF, &it, NULL);
    logm("profile: started"); return;
  }
  setitimer(ITIMER_PROF, &it, NULL);
  FILE *fp = fopen(*arg ? arg : "/tmp/nexplay-prof.txt", "w"); if (!fp) { logm("profile: can't write %s", arg); return; }
  fprintf(fp, "main %08X\n", (unsigned)(uintptr_t)&main);
  for (int i = 0; i < profN; i++) fprintf(fp, "%08X\n", profPc[i]);
  fclose(fp); logm("profile: %d samples to %s", profN, *arg ? arg : "/tmp/nexplay-prof.txt");
}
#else
static void profCmd(const char *arg) { (void)arg; logm("profile: only on ARM Linux"); }
#endif
static int remoteCheck(void) {              // 1: leave the game (for the menu, another game, or a restart)
  double now = nowS(); if (now - cmdCheckedAt < 0.5) return 0; cmdCheckedAt = now;
  FILE *fp = fopen(CMD_FILE, "r"); if (!fp) return 0;
  char ln[1200]; int leave = 0;
  while (fgets(ln, sizeof ln, fp)) {
    for (char *e = ln + strlen(ln); e > ln && isspace((unsigned char)e[-1]); ) *--e = 0;
    char *arg = strchr(ln, ' '); if (arg) { *arg++ = 0; while (*arg == ' ') arg++; } else arg = ln + strlen(ln);
    logm("remote: %s %s", ln, arg);
    if (!strcmp(ln, "play") && *arg) { snprintf(pendingPlay, sizeof pendingPlay, "%s", arg); leave = 1; }
    else if (!strcmp(ln, "menu")) leave = 1;
    else if (!strcmp(ln, "restart")) { wantRestart = 1; leave = 1; }
    else if (!strcmp(ln, "shot")) snprintf(pendingShot, sizeof pendingShot, "%s", *arg ? arg : tempFile("nexplay-shot.ppm"));
    else if (!strcmp(ln, "key")) { int k = nx_key_index(arg); if (k >= 0) { tapKey = k; tapFrames = 6; nx_key(k, 1); } else logm("remote: no key %s", arg); }
    else if (!strcmp(ln, "type")) typeStart(arg);
    else if (!strcmp(ln, "home")) remoteHome = 1;
    else if (!strcmp(ln, "nav")) remoteNav = arg[0];
    else if (!strcmp(ln, "prof")) profCmd(arg);
    else logm("remote: didn't understand \"%s\"", ln);
  }
  fclose(fp); unlink(CMD_FILE);
  return leave;
}
static void saveShot(const uint32_t *px, int w) {   // the picture as a PPM (P6, 320x256 or 640x256), then the request done
  if (!pendingShot[0]) return;
  FILE *fp = fopen(pendingShot, "wb");
  if (fp) {
    fprintf(fp, "P6\n%d %d\n255\n", w, NX_H);
    for (int i = 0; i < w * NX_H; i++) { uint8_t c[3] = { px[i] & 0xFF, (px[i] >> 8) & 0xFF, (px[i] >> 16) & 0xFF }; fwrite(c, 1, 3, fp); }
    fclose(fp); logm("remote: picture to %s", pendingShot);
  } else logm("remote: can't write %s", pendingShot);
  pendingShot[0] = 0;
}
// NextZXOS: an SD card image (.img) with enNextZX.rom and enNxtmmc.rom beside it (from System/Next's emulator package)
static int osRoms(const char *img, char *rom, char *mmc, size_t n) {   // 1: the image has its ROMs
  const char *sl = strrchr(img, '/'); int dl = sl ? (int)(sl - img + 1) : 0;
  snprintf(rom, n, "%.*senNextZX.rom", dl, img); snprintf(mmc, n, "%.*senNxtmmc.rom", dl, img);
  struct stat st; return !stat(rom, &st) && !stat(mmc, &st);
}
static int isImg(const char *p) { const char *dot = strrchr(p, '.'); return dot && !strcasecmp(dot, ".img"); }
static void typeTick(void);
static void tapTick(void) { if (tapKey >= 0 && --tapFrames <= 0) { nx_key(tapKey, 0); tapKey = -1; } typeTick(); }   // (a frame: the tapped key let go)
// "type text": the text typed on the Spectrum's keys, a key each 8 frames (4 down, 4 up). Capitals with CAPS SHIFT,
// punctuation with SYMBOL SHIFT as the Spectrum has it; \n is ENTER, \p a second's pause (and \\ a backslash)
#define TYPE_PAUSE 1
static char typeBuf[4096]; static int typeI, typeN, typeF, typeK[2];
static void typeStart(const char *t) {        // (added to what's still to type)
  if (typeI >= typeN) { typeI = typeN = 0; typeF = 0; }
  else if (typeI > 0) { memmove(typeBuf, typeBuf + typeI, typeN - typeI); typeN -= typeI; typeI = 0; }
  for (; *t && typeN < (int)sizeof typeBuf - 1; t++) {
    if (t[0] == '\\' && t[1] == 'n') { typeBuf[typeN++] = '\n'; t++; }
    else if (t[0] == '\\' && t[1] == 'p') { typeBuf[typeN++] = TYPE_PAUSE; t++; }
    else if (t[0] == '\\' && t[1] == '\\') { typeBuf[typeN++] = '\\'; t++; }
    else typeBuf[typeN++] = *t;
  }
}
static void typeTick(void) {
  if (typeI >= typeN) return;
  if (typeBuf[typeI] == TYPE_PAUSE) { if (++typeF >= 50) { typeF = 0; typeI++; } return; }
  if (typeF == 0) {
    nx_char_keys((unsigned char)typeBuf[typeI], &typeK[0], &typeK[1]);
    if (typeK[1] < 0) { logm("remote: can't type '%c'", typeBuf[typeI]); typeI++; return; }
    if (typeK[0] >= 0) nx_key(typeK[0], 1);
    nx_key(typeK[1], 1);
  } else if (typeF == 4) { nx_key(typeK[1], 0); if (typeK[0] >= 0) nx_key(typeK[0], 0); }
  if (++typeF >= (typeBuf[typeI] == '\n' ? 40 : 8)) { typeF = 0; typeI++; }   // (after ENTER, time for the editor to take the line)
}
// ---------- the pause menu ----------
// Home (or Esc, F5, a game's "quit" key) in a game: the game stops where it is (no frames, the sound paused) and this
// menu is drawn over its picture, dimmed. Its CPU speed and the display settings change at once (the display's
// through the same drawing, so they show on the menu as they're chosen); Home again (or RESUME) goes on with the game
// from where it stopped. In NextZXOS, SOFT RESET starts it again (most of its games have no way out of their own).
// Returns 0 to go on, 1 to leave the game (QUIT GAME, or the PC asking; SOFT RESET with it to play again), 2 to quit nexplay.
static int keysSpeed(const char *nexPath); static void setKeysSpeed(const char *nexPath, int sp);
static const char *SPEED_NAME[] = { "AUTO", "3.5 MHZ", "7 MHZ", "14 MHZ", "28 MHZ" };   // (by the speed + 1)
static void cycleDisplay(int which, int d) {   // a display setting round its values: 0 scanlines, 1 scaling, 2 curve, 3 noise
  if (which == 0) scanlines = ((scanlines + d) % 4 + 4) % 4;
  else if (which == 1) { scaleMode = ((scaleMode + d) % 3 + 3) % 3; makeTexture(); }
  else if (which == 2 && useGL) crtCurve = ((crtCurve + d) % 3 + 3) % 3;
  else if (which == 3 && useGL) rfNoise = ((rfNoise + d) % 3 + 3) % 3;
  else return;
  saveSettings();
}
#ifdef _WIN32
#define BACK_KEY "ESC"
#else
#define BACK_KEY "HOME"
#endif
static uint32_t pauseBg[NX_W * NX_H];
static int pauseMenu(const char *nexPath) {
  const uint32_t *px = nx_render();                          // (the game's picture as it stopped, dimmed)
  for (int i = 0; i < NX_W * NX_H; i++) {
    uint32_t c = px[i];
    pauseBg[i] = 0xFF000000u | ((((c >> 16) & 0xFF) * 3 / 8) << 16) | ((((c >> 8) & 0xFF) * 3 / 8) << 8) | ((c & 0xFF) * 3 / 8);
  }
  if (audioDev) SDL_PauseAudioDevice(audioDev, 1);
  const char *name = strrchr(nexPath, '/'); name = name ? name + 1 : nexPath;
  enum { P_RESUME, P_SPEED, P_SCAN, P_SCALE, P_CURVE, P_NOISE, P_RESET, P_QUIT, P_N };
  static const char *LABEL[] = { "RESUME", "CPU SPEED", "SCANLINES", "SCALING", "CRT CURVE", "RF NOISE", "SOFT RESET", "QUIT GAME" };
  const int os = isImg(nexPath);                             // (SOFT RESET: only in NextZXOS)
  int sel = P_RESUME, axisX = 0, axisY = 0, result = -1, speed = keysSpeed(nexPath);
  logm("paused"); logKeep();
  SDL_Event ev;
  while (result < 0) {
    if (remoteCheck()) { result = 1; break; }               // (the PC: another game, the games, a restart)
    memcpy(menuPx, pauseBg, sizeof menuPx);
    const int bx = 36, by = 34, bw = NX_W - 72, bh = os ? 191 : 176;
    for (int y = by; y < by + bh; y++) for (int x = bx; x < bx + bw; x++) menuPx[y * NX_W + x] = 0xFF2A1A12;
    for (int x = bx; x < bx + bw; x++) menuPx[by * NX_W + x] = menuPx[(by + bh - 1) * NX_W + x] = 0xFF6A3A1E;
    text(bx + 10, by + 8, "PAUSED", 0xFF3FD9FF, 2);
    char nm[40]; snprintf(nm, sizeof nm, "%s", name); char *dot = strrchr(nm, '.'); if (dot) *dot = 0; nm[38] = 0;
    text(bx + 10, by + 28, nm, 0xFFB0B0B0, 1);
    for (int i = 0; i < P_N; i++) {
      if (i == P_RESET && !os) continue;
      int y = by + 46 + (i - (i > P_RESET && !os)) * 15;
      if (i == sel) { for (int yy = y - 3; yy < y + 12; yy++) for (int x = bx + 4; x < bx + bw - 4; x++) menuPx[yy * NX_W + x] = 0xFF6A3A1E; text(bx + 8, y, ">", 0xFFFFFFFF, 1); }
      text(bx + 18, y, LABEL[i], i >= P_RESET ? 0xFF8080C0 : i == sel ? 0xFFFFFFFF : 0xFFD0D0D0, 1);
      const char *v = i == P_SPEED ? SPEED_NAME[speed + 1] : i == P_SCAN ? SCAN_NAME[scanlines] : i == P_SCALE ? SCALE_NAME[scaleMode]
                    : (i == P_CURVE || i == P_NOISE) && !useGL ? "NO OPENGL" : i == P_CURVE ? CURVE_NAME[crtCurve] : i == P_NOISE ? NOISE_NAME[rfNoise] : NULL;
      if (v) text(bx + bw - 10 - 6 * (int)strlen(v), y, v, i == P_SPEED && speed < 0 ? 0xFF808080 : 0xFF3FD9FF, 1);
    }
    text(bx + 10, by + bh - 14, BACK_KEY ": BACK TO THE GAME", 0xFF909090, 1);
    present(menuPx);
    int go = 0, mv = 0, sp = 0;
    while (SDL_PollEvent(&ev)) {
      if (ev.type == SDL_QUIT_EV) result = 2;
      if (ev.type == SDL_KEYDOWN && !EV_U8(&ev, 13)) {
        int sc = EV_I32(&ev, 16);
        if (sc == 68) fullScreen(!full);
        if (sc >= 0 && sc < NSC && quitKey[sc]) result = 0;      // (Home again: back to the game)
        if (sc == 82 || sc == 20 || sc == 36) mv = -1;            // up, Q, 7
        if (sc == 81 || sc == 4 || sc == 35) mv = 1;              // down, A, 6
        if (sc == 40 || sc == 44 || sc == 39) go = 1;             // Enter, space, 0
        if (sc == 80 || sc == 18 || sc == 34) sp = -1;            // left, O, 5
        if (sc == 79 || sc == 19 || sc == 37) sp = 1;             // right, P, 8
      }
      if (ev.type == SDL_JOYAXISMOTION && EV_U8(&ev, 12) == 0) { int v = EV_I16(&ev, 16), now = v < -16000 ? -1 : v > 16000 ? 1 : 0; if (now && now != axisX) sp = now; axisX = now; }
      if (ev.type == SDL_JOYAXISMOTION && EV_U8(&ev, 12) == 1) { int v = EV_I16(&ev, 16), now = v < -16000 ? -1 : v > 16000 ? 1 : 0; if (now && now != axisY) mv = now; axisY = now; }
      if (ev.type == SDL_JOYHATMOTION) { int v = EV_U8(&ev, 13); if (v & 1) mv = -1; if (v & 4) mv = 1; if (v & 8) sp = -1; if (v & 2) sp = 1; }
      if (ev.type == SDL_JOYBUTTONDOWN) go = 1;
    }
    if (remoteHome) { remoteHome = 0; result = 0; }
    if (remoteNav) { int c = remoteNav; remoteNav = 0; if (c == 'u') mv = -1; else if (c == 'd') mv = 1; else if (c == 'l') sp = -1; else if (c == 'r') sp = 1; else if (c == 'e') go = 1; }
    if (result >= 0) break;
    if (mv) do sel = (sel + mv + P_N) % P_N; while (sel == P_RESET && !os);
    int d = sp ? sp : go ? 1 : 0;
    if (d && sel == P_SPEED) {                               // this game's CPU speed: AUTO (its own), 3.5, 7, 14, 28 MHz
      speed = ((speed + 1 + d) % 5 + 5) % 5 - 1;
      setKeysSpeed(nexPath, speed); nx_set_speed(speed);
    }
    if (d && sel >= P_SCAN && sel <= P_NOISE) cycleDisplay(sel - P_SCAN, d);
    if (go && sel == P_RESUME) result = 0;
    if (go && sel == P_RESET) { snprintf(pendingPlay, sizeof pendingPlay, "%s", nexPath); logm("NextZXOS: soft reset"); result = 1; }
    if (go && sel == P_QUIT) result = 1;
    SDL_Delay(16);
  }
  SDL_Delay(150); while (SDL_PollEvent(&ev)) if (ev.type == SDL_QUIT_EV) result = 2;   // (the keys that closed it, let go)
  if (audioDev) { SDL_LockAudioDevice(audioDev); rIn = rOut = 0; SDL_UnlockAudioDevice(audioDev); owedSamples = 0; SDL_PauseAudioDevice(audioDev, 0); }
  logm(result == 0 ? "resumed (speed %s)" : "left the game from the pause menu", SPEED_NAME[speed + 1]);
  return result;
}
// the Raspberry Pi's program, for a game that has one: "pi = program arguments" in its .keys (beside the game), or a
// program of the game's own name (RainSPI.nex: rainspi), run with "spiserve". Its cores: the ones the player leaves.
static void piLog(const char *l) { logm("%s", l); }
static const char *piGame;
static int piLine(const char *l) { return mp3_shell(l, piGame, piLog); }   // (what the shell doesn't know: an MP3?)
static void piStart(const char *nexPath) {
  char prog[1300], args[256] = "spiserve";
  if (!strcasecmp(piOpt, "none")) return;
  if (!strcasecmp(piOpt, "shell") || (piShell && !piOpt[0] && !pi_find(nexPath, prog, sizeof prog))) {   // (what a game sends it is run: only if it was asked for)
    piGame = nexPath; pish_start(tempFile("nexplay-pi/ram"), piLine, piLog); if (!piOpt[0] && isImg(nexPath)) return;
    if (!strcasecmp(piOpt, "shell")) return;
  }
  if (piOpt[0]) {
    char o[256]; snprintf(o, sizeof o, "%s", piOpt);
    char *sp = strchr(o, ' '); if (sp) { *sp++ = 0; snprintf(args, sizeof args, "%s", sp); }
    const char *sl = strrchr(nexPath, '/'); snprintf(prog, sizeof prog, "%.*s%s", sl ? (int)(sl + 1 - nexPath) : 0, nexPath, o);
  } else if (!pi_find(nexPath, prog, sizeof prog)) return;
  if (!pi_start(prog, args, piLog)) keepWatch(prog);
}
static char gamesRoot[1100];                  // the menu's folder: NextZXOS's second card
// NextZXOS's second card: the games folder (the menu's, or the one above the image's own: ZX-Next-Games/NextZXOS/)
static void osFolder(const char *img, char *out, size_t n) {
  if (gamesRoot[0]) { snprintf(out, n, "%s", gamesRoot); return; }
  snprintf(out, n, "%s", img);
  for (int i = 0; i < 2; i++) { char *sl = strrchr(out, '/'); if (sl) *sl = 0; else { snprintf(out, n, i ? "." : ".."); return; } }
}
static void cantPlay(void) {               // the game wouldn't load: said on the screen, not just in the log
  int gone = stick_lost(); char w[200], l1[52], l2[52] = ""; stick_why(w, sizeof w);
  for (int i = 0; i < NX_W * NX_H; i++) menuPx[i] = 0xFF2A1A12;
  text(16, 60, gone ? "THE USB STICK HAS DROPPED OUT" : "THIS GAME WON'T LOAD", 0xFF3FD9FF, 1);
  if (gone) {
    text(16, 84, "PULL IT OUT AND PUT IT BACK IN,", 0xFFFFFFFF, 1); text(16, 98, "THEN CHOOSE THE GAME AGAIN.", 0xFFFFFFFF, 1);
    snprintf(l1, sizeof l1, "%.48s", w); if (strlen(w) > 48) snprintf(l2, sizeof l2, "%.48s", w + 48);
    text(16, 130, l1, 0xFF909090, 1); text(16, 142, l2, 0xFF909090, 1);
  } else text(16, 84, "NEXPLAY-LOG.TXT SAYS WHY.", 0xFFFFFFFF, 1);
  present(menuPx); logKeep(); SDL_Delay(gone ? 5000 : 2500);
}
// F2, and nexplay started with nothing to play: Windows asks for a game (it's then played as one asked for from the PC)
#ifdef _WIN32
#define HAVE_PICKER 1
static int pickGame(void) {
  static char path[1000]; OPENFILENAMEA of; memset(&of, 0, sizeof of); path[0] = 0;
  int was = full; if (was) fullScreen(0);
  mouseTake(0);
  of.lStructSize = sizeof of; of.hwndOwner = GetActiveWindow(); of.lpstrTitle = "A Spectrum Next game"; of.lpstrFile = path; of.nMaxFile = sizeof path;
  of.lpstrFilter = "Spectrum Next games (*.nex), NextZXOS card images (*.img)\0*.nex;*.img\0All files\0*.*\0";
  of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
  int ok = GetOpenFileNameA(&of); if (was) fullScreen(1);
  if (ok) { snprintf(pendingPlay, sizeof pendingPlay, "%s", path); slashes(pendingPlay); }
  return ok;
}
#else
#define HAVE_PICKER 0
static int pickGame(void) { return 0; }
#endif
// returns 1 to go back to the menu, 0 to quit altogether
static int play(const char *nexPath) {
  char saves[1100];
  if (savesOpt[0]) snprintf(saves, sizeof saves, "%s", savesOpt);
  else { snprintf(saves, sizeof saves, "%s", nexPath); char *sl = strrchr(saves, '/'); if (sl) strcpy(sl + 1, "saves"); else strcpy(saves, "saves"); }
  if (!isImg(nexPath)) mkdir(saves, 0777);   // (NextZXOS keeps its files on its card)
  if (threaded) renderIdle();
  if (stick_lost()) stick_wait(6);
  if (isImg(nexPath)) {                       // NextZXOS, its card the image (written to, as a real card)
    char rom[1100], mmc[1100];
    if (!osRoms(nexPath, rom, mmc, sizeof rom) || nx_load_rom(rom)) { logm("%s: no enNextZX.rom and enNxtmmc.rom beside it", nexPath); return 1; }
    char folder[1100]; osFolder(nexPath, folder, sizeof folder);
    int r = nx_boot_os(mmc, nexPath, 1, folder);
    logm("NextZXOS: its second card is %s", folder);
    if (r) { logm("NextZXOS didn't start (%d) from %s", r, nexPath); return 1; }
  } else {
  { // the ROM: $NEXT_ROM, 48.rom beside nexplay, or beside the game
    char rp[1100], exe[900]; int got = 0;
    const char *env = getenv("NEXT_ROM");
    if (env && !nx_load_rom(env)) { got = 1; snprintf(rp, sizeof rp, "%s", env); }
    if (!got) { ssize_t n = selfPath(exe, sizeof exe - 1); if (n > 0) { exe[n] = 0; char *sl = strrchr(exe, '/'); if (sl) { *sl = 0; snprintf(rp, sizeof rp, "%s/48.rom", exe); got = !nx_load_rom(rp); } } }
    if (!got) { snprintf(rp, sizeof rp, "%s", nexPath); char *sl = strrchr(rp, '/'); if (sl) strcpy(sl + 1, "48.rom"); else strcpy(rp, "48.rom"); got = !nx_load_rom(rp); }
    static int said; if (!said) { said = 1; logm(got ? "ROM: %s" : "no 48.rom (programs that call the ROM won't run)", rp); }
  }
  if (nx_load_file(nexPath, saves)) { logm("%s isn't a .nex (or can't be read)", nexPath); cantPlay(); return 1; }
  }
  nx_set_speed(-1); defaultBindings(); loadConfig(nexPath); releaseAll();
  logm("playing %s (saves in %s)", nexPath, saves);
  if (audioDev) { SDL_LockAudioDevice(audioDev); rIn = rOut = 0; SDL_UnlockAudioDevice(audioDev); owedSamples = 0; }
  if (!isImg(nexPath) || piShell || !strcasecmp(piOpt, "shell")) piStart(nexPath);
  title(nexPath);
  if (espOff) logm("WiFi: off (its .keys file)"); else esp_start(piLog);
  if (threaded) screenToThread();
  logKeep();

  double last = nowS(), owed = 0, statT = last, tEmu = 0, tSnd = 0, tRender = 0, tPresent = 0;
  int frames = 0, shown = 0, result = 1, wantPause = 0;
  for (;;) {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
      logInput(&ev);
      switch (ev.type) {
        case SDL_QUIT_EV: result = 0; goto done;
        case SDL_KEYDOWN: case SDL_KEYUP: {
          int down = ev.type == SDL_KEYDOWN, sc = EV_I32(&ev, 16);
          if (sc < 0 || sc >= NSC) break;
          if (down && quitKey[sc] && !EV_U8(&ev, 13)) { wantPause = 1; break; }   // (Home: the pause menu, below)
          if (EV_U8(&ev, 13)) break;                      // (a key's own repeats)
          if (outBy == OUT_SDL && !keyBind[sc].set) {     // (a player with a keyboard: F1 the mouse let go, F2 another game, F3 the CPU's speed, F9 a tape's sound, F11 full screen)
            if (down && sc == 66) { tapeHeard = !tapeHeard; nx_tape_sound(tapeHeard); logm("a tape's sound: %s", tapeHeard ? "on" : "off"); title(nexPath); }
            if (down && sc == 58) mouseTake(0);
            if (down && sc == 59 && pickGame()) { result = 1; goto done; }
            if (down && sc == 60) { int sp = keysSpeed(nexPath) + 1; if (sp > 3) sp = -1; setKeysSpeed(nexPath, sp); nx_set_speed(sp); title(nexPath); }
            if (down && sc == 68) fullScreen(!full);
            if (sc == 58 || sc == 60 || sc == 66 || sc == 68 || (sc == 59 && HAVE_PICKER)) break;
          }
          if (down && !seenKey[sc] && !keyBind[sc].set && !isPunct(sc)) { seenKey[sc] = 1; logm("key with nothing on it: scancode %d", sc); }
          if (keyDown[sc] == down) break;
          keyDown[sc] = down; symPress(sc, EV_I32(&ev, 20), down);
          if (keyBind[sc].set) press(&keyBind[sc], down);
          break;
        }
        case SDL_TEXTINPUT: symType(ev.raw[12]); break;
        case SDL_WINDOWEVENT: if (EV_U8(&ev, 12) == 13) { releaseAll(); if (!full) mouseTake(0); } break;   // (another window's chosen: nothing stays held)
        case SDL_MOUSEMOTION: {              // (the Kempston mouse: SDL's movement, in the Next's pixels)
          if ((uint32_t)EV_I32(&ev, 12) == SDL_TOUCH_MOUSEID) break;
          if (outBy == OUT_SDL && !mouseOurs) break;
          int ow = 0, oh = 0; outputSize(&ow, &oh);
          double sc = (double)ow / NX_W < (double)oh / NX_H ? (double)ow / NX_W : (double)oh / NX_H;
          if (sc <= 0) sc = 1;
          nx_mouse_rel(EV_I32(&ev, 28) / sc, EV_I32(&ev, 32) / sc);
          break;
        }
        case SDL_MOUSEBUTTONDOWN: case SDL_MOUSEBUTTONUP: {
          if ((uint32_t)EV_I32(&ev, 12) == SDL_TOUCH_MOUSEID) break;
          if (outBy == OUT_SDL && !mouseOurs) { if (ev.type == SDL_MOUSEBUTTONDOWN) mouseTake(1); break; }   // (that click only takes it)
          int b = EV_U8(&ev, 16), bit = b == 1 ? 2 : b == 3 ? 1 : b == 2 ? 4 : 0;   // (SDL: 1 left 2 middle 3 right)
          if (bit) nx_mouse_press(bit, ev.type == SDL_MOUSEBUTTONDOWN);
          break;
        }
        case SDL_JOYAXISMOTION: {
          int axis = EV_U8(&ev, 12), v = EV_I16(&ev, 16);
          if (axis == 0) { joyInput(J_LEFT, v < -16000); joyInput(J_RIGHT, v > 16000); }
          else if (axis == 1) { joyInput(J_UP, v < -16000); joyInput(J_DOWN, v > 16000); }
          break;
        }
        case SDL_JOYHATMOTION: {
          int v = EV_U8(&ev, 13);
          joyInput(J_UP, v & 1); joyInput(J_RIGHT, (v & 2) != 0); joyInput(J_DOWN, (v & 4) != 0); joyInput(J_LEFT, (v & 8) != 0);
          break;
        }
        case SDL_JOYBUTTONDOWN: case SDL_JOYBUTTONUP: {
          int btn = EV_U8(&ev, 12), down = ev.type == SDL_JOYBUTTONDOWN;
          if (down && btn < 64 && !seenBtn[btn]) { seenBtn[btn] = 1; logm("joystick button %d", btn); }
          if (btn < 32) joyInput(J_BUTTON0 + btn, down);
          break;
        }
      }
    }
    symNoText();
    { static int was = -1; if (nx_speed() != was) { was = nx_speed(); title(nexPath); } }
    if (remoteCheck()) { result = 1; goto done; }
    if (wantPause || remoteHome) {               // the pause menu: the game stops where it is
      wantPause = remoteHome = 0;
      releaseAll(); if (!full) mouseTake(0);
      if (threaded) renderIdle();
      int r = pauseMenu(nexPath); title(nexPath);
      if (r == 1) { result = 1; goto done; }
      if (r == 2) { result = 0; goto done; }
      if (threaded) screenToThread();
      last = nowS(); owed = 0; statT = last; frames = shown = 0; tEmu = tSnd = tRender = tPresent = 0;
      continue;
    }
    double now = nowS();
    owed += (now - last) * 1000 > 100 ? 100 : (now - last) * 1000; last = now;
    int ran = 0;
    while (owed >= 20 && ran < 4) {
      double t0 = nowS(); nx_frame(); double t1 = nowS(); frameSound(); tEmu += nowS() - t0; tSnd += nowS() - t1;
      { char ln[256]; if (nx_pi_line(ln, sizeof ln) && !mp3_shell(ln, nexPath, piLog)) logm("to the Pi's shell (nothing runs it): %s", ln); }
      owed -= 20; ran++; frames++; tapTick();
      if (ran == 1 && owed < 20 && nx_tape_on()) {   // (a tape loading: as many frames more as fit, unheard and undrawn; with F9, the one that's heard is at its own pitch)
        static float quiet[882]; double till = nowS() + 0.012;
        do { nx_frame(); nx_sound(quiet, 882, 44100); frames++; } while (nowS() < till && nx_tape_on());
      }
      if (threaded) { t0 = nowS(); renderStart(); tRender += nowS() - t0; }   // (drawing: just the copy, here; each frame, so catching up doesn't hold the pictures back)
    }
    if (pendingShot[0] && ran) { int w; const uint32_t *px = nx_render_wide(&w); saveShot(px, w); }   // (a picture asked for: drawn here, once)
    int didShow = 0;
    if (threaded) {
      double t0 = nowS();
      if (!showHas && renderShow()) { tPresent += nowS() - t0; shown++; didShow = 1; }
    } else if (ran) {
      double t0 = nowS(); int w; const uint32_t *px = nx_render_wide(&w); double t1 = nowS();
      uploadPx(px, w); showTexture(); double t2 = nowS();
      tRender += t1 - t0; tPresent += t2 - t1; shown++; didShow = 1;
    }
    if (!ran && !didShow) {
      int wait = (int)(20 - owed); if (wait > 1) SDL_Delay(threaded && !showHas ? 1 : wait - 1);    // (threaded: a picture may be nearly done, to be shown here)
    }
    if (now - statT >= 5) {
      double span = now - statT;
      if (threaded) {
        pthread_mutex_lock(&rMu); double rt = rTime; int rc = rCount; rTime = 0; rCount = 0; int own = showHas; if (own) { tPresent = sTime; shown = sCount; } sTime = 0; sCount = 0; pthread_mutex_unlock(&rMu);
        logm("speed: %.1f frames/s emulated (50 is full speed), %.1f shown; per second: emulation+sound %.0f ms (sound %.0f), copying for drawing %.0f ms, showing%s %.0f ms; drawing thread: %.1f pictures/s, %.0f ms",
             frames / span, shown / span, tEmu / span * 1000, tSnd / span * 1000, tRender / span * 1000, own ? " (on its own thread)" : "", tPresent / span * 1000, rc / span, rt / span * 1000);
      } else
        logm("speed: %.1f frames/s emulated (50 is full speed), %.1f shown; per second: emulation+sound %.0f ms (sound %.0f), drawing %.0f ms, showing %.0f ms",
             frames / span, shown / span, tEmu / span * 1000, tSnd / span * 1000, tRender / span * 1000, tPresent / span * 1000);
      if (outBy == OUT_FB) { char b[200]; fb_stats(b, sizeof b); logm("screen: %s", b); }
      { static int n; if (n++ < 6) logKeep(); }             // (the first few: enough to see how a game went)
      statT = now; frames = shown = 0; tEmu = tSnd = tRender = tPresent = 0;
    }
  }
done:
  logm("leaving the game"); logKeep();       // (each step said, and kept: if one hangs, the log says which)
  pish_stop(); pi_stop(); mp3_stop(); esp_stop(); keepWatch(NULL);
  logm("left: the Pi's program and sound stopped"); logKeep();
  if (threaded) renderIdle();
  releaseAll(); title(NULL); if (!full) mouseTake(0);
  sync();                                    // (NextZXOS's card: what it wrote, on the stick)
  logm("left: back to the menu"); logKeep();
  return result;
}

// the games: the .nex files in the folder and in its folders (four deep: a game that comes with its own folder, as
// "Atic Atac Next v1.0b/ATICATAC.NEX" or "Aliens_Neoplasma_1_3/ZX Spectrum Next/AlienNeoplasma_EN.nex"), by name
typedef struct { char *path, *label; int speed, os; } game_t;   // (speed: its .keys "speed", -1 the game's own; os: NextZXOS's card)
static game_t games[256]; static int nGames;
static int cmpGame(const void *x, const void *y) {   // (NextZXOS first)
  int d = ((const game_t *)y)->os - ((const game_t *)x)->os; if (d) return d;
  return strcasecmp(((const game_t *)x)->label, ((const game_t *)y)->label); }
// a game's .keys file (beside its .nex), and the "speed = ..." line in it: read, and written by the menu
static void keysPath(const char *nexPath, char *out, size_t n) {
  snprintf(out, n, "%s", nexPath);
  char *dot = strrchr(out, '.'); if (dot && (size_t)(dot - out) + 6 <= n) strcpy(dot, ".keys");
}
static int keyIs(const char *ln, const char *want) {   // the line's "name = ..." is want (comments and spaces aside)
  while (isspace((unsigned char)*ln)) ln++;
  size_t k = strlen(want);
  if (strncasecmp(ln, want, k)) return 0;
  ln += k; while (*ln == ' ' || *ln == '\t') ln++;
  return *ln == '=';
}
static int keysSpeed(const char *nexPath) {
  char path[1300]; keysPath(nexPath, path, sizeof path);
  FILE *fp = fopen(path, "r"); if (!fp) return -1;
  char ln[256]; int sp = -1;
  while (fgets(ln, sizeof ln, fp)) {
    char *hash = strchr(ln, '#'); if (hash) *hash = 0;
    if (!keyIs(ln, "speed")) continue;
    char *v = strchr(ln, '=') + 1; while (isspace((unsigned char)*v)) v++;
    for (char *e = v + strlen(v); e > v && isspace((unsigned char)e[-1]); ) *--e = 0;
    sp = speedByName(v);
  }
  fclose(fp); return sp;
}
static void setKeysSpeed(const char *nexPath, int sp) {   // the file as it was, but for its speed line (none for the game's own)
  static const char *N[] = { "3.5", "7", "14", "28" };
  char path[1300]; keysPath(nexPath, path, sizeof path);
  char *out = NULL; size_t len = 0;
  FILE *fp = fopen(path, "r"); int had = fp != NULL;
  if (fp) {
    char ln[512];
    while (fgets(ln, sizeof ln, fp)) if (!keyIs(ln, "speed")) { size_t k = strlen(ln); char *o = realloc(out, len + k + 32); if (!o) break; out = o; memcpy(out + len, ln, k); len += k; }
    fclose(fp);
  }
  if (sp >= 0) { char *o = realloc(out, len + 32); if (o) { out = o; len += (size_t)sprintf(out + len, "%sspeed = %s\n", len && out[len - 1] != '\n' ? "\n" : "", N[sp]); } }
  if (had || len) { fp = fopen(path, "w"); if (fp) { if (len) fwrite(out, 1, len, fp); fclose(fp); } else logm("can't write %s", path); }
  free(out); sync();
  logm("speed for %s: %s", nexPath, sp < 0 ? "the game's own" : N[sp]);
}
static void scan(const char *dir, int depth) {
  DIR *d = opendir(dir); if (!d) return;
  struct dirent *de;
  while ((de = readdir(d)) && nGames < 256) {
    if (de->d_name[0] == '.' || !strcasecmp(de->d_name, "saves")) continue;
    char path[1200]; snprintf(path, sizeof path, "%s/%s", dir, de->d_name);
    struct stat st; if (stat(path, &st)) continue;
    if (S_ISDIR(st.st_mode)) { if (depth < 4) scan(path, depth + 1); continue; }
    const char *dot = strrchr(de->d_name, '.');
    char label[256], rom[1300], mmc[1300]; int os = 0;
    if (dot && !strcasecmp(dot, ".img") && osRoms(path, rom, mmc, sizeof rom)) { os = 1; snprintf(label, sizeof label, "NEXTZXOS"); }
    else if (!dot || strcasecmp(dot, ".nex")) continue;
    else snprintf(label, sizeof label, "%.*s", (int)(dot - de->d_name), de->d_name);
    games[nGames].path = strdup(path); games[nGames].label = strdup(label); games[nGames].speed = keysSpeed(path); games[nGames].os = os; nGames++;
  }
  closedir(d);
}
// the menu's last line: the console off (sync, then poweroff, or the kernel's power-off if that can't), for when
// there's no other way out of a game folder short of the power switch
#if defined(__arm__) || defined(__aarch64__)
static const char *OFF_LABEL = "SHUT DOWN", *OFF_AGAIN = "SHUT DOWN? PRESS AGAIN";
static int shutDown(void) {
  for (int i = 0; i < NX_W * NX_H; i++) menuPx[i] = 0xFF2A1A12;
  text(16, 110, "SHUTTING DOWN...", 0xFFFFFFFF, 2);
  present(menuPx);
  logm("shutting down");
  if (logf_) fflush(logf_);
  sync();
  // the polite way first: poweroff (init stops everything); PCUAE's init may say yes and do nothing, so after a wait
  // the stick is made safe (synced, read-only) and the kernel is asked itself, then its emergency switch
  int r = system("poweroff");
  logm("poweroff: %d", r); if (logf_) fflush(logf_); sync();
  for (int i = 0; i < 8; i++) SDL_Delay(1000);
  logm("still running: switching off directly"); if (logf_) fflush(logf_);
  sync();
  r = system("mount -o remount,ro /tmp/pcu 2>/dev/null");          // (the stick: nothing half written)
  sync();
  reboot(RB_POWER_OFF);                                            // (only comes back if it couldn't)
  { FILE *q = fopen("/proc/sysrq-trigger", "w"); if (q) { fputs("o", q); fclose(q); } }   // (the kernel's own power-off key)
  SDL_Delay(3000);
  system("mount -o remount,rw /tmp/pcu 2>/dev/null");              // (still here: the stick back as it was)
  logm("couldn't shut down (poweroff, the kernel and sysrq all said no)");
  for (int i = 0; i < NX_W * NX_H; i++) menuPx[i] = 0xFF2A1A12;
  text(16, 110, "COULDN'T SHUT DOWN", 0xFF6060FF, 2);
  present(menuPx); SDL_Delay(2500);
  return 0;
}
#else                                      // (a PC isn't a console: only nexplay ends)
static const char *OFF_LABEL = "QUIT", *OFF_AGAIN = "QUIT? PRESS AGAIN";
static int shutDown(void) { return 1; }
#endif
static int menu(const char *dir) {
  nGames = 0; scan(dir, 0);
  int n = nGames;
  qsort(games, n, sizeof games[0], cmpGame);
  for (int i = 0; i < n; i++) logm("  %s", games[i].path);
  { double up = 0; FILE *u = fopen("/proc/uptime", "r"); if (u) { if (fscanf(u, "%lf", &up) != 1) up = 0; fclose(u); }
    logm("menu: %d games in %s (%.1f s since power on)", n, dir, up); }
  int sel = 0, top = 0, armed = 0; const int ROWS = 11;   // (armed: "shut down" chosen once, waiting for a second press)
  const int items = n + 5;                                 // the games, SCANLINES, SCALING, CRT CURVE, RF NOISE, SHUT DOWN
  const int SCAN = n, SCALE = n + 1, CURVE = n + 2, NOISE = n + 3, OFF = n + 4;
  int axisY = 0, axisX = 0;
  for (;;) {
    remoteCheck();
    while (pendingPlay[0] && !wantRestart) {   // (a game asked for from the PC: played, and so on while more are)
      char p[1100]; snprintf(p, sizeof p, "%s", pendingPlay); pendingPlay[0] = 0;
      if (!play(p)) return 0;
    }
    if (wantRestart) return 0;
    // draw
    for (int i = 0; i < NX_W * NX_H; i++) menuPx[i] = 0xFF2A1A12;
    text(16, 12, "NEXPLAY", 0xFF3FD9FF, 3);
    text(16, 44, "SPECTRUM NEXT GAMES", 0xFFB0B0B0, 1);
    if (!n) text(16, 80, "NO .NEX FILES IN THE GAMES FOLDER", 0xFF6060FF, 1);
    if (sel < top) top = sel; if (sel >= top + ROWS) top = sel - ROWS + 1;
    for (int i = top; i < items && i < top + ROWS; i++) {
      char label[64];
      if (i == OFF) snprintf(label, sizeof label, "%s", armed ? OFF_AGAIN : OFF_LABEL);
      else if (i == SCAN) snprintf(label, sizeof label, "SCANLINES");
      else if (i == SCALE) snprintf(label, sizeof label, "SCALING");
      else if (i == CURVE) snprintf(label, sizeof label, "CRT CURVE");
      else if (i == NOISE) snprintf(label, sizeof label, "RF NOISE");
      else snprintf(label, sizeof label, "%s", games[i].label);
      label[24] = 0;
      int y = 64 + (i - top) * 14;
      if (i == sel) { for (int yy = y - 3; yy < y + 12; yy++) for (int x = 10; x < NX_W - 10; x++) menuPx[yy * NX_W + x] = 0xFF6A3A1E; text(14, y, ">", 0xFFFFFFFF, 1); }
      text(26, y, label, i == OFF ? (armed ? 0xFF6060FF : 0xFF8080C0) : i >= n ? 0xFFE0C080 : i == sel ? 0xFFFFFFFF : 0xFFD0D0D0, 1);
      if (i == SCAN || i == SCALE || i == CURVE || i == NOISE) {
        const char *v = i == SCAN ? SCAN_NAME[scanlines] : i == SCALE ? SCALE_NAME[scaleMode] : !useGL ? "NO OPENGL"
                      : i == CURVE ? CURVE_NAME[crtCurve] : NOISE_NAME[rfNoise];
        text(NX_W - 16 - 6 * (int)strlen(v), y, v, 0xFF3FD9FF, 1);
      }
      if (i < n) {
        static const char *SP[] = { "3.5 MHZ", "7 MHZ", "14 MHZ", "28 MHZ" };
        const char *tag = games[i].speed < 0 ? "AUTO" : SP[games[i].speed];
        text(NX_W - 16 - 6 * (int)strlen(tag), y, tag, games[i].speed < 0 ? 0xFF808080 : 0xFF3FD9FF, 1);
      }
    }
    text(16, 226, "UP/DOWN PICK  LEFT/RIGHT SPEED, CHANGE", 0xFF909090, 1);
    text(16, 238, "ENTER/FIRE PLAY  " BACK_KEY " QUIT", 0xFF909090, 1);
    present(menuPx);
    saveShot(menuPx, NX_W);
    // input
    SDL_Event ev; int go = 0, mv = 0, sp = 0;   // (sp: left/right, the speed)
    while (SDL_PollEvent(&ev)) {
      logInput(&ev);
      if (ev.type == SDL_QUIT_EV) return 0;
      if (ev.type == SDL_KEYDOWN) {
        int sc = EV_I32(&ev, 16);
        if (sc == 41 || sc == 74 || sc == 62) return 0;
        if (sc == 68) fullScreen(!full);
        if (sc == 59 && pickGame()) break;
        if (sc == 82 || sc == 20 || sc == 36) mv = -1;            // up, Q, 7
        if (sc == 81 || sc == 4 || sc == 35) mv = 1;              // down, A, 6
        if (sc == 40 || sc == 44 || sc == 39) go = 1;             // Enter, space, 0
        if (sc == 80 || sc == 18 || sc == 34) sp = -1;            // left, O, 5
        if (sc == 79 || sc == 19 || sc == 37) sp = 1;             // right, P, 8
      }
      if (ev.type == SDL_JOYAXISMOTION && EV_U8(&ev, 12) == 0) {
        int v = EV_I16(&ev, 16), now = v < -16000 ? -1 : v > 16000 ? 1 : 0;
        if (now && now != axisX) sp = now; axisX = now;
      }
      if (ev.type == SDL_JOYAXISMOTION && EV_U8(&ev, 12) == 1) {
        int v = EV_I16(&ev, 16), now = v < -16000 ? -1 : v > 16000 ? 1 : 0;
        if (now && now != axisY) mv = now; axisY = now;
      }
      if (ev.type == SDL_JOYHATMOTION) { int v = EV_U8(&ev, 13); if (v & 1) mv = -1; if (v & 4) mv = 1; if (v & 8) sp = -1; if (v & 2) sp = 1; }
      if (ev.type == SDL_JOYBUTTONDOWN) go = 1;
    }
    if (mv) { sel = (sel + mv + items) % items; armed = 0; }
    if (sp && sel < n) {                       // the game's CPU speed: AUTO (its own), 3.5, 7, 14, 28 MHz, round
      int v = games[sel].speed + 1 + sp; v = (v % 5 + 5) % 5;
      games[sel].speed = v - 1; setKeysSpeed(games[sel].path, games[sel].speed);
    }
    if ((sp || go) && (sel == SCAN || sel == SCALE || ((sel == CURVE || sel == NOISE) && useGL))) {   // the display: round its values
      cycleDisplay(sel - SCAN, sp ? sp : 1);                                                         // (Enter: the next)
      go = 0;
    }
    if (go && sel == OFF) {                    // SHUT DOWN: once to ask, again to do it
      if (!armed) armed = 1; else { if (shutDown()) return 0; armed = 0; }
      go = 0;
    }
    if (go && sel < n) {
      if (!play(games[sel].path)) return 0;
      games[sel].speed = keysSpeed(games[sel].path);      // (perhaps changed in its pause menu)
      // (the key that quit the game may still be down: let its events go)
      SDL_Delay(200); while (SDL_PollEvent(&ev)) {}
    }
    SDL_Delay(16);
  }
}

// ---------------------------------------------------------------------------------------------------------------------
// Opening the screen
// ---------------------------------------------------------------------------------------------------------------------
enum { VID_AUTO, VID_SDL, VID_MALI, VID_FB };
static int videoNamed(const char *v) { return !strcasecmp(v, "sdl") ? VID_SDL : !strcasecmp(v, "mali") ? VID_MALI : !strcasecmp(v, "fb") ? VID_FB : VID_AUTO; }
static int videoFile(void) {                   // nexplay-video.txt, beside nexplay: its first word
  char exe[900], path[1000], w[32] = ""; ssize_t k = selfPath(exe, sizeof exe - 1);
  if (k <= 0) return VID_AUTO;
  exe[k] = 0; char *sl = strrchr(exe, '/'); if (sl) *sl = 0;
  snprintf(path, sizeof path, "%s/nexplay-video.txt", exe);
  FILE *fp = fopen(path, "r"); if (!fp) return VID_AUTO;
  if (fscanf(fp, "%31s", w) != 1) w[0] = 0;
  fclose(fp);
  logm("nexplay-video.txt: %s", w);
  return videoNamed(w);
}
static int openSDL(int windowed, int noGL) {   // SDL's window, with OpenGL in it (ES, or a desktop's) or SDL's own renderer
#ifdef _WIN32
  const int big = 3;
#else
  const int big = 2;
#endif
  full = !windowed;
  for (int gl = !noGL; !win && gl >= 0; gl--) {     // (with no OpenGL at all, a window without it)
    win = SDL_CreateWindow("nexplay", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, NX_W * big, NX_H * big, (gl ? SDL_WINDOW_OPENGL : 0) | SDL_WINDOW_RESIZABLE | (windowed ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP));
    if (!win && gl) { logm("no window for OpenGL (%s)", SDL_GetError()); noGL = 1; }
  }
  if (!win) { logm("SDL_CreateWindow: %s", SDL_GetError()); return -1; }
#if defined __arm__ || defined __aarch64__
  const int esFirst = 1;
#else
  const int esFirst = 0;                                              // (a PC's OpenGL ES may treat the window as sRGB: a pale picture)
#endif
  for (int n = 0, es = esFirst; !noGL && n < 2; n++, es = !es) {   // OpenGL ES 2 of our own, or OpenGL 2: the CRT shader (crt.c)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, es ? SDL_GL_CONTEXT_PROFILE_ES : 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2); SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, es ? 0 : 1);
    const char *kind = es ? "OpenGL ES" : "OpenGL"; void *ctx = SDL_GL_CreateContext(win);
#ifdef _WIN32
    int bad = !ctx || crt_init(SDL_GL_GetProcAddress);
#else
    int bad = !ctx || crt_init(es ? NULL : SDL_GL_GetProcAddress);
#endif
    if (!ctx) logm("no %s context (%s)", kind, SDL_GetError());
    else if (bad) { logm("the CRT shader didn't start in %s (%s)", kind, crt_error()); SDL_GL_DeleteContext(ctx); }
    else {
      useGL = 1; glCtx = ctx; if (SDL_GL_SetSwapInterval(1) < 0) logm("no vsync: %s", SDL_GetError());
      int ow, oh; SDL_GL_GetDrawableSize(win, &ow, &oh);
      logm("renderer: %s, the CRT shader (%s), screen %dx%d", kind, crt_info(), ow, oh);
      return 0;
    }
  }
  if (!noGL) logm("SDL's renderer instead");
  ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
  if (!ren) { logm("accelerated renderer failed (%s): trying any", SDL_GetError()); ren = SDL_CreateRenderer(win, -1, 0); }
  if (!ren) { logm("SDL_CreateRenderer: %s", SDL_GetError()); return -1; }
  SDL_RendererInfo ri; memset(&ri, 0, sizeof ri);
  if (!SDL_GetRendererInfo(ren, &ri)) { int ow, oh; SDL_GetRendererOutputSize(ren, &ow, &oh); logm("renderer: %s (flags %u), screen %dx%d", ri.name ? ri.name : "?", ri.flags, ow, oh); }
  return 0;
}
static int openMali(void) {                    // OpenGL ES without SDL: the same shader
  if (egl_open(logm)) return -1;
  if (crt_init(NULL)) { logm("the CRT shader didn't start (%s)", crt_error()); egl_close(); return -1; }
  int ow, oh; fbout_size(&ow, &oh);
  useGL = 1; outBy = OUT_EGL;
  logm("renderer: OpenGL ES without SDL, the CRT shader (%s), screen %dx%d", crt_info(), ow, oh);
  return 0;
}
static int openFb(void) {                      // no OpenGL: the CPU, straight into the framebuffer
  if (fb_open(logm)) return -1;
  int ow, oh; fbout_size(&ow, &oh);
  outBy = OUT_FB;
  logm("renderer: the framebuffer, without OpenGL, screen %dx%d", ow, oh);
  return 0;
}
static int openScreen(int video, int windowed, int noGL) {
  if (video == VID_AUTO || video == VID_SDL) {
    if (!openSDL(windowed, noGL)) return 0;
    // only where the framebuffer is the whole screen: on a desktop it would be drawn over (or behind) the desktop
    const char *d = SDL_GetCurrentVideoDriver();
    if (video == VID_SDL || !d || !strstr(d, "mali")) return -1;
    if (win) { SDL_DestroyWindow(win); win = NULL; }
    logm("no picture through SDL: the screen directly");
  }
  if (video != VID_FB && !noGL && !openMali()) return 0;
  if (video != VID_MALI && !openFb()) return 0;
  logm("no way to the screen");
  return -1;
}

int main(int argc, char **argv) {
  pi_aplay_main(argc, argv);
#ifdef _WIN32
  wantFull = 0;
#else
  wantFull = 1;
#endif
  const char *target = NULL, *logPath = NULL; int oneThread = 0, noGL = 0, video = -1;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--log") && i + 1 < argc) logPath = argv[++i];
    else if (!strcmp(argv[i], "--one-thread")) oneThread = 1;
    else if (!strcmp(argv[i], "--saves") && i + 1 < argc) snprintf(savesOpt, sizeof savesOpt, "%s", argv[++i]);
    else if (!strcmp(argv[i], "--window") || !strcmp(argv[i], "--full")) { wantFull = argv[i][2] == 'f'; fullFromArgs = 1; }
    else if (!strcmp(argv[i], "--pi-shell")) piShell = 1;
    else if (!strcmp(argv[i], "--no-gl")) noGL = 1;
    else if (!strcmp(argv[i], "--video") && i + 1 < argc) video = videoNamed(argv[++i]);
    else if (!strcmp(argv[i], "--scale") && i + 1 < argc) { i++; scaleMode = !strcmp(argv[i], "integer") ? 1 : !strcmp(argv[i], "smooth") ? 2 : 0; scaleFromArgs = 1; }
    else target = argv[i];
  }
  static char where[1100], logTo[1100];
  if (target) { snprintf(where, sizeof where, "%s", target); slashes(where); target = where; }
#ifdef _WIN32
  { char p[900]; ssize_t k = selfPath(p, sizeof p - 1); p[k > 0 ? k : 0] = 0; char *sl = strrchr(p, '/'); if (sl) *sl = 0;
    struct stat gs;
    if (!logPath) { snprintf(logTo, sizeof logTo, "%s/nexplay-log.txt", p); remove(logTo); logPath = logTo; }       // (always one: there's no console to say things on)
    if (!target) { snprintf(where, sizeof where, "%s/games", p); if (!stat(where, &gs) && S_ISDIR(gs.st_mode)) target = where; } }   // (nothing to play: the games folder, or it's asked)
#else
  (void)logTo;
#endif
  if (!target && !HAVE_PICKER) { fprintf(stderr, "nexplay [--log file] [--saves dir] [--window|--full] [--pi-shell] [--scale fit|integer|smooth] [--one-thread] [--no-gl] [--video auto|sdl|mali|fb] game.nex|folder\n"); return 1; }
  { char p[900]; selfPath(p, sizeof p); }
  logPath_ = logPath;
  if (logPath) logf_ = fopen(logPath, "a");      // (added to: the launcher writes what it knows first)
  logm("nexplay: %s", target ? target : "(nothing named)");
  if (pi_apart()) { piShell = 1; logm("Pi: its programs run in a computer of their own (pi-qemu)"); }
  if (video < 0) video = videoFile();
  if (loadSDL()) return 1;

#ifndef _WIN32                               // (a console's framebuffer window never has the focus)
  SDL_SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
#else
  SDL_SetHint("SDL_WINDOWS_DPI_AWARENESS", "permonitorv2");      // (the picture in the screen's own pixels)
#endif
  SDL_SetHint("SDL_RENDER_SCALE_QUALITY", scaleMode == 2 ? "1" : "0");
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK) < 0) {
    logm("SDL_Init with sound failed (%s): trying without", SDL_GetError());
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK) < 0) { logm("SDL_Init: %s", SDL_GetError()); sayWhy(SDL_GetError()); return 1; }
  }
  logm("video driver: %s", SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "?");
  loadSettings();
  if (openScreen(video, !wantFull, noGL || getenv("NEXPLAY_NO_GL") != NULL)) { sayWhy("no picture: nexplay-log.txt says why"); return 1; }
  logm("display: scanlines %s, scale %s, curve %s, noise %s", SCAN_NAME[scanlines], SCALE_NAME[scaleMode], CURVE_NAME[crtCurve], NOISE_NAME[rfNoise]);
  if (makeTexture()) return 1;
  if (outBy != OUT_SDL || full) { SDL_ShowCursor(0); if (SDL_SetRelativeMouseMode(1) < 0) logm("no relative mouse mode: %s", SDL_GetError()); mouseOurs = 1; }
  if (!oneThread) {
    pthread_t th;
    snap = nx_snap_new();
    if (snap && !pthread_create(&th, NULL, renderThread, NULL)) {
      threaded = 1; logm("drawing: on a second thread");
#ifdef _WIN32
      SYSTEM_INFO si; GetSystemInfo(&si); int cores = (int)si.dwNumberOfProcessors;
#else
      int cores = (int)sysconf(_SC_NPROCESSORS_ONLN);
#endif
      if (cores > 2 && !getenv("NEXPLAY_NO_HELPER") && !pthread_create(&th, NULL, helperThread, NULL)) { helper = 1; logm("drawing: shared with another thread"); }
      if (useGL && !getenv("NEXPLAY_NO_SHOW_THREAD") && !pthread_create(&th, NULL, showThread, NULL)) { showThr = 1; logm("showing: on a third thread"); }
    }
    else logm("drawing: on the main thread (no second thread)");
  } else logm("drawing: on the main thread (--one-thread)");

  { pthread_t th; if (pthread_create(&th, NULL, keepThread, NULL)) logm("no thread to keep the saves"); }

  SDL_AudioSpec want, have; memset(&want, 0, sizeof want); memset(&have, 0, sizeof have);
  want.freq = 22050; want.format = AUDIO_S16SYS; want.channels = 1; want.samples = 512; want.callback = audioCallback;
  audioDev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 1 /* frequency may change */);
  if (audioDev) {
    rate = have.freq; SDL_PauseAudioDevice(audioDev, 0);
    logm("sound: %s, %d Hz, %d-sample buffer", SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "?", have.freq, have.samples);
  } else logm("no sound: %s", SDL_GetError());

  int nj = SDL_NumJoysticks();
  for (int i = 0; i < nj; i++) {
    SDL_Joystick *j = SDL_JoystickOpen(i);
    const char *nm = SDL_JoystickNameForIndex(i);
    logm("joystick %d: %s (%d axes, %d buttons, %d hats)", i, nm ? nm : "?", j ? SDL_JoystickNumAxes(j) : 0, j ? SDL_JoystickNumButtons(j) : 0, j ? SDL_JoystickNumHats(j) : 0);
  }

#ifndef _WIN32
  if (!strncmp(target, "/tmp/pcu/", 9)) stick_start("/tmp/pcu", target, logm, logAgain);   // (THESpectrum's)
#endif

  struct stat st;
  if (!target) pickGame();
  else if (!stat(target, &st) && S_ISDIR(st.st_mode)) { snprintf(gamesRoot, sizeof gamesRoot, "%s", target); menu(target); pendingPlay[0] = 0; }
  else snprintf(pendingPlay, sizeof pendingPlay, "%s", target);
  if (pendingPlay[0] && !wantRestart) {      // (a game by itself; after QUIT GAME, the games in its folder: a card image's is the one above its own, as its second card is)
    char p[1100]; int on;
    do { snprintf(p, sizeof p, "%s", pendingPlay); pendingPlay[0] = 0; on = play(p); } while (on && pendingPlay[0] && !wantRestart);   // (F2: another)
    if (on && !wantRestart) {
      const char *dot = strrchr(p, '.'); int up = dot && !strcasecmp(dot, ".img") ? 2 : 1;
      for (char *sl; up-- && (sl = strrchr(p, '/')); ) { if (sl == p || sl[-1] == ':') { sl[1] = 0; break; } *sl = 0; }
      if (stat(p, &st) || !S_ISDIR(st.st_mode)) snprintf(p, sizeof p, ".");
      snprintf(gamesRoot, sizeof gamesRoot, "%s", p); title(NULL);
      SDL_Event ev; SDL_Delay(200); while (SDL_PollEvent(&ev)) {}
      menu(gamesRoot);
    }
  }
  logm(wantRestart ? "restarting (a new build, perhaps)" : "bye"); logKeep();
  if (outBy == OUT_EGL) egl_close(); else if (outBy == OUT_FB) fb_close();
  if (outBy != OUT_SDL) { logm("the screen closed"); logKeep(); }
  SDL_Quit();
  return wantRestart ? 42 : 0;               // (42: nexplay-start.sh starts it again)
}
