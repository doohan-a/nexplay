// nextpi: runs a Raspberry Pi program written for the Next's Pi (see nextpi.h).
// The KS2 and KS3 Nexts give the Pi Zero an SPI link into their memory. A program on the Pi opens /dev/spidev0.0 and
// asks for transfers with ioctl(SPI_IOC_MESSAGE). Here the same program, unchanged, runs under ptrace: it opens
// /dev/null in the link's place, and as each of its SPI ioctls comes back, the transfer is done here, on the core's
// memory (nx_spi_slave), and its answer put in the program's buffers. The Z80 goes on meanwhile on its own thread, as
// on the Next. (THESpectrum's kernel is a 3.4: no seccomp filters, so every system call stops the program twice; its
// programs make few.)
// Its sound: the sound devices aren't there for it, so it plays through "aplay", which is this player again
// (pi_aplay_main), passing the samples on down a pipe that pi_sound reads.
#ifdef __linux__
#define _GNU_SOURCE
#define _LARGEFILE64_SOURCE                      // (musl's pread64, in pivm-arm.c's static build)
#endif
#include "nextpi.h"
#include "nextcore.h"
#ifdef __linux__
#include <stdarg.h>
#include <sys/ioctl.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/prctl.h>
#include <sys/ptrace.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#ifndef __WALL
#define __WALL 0x40000000
#endif
#ifndef F_SETPIPE_SZ
#define F_SETPIPE_SZ 1031
#endif
#define SND_RATE 44100

// the registers a system call uses
#if defined __arm__
typedef struct user_regs regs_t;
#define R_NR(r) ((r).uregs[7])
#define R_A0(r) ((r).uregs[0])
#define R_A1(r) ((r).uregs[1])
#define R_A2(r) ((r).uregs[2])
#define R_RET(r) ((r).uregs[0])
#define R_SP(r) ((r).uregs[13])
#define ELF_MACH 40
#elif defined __x86_64__
typedef struct user_regs_struct regs_t;
#define R_NR(r) ((r).orig_rax)
#define R_A0(r) ((r).rdi)
#define R_A1(r) ((r).rsi)
#define R_A2(r) ((r).rdx)
#define R_RET(r) ((r).rax)
#define R_SP(r) ((r).rsp)
#define ELF_MACH 62
#elif defined __i386__
typedef struct user_regs_struct regs_t;
#define R_NR(r) ((r).orig_eax)
#define R_A0(r) ((r).ebx)
#define R_A1(r) ((r).ecx)
#define R_A2(r) ((r).edx)
#define R_RET(r) ((r).eax)
#define R_SP(r) ((r).esp)
#define ELF_MACH 3
#elif defined __aarch64__
typedef struct user_regs_struct regs_t;               // (x8 still holds the call's number when it comes back)
#define R_NR(r) ((r).regs[8])
#define R_A0(r) ((r).regs[0])
#define R_A1(r) ((r).regs[1])
#define R_A2(r) ((r).regs[2])
#define R_RET(r) ((r).regs[0])
#define R_SP(r) ((r).sp)
#define ELF_MACH 183
#else
#error "nextpi: this processor's system call registers"
#endif
#ifndef NT_PRSTATUS
#define NT_PRSTATUS 1
#endif
#if defined __aarch64__                                  // (arm64 has no PTRACE_GETREGS: the register-set calls)
static int getRegs(pid_t tid, regs_t *r) { struct iovec v = { r, sizeof *r }; return ptrace(PTRACE_GETREGSET, tid, (void *)NT_PRSTATUS, &v) ? -1 : 0; }
static void setRegs(pid_t tid, regs_t *r) { struct iovec v = { r, sizeof *r }; ptrace(PTRACE_SETREGSET, tid, (void *)NT_PRSTATUS, &v); }
#else                                                   // (as ever: THESpectrum's 3.4 kernel on ARM)
static int getRegs(pid_t tid, regs_t *r) { return ptrace(PTRACE_GETREGS, tid, 0, r) ? -1 : 0; }
static void setRegs(pid_t tid, regs_t *r) { ptrace(PTRACE_SETREGS, tid, 0, r); }
#endif

