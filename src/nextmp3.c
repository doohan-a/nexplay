// nextmp3: the two things Next programs mostly ask the Raspberry Pi's shell for, down the UART: "mpg123 ... song.mp3" and
// "pkill mpg123" (see nextmp3.h). Nothing is given to a shell here: the line is only looked at, and the song is the file
// of that name in the game's own folder, whatever folder the Pi had it in.
// Linux: the machine's own libmpg123 (THESpectrum has it, for its SDL_mixer), found as it runs, decoding on a thread of
// its own. Windows: Windows plays it.
#ifdef __linux__
#define _GNU_SOURCE
#endif
#include "nextmp3.h"
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>

static void (*say_)(const char *);
static void say(const char *fmt, ...) {
  char b[1400]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
  if (say_) say_(b);
}
static int begin(const char *dir, const char *name);

// the song's name in an mpg123 line: what comes before ".mp3", back to the folder, the quote or the space before it
static int songIn(const char *l, char *out, size_t n) {
  for (const char *p = l; *p; p++) {
    if (p[0] != '.' || tolower((uint8_t)p[1]) != 'm' || tolower((uint8_t)p[2]) != 'p' || p[3] != '3') continue;
    const char *e = p + 4; char q = *e == '"' || *e == '\'' ? *e : 0;
    if (!q && *e && *e != ' ') continue;
    const char *s = p; while (s > l && s[-1] != '/' && s[-1] != '\\' && s[-1] != (q ? q : ' ')) s--;
    if (s == p) return 0;
    snprintf(out, n, "%.*s", (int)(e - s), s); return 1;
  }
  return 0;
}
int mp3_shell(const char *line, const char *gamePath, void (*log)(const char *)) {
  while (*line == ' ') line++;
  say_ = log;
  if (!strncmp(line, "pkill ", 6) || !strncmp(line, "killall ", 8)) { if (!strstr(line, "mpg123")) return 0; mp3_stop(); return 1; }
  if (strncmp(line, "mpg123 ", 7)) return 0;
  char name[256], dir[1100]; if (!songIn(line + 7, name, sizeof name)) return 0;
  snprintf(dir, sizeof dir, "%s", gamePath);
  char *a = strrchr(dir, '/'), *b = strrchr(dir, '\\'); if (b > a) a = b;
  if (a) *a = 0; else strcpy(dir, ".");
  mp3_stop();
  if (!begin(dir, name)) say("Pi: playing %s", name);
  return 1;
}

#ifdef __linux__
#include <dirent.h>
#include <dlfcn.h>
#include <pthread.h>
#include <strings.h>
#include <unistd.h>

#define S16 0xD0                                     // (mpg123's number for 16-bit samples)
static struct {
  int (*init)(void); void *(*make)(const char *, int *); void (*del)(void *); int (*open)(void *, const char *);
  int (*getformat)(void *, long *, int *, int *); int (*format_none)(void *); int (*format)(void *, long, int, int);
  int (*read)(void *, void *, size_t, size_t *); int (*param)(void *, int, long, double);
} M;
static int lib(void) {
  static int state;                                  // 1 there, -1 not
  if (state) return state > 0;
  void *h = dlopen("libmpg123.so.0", RTLD_NOW); if (!h) h = dlopen("libmpg123.so", RTLD_NOW);
  if (!h) { say("Pi: no libmpg123 here, so no MP3s (%s)", dlerror()); state = -1; return 0; }
  const char *N[] = { "init", "new", "delete", "open", "getformat", "format_none", "format", "read", "param" };
  void **f = (void **)&M;
  for (int i = 0; i < 9; i++) {
    char s[40]; snprintf(s, sizeof s, "mpg123_%s", N[i]);
    if (!(f[i] = dlsym(h, s)) && i == 3) f[i] = dlsym(h, "mpg123_open_64");      // (THESpectrum's has it by this name only)
    if (!f[i]) { say("Pi: libmpg123 has no %s: no MP3s", s); state = -1; return 0; }
  }
  M.init(); state = 1; return 1;
}

