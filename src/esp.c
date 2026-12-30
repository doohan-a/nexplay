// esp: the Next's ESP-01, as a program sees it down UART 0. It answers the AT commands of Espressif's firmware (1.x's
// replies, which the Next's ESP usually has) and its connections are this machine's own: TCP and UDP, over IPv4.
//   What it has: AT, ATE, GMR, RST, RESTORE, UART(_CUR, _DEF), CWMODE, CWJAP, CWQAP, CWLAP, CIFSR, CIPSTATUS, CIPMUX,
//   CIPMODE (1: straight through, "+++" out of it), CIPDINFO, CIPSTO, CIPSTART, CIPSEND, CIPSENDEX, CIPCLOSE, CIPDOMAIN.
//   What it hasn't: SSL, being a server (CIPSERVER), PING, its access point. They answer ERROR, and the log says so.
// The network it says it has joined, and its address, are made up: a program can't learn this machine's from it.
// Everything runs on the emulation's thread and nothing there waits; only looking up a name has a thread of its own.
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
typedef SOCKET sock_t;
#define NOSOCK INVALID_SOCKET
#define sockClose closesocket
#define sockErr() WSAGetLastError()
#define AGAIN(e) ((e) == WSAEWOULDBLOCK || (e) == WSAEINPROGRESS)
#define MSG_NOSIGNAL 0
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
typedef int sock_t;
#define NOSOCK (-1)
#define sockClose close
#define sockErr() errno
#define AGAIN(e) ((e) == EWOULDBLOCK || (e) == EAGAIN || (e) == EINPROGRESS)
#endif
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp.h"

#define NLINK 5
#define SENDMAX 2048                       // (the most one AT+CIPSEND takes)
#define PACKET 1460                        // (the most one +IPD brings)
#define CONNECT_MS 10000                   // (this machine's time: how long a connection may take)

static void (*logFn)(const char *);
static void say(const char *fmt, ...) {
  char b[400]; va_list ap; if (!logFn) return;
  va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap); logFn(b);
}
static double wallMs(void) {
#ifdef _WIN32
  return (double)GetTickCount64();
#else
  struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
#endif
}

// ---------- to the Next: bytes, and the changes of speed among them (each once all before it has gone) ----------
#define RING 16384
#define NEWBAUD 0x80000000u
static uint32_t ring[RING]; static unsigned rIn, rOut;
static int baud = 115200;
static unsigned room(void) { return RING - (rIn - rOut); }
static void push(uint32_t v) { if (room()) ring[rIn++ % RING] = v; }
static void outn(const void *p, int n) { for (int i = 0; i < n; i++) push(((const uint8_t *)p)[i]); }
static void out(const char *fmt, ...) {
  char b[512]; va_list ap; va_start(ap, fmt); int n = vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
  outn(b, n < (int)sizeof b ? n : (int)sizeof b - 1);
}
static void ok(void) { out("\r\nOK\r\n"); }
static void error(void) { out("\r\nERROR\r\n"); }

// ---------- looking up a name, on a thread: whichever of the two is done with it last frees it ----------
typedef struct { char host[128]; int found; struct in_addr ip; int state; } job_t;   // (state: 0 looking, 1 done, 2 not wanted any more)
static void lookup(job_t *j) {
  struct addrinfo want, *got = NULL; memset(&want, 0, sizeof want); want.ai_family = AF_INET; want.ai_socktype = SOCK_STREAM;
  if (!getaddrinfo(j->host, NULL, &want, &got) && got) { j->ip = ((struct sockaddr_in *)got->ai_addr)->sin_addr; j->found = 1; }
  if (got) freeaddrinfo(got);
  if (__atomic_exchange_n(&j->state, 1, __ATOMIC_ACQ_REL) == 2) free(j);
}
#ifdef _WIN32
static DWORD WINAPI lookupThread(LPVOID p) { lookup(p); return 0; }
#else
static void *lookupThread(void *p) { lookup(p); return NULL; }
#endif
static job_t *jobStart(const char *host) {
  job_t *j = calloc(1, sizeof *j); if (!j) return NULL;
  snprintf(j->host, sizeof j->host, "%s", host);
  if (inet_pton(AF_INET, host, &j->ip) == 1) { j->found = 1; j->state = 1; return j; }
#ifdef _WIN32
  HANDLE h = CreateThread(NULL, 0, lookupThread, j, 0, NULL); if (!h) { free(j); return NULL; } CloseHandle(h);
#else
  pthread_t th; if (pthread_create(&th, NULL, lookupThread, j)) { free(j); return NULL; } pthread_detach(th);
#endif
  return j;
}
static int jobDone(job_t *j) { return __atomic_load_n(&j->state, __ATOMIC_ACQUIRE) == 1; }
static void jobDrop(job_t *j) { if (j && __atomic_exchange_n(&j->state, 2, __ATOMIC_ACQ_REL) == 1) free(j); }