static void (*say_)(const char *);
static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...) {
  char b[600]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
  if (say_) say_(b);
}
static double nowS(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec / 1e9; }

#define DIR_ "/tmp/nexplay-pi"
static char prog_[1100], args_[256], self_[900];   // (self_: the player's own path, asked as it starts: stick.h)
static pthread_t th; static int running; static volatile int stopping, onceOnly, ended;
static volatile pid_t child;
static int sndR = -1, sndW = -1;
#ifndef __arm__                                     // (pivm.c: the Pi's own programs, in an ARM computer qemu emulates)
#include "pivm.h"
#define VM(x) if (inVm) { x; }
static int inVm;
int pi_apart(void) { return vm_here(); }
#else
#define VM(x)
int pi_apart(void) { return 0; }
#endif
static int wantTty, ttyM = -1, ttyLog = -1; static char ttyS[64], qemu_[300], qemuL[600];   // (qemu_: what runs it, if not this processor)

// ---------- the program's memory ----------
static int memFd = -1;
static int peek(uintptr_t a, void *b, size_t n) { return pread64(memFd, b, n, (off64_t)a) == (ssize_t)n; }
static int poke(uintptr_t a, const void *b, size_t n) { return pwrite64(memFd, b, n, (off64_t)a) == (ssize_t)n; }

// ---------- an SPI message: its transfers (struct spi_ioc_transfer, 32 bytes) end to end are one transaction ----------
typedef struct { uint64_t tx, rx; uint32_t len, hz; uint16_t delay; uint8_t bits, csChange, txn, rxn, wdelay, pad; } xfer_t;
static unsigned long nMsg, nBytes;
static long spiMessage(unsigned cmd, uintptr_t arg) {
  static uint8_t tx[1 << 17], rx[1 << 17];
  int nx = (int)((cmd >> 16) & 0x3FFF) / 32; xfer_t x[16];
  if (nx < 1 || nx > 16) return -EINVAL;
  if (!peek(arg, x, nx * sizeof *x)) return -EFAULT;
  size_t total = 0, at = 0;
  for (int i = 0; i < nx; i++) {
    if (total + x[i].len > sizeof tx) return -EMSGSIZE;
    if (x[i].tx) { if (!peek((uintptr_t)x[i].tx, tx + total, x[i].len)) return -EFAULT; } else memset(tx + total, 0, x[i].len);
    total += x[i].len;
    if (i + 1 < nx && !x[i].csChange) continue;      // (chip select goes up after the last, or where it's asked to)
    nx_spi_slave(tx + at, rx + at, total - at); at = total;
  }
  for (int i = 0, o = 0; i < nx; o += x[i++].len) if (x[i].rx && !poke((uintptr_t)x[i].rx, rx + o, x[i].len)) return -EFAULT;
  nMsg++; nBytes += total;
  return (long)total;
}

