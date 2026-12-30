// nexnet: brings a network interface up on THESpectrum, whose system has no tools for it: waits for the cable, asks the
// router for an address (DHCP), sets it, the route and the name servers, and renews it for as long as it runs.
//   nexnet eth0            once it's up it looks up a name, as nexplay does it, and says how that went
//   nexnet eth0 -once      ends after that (for tests)
#define _GNU_SOURCE                                        // (struct in_pktinfo)
#include <arpa/inet.h>
#include <errno.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <net/route.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static const char *ifn; static uint8_t mac[6]; static uint32_t xid;
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void say(const char *f, ...) { va_list a; va_start(a, f); printf("[%.1f] net: ", now()); vprintf(f, a); putchar('\n'); fflush(stdout); va_end(a); }
static const char *ip(uint32_t a) { static char b[4][16]; static int i; i = (i + 1) & 3; inet_ntop(AF_INET, &a, b[i], 16); return b[i]; }

static int req(unsigned long what, struct ifreq *r) {
  int s = socket(AF_INET, SOCK_DGRAM, 0); if (s < 0) return -1;
  snprintf(r->ifr_name, sizeof r->ifr_name, "%s", ifn); int e = ioctl(s, what, r); int k = errno; close(s); errno = k; return e;
}
static int setAddr(unsigned long what, uint32_t a) {
  struct ifreq r; memset(&r, 0, sizeof r); struct sockaddr_in *s = (struct sockaddr_in *)&r.ifr_addr;
  s->sin_family = AF_INET; s->sin_addr.s_addr = a; return req(what, &r);
}
static int carrier(void) {
  char p[80]; snprintf(p, sizeof p, "/sys/class/net/%s/carrier", ifn); FILE *f = fopen(p, "r"); if (!f) return -1;
  int c = fgetc(f); fclose(f); return c == '1';
}

typedef struct { uint32_t ip, mask, gw, server, dns[3]; int ndns; uint32_t lease; int type; } Lease;

typedef struct __attribute__((packed)) {
  uint8_t op, htype, hlen, hops; uint32_t xid; uint16_t secs, flags; uint32_t ciaddr, yiaddr, siaddr, giaddr;
  uint8_t chaddr[16], sname[64], file[128]; uint32_t magic; uint8_t opt[312];
} Dhcp;

static int dhcpSend(int s, int type, const Lease *l, int renew) {
  Dhcp d; memset(&d, 0, sizeof d); d.op = 1; d.htype = 1; d.hlen = 6; d.xid = xid; d.magic = htonl(0x63825363);
  if (renew) d.ciaddr = l->ip; else d.flags = htons(0x8000);   // (no address yet: the answer has to be a broadcast)
  memcpy(d.chaddr, mac, 6);
  uint8_t *o = d.opt; *o++ = 53; *o++ = 1; *o++ = type;
  *o++ = 61; *o++ = 7; *o++ = 1; memcpy(o, mac, 6); o += 6;
  static const char host[] = "nexplay"; *o++ = 12; *o++ = sizeof host - 1; memcpy(o, host, sizeof host - 1); o += sizeof host - 1;
  if (type == 3 && !renew) { *o++ = 50; *o++ = 4; memcpy(o, &l->ip, 4); o += 4; *o++ = 54; *o++ = 4; memcpy(o, &l->server, 4); o += 4; }
  *o++ = 55; *o++ = 4; *o++ = 1; *o++ = 3; *o++ = 6; *o++ = 51; *o++ = 255;
  struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(67), .sin_addr.s_addr = renew ? l->server : INADDR_BROADCAST };
  // out of our interface, said with the packet: there's no route to anywhere yet, and SO_BINDTODEVICE isn't in the
  // console's kernel (it was built without network devices)
  union { struct cmsghdr h; char b[CMSG_SPACE(sizeof(struct in_pktinfo))]; } c; memset(&c, 0, sizeof c);
  struct iovec v = { &d, sizeof d };
  struct msghdr m = { .msg_name = &to, .msg_namelen = sizeof to, .msg_iov = &v, .msg_iovlen = 1, .msg_control = &c, .msg_controllen = sizeof c };
  c.h.cmsg_level = IPPROTO_IP; c.h.cmsg_type = IP_PKTINFO; c.h.cmsg_len = CMSG_LEN(sizeof(struct in_pktinfo));
  struct in_pktinfo pi = { .ipi_ifindex = (int)if_nametoindex(ifn) }; memcpy(CMSG_DATA(&c.h), &pi, sizeof pi);
  return sendmsg(s, &m, 0) == (ssize_t)sizeof d ? 0 : -1;
}

