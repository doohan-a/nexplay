// nextpi-wsl: a Raspberry Pi program beside nexwin. nextpi.c needs Linux, so on Windows the Pi's program (built for a PC)
// runs in WSL, under this file's Linux half, a small program of its own (build/nextpi-wsl, beside nexwin.exe); the
// Windows half is nextpi.h's functions for nexwin. They talk through the Linux one's standard input and output:
//   from Linux, a letter and a 32-bit length, then so many bytes: S an SPI transaction (as many bytes go back),
//   A sound (44100 Hz mono 16-bit), L a line for the log.
#ifdef __linux__
#define _GNU_SOURCE
#include "nextpi.h"
#include "nextcore.h"
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static void put(const void *p, size_t n) { const char *b = p; while (n) { ssize_t k = write(1, b, n); if (k <= 0) _exit(0); b += k; n -= (size_t)k; } }
static void send_(char op, const void *d, uint32_t n) {
  static uint8_t m[(1 << 17) + 5];
  pthread_mutex_lock(&mu);
  m[0] = (uint8_t)op; memcpy(m + 1, &n, 4); memcpy(m + 5, d, n); put(m, n + 5);
  pthread_mutex_unlock(&mu);
}
void nx_spi_slave(const uint8_t *tx, uint8_t *rx, size_t n) {
  send_('S', tx, (uint32_t)n);
  while (n) { ssize_t k = read(0, rx, n); if (k <= 0) _exit(0); rx += k; n -= (size_t)k; }       // (nexwin has gone)
}
static void logLine(const char *l) { send_('L', l, (uint32_t)strlen(l)); }
int main(int argc, char **argv) {
  pi_aplay_main(argc, argv);
  if (argc < 2) return 1;
  char args[256] = ""; for (int i = 2; i < argc; i++) snprintf(args + strlen(args), sizeof args - strlen(args), "%s%s", i > 2 ? " " : "", argv[i]);
  if (pi_start(argv[1], args, logLine)) return 1;
  struct timespec due; clock_gettime(CLOCK_MONOTONIC, &due);
  for (;;) {                                         // (its sound, by the clock: 882 samples each 1/50 s)
    due.tv_nsec += 20000000; if (due.tv_nsec >= 1000000000) { due.tv_nsec -= 1000000000; due.tv_sec++; }
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &due, NULL);
    float f[882]; int16_t s[882]; memset(f, 0, sizeof f); pi_sound(f, 882, 44100);
    for (int i = 0; i < 882; i++) s[i] = (int16_t)(f[i] * 32767);
    send_('A', s, sizeof s);
  }
}

#elif defined _WIN32
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "nextpi.h"
#include "nextcore.h"

