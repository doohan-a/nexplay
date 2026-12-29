// pivm: runs one of the Pi's own programs in an ARM computer emulated by qemu (see pivm.h). In the pi-qemu folder beside
// the player: qemu-system-arm (on Linux, or the system's own), a Linux kernel for it (vmlinuz-lts), its first program
// (nextpi-arm: pivm-arm.c) and, for programs that aren't static builds, an ARM system's libraries (lib).
#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include "nextpi.h"
#include "nextcore.h"
#include "pivm.h"
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
typedef SOCKET sock_t;
#define NOSOCK INVALID_SOCKET
#define SHUT_RDWR SD_BOTH
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <fcntl.h>
typedef int sock_t;
#define NOSOCK (-1)
#define closesocket close
#endif
#include <dirent.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

static sock_t lis = NOSOCK, sock = NOSOCK; static void (*say_)(const char *);
static int running; static volatile int up, ended, once, quitting, speed_;
static pthread_t thr; static pthread_mutex_t ringMu = PTHREAD_MUTEX_INITIALIZER, sendMu = PTHREAD_MUTEX_INITIALIZER;
static char initrd[400], bootLog[400];
#define RING 32768
static int16_t ring[RING]; static unsigned rIn, rOut; static int dry = 1;
static uint8_t tty[PIVM_WAY * 2]; static volatile unsigned tIn, tOut; static unsigned tSaid;
static uint8_t typed[4096]; static int nTyped;
static void say(const char *f, ...) { char b[700]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); if (say_) say_(b); }