#define RING 32768                                   // mono samples at the song's rate: 0.7 s in hand
static int16_t ring[RING]; static volatile unsigned rIn, rOut; static volatile long songRate; static volatile int stopping, ended;
static pthread_t th; static int running; static char path[1400];
static void *decoder(void *u) {
  (void)u; long r = 0; int ch = 0, enc = 0, err = 0; static int16_t b[4096]; unsigned long total = 0;
  void *m = M.make(NULL, &err);
  if (m) M.param(m, 2, 0x20, 0);                     // (quiet)
  if (!m || M.open(m, path) || M.getformat(m, &r, &ch, &enc)) { say("Pi: can't play %s", path); goto out; }
  if (enc != S16) { M.format_none(m); M.format(m, r, ch, S16); }
  if (ch < 1 || ch > 2 || r < 8000) goto out;
  songRate = r;
  while (!stopping) {
    if (rIn - rOut > RING - 4096) { usleep(10000); continue; }
    size_t got = 0; int e = M.read(m, b, sizeof b, &got); int k = (int)(got / 2 / ch); unsigned at = rIn;
    for (int i = 0; i < k; i++) ring[at++ % RING] = ch == 2 ? (b[i * 2] + b[i * 2 + 1]) / 2 : b[i];
    __sync_synchronize(); rIn = at; total += k;
    if (e) { if (e != -12 && e != -11) say("Pi: the MP3 stopped early (%d)", e); if (e != -11) break; }     // (-12: its end; -11: its format, told)
  }
  if (!stopping) say("Pi: the MP3 is all decoded: %.1f s at %ld Hz", (double)total / r, r);
out:
  if (m) M.del(m);
  ended = 1; return NULL;
}
static int begin(const char *dir, const char *name) {
  if (!lib()) return -1;
  path[0] = 0;
  DIR *d = opendir(dir); struct dirent *e;
  while (d && (e = readdir(d))) if (!strcasecmp(e->d_name, name)) { snprintf(path, sizeof path, "%s/%s", dir, e->d_name); break; }
  if (d) closedir(d);
  if (!path[0]) { say("Pi: %s isn't in the game's folder, so it isn't played", name); return -1; }
  rIn = rOut = 0; songRate = 0; stopping = ended = 0;
  if (pthread_create(&th, NULL, decoder, NULL)) return -1;
  running = 1; return 0;
}
void mp3_stop(void) { if (!running) return; stopping = 1; pthread_join(th, NULL); running = 0; }
void mp3_sound(float *buf, int n, int rate) {
  static double frac; static float was, cur;
  if (!running || !songRate) { frac = 1; was = cur = 0; return; }
  if (!ended && rIn - rOut < 4096 && rOut == 0) return;        // (a little in hand first)
  double step = (double)songRate / rate;
  for (int i = 0; i < n; i++) {                      // (between two samples, a straight line)
    for (; frac >= 1; frac -= 1) {
      was = cur;
      if (rOut == rIn) { cur = 0; continue; }
      cur = ring[rOut % RING] / 32768.0f; __sync_synchronize(); rOut++;
    }
    buf[i] += (was + (cur - was) * (float)frac) * 0.6f; frac += step;
  }
}
#elif defined _WIN32
#include <windows.h>
#include <mmsystem.h>
static int begin(const char *dir, const char *name) {
  char c[1500]; snprintf(c, sizeof c, "open \"%s\\%s\" type mpegvideo alias nextmp3", dir, name);
  if (strchr(name, '"') || mciSendStringA(c, NULL, 0, NULL)) { say("Pi: can't play %s (is it in the game's folder?)", name); return -1; }
  mciSendStringA("setaudio nextmp3 volume to 600", NULL, 0, NULL);
  if (mciSendStringA("play nextmp3", NULL, 0, NULL)) { mp3_stop(); say("Pi: can't play %s", name); return -1; }
  return 0;
}
void mp3_stop(void) { mciSendStringA("close nextmp3", NULL, 0, NULL); }
void mp3_sound(float *buf, int n, int rate) { (void)buf; (void)n; (void)rate; }      // (Windows mixes it)
#else
static int begin(const char *dir, const char *name) { (void)dir; (void)name; return -1; }
void mp3_stop(void) { }
void mp3_sound(float *buf, int n, int rate) { (void)buf; (void)n; (void)rate; }
#endif