// ---------- its threads, each stopped at every system call ----------
typedef struct { pid_t tid; int in; int own; uintptr_t saved, saved1, saved2; int path; } thr_t;   // (path: 1 + the argument its path was changed in)
static thr_t thr[64];
static thr_t *thrOf(pid_t tid, int make) {
  thr_t *f = NULL;
  for (int i = 0; i < 64; i++) { if (thr[i].tid == tid) return &thr[i]; if (!thr[i].tid && !f) f = &thr[i]; }
  if (make && f) { memset(f, 0, sizeof *f); f->tid = tid; return f; }
  return NULL;
}
// memfd_create, for a kernel older than 3.17 (THESpectrum's is 3.4): a program packed with UPX 5 unpacks itself into one.
// The call is made an open of a file here instead
#if defined __arm__
#define NR_MEMFD 385
#elif defined __x86_64__
#define NR_MEMFD 319
#elif defined __i386__
#define NR_MEMFD 356
#endif
#ifdef NR_MEMFD
static int noMemfd(void) {
  static int no = -1;
  if (no < 0) { long f = syscall(NR_MEMFD, "nexplay", 0u); no = getenv("NEXPLAY_NO_MEMFD") ? 1 : f < 0 && errno == ENOSYS; if (f >= 0) close((int)f); }
  return no;
}
static void memfdToFile(thr_t *t, regs_t *r) {
  static const char to[] = DIR_ "/unpacked"; uintptr_t at = (R_SP(*r) - 1024) & ~(uintptr_t)15;
  if (!poke(at, to, sizeof to)) return;
  t->saved = R_A0(*r); t->saved1 = R_A1(*r); t->saved2 = R_A2(*r); t->path = 3;
  R_A0(*r) = at; R_A1(*r) = O_RDWR | O_CREAT | O_TRUNC; R_A2(*r) = 0700;
#if defined __arm__
  setRegs(t->tid, r); ptrace(23 /* PTRACE_SET_SYSCALL */, t->tid, 0, (void *)(uintptr_t)SYS_open);
#else
  R_NR(*r) = SYS_open; setRegs(t->tid, r);
#endif
}
#endif
static void sysEnter(thr_t *t) {
  regs_t r; if (getRegs(t->tid, &r)) return;
#ifdef NR_MEMFD
  if ((long)R_NR(r) == NR_MEMFD && noMemfd()) { memfdToFile(t, &r); return; }
#endif
  long nr = (long)R_NR(r); int arg = nr == SYS_openat ? 1 : 0;
#ifdef SYS_open
  if (nr != SYS_openat && nr != SYS_open) return;
#else
  if (nr != SYS_openat) return;
#endif
  uintptr_t pa = arg ? R_A1(r) : R_A0(r); char path[32]; memset(path, 0, sizeof path);
  for (int i = 0; i < 31; i++) if (!peek(pa + i, path + i, 1) || !path[i]) break;
  const char *to = !strncmp(path, "/dev/spidev", 11) ? "/dev/null" : !strncmp(path, "/dev/snd/", 9) ? "/dev/snd/none" : NULL;
  if (!to) return;
  if (to[5] == 'n') say(qemu_[0] ? "Pi: the program opened its link (%s): not there through qemu" : "Pi: the program opened its link (%s)", path);
  uintptr_t at = (R_SP(r) - 1024) & ~(uintptr_t)15;  // (the new name, under its stack)
  if (!poke(at, to, strlen(to) + 1)) return;
  t->saved = pa; t->path = 1 + arg;
  if (arg) R_A1(r) = at; else R_A0(r) = at;
  setRegs(t->tid, &r);
}
static void sysExit(thr_t *t) {
  regs_t r; if (getRegs(t->tid, &r)) return;
  if (t->path) {                                     // (the register as it was: the program may still use it)
    if (t->path == 3) {                              // (memfd_create's: the file needs no name now)
      R_A1(r) = t->saved1; R_A2(r) = t->saved2; remove(DIR_ "/unpacked");
#if defined __x86_64__ || defined __i386__
      R_A0(r) = t->saved;
#endif
      t->path = 0; setRegs(t->tid, &r); return;
    }
    if (t->path == 2) R_A1(r) = t->saved;
#if defined __x86_64__ || defined __i386__
    else R_A0(r) = t->saved;                         // (on ARM the result is in it)
#endif
    t->path = 0; setRegs(t->tid, &r); return;
  }
  if ((long)R_NR(r) != SYS_ioctl) return;
  unsigned cmd = (unsigned)R_A1(r);
  if (((cmd >> 8) & 0xFF) != 'k') return;            // (SPI's ioctls, which /dev/null refused)
  long v = 0;
  if ((cmd & 0xFF) == 0) v = spiMessage(cmd, (uintptr_t)R_A2(r));
  R_RET(r) = v; setRegs(t->tid, &r);   // (its mode, bits and speed: fine)
}