// ---------- the system's part: where the player is, and qemu's process ----------
#ifdef _WIN32
#define QEMU "qemu-system-arm.exe"
static HANDLE proc, job;
static void folder(char *out, size_t n) { char me[MAX_PATH]; DWORD k = GetModuleFileNameA(NULL, me, sizeof me); char *sl = k && k < sizeof me ? strrchr(me, '\\') : NULL; if (sl) *sl = 0; snprintf(out, n, "%s", sl ? me : "."); }
static void tempName(char *out, size_t n, const char *end) { char t[MAX_PATH]; GetTempPathA(sizeof t, t); snprintf(out, n, "%snexplay-pi-%lu%s", t, GetCurrentProcessId(), end); }
static int procGone(void) { return !proc || WaitForSingleObject(proc, 0) != WAIT_TIMEOUT; }
static int procStart(char *const *argv, const char *dir) {
  char cmd[4000]; int k = 0;
  for (int i = 0; argv[i]; i++) { if (strchr(argv[i], '"')) return -1; k += snprintf(cmd + k, sizeof cmd - (size_t)k, "%s\"%s\"", i ? " " : "", argv[i]); if (k >= (int)sizeof cmd) return -1; }
  SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
  STARTUPINFOA si; PROCESS_INFORMATION pi; memset(&si, 0, sizeof si); si.cb = sizeof si;
  HANDLE nul = CreateFileA("NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
  si.dwFlags = STARTF_USESTDHANDLES; si.hStdInput = si.hStdOutput = si.hStdError = nul;
  int ok = CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, dir, &si, &pi);
  CloseHandle(nul); if (!ok) return -1;
  if (!job) {                                        // (it never outlives the player, however that ends)
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION l; memset(&l, 0, sizeof l); l.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    job = CreateJobObjectA(NULL, NULL); if (job) SetInformationJobObject(job, JobObjectExtendedLimitInformation, &l, sizeof l);
  }
  if (job) AssignProcessToJobObject(job, pi.hProcess);
  ResumeThread(pi.hThread); CloseHandle(pi.hThread); proc = pi.hProcess; return 0;
}
static void procKill(void) { if (proc) TerminateProcess(proc, 0); }
static void procStop(void) { if (proc) { TerminateProcess(proc, 0); WaitForSingleObject(proc, 2000); CloseHandle(proc); proc = NULL; } }
static sock_t listener(void) {
  static int ws; WSADATA w; if (!ws && WSAStartup(MAKEWORD(2, 2), &w)) return NOSOCK;
  ws = 1; return WSASocketW(AF_INET, SOCK_STREAM, 0, NULL, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
}
#else
#define QEMU "qemu-system-arm"
static pid_t proc;
static void folder(char *out, size_t n) { char me[900]; ssize_t k = readlink("/proc/self/exe", me, sizeof me - 1); me[k > 0 ? k : 0] = 0; char *sl = strrchr(me, '/'); if (sl) *sl = 0; snprintf(out, n, "%s", sl ? me : "."); }
static char tmp_[40];                                // (a folder of our own in /tmp: nobody else's file or link is written)
static void tempName(char *out, size_t n, const char *end) { if (!tmp_[0]) { strcpy(tmp_, "/tmp/nexplay-vm-XXXXXX"); if (!mkdtemp(tmp_)) strcpy(tmp_, "/nowhere"); } snprintf(out, n, "%s/pi%s", tmp_, end); }
static int procGone(void) { if (proc > 0 && waitpid(proc, NULL, WNOHANG) == proc) proc = 0; return proc <= 0; }
static int procStart(char *const *argv, const char *dir) {
  pid_t parent = getpid(); proc = fork();
  if (proc) return proc < 0 ? -1 : 0;
  prctl(PR_SET_PDEATHSIG, SIGKILL); if (getppid() != parent) _exit(1);      // (never outlives the player)
  int nul = open("/dev/null", O_RDWR); dup2(nul, 0); dup2(nul, 1); dup2(nul, 2);
  for (int i = 3; i < 256; i++) close(i);
  if (chdir(dir)) _exit(127);
  execv(argv[0], argv); _exit(127);
}
static void procKill(void) { if (proc > 0) kill(proc, SIGKILL); }
static void procStop(void) { if (proc > 0) { kill(proc, SIGKILL); waitpid(proc, NULL, 0); } proc = 0; }
static sock_t listener(void) { return socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0); }
#endif
static int there(const char *p) { FILE *f = fopen(p, "rb"); if (f) fclose(f); return f != NULL; }
static void part(const char *name, char *out, size_t n) { char d[900]; folder(d, sizeof d); snprintf(out, n, "%s/pi-qemu/%s", d, name); }
static int qemu(char *out, size_t n) {               // pi-qemu's, or on Linux the system's
  part(QEMU, out, n); if (there(out)) return 1;
#ifndef _WIN32
  char p[2000], *sv; const char *e = getenv("PATH"); snprintf(p, sizeof p, "%s", e ? e : "/usr/bin");
  for (char *d = strtok_r(p, ":", &sv); d; d = strtok_r(NULL, ":", &sv)) { snprintf(out, n, "%s/" QEMU, d); if (!access(out, X_OK)) return 1; }
#endif
  return 0;
}
static int here(void) { char p[1000]; part("vmlinuz-lts", p, sizeof p); if (!there(p)) return 0; part("nextpi-arm", p, sizeof p); return there(p) && qemu(p, sizeof p); }