// ---------- its state ----------
enum { L_FREE, L_LOOKUP, L_CONNECT, L_OPEN };
typedef struct {
  int st, udp, port, lport; sock_t s; job_t *job; struct sockaddr_in to; double since; char host[128];
  uint8_t out[SENDMAX]; int outN, outI;    // (being sent)
} link_t;
static link_t lk[NLINK];
enum { DO_NOTHING, DO_CONNECT, DO_SEND, DO_DOMAIN, DO_RESTART };
static int doing, doLink; static uint32_t doUntil; static job_t *domain;   // (the command not finished yet)
static uint32_t ms;                        // (the Next's own time)
static char cmd[512]; static int cmdN;
static int echo, mux, through, dinfo, wmode;
static int takeN, takeGot, takeLink; static uint8_t take[SENDMAX];   // (AT+CIPSEND's bytes, after its ">")
static int passing, passN; static uint32_t passAt; static uint8_t pass[SENDMAX];   // (straight through: what's come and not gone yet)
static int fitted;

static void linkFree(link_t *l) {
  if (l->s != NOSOCK) sockClose(l->s);
  jobDrop(l->job); l->job = NULL; l->s = NOSOCK; l->st = L_FREE; l->outN = l->outI = 0;
}
static void linkEnd(int i, int told) {     // (closed, by either end)
  linkFree(&lk[i]);
  if (passing) return;                     // (straight through: not a word of it, and only "+++" ends that. What's sent next connects again)
  if (told) { if (mux) out("%d,", i); out("CLOSED\r\n"); }
}
static void fresh(void) {
  for (int i = 0; i < NLINK; i++) linkFree(&lk[i]);
  jobDrop(domain); domain = NULL;
  doing = DO_NOTHING; cmdN = takeN = takeGot = passing = passN = 0; echo = 1; mux = through = dinfo = 0; wmode = 1;
}
int esp_online(void) {
  if (!fitted) return 0;
  if (domain) return 1;
  for (int i = 0; i < NLINK; i++) if (lk[i].st != L_FREE) return 1;
  return 0;
}

// ---------- connections ----------
static void nonBlocking(sock_t s) {
#ifdef _WIN32
  u_long on = 1; ioctlsocket(s, FIONBIO, &on);
#else
  fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK); fcntl(s, F_SETFD, FD_CLOEXEC);