static HANDLE toPi, fromPi, proc, thr; static void (*say_)(const char *);
static CRITICAL_SECTION cs; static int csReady;
#define RING 32768
static int16_t ring[RING]; static unsigned rIn, rOut; static int dry = 1;
static int get(void *p, DWORD n) { char *b = p; while (n) { DWORD k; if (!ReadFile(fromPi, b, n, &k, NULL) || !k) return 0; b += k; n -= k; } return 1; }
static DWORD WINAPI reader(void *u) {
  (void)u; static uint8_t d[(1 << 17) + 1], a[1 << 17]; uint8_t h[5];
  while (get(h, 5)) {
    uint32_t n; memcpy(&n, h + 1, 4);
    if (n > 1 << 17 || !get(d, n)) break;
    if (h[0] == 'S') { DWORD k; nx_spi_slave(d, a, n); if (!WriteFile(toPi, a, n, &k, NULL)) break; }
    else if (h[0] == 'A') {
      EnterCriticalSection(&cs);
      for (uint32_t i = 0; i < n / 2; i++) ring[rIn++ % RING] = ((int16_t *)d)[i];
      if (rIn - rOut > 882 * 8) rOut = rIn - 882 * 3;            // (too far behind: catch up)
      LeaveCriticalSection(&cs);
    }
    else if (h[0] == 'L') { d[n] = 0; if (say_) say_((char *)d); }
  }
  return 0;
}
static void wslPath(const char *w, char *out, size_t n) {        // C:\x\y as WSL has it: /mnt/c/x/y
  char full[MAX_PATH]; if (!GetFullPathNameA(w, sizeof full, full, NULL)) snprintf(full, sizeof full, "%s", w);
  snprintf(out, n, "/mnt/%c%s", full[0] | 32, full + 2); for (char *p = out; *p; p++) if (*p == '\\') *p = '/';
}
int pi_start(const char *prog, const char *args, void (*log)(const char *)) {
  pi_stop(); say_ = log;
  if (!csReady) { InitializeCriticalSection(&cs); csReady = 1; }
  char me[MAX_PATH + 16], b[600], p[600], cmd[1600];
  GetModuleFileNameA(NULL, me, MAX_PATH); { char *sl = strrchr(me, '\\'); strcpy(sl ? sl + 1 : me, "nextpi-wsl"); }
  if (GetFileAttributesA(me) == INVALID_FILE_ATTRIBUTES) { if (log) log("Pi: no nextpi-wsl beside nexwin.exe"); return -1; }
  wslPath(me, b, sizeof b); wslPath(prog, p, sizeof p);
  snprintf(cmd, sizeof cmd, "wsl.exe -e \"%s\" \"%s\" %s", b, p, args);
  SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE }; HANDLE inR, outW;
  if (!CreatePipe(&inR, &toPi, &sa, 1 << 16) || !CreatePipe(&fromPi, &outW, &sa, 1 << 18)) return -1;
  SetHandleInformation(toPi, HANDLE_FLAG_INHERIT, 0); SetHandleInformation(fromPi, HANDLE_FLAG_INHERIT, 0);
  STARTUPINFOA si; PROCESS_INFORMATION pi; memset(&si, 0, sizeof si); si.cb = sizeof si;
  si.dwFlags = STARTF_USESTDHANDLES; si.hStdInput = inR; si.hStdOutput = outW; si.hStdError = outW;
  HANDLE nul = CreateFileA("NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL); si.hStdError = nul;
  int ok = CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
  CloseHandle(inR); CloseHandle(outW); CloseHandle(nul);
  if (!ok) { CloseHandle(toPi); CloseHandle(fromPi); if (log) log("Pi: WSL didn't start"); return -1; }
  CloseHandle(pi.hThread); proc = pi.hProcess; rIn = rOut = 0; dry = 1;
  thr = CreateThread(NULL, 0, reader, NULL, 0, NULL);
  return 0;
}
void pi_stop(void) {
  if (!proc) return;
  TerminateProcess(proc, 0); WaitForSingleObject(proc, 2000);    // (its end of the pipes goes, and the Linux side stops)
  WaitForSingleObject(thr, 2000); CloseHandle(thr); CloseHandle(proc); CloseHandle(toPi); CloseHandle(fromPi); proc = NULL;
}
int pi_find(const char *nexPath, char *out, size_t n) {          // (a PC's Linux program: the Pi's own, for ARM, can't run here)
  snprintf(out, n, "%s", nexPath);
  char *dot = strrchr(out, '.'); if (dot && !strpbrk(dot, "\\/")) *dot = 0; else return 0;
  uint8_t h[20]; FILE *f = fopen(out, "rb"); if (!f) return 0;
  int got = fread(h, 1, 20, f) == 20 && !memcmp(h, "\177ELF", 4) && h[18] == 62; fclose(f); return got;
}
void pi_sound(float *buf, int n, int rate) {                     // (rate: 44100, as nexwin plays)
  (void)rate; if (!proc) return;
  EnterCriticalSection(&cs);
  if (dry && rIn - rOut >= 882 * 3) dry = 0;
  for (int i = 0; i < n && !dry; i++) { if (rOut == rIn) { dry = 1; break; } buf[i] += ring[rOut++ % RING] / 32768.0f; }
  LeaveCriticalSection(&cs);
}
void pi_aplay_main(int c, char **v) { (void)c; (void)v; }
#endif