// ---------- the link ----------
static int get(void *p, int n) { char *b = p; while (n) { int r = (int)recv(sock, b, (size_t)n, 0); if (r <= 0) return 0; b += r; n -= r; } return 1; }
static int put(const void *p, int n) { const char *b = p; while (n) { int r = (int)send(sock, b, (size_t)n, MSG_NOSIGNAL); if (r <= 0) return 0; b += r; n -= r; } return 1; }
static int send_(char op, const void *d, uint32_t n) {
  uint8_t h[5]; h[0] = (uint8_t)op; memcpy(h + 1, &n, 4);
  pthread_mutex_lock(&sendMu); int ok = put(h, 5) && put(d, (int)n); pthread_mutex_unlock(&sendMu); return ok;
}
static void flush(void) { if (nTyped && up) { send_('T', typed, (uint32_t)nTyped); nTyped = 0; } }
static int connected(void) {                         // (qemu connects as it starts)
  for (int i = 0; i < 1500 && !quitting && !procGone(); i++) {
    fd_set r; struct timeval t = { 0, 20000 }; FD_ZERO(&r); FD_SET(lis, &r);
    if (select((int)lis + 1, &r, NULL, NULL, &t) > 0) { sock = accept(lis, NULL, NULL); int on = 1; setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, (char *)&on, sizeof on); return sock != NOSOCK; }
  }
  return 0;
}
static void *reader(void *u) {
  (void)u; static uint8_t d[PIVM_MSG + 1], a[PIVM_MSG]; uint8_t h[5];
  if (connected()) while (get(h, 5)) {
    uint32_t n; memcpy(&n, h + 1, 4);
    if (n > PIVM_MSG || !get(d, (int)n)) break;
    if (h[0] == 'S') { nx_spi_slave(d, a, n); if (!send_('S', a, n)) break; }
    else if (h[0] == 'A') {
      pthread_mutex_lock(&ringMu);
      for (uint32_t i = 0; i < n / 2; i++) { int16_t s; memcpy(&s, d + i * 2, 2); ring[rIn++ % RING] = s; }
      if (rIn - rOut > 882 * 8) rOut = rIn - 882 * 3;            // (too far behind: catch up)
      pthread_mutex_unlock(&ringMu);
    }
    else if (h[0] == 'L') { d[n] = 0; say("%s", (char *)d); }
    else if (h[0] == 'T') { for (uint32_t i = 0; i < n && tIn - tOut < sizeof tty; i++) { tty[tIn % sizeof tty] = d[i]; __sync_synchronize(); tIn++; } }
    else if (h[0] == 'B' && n == 4) { int b; memcpy(&b, d, 4); speed_ = b; }
    else if (h[0] == 'H') { up = 1; __sync_synchronize(); if (once) send_('O', NULL, 0); remove(initrd); }   // (once: it may be said twice)
    else if (h[0] == 'E') ended = 1;
  }
  if (!up && !quitting) {                            // (never got going: its kernel's last words)
    char t[400] = ""; FILE *f = fopen(bootLog, "rb"); if (f) { if (fseek(f, -399, SEEK_END)) rewind(f); size_t k = fread(t, 1, 399, f); t[k] = 0; fclose(f); }
    say("Pi: qemu's computer didn't start. %s", t);
  }
  ended = 1;
  return NULL;
}