#endif
}
static void connected(int i) {
  link_t *l = &lk[i]; struct sockaddr_in me; socklen_t n = sizeof me;
  l->st = L_OPEN; if (!getsockname(l->s, (struct sockaddr *)&me, &n)) l->lport = ntohs(me.sin_port);
  say("WiFi: connected to %s, %s port %d%s", l->host, l->udp ? "UDP" : "TCP", l->port, passing ? ", again" : "");
  if (passing) return;
  if (mux) out("%d,", i);
  out("CONNECT\r\n"); ok(); doing = DO_NOTHING;
}
static void connectFailed(int i, const char *why) {
  link_t *l = &lk[i]; say("WiFi: no connection to %s, %s port %d: %s", l->host, l->udp ? "UDP" : "TCP", l->port, why);
  linkFree(l); if (passing) { passN = 0; return; }
  doing = DO_NOTHING; error(); if (mux) out("%d,", i); out("CLOSED\r\n");
}
static void connecting(int i) {            // (one step of it: called each millisecond until it's made or not)
  link_t *l = &lk[i];
  if (l->st == L_LOOKUP) {
    if (!jobDone(l->job)) { if (wallMs() - l->since > CONNECT_MS) connectFailed(i, "the name wasn't found in time"); return; }
    if (!l->job->found) { if (!passing) out("DNS Fail\r\n"); connectFailed(i, "no such name (or no network)"); return; }
    memset(&l->to, 0, sizeof l->to); l->to.sin_family = AF_INET; l->to.sin_port = htons((uint16_t)l->port); l->to.sin_addr = l->job->ip;
    jobDrop(l->job); l->job = NULL;
    l->s = socket(AF_INET, l->udp ? SOCK_DGRAM : SOCK_STREAM, 0);
    if (l->s == NOSOCK) { connectFailed(i, "no socket"); return; }
    nonBlocking(l->s);
    if (l->udp && l->lport) {
      struct sockaddr_in me; memset(&me, 0, sizeof me); me.sin_family = AF_INET; me.sin_port = htons((uint16_t)l->lport); me.sin_addr.s_addr = htonl(INADDR_ANY);
      if (bind(l->s, (struct sockaddr *)&me, sizeof me)) { connectFailed(i, "its own port is taken"); return; }
    }
    if (!l->udp) { int one = 1; setsockopt(l->s, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof one); }
    if (!connect(l->s, (struct sockaddr *)&l->to, sizeof l->to)) { connected(i); return; }
    if (!AGAIN(sockErr())) { connectFailed(i, "refused, or no network"); return; }
    l->st = L_CONNECT; return;
  }
  fd_set w, x; FD_ZERO(&w); FD_ZERO(&x);
#ifndef _WIN32
  if (l->s >= FD_SETSIZE) { connectFailed(i, "too many files open"); return; }
#endif
  FD_SET(l->s, &w); FD_SET(l->s, &x);
  struct timeval none = { 0, 0 };
  if (select((int)l->s + 1, NULL, &w, &x, &none) > 0) {
    int e = 0; socklen_t n = sizeof e; getsockopt(l->s, SOL_SOCKET, SO_ERROR, (char *)&e, &n);
    if (e || !FD_ISSET(l->s, &w)) connectFailed(i, "refused, or not reached"); else connected(i);
  } else if (wallMs() - l->since > CONNECT_MS) connectFailed(i, "no answer");
}
static int sendSome(link_t *l) {           // 1 all gone, 0 not yet, -1 the connection's lost
  while (l->outI < l->outN) {
    int n = (int)send(l->s, (const char *)l->out + l->outI, l->outN - l->outI, MSG_NOSIGNAL);
    if (n < 0) { if (AGAIN(sockErr())) return 0; return -1; }
    l->outI += n;
  }
  l->outN = l->outI = 0; return 1;
}
static void receive(int i) {
  link_t *l = &lk[i]; static uint8_t b[PACKET];
  while (l->st == L_OPEN && room() > PACKET + 256) {   // (no room: it waits in the network, as TCP does)
    int n = (int)recv(l->s, (char *)b, sizeof b, 0);
    if (n < 0) {
      int e = sockErr(); if (AGAIN(e)) return;
      if (l->udp) return;                  // (nobody there to hear the last packet: UDP doesn't mind)
      linkEnd(i, 1); return;
    }
    if (!n) { if (l->udp) return; linkEnd(i, 1); return; }
    if (passing) { outn(b, n); continue; }
    char from[48] = ""; if (dinfo) { char ip[20] = "0.0.0.0"; inet_ntop(AF_INET, &l->to.sin_addr, ip, sizeof ip); snprintf(from, sizeof from, ",%s,%d", ip, l->port); }
    if (mux) out("\r\n+IPD,%d,%d%s:", i, n, from); else out("\r\n+IPD,%d%s:", n, from);
    outn(b, n);
  }
}

