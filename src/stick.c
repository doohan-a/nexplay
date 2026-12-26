// See stick.h
#define _GNU_SOURCE
#include "stick.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/klog.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static char mnt[300], games[600], dev[300], why[200];
static const char *testDir;                // (testing, NEXPLAY_TEST_STICK=folder: the "devices" are files in it, each with a folder of its name + ".d")
static void (*logm)(const char *fmt, ...);
static void (*backAgain)(void);
static volatile int lost;
static double nowS(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec / 1e9; }
static void nap(int ms) { struct timespec ts = { ms / 1000, ms % 1000 * 1000000L }; nanosleep(&ts, NULL); }

int stick_lost(void) { return lost; }
int stick_wait(double s) { for (double t0 = nowS(); lost && nowS() - t0 < s; ) nap(100); return lost; }
void stick_why(char *out, int n) { snprintf(out, n, "%s", why); }

// the kernel's log as it is now, only its lines about USB and the stick (malloc'd); and in `why`, the last that says what
// went wrong: a disconnect, too much current, a reset (else the last of any)
static char *kernelLog(void) {
  int n = klogctl(10 /* its size */, NULL, 0); if (n <= 0 || n > 1 << 20) n = 1 << 16;
  char *b = malloc(n + 1); if (!b) return NULL;
  int k = klogctl(3 /* read it all */, b, n), told = 0; if (k < 0) k = 0;
  b[k] = 0; char *o = b; why[0] = 0;
  for (char *p = b, *next; *p; p = next) {
    size_t len = strcspn(p, "\n"); next = p + len + (p[len] == '\n'); int end = p[len]; p[len] = 0;
    if (strstr(p, "usb ") || strstr(p, "sd ") || strstr(p, "scsi") || strstr(p, "hub ") || strstr(p, "ehci") || strstr(p, "I/O error, dev") || strstr(p, "over-current")) {
      int tells = strstr(p, "disconnect") || strstr(p, "over-current") || strstr(p, "reset ") || strstr(p, "error -");
      if (tells || !told) { char *c = strstr(p, "] "); snprintf(why, sizeof why, "%s", c ? c + 2 : p); }
      told |= tells;
      memmove(o, p, len); o += len; *o++ = '\n';
    }
    if (!end) break;
  }
  if (o > b + k) o = b + k;
  *o = 0;
  return b;
}
// does it answer: its first sector, from the stick itself (not what's remembered of it)
static int answers(void) {
  static char raw[8192]; char *b = (char *)(((uintptr_t)raw + 4095) & ~(uintptr_t)4095);
  int fd = open(dev, O_RDONLY | O_CLOEXEC | (testDir ? 0 : O_DIRECT)); if (fd < 0) return 0;
  int ok = pread(fd, b, 512, 0) == 512; close(fd); return ok;
}
// there but not answering: off the bus and on again, as if pulled out and put back
static void replug(void) {
  char p[PATH_MAX], real[PATH_MAX], disk[64]; const char *s = strrchr(dev, '/'); if (testDir || !s) return;
  snprintf(disk, sizeof disk, "%s", s + 1); disk[strcspn(disk, "0123456789")] = 0;
  snprintf(p, sizeof p, "/sys/block/%s/device", disk); if (!realpath(p, real)) return;
  for (char *e; (e = strrchr(real, '/')) && e != real; *e = 0) {
    char v[PATH_MAX + 20], a[PATH_MAX + 20]; snprintf(v, sizeof v, "%s/idVendor", real); snprintf(a, sizeof a, "%s/authorized", real);
    if (access(v, F_OK) || access(a, W_OK)) continue;
    logm("the stick: off the bus and on again (%s)", real);
    for (int on = 0; on < 2; on++) { FILE *f = fopen(a, "w"); if (f) { fprintf(f, "%d", on); fclose(f); } nap(1000); }
    return;
  }
}
static int mountAt(const char *from) {
  umount2(mnt, MNT_DETACH);                // (files still open on the old one keep it, out of the way)
  if (testDir) { char d[400]; snprintf(d, sizeof d, "%s.d", from); return mount(d, mnt, NULL, MS_BIND, NULL); }
  return mount(from, mnt, "vfat", MS_NOATIME, NULL);
}
static int findAgain(void) {               // the stick, by whatever name it has now: 0 when it's mounted
  const char *dir = testDir ? testDir : "/dev";
  DIR *d = opendir(dir); if (!d) return -1;
  struct dirent *e; char names[16][300]; int n = 0;
  while ((e = readdir(d)) && n < 16) if (!strncmp(e->d_name, "sd", 2) && e->d_name[2] && e->d_name[3] == '1' && !e->d_name[4]) snprintf(names[n++], 300, "%s/%s", dir, e->d_name);
  closedir(d);
  for (int i = 0; i < n; i++) {
    snprintf(dev, sizeof dev, "%s", names[i]);
    if (!answers()) continue;
    if (mountAt(dev)) { logm("the stick: can't mount %s: %s", dev, strerror(errno)); continue; }
    if (!access(games, F_OK)) { if (!testDir && !access("/mnt2", F_OK)) { umount2("/mnt2", MNT_DETACH); mount(mnt, "/mnt2", NULL, MS_BIND, NULL); } return 0; }
    umount2(mnt, MNT_DETACH);              // (another stick: not ours)
  }
  return -1;
}
static void *watch(void *u) {
  (void)u;
  for (;;) {
    nap(500);
    if (answers()) continue;
    nap(200); if (answers()) continue;     // (once might be nothing)
    lost = 1; double t0 = nowS(), tried = t0;
    char *k = kernelLog();
    logm("THE STICK HAS DROPPED OUT (%s): %s", dev, why[0] ? why : "the kernel says nothing about it");
    char was[300]; snprintf(was, sizeof was, "%s", dev);
    while (findAgain()) {
      snprintf(dev, sizeof dev, "%s", was);
      nap(300);
      if (nowS() - tried > 8 && !access(dev, F_OK)) { replug(); tried = nowS(); }
    }
    char was2[200]; memcpy(was2, why, sizeof was2); char *k2 = kernelLog(), path[400]; memcpy(why, was2, sizeof why); snprintf(path, sizeof path, "%s/nexplay-usb.txt", mnt);
    struct stat st; FILE *f = fopen(path, !stat(path, &st) && st.st_size > 200000 ? "w" : "a");   // (not for ever longer)
    if (f) {
      fprintf(f, "=== the stick dropped out (%s) and was back after %.1f s as %s\n--- the kernel on USB and the stick, as it went\n%s--- and when it was back\n%s\n", was, nowS() - t0, dev, k ? k : "", k2 ? (k && !strncmp(k2, k, strlen(k)) ? k2 + strlen(k) : k2) : "");
      fflush(f); fsync(fileno(f)); fclose(f);
    }
    free(k); free(k2);
    lost = 0;
    if (backAgain) backAgain();
    logm("the stick is back after %.1f s, as %s", nowS() - t0, dev);
  }
  return NULL;
}
// nexplay's own program is on the stick, and the system reads parts of it only as they're wanted: all of it, kept in memory
static void keepProgram(void) {
  char exe[600], ln[900]; ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1); if (n <= 0) return;
  exe[n] = 0;
  FILE *f = fopen("/proc/self/maps", "r"); if (!f) return;
  int bad = 0;
  while (fgets(ln, sizeof ln, f)) {
    unsigned long a, b; char *p = strchr(ln, '/'); if (!p || sscanf(ln, "%lx-%lx", &a, &b) != 2) continue;
    p[strcspn(p, "\n")] = 0;
    if (!strcmp(p, exe) && mlock((void *)a, b - a)) bad = errno;
  }
  fclose(f);
  if (bad) logm("the stick: nexplay's program can't be kept in memory (%s)", strerror(bad));
}
void stick_start(const char *at, const char *gamesAt, void (*log)(const char *fmt, ...), void (*back)(void)) {
  logm = log; backAgain = back; testDir = getenv("NEXPLAY_TEST_STICK");
  snprintf(mnt, sizeof mnt, "%s", at); snprintf(games, sizeof games, "%s", gamesAt);
  if (testDir) snprintf(dev, sizeof dev, "%s/sda1", testDir);
  else {
    FILE *f = fopen("/proc/mounts", "r"); char ln[900], a[300], b[300], t[40]; if (!f) return;
    while (fgets(ln, sizeof ln, f)) if (sscanf(ln, "%299s %299s %39s", a, b, t) == 3 && !strcmp(b, mnt) && !strncmp(a, "/dev/sd", 7) && !strcmp(t, "vfat")) snprintf(dev, sizeof dev, "%s", a);
    fclose(f);
  }
  if (!dev[0]) return;
  if (!answers()) { logm("the stick: %s can't be read directly (%s): not watched", dev, strerror(errno)); return; }
  keepProgram();
  pthread_t th; if (!pthread_create(&th, NULL, watch, NULL)) logm("the stick: %s, watched in case it drops out", dev);
}