// ---------- the emulated computer's files: a cpio archive, which its kernel unpacks as it starts ----------
static int cpioIno;
static void cpioPut(FILE *f, const char *name, unsigned mode, const void *d, unsigned n) {
  static const char zero[4]; unsigned nl = (unsigned)strlen(name) + 1; int con = (mode & 0170000) == 0020000;   // (the console: 5, 1)
  fprintf(f, "070701%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X", ++cpioIno, mode, 0u, 0u, 1u, 0u, n, 0u, 0u, con ? 5u : 0u, con ? 1u : 0u, nl, 0u);
  fwrite(name, 1, nl, f); fwrite(zero, 1, (4 - (110 + nl) % 4) % 4, f);
  if (n) fwrite(d, 1, n, f);
  fwrite(zero, 1, (4 - n % 4) % 4, f);
}
static int cpioFile(FILE *f, const char *name, const char *from) {
  FILE *g = fopen(from, "rb"); if (!g) return -1;
  fseek(g, 0, SEEK_END); long n = ftell(g); rewind(g);
  char *d = n >= 0 && n < 128 << 20 ? malloc((size_t)n + 1) : NULL; int bad = !d || fread(d, 1, (size_t)n, g) != (size_t)n;
  if (!bad) cpioPut(f, name, 0100755, d, (unsigned)n);
  free(d); fclose(g); return bad ? -1 : 0;
}
static int makeInitrd(const char *prog, const char *args, int tt) {
  char p[1000], q[1300], to[320], run[700]; const char *b = prog;
  for (const char *c = prog; *c; c++) if (*c == '/' || *c == '\\') b = c + 1;
  FILE *f = fopen(initrd, "wb"); if (!f) return -1;
  cpioIno = 0; cpioPut(f, "dev", 0040755, NULL, 0); cpioPut(f, "dev/console", 0020600, NULL, 0); cpioPut(f, "lib", 0040755, NULL, 0); cpioPut(f, "pi", 0040755, NULL, 0);
  part("nextpi-arm", p, sizeof p); int bad = cpioFile(f, "init", p);
  part("lib", p, sizeof p); DIR *d = opendir(p);
  if (d) {
    for (struct dirent *e; (e = readdir(d)); ) if (e->d_name[0] != '.') { snprintf(q, sizeof q, "%s/%.255s", p, e->d_name); snprintf(to, sizeof to, "lib/%.255s", e->d_name); if (cpioFile(f, to, q)) bad = 1; }
    closedir(d);
  }
  snprintf(to, sizeof to, "pi/%.250s", b); if (cpioFile(f, to, prog)) bad = 1;
  snprintf(run, sizeof run, "%d\n/pi/%.250s\n%s\n", tt, b, args); cpioPut(f, "pi.run", 0100644, run, (unsigned)strlen(run));
  cpioPut(f, "TRAILER!!!", 0, NULL, 0);
  if (ferror(f)) bad = 1;
  if (fclose(f)) bad = 1;
  return bad ? -1 : 0;
}

static void shut(void) {
  if (sock != NOSOCK) closesocket(sock);
  if (lis != NOSOCK) closesocket(lis);
  sock = lis = NOSOCK; remove(initrd); remove(bootLog);
#ifndef _WIN32
  if (tmp_[0]) { rmdir(tmp_); tmp_[0] = 0; }
#endif
}
static void stop(void) {
  if (!running) return;
  quitting = 1; procKill(); if (sock != NOSOCK) shutdown(sock, SHUT_RDWR);      // (qemu first: its end closing is what ends a read on Windows)
  pthread_join(thr, NULL); procStop(); shut(); running = 0;
}
static int start(const char *prog, const char *args, int tt, void (*log)(const char *)) {
  stop(); say_ = log;
  rIn = rOut = tIn = tOut = tSaid = 0; dry = 1; nTyped = 0; up = ended = once = quitting = 0; speed_ = 115200;
  char q[1000], dir[1000], cha[120], ser[440];
  if (!here() || !qemu(q, sizeof q)) { say("Pi: %s is for the Pi's own processor, and there's no pi-qemu folder beside the player to run it", prog); return -1; }
  tempName(initrd, sizeof initrd, ".img"); tempName(bootLog, sizeof bootLog, ".txt");
  if (makeInitrd(prog, args, tt)) { say("Pi: can't make qemu's files"); shut(); return -1; }
  struct sockaddr_in a; socklen_t al = sizeof a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  lis = listener();
  if (lis == NOSOCK || bind(lis, (struct sockaddr *)&a, sizeof a) || listen(lis, 1) || getsockname(lis, (struct sockaddr *)&a, &al)) { say("Pi: no port for qemu"); shut(); return -1; }
  part("", dir, sizeof dir); dir[strlen(dir) - 1] = 0;
  snprintf(cha, sizeof cha, "socket,id=link,host=127.0.0.1,port=%d,nodelay=on", ntohs(a.sin_port)); snprintf(ser, sizeof ser, "file:%s", bootLog);
  char *argv[] = { q, "-M", "virt", "-cpu", "cortex-a15", "-m", "256", "-nodefaults", "-no-user-config", "-no-reboot", "-display", "none", "-chardev", cha, "-serial", ser,
    "-global", "virtio-mmio.force-legacy=false", "-device", "virtio-serial-device,max_ports=1", "-device", "virtconsole,chardev=link",
    "-kernel", "vmlinuz-lts", "-initrd", initrd, "-append", "console=ttyAMA0 quiet panic=-1 mem=240M", NULL };
  if (procStart(argv, dir)) { say("Pi: qemu didn't start"); shut(); return -1; }
  if (pthread_create(&thr, NULL, reader, NULL)) { procStop(); shut(); return -1; }
  running = 1; say("Pi: running %s %s in qemu", prog, args);
  return 0;
}
static void putc_(uint8_t c) { if (nTyped < (int)sizeof typed) typed[nTyped++] = c; if (nTyped >= 512) flush(); }
static int getc_(void) {
  flush();
  if (tOut == tIn) return -1;
  int c = tty[tOut % sizeof tty]; __sync_synchronize(); tOut++;
  if (tOut - tSaid >= PIVM_WAY / 4) { uint32_t n = tOut - tSaid; tSaid = tOut; send_('K', &n, 4); }
  return c;
}
static int baud(void) { flush(); return speed_; }    // (pishell.c asks each millisecond)
static void once_(void) { once = 1; __sync_synchronize(); if (up) send_('O', NULL, 0); }
static int alive(void) { return running && !ended && !procGone(); }
static void sound(float *buf, int n, int rate) {
  static double frac; static float cur; if (!running) return;
  double step = 44100.0 / rate;
  pthread_mutex_lock(&ringMu);
  if (dry && rIn - rOut >= 882 * 3) dry = 0;
  for (int i = 0; i < n && !dry; i++) {              // (each sample the mean of those it covers)
    float sum = 0; int k = 0;
    for (frac += step; frac >= 1; frac -= 1) { if (rOut == rIn) { dry = 1; frac = 0; break; } sum += ring[rOut++ % RING] / 32768.0f; k++; }
    if (k) cur = sum / (float)k;
    if (!dry) buf[i] += cur;
  }
  pthread_mutex_unlock(&ringMu);
}