// ---------- commands ----------
#define MAXARG 8
static char *arg[MAXARG]; static int nArg;
static void splitArgs(char *p) {           // "a","b",3 -> a b 3 (a backslash keeps the next character)
  nArg = 0;
  while (nArg < MAXARG) {
    char *o = p; int q = 0; arg[nArg++] = p;
    for (; *p && (q || *p != ','); p++) { if (*p == '"') q = !q; else { if (*p == '\\' && p[1]) p++; *o++ = *p; } }
    int more = *p == ','; *o = 0; if (!more) return;
    p++;
  }
}
static int num(int i, int lo, int hi, int *v) {
  if (i >= nArg || !*arg[i]) return 0;
  char *e; long n = strtol(arg[i], &e, 10); if (*e || n < lo || n > hi) return 0;
  *v = (int)n; return 1;
}
static void cipStart(void) {
  int i = 0, k = 0, port, lport = 0;
  if (mux) { if (!num(k++, 0, NLINK - 1, &i)) { error(); return; } }
  if (nArg < k + 3 || !*arg[k + 1] || strlen(arg[k + 1]) > 127 || !num(k + 2, 1, 65535, &port)) { error(); return; }
  int udp = !strcmp(arg[k], "UDP");
  if (!udp && strcmp(arg[k], "TCP")) { say("WiFi: a connection by \"%s\" was asked for: only TCP and UDP are emulated", arg[k]); error(); return; }
  if (udp && nArg > k + 3 && *arg[k + 3] && !num(k + 3, 1, 65535, &lport)) { error(); return; }
  link_t *l = &lk[i];
  if (l->st != L_FREE) { out("ALREADY CONNECTED\r\n"); error(); return; }
  if (!(l->job = jobStart(arg[k + 1]))) { error(); return; }
  snprintf(l->host, sizeof l->host, "%s", arg[k + 1]);
  l->udp = udp; l->port = port; l->lport = lport; l->since = wallMs(); l->st = L_LOOKUP;
  doing = DO_CONNECT; doLink = i;
}
static void cipSend(void) {
  int i = 0, k = 0, n;
  if (mux) { if (!num(k++, 0, NLINK - 1, &i)) { error(); return; } }
  if (!num(k, 1, SENDMAX, &n)) { error(); return; }
  if (lk[i].st != L_OPEN) { out("link is not valid\r\n"); error(); return; }
  takeN = n; takeGot = 0; takeLink = i; ok(); out("> ");
}
static void flag(int *v, int hi) { int n; if (num(0, 0, hi, &n)) { *v = n; ok(); } else error(); }
static void uart(void) {                   // AT+UART_CUR=speed,8,1,0,0: "OK" at the old speed, then the new
  int b; if (!num(0, 300, 4608000, &b)) { error(); return; }
  ok(); push(NEWBAUD | (uint32_t)b);
}
static void command(char *c) {
  char *eq = strchr(c, '='), *a = eq ? eq + 1 : NULL; int ask = 0; size_t n = strlen(c);
  if (strncmp(c, "AT", 2)) { error(); return; }
  if (eq) *eq = 0; else if (n && c[n - 1] == '?') { c[n - 1] = 0; ask = 1; }
  c += 2;
  // (the _CUR and _DEF pairs: for now, or kept for next time; nothing is kept here)
  n = strlen(c); if (n > 4 && (!strcmp(c + n - 4, "_CUR") || !strcmp(c + n - 4, "_DEF"))) c[n - 4] = 0;
  if (a && *a == '?') { ok(); return; }    // (AT+X=?: is there such a command)
  splitArgs(a ? a : c + strlen(c));
  int set = a != NULL, run = !set && !ask;
  #define IS(name) (!strcmp(c, name))
  if (!*c && run) { ok(); return; }
  if (IS("E0") || IS("E1")) { echo = c[1] == '1'; ok(); return; }
  if (IS("+GMR")) { out("AT version:1.7.0.0(nexplay)\r\nSDK version:3.0.0(nexplay)\r\n"); ok(); return; }
  if (IS("+RST") || IS("+RESTORE")) { ok(); fresh(); doing = DO_RESTART; doUntil = ms + 300; return; }
  if (IS("+UART") || IS("+CIOBAUD")) { if (set) uart(); else { out("+UART:%d,8,1,0,0\r\n", baud); ok(); } return; }
  if (IS("+CWMODE")) { if (set) flag(&wmode, 3); else { out("+CWMODE:%d\r\n", wmode); ok(); } return; }
  if (IS("+CWJAP")) {
    if (ask) { out("+CWJAP:\"nexplay\",\"02:00:00:00:00:01\",1,-40\r\n"); ok(); }
    else if (set) { out("WIFI CONNECTED\r\nWIFI GOT IP\r\n"); ok(); } else error();   // (any name and password will do: neither is looked at)
    return;
  }
  if (IS("+CWQAP") || IS("+CWAUTOCONN") || IS("+CIPSTO") || IS("+SLEEP")) { ok(); return; }
  if (IS("+CWLAP")) { out("+CWLAP:(3,\"nexplay\",-40,\"02:00:00:00:00:01\",1)\r\n"); ok(); return; }
  if (IS("+CIFSR")) { out("+CIFSR:STAIP,\"192.168.4.2\"\r\n+CIFSR:STAMAC,\"02:00:00:00:00:02\"\r\n"); ok(); return; }
  if (IS("+CIPSTATUS")) {
    int any = 0; for (int i = 0; i < NLINK; i++) if (lk[i].st == L_OPEN) any = 1;
    out("STATUS:%d\r\n", any ? 3 : 2);
    for (int i = 0; i < NLINK; i++) if (lk[i].st == L_OPEN) {
      char ip[20] = "0.0.0.0"; inet_ntop(AF_INET, &lk[i].to.sin_addr, ip, sizeof ip);
      out("+CIPSTATUS:%d,\"%s\",\"%s\",%d,%d,0\r\n", i, lk[i].udp ? "UDP" : "TCP", ip, lk[i].port, lk[i].lport);
    }
    ok(); return;
  }
  if (IS("+CIPMUX")) {
    if (!set) { out("+CIPMUX:%d\r\n", mux); ok(); return; }
    for (int i = 0; i < NLINK; i++) if (lk[i].st != L_FREE) { out("link is builded\r\n"); error(); return; }   // (its own words)
    if (through && strcmp(arg[0], "0")) { error(); return; }   // (many at once, no; one, as it is, yes)
    flag(&mux, 1); return;
  }
  if (IS("+CIPMODE")) { if (!set) { out("+CIPMODE:%d\r\n", through); ok(); } else if (mux) error(); else flag(&through, 1); return; }
  if (IS("+CIPDINFO")) { if (set) flag(&dinfo, 1); else { out("+CIPDINFO:%d\r\n", dinfo); ok(); } return; }
  if (IS("+CIPSTART") && set) { cipStart(); return; }
  if ((IS("+CIPSEND") || IS("+CIPSENDEX")) && set) { cipSend(); return; }
  if (IS("+CIPSEND") && run) {
    if (!through || lk[0].st != L_OPEN) { error(); return; }
    ok(); out("\r\n>"); passing = 1; passN = 0; return;
  }
  if (IS("+CIPCLOSE")) {
    int i = 0, any = 0;
    if (mux) {
      if (!set || !num(0, 0, NLINK, &i)) { error(); return; }
      if (i == NLINK) { for (i = 0; i < NLINK; i++) if (lk[i].st != L_FREE) linkEnd(i, 1); ok(); return; }
    }
    if (lk[i].st != L_FREE) { any = 1; linkEnd(i, 1); }
    if (any) ok(); else error();
    return;
  }
  if (IS("+CIPDOMAIN") && set) { if (*arg[0] && (domain = jobStart(arg[0]))) doing = DO_DOMAIN; else error(); return; }
  { static char said[8][24]; static int nSaid; int k; for (k = 0; k < nSaid; k++) if (!strncmp(said[k], c, 23)) break;
    if (k == nSaid && nSaid < 8) { snprintf(said[nSaid++], 24, "%s", c); say("WiFi: AT%s was asked for: not emulated", c); } }
  error();
}

