// pishell: the Raspberry Pi's shell for a Next program at the other end of the UART (see pishell.h). It isn't a real
// shell: nothing it's sent is given to this machine's. It knows a few commands, and runs only programs sent to it:
//   nextpi-admin_version            NextPi's version
//   nextpi-file_receive -nbn 256    a file to /ram. "OK", then from the Next its size (4 bytes, high first), its whole 16K
//                                   blocks (4) and the bytes past them (2), its name and a 0; "OK"; then each block, the
//                                   last one short (or empty), and its bytes' sum: "!" if it's right, "?" to send it again
//   nextpi-file_stream > '/ram/name'   a file in base64, as uuencode -m has it, up to a line that isn't (.pisend's way,
//                                   for a NextPi before 1.92 or a card that can't be written to)
//   chmod, stty, clear, true        nothing to do
//   ... tape2wav -r a ... ; play -r b ...   a tape that was sent, played to the Next (NextZXOS's TZX and TAP loaders). The real
//                                   ones make a recording with a samples a second and play it with b, so b / a as fast
//   Ctrl-D                          logs out, and in again: NextPi's greeting (.pisend -q looks for it)
//   /ram/name arguments             runs it (nextpi.c), in front, or behind with a & at the end
//   pkill name, killall name        stops it. (In front, the line is its own terminal's: Ctrl-C too)
#include "pishell.h"
#include "nextcore.h"
#include "nextpi.h"
#include "tape.h"
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#define mkdir(p, m) _mkdir(p)
#else
#include <sys/stat.h>
#endif

#define PROMPT "SUP>"
#define GREETING "\nDietPi for the SpecNext\n"
#define VERSION "1.93D"
#define BLOCK 16384
#define BIGGEST (64u << 20)
enum { LINE, HEAD, NAME, DATA, B64, FRONT };              // (FRONT: a program running in front, the prompt when it ends)
static struct {
  int st, n, quiet; char ln[1024], ram[1000], name[200], prog[64];
  uint8_t out[4096]; unsigned oi, oo;
  uint8_t h[10], sum; uint8_t *d; uint32_t size, got, at; int len;
} s;
static int (*line_)(const char *); static void (*say_)(const char *);
static void say(const char *f, ...) { char b[400]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); if (say_) say_(b); }
static void ch(uint8_t c) { if (s.oi - s.oo < sizeof s.out) s.out[s.oi++ % sizeof s.out] = c; }
static void put(const char *p) { for (; *p; p++) { if (*p == '\n') ch('\r'); ch((uint8_t)*p); } }
static void prompt(void) { s.st = LINE; s.n = 0; put(PROMPT); }