#ifdef _WIN32
static int wantTty;
int pi_apart(void) { return here(); }
void pi_tty(int on) { wantTty = on; }
int pi_start(const char *prog, const char *args, void (*log)(const char *)) { int t = wantTty; wantTty = 0; return start(prog, args, t, log); }
void pi_stop(void) { stop(); }
void pi_put(uint8_t c) { putc_(c); }
int pi_get(void) { return getc_(); }
int pi_baud(void) { return baud(); }
void pi_once(void) { once_(); }
int pi_alive(void) { return alive(); }
void pi_sound(float *b, int n, int r) { sound(b, n, r); }
void pi_aplay_main(int c, char **v) { (void)c; (void)v; }
int pi_find(const char *nexPath, char *out, size_t n) {          // (the .nex's name and no extension, as nextpi.c's)
  snprintf(out, n, "%s", nexPath);
  char *dot = strrchr(out, '.'); if (dot && !strpbrk(dot, "\\/")) *dot = 0; else return 0;
  uint8_t h[20]; FILE *f = fopen(out, "rb"); if (!f) return 0;
  int ok = fread(h, 1, 20, f) == 20 && !memcmp(h, "\177ELF", 4) && h[18] == 40; fclose(f); return ok && here();
}
#else
int vm_here(void) { return here(); }
int vm_start(const char *prog, const char *args, int tt, void (*log)(const char *)) { return start(prog, args, tt, log); }
void vm_stop(void) { stop(); }
void vm_put(uint8_t c) { putc_(c); }
int vm_get(void) { return getc_(); }
int vm_baud(void) { return baud(); }
void vm_once(void) { once_(); }
int vm_alive(void) { return alive(); }
void vm_sound(float *b, int n, int r) { sound(b, n, r); }
#endif