// an answer to our request, within ms: its type (2 offer, 5 yes, 6 no), or 0
static int dhcpGet(int s, Lease *l, int ms) {
  double end = now() + ms / 1000.0; int left;
  while ((left = (int)((end - now()) * 1000)) > 0) {
    struct pollfd p = { s, POLLIN, 0 }; if (poll(&p, 1, left) <= 0) continue;
    Dhcp d; memset(&d, 0, sizeof d); ssize_t n = recv(s, &d, sizeof d, 0);
    if (n < 241 || d.op != 2 || d.xid != xid || d.magic != htonl(0x63825363) || memcmp(d.chaddr, mac, 6)) continue;
    Lease r; memset(&r, 0, sizeof r); r.ip = d.yiaddr; r.lease = 3600;
    const uint8_t *o = d.opt, *e = (const uint8_t *)&d + n;
    while (o < e && *o != 255) {
      if (!*o) { o++; continue; }
      if (o + 2 > e || o + 2 + o[1] > e) break;
      int t = o[0], k = o[1]; const uint8_t *v = o + 2;
      if (t == 53 && k >= 1) r.type = v[0];
      if (t == 1 && k >= 4) memcpy(&r.mask, v, 4);
      if (t == 3 && k >= 4) memcpy(&r.gw, v, 4);
      if (t == 54 && k >= 4) memcpy(&r.server, v, 4);
      if (t == 51 && k >= 4) { uint32_t x; memcpy(&x, v, 4); r.lease = ntohl(x); }
      if (t == 6) while (r.ndns < 3 && r.ndns < k / 4) { memcpy(&r.dns[r.ndns], v + 4 * r.ndns, 4); r.ndns++; }
      o += 2 + k;
    }
    if (r.type == 2 || r.type == 5) { if (!r.server) r.server = l->server; *l = r; return r.type; }
    if (r.type == 6) return 6;
  }
  return 0;
}

static int sock(uint32_t from) {
  int s = socket(AF_INET, SOCK_DGRAM, 0), one = 1; if (s < 0) return -1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one); setsockopt(s, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);
  struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(68), .sin_addr.s_addr = from };
  if (bind(s, (struct sockaddr *)&a, sizeof a)) { say("no socket: %s", strerror(errno)); close(s); return -1; }
  return s;
}

static int dhcp(Lease *l) {
  int s = sock(INADDR_ANY); if (s < 0) return -1;
  for (int i = 0; i < 5 && carrier() == 1; i++) {
    xid = (uint32_t)(now() * 1000) * 2654435761u ^ mac[5] ^ (uint32_t)i << 8;
    if (dhcpSend(s, 1, l, 0)) { say("can't send: %s", strerror(errno)); sleep(1); continue; }
    if (dhcpGet(s, l, 2000 + 1000 * i) != 2) continue;
    Lease offer = *l;
    if (dhcpSend(s, 3, &offer, 0) == 0 && dhcpGet(s, l, 4000) == 5) { close(s); return 0; }
  }
  close(s); return -1;
}

// the name servers: /etc/resolv.conf, or a copy bound over it if the system's own can't be written
static void names(const Lease *l) {
  char t[200] = ""; for (int i = 0; i < l->ndns; i++) sprintf(t + strlen(t), "nameserver %s\n", ip(l->dns[i]));
  if (!l->ndns) { say("the router gave no name servers"); return; }
  const char *etc = getenv("NEXNET_RESOLV"), *tmp = "/tmp/resolv.conf"; if (!etc) etc = "/etc/resolv.conf";
  FILE *f = fopen(tmp, "w"); if (!f || fputs(t, f) < 0) say("can't write %s", tmp);
  if (f) fclose(f);
  char got[200] = ""; f = fopen(etc, "r"); int there = f != 0; if (f) { got[fread(got, 1, sizeof got - 1, f)] = 0; fclose(f); }
  if (!strcmp(got, t)) return;                             // (a link to /tmp's, or bound over already)
  if (there && !mount(tmp, etc, 0, MS_BIND, 0)) return;        // (this boot only: nothing on the console changes)
  say("can't set the name servers (%s: %s)", etc, strerror(errno));
}