// ---------- running it ----------
static pid_t launch(void) {
  char *argv[38]; int n = 0; static char a[256]; snprintf(a, sizeof a, "%s", args_);
  char base[300]; const char *sl = strrchr(prog_, '/'); snprintf(base, sizeof base, DIR_ "/%s", sl ? sl + 1 : prog_);
  if (qemu_[0]) { argv[n++] = qemu_; if (qemuL[0]) { argv[n++] = "-L"; argv[n++] = qemuL; } }
  argv[n++] = base; for (char *sv, *p = strtok_r(a, " \t", &sv); p && n < 37; p = strtok_r(NULL, " \t", &sv)) argv[n++] = p;
  argv[n] = NULL;
  char cwd[1100]; snprintf(cwd, sizeof cwd, "%s", prog_); { char *e = strrchr(cwd, '/'); if (e) *e = 0; else strcpy(cwd, "."); }
  char path[1200]; { const char *p = getenv("PATH"); snprintf(path, sizeof path, DIR_ ":%s", p ? p : "/bin:/usr/bin"); }
  char sfd[16]; snprintf(sfd, sizeof sfd, "%d", sndW);
  char *env[] = { NULL, NULL, "HOME=/tmp", NULL }; static char e0[1300], e1[40];
  snprintf(e0, sizeof e0, "PATH=%s", path); snprintf(e1, sizeof e1, "NEXPLAY_PI_SOUND=%s", sfd); env[0] = e0; env[1] = e1;
  pid_t parent = getpid(), p = fork();
  if (p) return p;
  prctl(PR_SET_PDEATHSIG, SIGKILL);                  // (never outlives the player)
  if (getppid() != parent) _exit(1);
  int nul = open("/dev/null", O_RDWR), lg = open(DIR_ "/log.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644);
  dup2(nul, 0); dup2(lg >= 0 ? lg : nul, 1); dup2(lg >= 0 ? lg : nul, 2);
  if (ttyM >= 0) { setsid(); int s = open(ttyS, O_RDWR); if (s >= 0) { ioctl(s, TIOCSCTTY, 0); dup2(s, 0); dup2(s, 1); dup2(s, 2); } }
  for (int i = 3; i < 256; i++) if (i != sndW) close(i);      // (the player's screen, sound and files aren't its)
  if (chdir(cwd)) { }
  for (int i = 1; i < 32; i++) signal(i, SIG_DFL);
  ptrace(PTRACE_TRACEME, 0, 0, 0);
  raise(SIGSTOP);
  execve(qemu_[0] ? qemu_ : base, argv, env);
  _exit(127);
}
static void killAll(void) {
  for (int i = 0; i < 64; i++) if (thr[i].tid) kill(thr[i].tid, SIGKILL);
  if (child > 0) kill(child, SIGKILL);
}
static int once(void) {                              // runs it to its end: its exit status, -1 if it couldn't be started
  memset(thr, 0, sizeof thr);
  pid_t p = launch(); if (p < 0) return -1;
  int st, status = -1;
  if (waitpid(p, &st, __WALL) != p || !WIFSTOPPED(st)) return -1;
  ptrace(PTRACE_SETOPTIONS, p, 0, (void *)(uintptr_t)(PTRACE_O_TRACESYSGOOD | PTRACE_O_TRACECLONE | PTRACE_O_TRACEFORK | PTRACE_O_TRACEVFORK | PTRACE_O_TRACEEXEC));
  child = p; thrOf(p, 1);
  char mp[40]; snprintf(mp, sizeof mp, "/proc/%d/mem", (int)p);
  memFd = open(mp, O_RDWR | O_CLOEXEC);
  ptrace(PTRACE_SYSCALL, p, 0, 0);
  for (;;) {
    pid_t w = waitpid(-1, &st, __WALL | __WNOTHREAD);      // (only what this thread started: the player's other children aren't its)
    if (w < 0) { if (errno == EINTR) continue; break; }
    thr_t *t = thrOf(w, 0);
    if (WIFEXITED(st) || WIFSIGNALED(st)) {
      if (t) t->tid = 0;
      if (w == p) { status = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st); killAll(); }
      continue;
    }
    if (!WIFSTOPPED(st)) continue;
    if (stopping) { killAll(); ptrace(PTRACE_CONT, w, 0, 0); continue; }
    int sig = WSTOPSIG(st), ev = st >> 16, pass = 0;
    if (!t) { t = thrOf(w, 1); if (!t) { ptrace(PTRACE_DETACH, w, 0, 0); continue; } if (sig == SIGSTOP) sig = 0; }   // (a new thread's first stop)
    if (sig == (SIGTRAP | 0x80)) { t->in = !t->in; if (t->in) sysEnter(t); else sysExit(t); }
    else if (sig == SIGTRAP && ev == PTRACE_EVENT_EXEC) {
      if (w != p) { t->tid = 0; ptrace(PTRACE_DETACH, w, 0, 0); continue; }     // (its aplay: on its own from here)
      if (memFd >= 0) close(memFd);                  // (a new program, so new memory)
      memFd = open(mp, O_RDWR | O_CLOEXEC);
      if (memFd < 0) say("Pi: can't reach its memory (%s)", strerror(errno));
    }
    else if (sig == SIGTRAP && ev) { }
    else pass = sig;
    ptrace(PTRACE_SYSCALL, w, 0, (void *)(uintptr_t)pass);
  }
  if (memFd >= 0) close(memFd);
  memFd = -1; child = 0;
  return status;
}
static void *runner(void *u) {
  (void)u; int quick = 0;
  while (!stopping) {
    double t0 = nowS(); nMsg = nBytes = 0;
    int r = once(); double ran = nowS() - t0;
    if (stopping) break;
    say("Pi: the program ended (%d) after %.1f s: %lu transfers, %lu KB", r, ran, nMsg, nBytes >> 10);
    if (onceOnly) break;
    quick = ran < 1 ? quick + 1 : 0;                 // (RainSPI's stops when the Next has asked nothing for 3 seconds: again, then)
    if (r == -1 || r == 127 || quick >= 3) { say("Pi: not started again"); break; }
    usleep(100000);
  }
  ended = 1;
  return NULL;
}
static int copyFile(const char *from, const char *to) {     // (to /tmp, where it can be run: a stick's files often can't)
  FILE *f = fopen(from, "rb"), *g; if (!f) return -1;
  remove(to); g = fopen(to, "wb"); if (!g) { fclose(f); return -1; }
  static char b[65536]; size_t k; int bad = 0;
  while ((k = fread(b, 1, sizeof b, f)) > 0) if (fwrite(b, 1, k, g) != k) bad = 1;
  fclose(f); if (fclose(g)) bad = 1;
  return bad || chmod(to, 0755) ? -1 : 0;
}
// the system file a program not built whole ("dynamic") is started by, when it isn't here: without it, it can't run
static int noLoader(const char *prog, char *out, size_t n) {
  uint8_t h[64], p[56]; int bad = 0; FILE *f = fopen(prog, "rb"); if (!f) return 0;
  if (fread(h, 1, sizeof h, f) == sizeof h && !memcmp(h, "\177ELF", 4)) {
    int w = h[4] == 2; uint64_t at = 0; memcpy(&at, h + (w ? 32 : 28), w ? 8 : 4);
    int size = h[w ? 54 : 42] | h[w ? 55 : 43] << 8, count = h[w ? 56 : 44] | h[w ? 57 : 45] << 8;
    for (int i = 0; i < count && size <= (int)sizeof p; i++) {
      if (fseek(f, (long)(at + (uint64_t)i * size), SEEK_SET) || fread(p, 1, size, f) != (size_t)size) break;
      uint32_t type; memcpy(&type, p, 4); if (type != 3) continue;      // (PT_INTERP)
      uint64_t o = 0; memcpy(&o, p + (w ? 8 : 4), w ? 8 : 4);
      memset(out, 0, n); if (fseek(f, (long)o, SEEK_SET) || !fread(out, 1, n - 1, f)) break;
      bad = access(out, F_OK) != 0; break;
    }
  }
  fclose(f); return bad;
}
// qemu's user-mode ARM, for the Pi's own programs on a PC (Debian's and Ubuntu's qemu-user), and the ARM system's files for
// those that need them: $QEMU_LD_PREFIX, or where libc6-armhf-cross puts them
static int findQemu(void) {
  static const char *const N[] = { "qemu-arm", "qemu-arm-static" }; char p[2000], *sv; const char *e = getenv("PATH");
  snprintf(p, sizeof p, "%s", e ? e : "/usr/bin:/bin"); qemu_[0] = qemuL[0] = 0;
  for (char *d = strtok_r(p, ":", &sv); d && !qemu_[0]; d = strtok_r(NULL, ":", &sv))
    for (int i = 0; i < 2 && !qemu_[0]; i++) { snprintf(qemu_, sizeof qemu_, "%.250s/%s", d, N[i]); if (access(qemu_, X_OK)) qemu_[0] = 0; }
  if (!qemu_[0]) return 0;
  e = getenv("QEMU_LD_PREFIX"); snprintf(qemuL, sizeof qemuL, "%s", e ? e : access("/usr/arm-linux-gnueabihf/lib", F_OK) ? "" : "/usr/arm-linux-gnueabihf");
  return 1;
}
void pi_tty(int on) { wantTty = on; }
static void ttyOpen(void) {                          // (115200 baud, as the Pi's shell is)
  ttyM = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC); if (ttyM < 0) return;
  if (grantpt(ttyM) || unlockpt(ttyM) || ptsname_r(ttyM, ttyS, sizeof ttyS)) { close(ttyM); ttyM = -1; return; }
  struct termios t; if (!tcgetattr(ttyM, &t)) { cfsetispeed(&t, B115200); cfsetospeed(&t, B115200); tcsetattr(ttyM, TCSANOW, &t); }
  ttyLog = 2048;
}
void pi_put(uint8_t c) { VM(vm_put(c); return) if (ttyM >= 0 && write(ttyM, &c, 1) != 1) { static int said; if (!said++) say("Pi: the program isn't reading what it's sent"); } }
int pi_get(void) {
  VM(return vm_get())
  static uint8_t b[4096]; static int n, i, of = -1;
  if (of != ttyM) { of = ttyM; n = i = 0; }
  if (ttyM < 0) return -1;
  if (i >= n) {
    i = 0; n = (int)read(ttyM, b, sizeof b); if (n <= 0) { n = 0; return -1; }
    if (ttyLog > 0) { FILE *f = fopen(DIR_ "/log.txt", "ab"); if (f) { fwrite(b, 1, (size_t)(n < ttyLog ? n : ttyLog), f); fclose(f); } ttyLog -= n; }   // (its first words, for why it stopped)
  }
  return b[i++];
}
int pi_baud(void) {
  VM(return vm_baud())
  static const struct { speed_t s; int v; } B[] = { { B9600, 9600 }, { B19200, 19200 }, { B38400, 38400 }, { B57600, 57600 }, { B115200, 115200 }, { B230400, 230400 }, { B460800, 460800 },
    { B500000, 500000 }, { B576000, 576000 }, { B921600, 921600 }, { B1000000, 1000000 }, { B1152000, 1152000 }, { B1500000, 1500000 }, { B2000000, 2000000 }, { B2500000, 2500000 }, { B3000000, 3000000 } };
  struct termios t; if (ttyM < 0 || tcgetattr(ttyM, &t)) return 115200;
  speed_t s = cfgetospeed(&t); for (size_t i = 0; i < sizeof B / sizeof *B; i++) if (B[i].s == s) return B[i].v;
  return 115200;
}
int pi_start(const char *prog, const char *args, void (*log)(const char *)) {
  pi_stop(); say_ = log; qemu_[0] = 0;
  { uint8_t h[20]; FILE *f = fopen(prog, "rb"); size_t k = f ? fread(h, 1, 20, f) : 0; if (f) fclose(f);
#ifndef __arm__
    if (k == 20 && !memcmp(h, "\177ELF", 4) && h[18] == 40 && vm_here()) { int t = wantTty; wantTty = 0; if (vm_start(prog, args, t, log)) return -1; inVm = 1; return 0; }
#endif
    if (k == 20 && !memcmp(h, "\177ELF", 4) && h[18] != ELF_MACH && !(h[18] == 40 && findQemu())) {
      say("Pi: %s can't run here: it's built for %s, and this machine isn't", prog, h[18] == 40 ? "the Pi (32-bit ARM)" : h[18] == 183 ? "64-bit ARM" : h[18] == 62 ? "a PC" : "another processor");
      if (h[18] == 40) say("Pi: (with qemu-user installed it could)");
      return -1; } }
  { char ld[128]; if (!qemu_[0] && noLoader(prog, ld, sizeof ld)) { say("Pi: %s can't run here: it needs %s, which this system hasn't got (a static build of it would run)", prog, ld); return -1; } }
  snprintf(prog_, sizeof prog_, "%s", prog); snprintf(args_, sizeof args_, "%s", args);
  char to[300], self[900]; const char *sl = strrchr(prog, '/');
  mkdir(DIR_, 0755); snprintf(to, sizeof to, DIR_ "/%s", sl ? sl + 1 : prog);
  if (copyFile(prog, to)) { say("Pi: can't copy %s to " DIR_, prog); return -1; }
  snprintf(self, sizeof self, "%s", self_);
  remove(DIR_ "/aplay"); if (self[0]) { if (symlink(self, DIR_ "/aplay")) say("Pi: no sound (%s)", strerror(errno)); }
  int fd[2]; if (pipe(fd)) return -1;
  sndR = fd[0]; sndW = fd[1];
  fcntl(sndR, F_SETFL, O_NONBLOCK); fcntl(sndR, F_SETFD, FD_CLOEXEC); fcntl(sndW, F_SETPIPE_SZ, 8192);
  if (wantTty) ttyOpen();
  wantTty = 0; stopping = onceOnly = ended = 0;
  if (pthread_create(&th, NULL, runner, NULL)) { close(sndR); close(sndW); sndR = sndW = -1; if (ttyM >= 0) close(ttyM); ttyM = -1; return -1; }
  running = 1; say("Pi: running %s %s%s%s", prog, args, qemu_[0] ? " through " : "", qemu_);
  return 0;
}
void pi_stop(void) {
  VM(vm_stop(); inVm = 0; return)
  if (!running) return;
  stopping = 1;
  // (killed until its thread sees it: it may be between two runs)
  struct timespec ts;
  for (;;) {
    pid_t c = child; if (c > 0) kill(c, SIGKILL);
    clock_gettime(CLOCK_REALTIME, &ts); ts.tv_nsec += 20000000; if (ts.tv_nsec >= 1000000000) { ts.tv_nsec -= 1000000000; ts.tv_sec++; }
    int e = pthread_timedjoin_np(th, NULL, &ts); if (!e) break;
    if (e != ETIMEDOUT) { say("Pi: its thread: %s", strerror(e)); break; }
  }
  running = 0; close(sndR); close(sndW); sndR = sndW = -1; if (ttyM >= 0) close(ttyM); ttyM = -1;   // (its aplay ends: the pipe's gone)
}