// a plain file name: no folders, nothing hidden
static int plain(const char *n) { return n[0] && n[0] != '.' && n[0] != '-' && strspn(n, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") == strlen(n); }
// a name a file may have in the folder here, on any machine: a tape's has spaces and brackets
static int fits(const char *n) {
  size_t l = strlen(n); if (!l || n[0] == '.' || n[0] == '-' || n[0] == ' ' || n[l - 1] == '.' || n[l - 1] == ' ') return 0;
  for (; *n; n++) if ((unsigned char)*n < 32 || (unsigned char)*n > 126 || strchr("/\\:*?\"<>|", *n)) return 0;
  return 1;
}
static char *word(char **p) {                        // (strtok's work, without its one memory for everybody)
  char *w = *p + strspn(*p, " \t"); if (!*w) return NULL;
  *p = w + strcspn(w, " \t"); if (**p) *(*p)++ = 0;
  return w;
}
static void run(char *cmd) {                         // /ram/name arguments [> file] [2>&1] [&]
  char args[256] = "", path[1100]; int behind = 0, n = 0; char *w = word(&cmd), *name = w + 5;
  while ((w = word(&cmd))) {
    if (!strcmp(w, "&")) { behind = 1; break; }
    if (strchr(w, '>')) { if (w[strlen(w) - 1] == '>') word(&cmd); continue; }   // (what it prints is in its log)
    if (n < (int)sizeof args - 1) n += snprintf(args + n, sizeof args - (size_t)n, "%s%s", n ? " " : "", w);
  }
  if (plain(name)) snprintf(path, sizeof path, "%s/%s", s.ram, name);
  FILE *f = plain(name) ? fopen(path, "rb") : NULL;
  if (!f) { put("sh: not found\n"); say("Pi: %s was never sent", name); prompt(); return; }
  // (where they run apart from this machine, only the Pi's own kind: another would run on the machine itself)
  { uint8_t h[20]; if (pi_apart() && (fread(h, 1, 20, f) != 20 || memcmp(h, "\177ELF", 4) || h[18] != 40)) { fclose(f); put("sh: can't run it\n"); say("Pi: %s isn't an ARM program", name); prompt(); return; } }
  fclose(f);
  pi_tty(!behind);                                   // (in front, the line is its own till it ends)
  if (pi_start(path, args, say_)) { put("sh: can't run it\n"); prompt(); return; }
  pi_once(); snprintf(s.prog, sizeof s.prog, "%s", name);
  if (behind) prompt(); else s.st = FRONT;
}
// a name in quotes at c, as a shell has it ('\'' is a ' in it), without its folders
static void quoted(const char *c, char *name, size_t size) {
  size_t n = 0;
  for (; *c && n < size - 1; c++) { if (*c == '\'') { if (strncmp(c, "'\\''", 4)) break; c += 3; } name[n++] = *c; }
  name[n] = 0; char *sl = strrchr(name, '/'); if (sl) memmove(name, sl + 1, strlen(sl));
}
// NextZXOS's loaders send one long line: ... cat 'NAME' /ram/tapfix.bin > /ram/file.tap ; tape2wav -r RATE ... ; play -rRATE ...
static int tape(const char *p) {
  const char *c = strstr(p, "cat '"), *w = strstr(p, "tape2wav -r"), *y = strstr(p, "play -r"); if (!c || !w || !y) return 0;
  char name[200]; quoted(c + 5, name, sizeof name);
  double rate = atof(w + 11), speed = rate > 0 ? atof(y + 7) / rate : 0; if (!(speed > 0.05 && speed < 50)) speed = 1;
  char path[1300]; snprintf(path, sizeof path, "%s/%s", s.ram, name);
  FILE *f = fits(name) ? fopen(path, "rb") : NULL; if (!f) { say("Pi: the tape %s was never sent", name); return 1; }
  uint8_t *d = NULL; long z = 0; if (!fseek(f, 0, SEEK_END) && (z = ftell(f)) > 0 && (d = malloc((size_t)z))) { rewind(f); z = (long)fread(d, 1, (size_t)z, f); }
  fclose(f);
  size_t k = 0; const char *why = "can't read it"; uint32_t *sig = d ? tape_signal(d, (size_t)z, &k, &why) : NULL; free(d);
  if (!sig) { say("Pi: the tape %s: %s", name, why); return 1; }
  double secs = 0; for (size_t i = 0; i < k; i++) if (!(sig[i] & TAPE_STOP)) secs += (sig[i] & ~TAPE_HIGH) / 3.5e6;
  say("Pi: playing the tape %s: %.0f:%02d at the Spectrum's speed, %.3g times that here", name, (double)((int)secs / 60), (int)secs % 60, speed);
  nx_tape(sig, k, speed); return 1;
}
static void command(void) {
  char *p = s.ln; s.ln[s.n] = 0; while (*p == ' ') p++;
  if (!strncmp(p, "nohup ", 6)) p += 6;
  if (!strncmp(p, "sudo ", 5)) p += 5;
  size_t w = strcspn(p, " \t");
  #define IS(c) (w == sizeof c - 1 && !strncmp(p, c, w))
  if (!w) { prompt(); return; }
  say("Pi: the shell was sent: %s", p);
  nx_tape(NULL, 0, 1);
  if (tape(p)) { prompt(); return; }
  if (!strncmp(p, "/ram/", 5)) { run(p); return; }
  if (IS("nextpi-file_receive")) {
    if (strstr(p, " -nbn")) { s.st = HEAD; s.n = 0; put("OK\n"); return; }
    put("not supported\n"); say("Pi: only file_receive -nbn is here");
  }
  else if (IS("nextpi-file_stream") && strchr(p, '\'')) {
    quoted(strchr(p, '\'') + 1, s.name, sizeof s.name); free(s.d); s.d = NULL; s.size = s.got = 0;
    if (!fits(s.name)) say("Pi: %s isn't a name to use", s.name); else { s.st = B64; s.n = 0; return; }
  }
  else if (IS("nextpi-admin_version")) put(VERSION "\n");
  else if ((IS("pkill") || IS("killall")) && s.prog[0] && strstr(p + w, s.prog)) { pi_stop(); s.prog[0] = 0; }
  else if (IS("chmod") || IS("stty") || IS("clear") || IS("true")) { }
  else if (!(line_ && line_(p)) && !IS("pkill") && !IS("killall")) { put("sh: not found\n"); say("Pi: (nothing here knows that)"); }
  prompt();
}
static void block(void) { uint32_t l = s.size - s.at; s.len = l < BLOCK ? (int)l : BLOCK; s.got = 0; s.sum = 0; }
static void received(void) {
  char path[1100]; snprintf(path, sizeof path, "%s/%s", s.ram, s.name);
  remove(path);
  FILE *f = fopen(path, "wb"); int bad = !f || fwrite(s.d, 1, s.size, f) != s.size; if (f && fclose(f)) bad = 1;
  say(bad ? "Pi: can't write %s" : "Pi: %s was sent (%u KB)", bad ? path : s.name, (unsigned)(s.size >> 10));
  free(s.d); s.d = NULL; prompt();
}
// a line of a file in base64 (s.got: how much there's room for)
static int value(char c) { const char *a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/", *q = c ? strchr(a, c) : NULL; return q ? (int)(q - a) : -1; }
static void base64(void) {
  char *l = s.ln; l[s.n] = 0; if (!strncmp(l, "begin-base64 ", 13)) { s.n = 0; return; }
  if (s.n && s.n % 4 == 0 && strcmp(l, "====")) {
    if (s.size + (uint32_t)s.n > s.got) { uint32_t g = s.got ? s.got * 2 : 65536; uint8_t *q = g <= BIGGEST ? realloc(s.d, g) : NULL; if (!q) { s.size = 0; s.n = 0; return; } s.d = q; s.got = g; }
    for (int i = 0; i < s.n; i += 4) {
      int v[4]; for (int k = 0; k < 4; k++) v[k] = value(l[i + k]);
      if (v[0] < 0 || v[1] < 0) break;
      s.d[s.size++] = (uint8_t)(v[0] << 2 | v[1] >> 4); if (v[2] < 0) continue;   // (= is the end of 16K, and more may follow it on the line)
      s.d[s.size++] = (uint8_t)(v[1] << 4 | v[2] >> 2); if (v[3] < 0) continue;
      s.d[s.size++] = (uint8_t)(v[2] << 6 | v[3]);
    }
    s.n = 0; return;
  }
  if (!s.d) { s.n = 0; if (l[0]) { say("Pi: no file came"); prompt(); } return; }   // (an empty line before it: nothing yet)
  received();
}
static void giveUp(const char *why) { say("Pi: the file: %s", why); free(s.d); s.d = NULL; put("\n"); prompt(); }

static void fromNext(uint8_t c) {
  s.quiet = 0;
  switch (s.st) {
    case FRONT: pi_put(c); return;
    case LINE:
      if (c == 3) { nx_tape(NULL, 0, 1); put("^C\n"); prompt(); }
      else if (c == 4) { if (!s.n) { put(GREETING); prompt(); } }
      else if (c == '\n' || c == '\r') { put("\n"); command(); }
      else if (c == 8 || c == 127) { if (s.n) { s.n--; put("\b \b"); } }
      else if (c >= 32 && s.n < (int)sizeof s.ln - 1) { s.ln[s.n++] = (char)c; ch(c); }
      return;
    case B64:                                        // (^D and ^C end it too; a line's end may be two characters)
      if (c == 3 || c == 4) { if (s.d) { s.n = 0; base64(); } else if (c == 3) prompt(); }
      else if (c == '\n' || c == '\r') base64();
      else if (c >= 32 && s.n < (int)sizeof s.ln - 1) s.ln[s.n++] = (char)c;
      return;
    case HEAD:
      s.h[s.n++] = c; if (s.n < 10) return;
      s.size = (uint32_t)s.h[0] << 24 | (uint32_t)s.h[1] << 16 | (uint32_t)s.h[2] << 8 | s.h[3];
      s.n = 0; s.st = NAME; return;
    case NAME:
      if (c && s.n < (int)sizeof s.name - 1) { s.name[s.n++] = (char)c; return; }
      s.name[s.n] = 0;
      if (c || !fits(s.name)) { giveUp("not a name to use"); return; }
      if (s.size > BIGGEST || !(s.d = malloc(s.size + 1))) { giveUp("too big"); return; }
      s.at = 0; block(); s.st = DATA; put("OK\n"); return;
    case DATA:
      if ((int)s.got < s.len) { s.d[s.at + s.got++] = c; s.sum += c; return; }
      if (c != s.sum) { say("Pi: a block came wrong: again"); ch('?'); block(); return; }
      ch('!'); s.at += (uint32_t)s.len;
      if (s.len < BLOCK) received(); else block();
      return;
  }
}
static int toNext(void) { return s.oi != s.oo ? s.out[s.oo++ % sizeof s.out] : s.st == FRONT ? pi_get() : -1; }
static int baud;
static int speed(void) { return baud; }
static void tick(void) {                             // (each millisecond)
  if (s.st == LINE) return;
  if (s.st == FRONT) {                               // (what it wrote last goes first)
    int b = pi_baud(); if (b != baud) { baud = b; say("Pi: the line is at %d baud", b); }
    int c; if (!pi_alive()) { while (s.oi - s.oo < sizeof s.out && (c = pi_get()) >= 0) ch((uint8_t)c); if (s.oi == s.oo) { pi_stop(); s.prog[0] = 0; prompt(); } }
    return;
  }
  if (++s.quiet > 10000) giveUp("nothing more came");
}
static void restart(void) { }
void pish_start(const char *ram, int (*line)(const char *), void (*log)(const char *)) {
  static const nx_wifi_t dev = { fromNext, toNext, speed, tick, restart };
  pish_stop(); memset(&s, 0, sizeof s); baud = 115200; line_ = line; say_ = log; snprintf(s.ram, sizeof s.ram, "%s", ram);
  { char d[1000]; snprintf(d, sizeof d, "%s", ram); char *e = strrchr(d, '/'); if (e) { *e = 0; mkdir(d, 0755); } mkdir(ram, 0755); }
  nx_pi_uart(&dev); say("Pi: its shell is on (programs a game sends it are run)");
}
void pish_stop(void) { nx_pi_uart(NULL); free(s.d); s.d = NULL; if (s.prog[0]) pi_stop(); s.prog[0] = 0; }