static int apply(const Lease *l) {
  uint32_t mask = l->mask ? l->mask : htonl(0xFFFFFF00);
  if (setAddr(SIOCSIFADDR, l->ip) || setAddr(SIOCSIFNETMASK, mask)) { say("can't set the address: %s", strerror(errno)); return -1; }
  if (l->gw) {
    struct rtentry r; memset(&r, 0, sizeof r); struct sockaddr_in *a;
    a = (struct sockaddr_in *)&r.rt_dst; a->sin_family = AF_INET; a = (struct sockaddr_in *)&r.rt_genmask; a->sin_family = AF_INET;
    a = (struct sockaddr_in *)&r.rt_gateway; a->sin_family = AF_INET; a->sin_addr.s_addr = l->gw;
    r.rt_flags = RTF_UP | RTF_GATEWAY; r.rt_dev = (char *)ifn;
    int s = socket(AF_INET, SOCK_DGRAM, 0); if (ioctl(s, SIOCADDRT, &r) && errno != EEXIST) say("can't set the route: %s", strerror(errno));
    close(s);
  }
  names(l);
  say("connected: address %s, mask %s, router %s, %d name server%s, for %u s", ip(l->ip), ip(mask), ip(l->gw), l->ndns, l->ndns == 1 ? "" : "s", l->lease);
  return 0;
}

static void check(void) {
  const char *h = getenv("NEXNET_TEST"); if (!h) h = "example.org";
  struct addrinfo q = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM }, *r = 0; double t = now(); int e = getaddrinfo(h, "80", &q, &r);
  if (e) { say("looking up a name failed: %s", gai_strerror(e)); return; }
  say("looking up a name works (%.0f ms)", (now() - t) * 1000); freeaddrinfo(r);
}

int main(int n, char **v) {
  if (n < 2) { fprintf(stderr, "nexnet INTERFACE [-once]\n"); return 2; }
  ifn = v[1]; int once = n > 2 && !strcmp(v[2], "-once"); struct ifreq r; memset(&r, 0, sizeof r);
  char p[96]; snprintf(p, sizeof p, "/proc/sys/net/ipv4/conf/%s/rp_filter", ifn); FILE *f = fopen(p, "w"); if (f) { fputs("0\n", f); fclose(f); }
  if (req(SIOCGIFHWADDR, &r)) { say("no %s: %s", ifn, strerror(errno)); return 1; }
  memcpy(mac, r.ifr_hwaddr.sa_data, 6);
  int said = 0;
  for (;;) {
    memset(&r, 0, sizeof r); if (req(SIOCGIFFLAGS, &r)) { say("%s is gone", ifn); return 1; }
    if (!(r.ifr_flags & IFF_UP)) { r.ifr_flags |= IFF_UP; if (req(SIOCSIFFLAGS, &r)) { say("can't start %s: %s", ifn, strerror(errno)); return 1; } sleep(3); }   // (its first word on the cable is a guess)
    double t = now(); int c;
    while ((c = carrier()) != 1) {
      if (c < 0 && if_nametoindex(ifn) == 0) { say("%s is gone", ifn); return 1; }
      if (!said && now() - t > 5) { said = 1; say("waiting for the network cable"); }
      if (once && now() - t > 15) return 1;
      usleep(200000);
    }
    Lease l; memset(&l, 0, sizeof l); said = 0;
    if (dhcp(&l)) { say("no address from the router"); if (once) return 1; sleep(5); continue; }
    if (apply(&l)) { if (once) return 1; sleep(5); continue; }
    check(); if (once) return 0;
    double got = now(), life = l.lease < 60 ? 60 : l.lease, next = got + life / 2;
    for (;;) {                                             // until the cable's out, or the lease has gone unrenewed
      sleep(1); c = carrier(); if (c < 0) { say("%s is gone", ifn); return 1; }
      if (!c) { sleep(2); if (carrier() != 1) { say("the cable is out"); break; } }
      if (now() < next) continue;
      if (now() > got + life) { say("the address has run out"); break; }
      int s = sock(l.ip), k = 0; Lease m = l; xid += 0x01000193;
      if (s >= 0) { if (!dhcpSend(s, 3, &m, 1)) k = dhcpGet(s, &m, 5000); close(s); }
      if (k == 6 || (k == 5 && m.ip != l.ip)) { say("the router wants another address"); break; }
      if (k == 5) { l = m; got = now(); life = l.lease < 60 ? 60 : l.lease; next = got + life / 2; } else next = now() + 60;
    }
    setAddr(SIOCSIFADDR, 0);
  }
}