// ---------- the UART's other end ----------
static void put(uint8_t c) {               // a byte from the Next
  if (passing) { if (passN < (int)sizeof pass) pass[passN++] = c; passAt = ms; return; }
  if (takeN) {                             // (AT+CIPSEND's bytes: not echoed)
    take[takeGot++] = c; if (takeGot < takeN) return;
    link_t *l = &lk[takeLink]; int n = takeN; takeN = 0;
    out("\r\nRecv %d bytes\r\n", n);
    if (l->st != L_OPEN) { error(); return; }
    memcpy(l->out, take, n); l->outN = n; l->outI = 0; doing = DO_SEND; doLink = takeLink; return;
  }
  if (doing) { if (c == '\n' && doing != DO_RESTART) out("\r\nbusy %c...\r\n", doing == DO_SEND ? 's' : 'p'); cmdN = 0; return; }
  if (echo) { if (c == '\n' && cmdN && cmd[cmdN - 1] == '\r') push('\r'); push(c); }
  if (cmdN == (int)sizeof cmd - 1) { if (c == '\n') { cmdN = 0; error(); } return; }   // (far too long a line: none of it's done)
  if (c != '\n' || !cmdN || cmd[cmdN - 1] != '\r') { if (cmdN < (int)sizeof cmd - 1) cmd[cmdN++] = c; return; }   // (a line ends CR LF, both)
  cmd[--cmdN] = 0; cmdN = 0; command(cmd);
}
static int get(void) {                     // the next byte for the Next, or -1
  while (rIn != rOut) { uint32_t v = ring[rOut++ % RING]; if (!(v & NEWBAUD)) return (int)v; baud = (int)(v & ~NEWBAUD); }
  return -1;
}
static int speed(void) { return baud; }
static void tick(void) {                   // each millisecond of the Next's time
  ms++;
  switch (doing) {
    case DO_CONNECT: connecting(doLink); break;
    case DO_SEND: { int r = sendSome(&lk[doLink]); if (r) { doing = DO_NOTHING; if (r > 0) out("\r\nSEND OK\r\n"); else { out("\r\nSEND FAIL\r\n"); linkEnd(doLink, 1); } } break; }
    case DO_DOMAIN: if (jobDone(domain)) {
      char ip[20]; if (domain->found) { inet_ntop(AF_INET, &domain->ip, ip, sizeof ip); out("+CIPDOMAIN:%s\r\n", ip); ok(); } else { out("DNS Fail\r\n"); error(); }
      jobDrop(domain); domain = NULL; doing = DO_NOTHING;
    } break;
    case DO_RESTART: if ((int32_t)(ms - doUntil) >= 0) { doing = DO_NOTHING; out("\r\nready\r\nWIFI CONNECTED\r\nWIFI GOT IP\r\n"); } break;
  }
  if (passing) {                           // (a packet goes after 20 ms' quiet, or full)
    link_t *l = &lk[0];
    int go = passN && (ms - passAt >= 20 || passN >= PACKET), off = go && passN == 3 && !memcmp(pass, "+++", 3);
    if (l->st == L_LOOKUP || l->st == L_CONNECT) {         // (connecting again: what's to go waits)
      if (go && passN >= 3 && !memcmp(pass + passN - 3, "+++", 3)) { linkFree(l); passing = passN = 0; } else connecting(0);
    } else if (l->outN) { if (sendSome(l) < 0) linkEnd(0, 1); }
    else if (go) {
      if (off) passing = 0;
      else if (l->st == L_FREE) {
        if ((l->job = jobStart(l->host))) { l->since = wallMs(); l->st = L_LOOKUP; } else passN = 0;
        return;
      } else { memcpy(l->out, pass, passN); l->outN = passN; l->outI = 0; if (sendSome(l) < 0) linkEnd(0, 1); }
      passN = 0;
    }
  }
  if (!takeN && doing != DO_SEND) for (int i = 0; i < NLINK; i++) if (lk[i].st == L_OPEN) receive(i);
}
static void restart(void) { fresh(); rIn = rOut = 0; baud = 115200; doing = DO_RESTART; doUntil = ms + 300; }   // (its reset line: nextreg 0x02 bit 7)

void esp_start(void (*log)(const char *line)) {
  static const nx_wifi_t DEV = { put, get, speed, tick, restart };
#ifdef _WIN32
  static int up; if (!up) { WSADATA w; if (WSAStartup(MAKEWORD(2, 2), &w)) return; up = 1; }
#endif
  static int once; if (!once) { once = 1; for (int i = 0; i < NLINK; i++) lk[i].s = NOSOCK; }
  logFn = log; fresh(); rIn = rOut = 0; baud = 115200; ms = 0; fitted = 1;
  nx_wifi(&DEV);
}
void esp_stop(void) { nx_wifi(NULL); if (fitted) { fresh(); fitted = 0; } }