void pi_once(void) { VM(vm_once(); return) onceOnly = 1; }
int pi_alive(void) { VM(return vm_alive()) return running && !ended; }

// ---------- finding it ----------
int pi_find(const char *nexPath, char *out, size_t n) {
  char dir[1000], name[300]; const char *sl = strrchr(nexPath, '/');
  snprintf(dir, sizeof dir, "%.*s", sl ? (int)(sl - nexPath) : 1, sl ? nexPath : ".");
  snprintf(name, sizeof name, "%s", sl ? sl + 1 : nexPath); { char *d = strrchr(name, '.'); if (d) *d = 0; }
  DIR *d = opendir(dir); if (!d) return 0;
  struct dirent *e; int got = 0;
  while (!got && (e = readdir(d))) {
    if (strcasecmp(e->d_name, name)) continue;
    snprintf(out, n, "%s/%s", dir, e->d_name);
    uint8_t h[20]; FILE *f = fopen(out, "rb"); if (!f) continue;
    got = fread(h, 1, 20, f) == 20 && !memcmp(h, "\177ELF", 4) && (h[18] == ELF_MACH || (h[18] == 40 && pi_apart())); fclose(f);   // (a folder isn't)
  }
  closedir(d); return got;
}

// ---------- its sound ----------
void pi_sound(float *buf, int n, int rate) {
  static int16_t in[2 * 4096]; static int have, pos; static double frac; static float cur; static int dry = 1;
  VM(vm_sound(buf, n, rate); return)
  if (sndR < 0) { have = pos = 0; dry = 1; return; }
  if (dry) { int w = 0; if (ioctl(sndR, FIONREAD, &w) || w < 4096) return; dry = 0; }   // (after a gap: 23 ms in hand first)
  double step = (double)SND_RATE / rate;
  for (int i = 0; i < n; i++) {                      // (each sample the mean of those it covers, left and right)
    float sum = 0; int k = 0;
    for (frac += step; frac >= 1; frac -= 1) {
      if (pos >= have) {
        ssize_t got = read(sndR, in, sizeof in);
        have = got > 0 ? (int)(got / 4) : 0; pos = 0;
        if (!have) { frac = 0; dry = 1; return; }    // (nothing ready: silence)
      }
      sum += (in[pos * 2] + in[pos * 2 + 1]) / 65536.0f; pos++; k++;
    }
    if (k) cur = sum / k;
    buf[i] += cur * 0.6f;
  }
}
void pi_aplay_main(int argc, char **argv) {
  const char *b = strrchr(argv[0], '/'), *s = getenv("NEXPLAY_PI_SOUND");
  if (!s || strcmp(b ? b + 1 : argv[0], "aplay")) { ssize_t k = readlink("/proc/self/exe", self_, sizeof self_ - 1); self_[k > 0 ? k : 0] = 0; return; }
  int out = atoi(s), ch = 1, rate = 8000;            // (aplay's own defaults)
  for (int i = 1; i + 1 < argc; i++) { if (!strcmp(argv[i], "-c")) ch = atoi(argv[i + 1]); if (!strcmp(argv[i], "-r")) rate = atoi(argv[i + 1]); }
  if (ch < 1 || ch > 2 || rate < 1000) _exit(1);
  static int16_t in[2048], o[2 * 2048]; int k = 0; double at = 0;
  for (;;) {
    ssize_t got = read(0, in, (size_t)(1024 * ch)); if (got <= 0) break;
    while (got % (2 * ch)) { ssize_t m = read(0, (char *)in + got, (size_t)(2 * ch - got % (2 * ch))); if (m <= 0) _exit(0); got += m; }
    for (int i = 0; i < got / 2 / ch; i++)
      for (at += SND_RATE; at >= rate; at -= rate) {
        o[k * 2] = in[i * ch]; o[k * 2 + 1] = in[i * ch + ch - 1];
        if (++k == 512) { k = 0; if (write(out, o, 512 * 4) != 512 * 4) _exit(0); }
      }
  }
  _exit(0);
}
#endif                                         // (Windows: pivm.c)
