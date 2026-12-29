// pivm-arm: the first program of the small ARM computer pivm.c has qemu emulate for the Pi's programs (its /init). It
// does what a system's start does, as far as they need it, and runs the program with nextpi.c, as on THESpectrum: its SPI
// link, its sound and its terminal caught, and passed on to nexplay in pivm.h's messages. They go through the computer's
// virtio console, used straight from here (its kernel has no driver built in; a serial port, a byte at a time, is too
// slow for SPI).
#define _GNU_SOURCE
#include "nextpi.h"
#include "nextcore.h"
#include "pivm.h"
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

// The virtio console, in its plainest form: one queue each way, asked rather than interrupting. Its kernel is told it has
// 240 MB of the 256 (mem=240M), and the queues and their buffers are in the rest, through /dev/mem
#define VMEM 0x4F000000u
#define VBUF 4096
#define VN 64
typedef struct { uint32_t at, at1, len; uint16_t flags, next; } vdesc_t;
typedef struct { volatile vdesc_t d[VN]; volatile uint16_t aFlags, aIdx, a[VN], pad[2]; char gap[1024 - 16]; volatile uint16_t uFlags, uIdx; volatile struct { uint32_t id, len; } u[VN]; char end[VBUF]; } vq_t;
static volatile uint32_t *vr; static uint8_t *vm_; static uint16_t txN, rxN; static uint32_t rxAt; static volatile int spiWait;
#define VQ(i) ((vq_t *)(vm_ + (i) * 0x4000))
#define TXBUF 0x100000u
#define RXBUF 0x200000u
static void words(volatile void *to, const volatile void *from, size_t n) {   // (that memory takes no unaligned words)
  volatile uint8_t *t = to; const volatile uint8_t *f = from;
  if (!(((uintptr_t)t | (uintptr_t)f) & 3)) for (; n >= 4; n -= 4, t += 4, f += 4) *(volatile uint32_t *)t = *(const volatile uint32_t *)f;
  while (n--) *t++ = *f++;
}
static int vOpen(void) {
  int f = open("/dev/mem", O_RDWR | O_SYNC); if (f < 0) return -1;
  uint8_t *io = mmap(NULL, 0x4000, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0x0A000000);
  vm_ = mmap(NULL, 0x300000, PROT_READ | PROT_WRITE, MAP_SHARED, f, VMEM); close(f);
  if (io == MAP_FAILED || vm_ == MAP_FAILED) return -1;
  for (int i = 0; i < 32 && !vr; i++) { volatile uint32_t *r = (uint32_t *)(io + i * 0x200); if (r[0] == 0x74726976 && r[1] == 2 && r[2] == 3) vr = r; }
  if (!vr) return -1;
  for (uint32_t i = 0; i < 0x8000; i += 4) *(volatile uint32_t *)(vm_ + i) = 0;
  #define VR(o) vr[(o) / 4]
  VR(0x70) = 0; VR(0x70) = 1; VR(0x70) = 3;          // (reset, seen, there's a driver)
  VR(0x24) = 0; VR(0x20) = 0; VR(0x24) = 1; VR(0x20) = 1;      // (features: only "version 1")
  VR(0x70) = 11; if (!(VR(0x70) & 8)) return -1;
  for (int q = 0; q < 2; q++) {                      // (0 from the host, 1 to it)
    uint32_t b = VMEM + (uint32_t)q * 0x4000; vq_t *v = VQ(q);
    VR(0x30) = (uint32_t)q; VR(0x38) = VN; v->aFlags = 1;
    for (int i = 0; i < VN; i++) { v->d[i].at = VMEM + (q ? TXBUF : RXBUF) + (uint32_t)i * VBUF; v->d[i].len = VBUF; v->d[i].flags = q ? 0 : 2; v->a[i] = (uint16_t)i; }
    VR(0x80) = b; VR(0x84) = 0; VR(0x90) = b + (uint32_t)offsetof(vq_t, aFlags); VR(0x94) = 0; VR(0xA0) = b + (uint32_t)offsetof(vq_t, uFlags); VR(0xA4) = 0;
    VR(0x44) = 1;
  }
  VQ(0)->aIdx = VN; VR(0x70) = 15; __sync_synchronize(); VR(0x50) = 0;
  return 0;
}
static void nap(long us) { struct timespec t = { 0, us * 1000 }; nanosleep(&t, NULL); }
static void vPut(const uint8_t *b, size_t n) {
  vq_t *v = VQ(1);
  while (n) {
    size_t k = n < VBUF * VN ? n : VBUF * VN; int d = 0;
    words(vm_ + TXBUF, b, k);
    for (size_t o = 0; o < k; o += VBUF, d++) { v->d[d].len = (uint32_t)(k - o < VBUF ? k - o : VBUF); v->a[(txN + d) % VN] = (uint16_t)d; }
    txN = (uint16_t)(txN + d); __sync_synchronize(); v->aIdx = txN; __sync_synchronize(); VR(0x50) = 1;
    for (int i = 0; v->uIdx != txN; i++) { if (i > 100) nap(100); else sched_yield(); }
    b += k; n -= k;
  }
}
static void vGet(uint8_t *b, size_t n) {
  vq_t *v = VQ(0); int idle = 0;
  while (n) {
    if (v->uIdx == rxN) { if (spiWait && idle < 20000) sched_yield(); else nap(idle > 200 && !spiWait ? 2000 : 500); idle++; continue; }
    idle = 0; __sync_synchronize();
    uint32_t id = v->u[rxN % VN].id % VN, len = v->u[rxN % VN].len, k = len - rxAt < n ? len - rxAt : (uint32_t)n;
    words(b, vm_ + RXBUF + id * VBUF + rxAt, k); b += k; n -= k; rxAt += k;
    if (rxAt >= len) { rxAt = 0; v->a[rxN % VN] = (uint16_t)id; rxN++; __sync_synchronize(); v->aIdx = (uint16_t)(rxN + VN); __sync_synchronize(); VR(0x50) = 0; }
  }
}
static void bye(void) {
  reboot(RB_POWER_OFF); for (;;) pause();
}
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER, sm = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t sc = PTHREAD_COND_INITIALIZER;
static void send_(char op, const void *d, uint32_t n) {
  static uint8_t m[(PIVM_MSG) + 5];
  pthread_mutex_lock(&mu);
  m[0] = (uint8_t)op; memcpy(m + 1, &n, 4); if (n) memcpy(m + 5, d, n);
  vPut(m, n + 5);
  pthread_mutex_unlock(&mu);
}
static uint8_t *spiTo; static size_t spiN; static volatile uint32_t ttyRead;
void nx_spi_slave(const uint8_t *tx, uint8_t *rx, size_t n) {
  pthread_mutex_lock(&sm); spiTo = rx; spiN = n; spiWait = 1; pthread_mutex_unlock(&sm);
  send_('S', tx, (uint32_t)n);
  pthread_mutex_lock(&sm); while (spiTo) pthread_cond_wait(&sc, &sm); pthread_mutex_unlock(&sm);
}
static void *fromHost(void *u) {
  (void)u; static uint8_t d[PIVM_MSG]; uint8_t h[5]; uint32_t n;
  for (;;) {
    vGet(h, 5); memcpy(&n, h + 1, 4); if (n > sizeof d) bye();
    vGet(d, n);
    if (h[0] == 'S') { pthread_mutex_lock(&sm); if (spiTo && n == spiN) memcpy(spiTo, d, n); spiTo = NULL; spiWait = 0; pthread_cond_signal(&sc); pthread_mutex_unlock(&sm); }
    else if (h[0] == 'T') for (uint32_t i = 0; i < n; i++) pi_put(d[i]);
    else if (h[0] == 'K') { memcpy(&n, d, 4); ttyRead += n; }
    else if (h[0] == 'O') pi_once();
  }
  return NULL;
}
static void logLine(const char *l) { send_('L', l, (uint32_t)strlen(l)); }
// the emulated computer's first program: what a system's start does, as far as nextpi.c needs it
static void startUp(void) {
  mount("dev", "/dev", "devtmpfs", 0, NULL);
  mkdir("/dev/pts", 0755); mkdir("/proc", 0755); mkdir("/tmp", 0777); mkdir("/bin", 0755);
  if (symlink("/init", "/bin/sh")) { }
  mount("pts", "/dev/pts", "devpts", 0, "ptmxmode=666"); mount("proc", "/proc", "proc", 0, NULL);
  if (vOpen()) { printf("nextpi: no virtio console\n"); fflush(stdout); sleep(1); reboot(RB_POWER_OFF); }
}
// its /bin/sh, for a program that starts its aplay with popen or system: one command and its arguments, no more
static void shell(char *l) {
  char *a[40]; int n = 0;
  for (char *sv, *w = strtok_r(l, " \t", &sv); w && n < 39; w = strtok_r(NULL, " \t", &sv)) {
    if (!n && !strcmp(w, "exec")) continue;
    if (strchr(w, '>') || !strcmp(w, "&")) { if (w[strlen(w) - 1] == '>') strtok_r(NULL, " \t", &sv); continue; }     // (what it prints goes where its program's does)
    char q = *w; size_t e = strlen(w); if (e > 1 && (q == '"' || q == '\'') && w[e - 1] == q) { w[e - 1] = 0; w++; }
    a[n++] = w;
  }
  a[n] = NULL; if (n) execvp(a[0], a);
  _exit(127);
}
int main(int argc, char **argv) {
  if (getpid() == 1) startUp();
  if (argc == 3 && !strcmp(argv[0], "sh") && !strcmp(argv[1], "-c")) shell(argv[2]);
  pi_aplay_main(argc, argv);
  char prog[1100] = "", args[256] = ""; int tty = 0;
  { char l[8] = ""; FILE *f = fopen("/pi.run", "r");  // (what to run: three lines)
    if (f) { if (fgets(l, sizeof l, f)) tty = l[0] == '1'; if (!fgets(prog, sizeof prog, f)) prog[0] = 0; if (!fgets(args, sizeof args, f)) args[0] = 0; fclose(f); }
    prog[strcspn(prog, "\n")] = args[strcspn(args, "\n")] = 0; }
  send_('H', NULL, 0); pi_tty(tty);
  if (pi_start(prog, args, logLine)) { send_('E', NULL, 0); bye(); }
  pthread_t th; pthread_create(&th, NULL, fromHost, NULL);
  struct timespec due; clock_gettime(CLOCK_MONOTONIC, &due);
  uint32_t sent = 0; int baud = 0, silent = 50;
  for (int ms = 0; ; ms += 2) {                      // (each 2 ms its terminal; its sound by the clock, 882 samples each 1/50 s)
    due.tv_nsec += tty ? 2000000 : 20000000; if (due.tv_nsec >= 1000000000) { due.tv_nsec -= 1000000000; due.tv_sec++; }
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &due, NULL);
    int alive = pi_alive();                          // (asked first: what it wrote last is read after)
    if (tty) {
      uint8_t b[1024]; int n = 0, c, w = pi_baud();
      if (w != baud) { baud = w; send_('B', &baud, 4); }
      while (n < (int)sizeof b && sent + (uint32_t)n - ttyRead < PIVM_WAY && (c = pi_get()) >= 0) b[n++] = (uint8_t)c;
      if (n) { send_('T', b, (uint32_t)n); sent += (uint32_t)n; }
      if (n || sent - ttyRead >= PIVM_WAY) alive = 1;
    }
    if (!alive) { send_('E', NULL, 0); bye(); }
    if (tty && ms % 20) continue;
    float f[882]; int16_t s[882]; int any = 0; memset(f, 0, sizeof f); pi_sound(f, 882, 44100);
    for (int i = 0; i < 882; i++) any |= s[i] = (int16_t)(f[i] * 32767);
    if (any) silent = 0;
    if (silent < 50) { silent++; send_('A', s, sizeof s); }      // (a second of silence, then none of it)
  }
}
