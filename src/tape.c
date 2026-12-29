// tape: see tape.h. TZX is as its specification 1.20 has it (worldofspectrum.org's "TZX format"): every block but the
// compressed kind of CSW recording. A block's pulses each turn the signal over; a pause leaves it low.
#include "tape.h"
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t *p; size_t n, cap; int level, bad; const uint8_t *d; size_t len; } sig_t;
#define MOST (48u << 20)                             // (stretches: hours of tape)
static void put(sig_t *s, uint32_t v) {
  if (s->n == s->cap) {
    size_t c = s->cap ? s->cap * 2 : 65536; uint32_t *q = c <= MOST ? realloc(s->p, c * sizeof *q) : NULL;
    if (!q) { s->bad = 1; return; }
    s->p = q; s->cap = c;
  }
  s->p[s->n++] = v;
}
static void hold(sig_t *s, uint32_t t) { while (t && !s->bad) { uint32_t k = t < TAPE_STOP - 1 ? t : TAPE_STOP - 1; put(s, k | (s->level ? TAPE_HIGH : 0)); t -= k; } }
static void pulse(sig_t *s, uint32_t t) { hold(s, t); s->level ^= 1; }
static void pulses(sig_t *s, uint32_t t, uint32_t n) { while (n-- && !s->bad) pulse(s, t); }
static void pauseMs(sig_t *s, uint32_t ms) { if (!ms) return; hold(s, 3500); s->level = 0; if (ms > 1) hold(s, (ms - 1) * 3500); }   // (a millisecond for the last pulse's edge)
static void bits(sig_t *s, const uint8_t *d, size_t len, int last, uint32_t zero, uint32_t one) {
  for (size_t i = 0; i < len && !s->bad; i++) for (int b = 7, e = i == len - 1 ? 8 - last : 0; b >= e; b--) pulses(s, d[i] >> b & 1 ? one : zero, 2);
}
static void standard(sig_t *s, const uint8_t *d, size_t len, uint32_t ms) {
  if (len) { pulses(s, 2168, d[0] < 128 ? 8063 : 3223); pulse(s, 667); pulse(s, 735); bits(s, d, len, 8, 855, 1710); }
  pauseMs(s, ms);
}

static uint32_t rd(const uint8_t *d, int n) { uint32_t v = 0; while (n--) v = v << 8 | d[n]; return v; }
// block 0x19: pulses from a table of symbols, for the pilot (with repeats) and the data (some bits for each)
static void symbol(sig_t *s, const uint8_t *def, int np) {
  int f = def[0] & 3; if (f == 1) s->level ^= 1; else if (f >= 2) s->level = f == 3;   // (0: turn over, as ever; 1: as it was; 2: low; 3: high)
  for (int i = 0; i < np; i++) { uint32_t t = rd(def + 1 + i * 2, 2); if (!t) { break; } pulse(s, t); }
}
static int general(sig_t *s, const uint8_t *b, size_t len) {
  if (len < 14) return -1;
  uint32_t ms = rd(b, 2), totp = rd(b + 2, 4), totd = rd(b + 8, 4); int npp = b[6], asp = b[7] ? b[7] : 256, npd = b[12], asd = b[13] ? b[13] : 256;
  const uint8_t *p = b + 14, *end = b + len;
  if (totp) {
    const uint8_t *def = p; size_t sz = (size_t)asp * (1 + 2 * (size_t)npp); if ((size_t)(end - p) < sz + (size_t)totp * 3 || totp > len) return -1;
    p += sz;
    for (uint32_t i = 0; i < totp; i++, p += 3) { if (p[0] >= asp) return -1; for (uint32_t k = rd(p + 1, 2); k-- && !s->bad; ) symbol(s, def + p[0] * (1 + 2 * npp), npp); }
  }
  if (totd) {
    const uint8_t *def = p; size_t sz = (size_t)asd * (1 + 2 * (size_t)npd); int nb = 1; while (1 << nb < asd) nb++;
    if ((size_t)(end - p) < sz || ((uint64_t)totd * nb + 7) / 8 > (uint64_t)(end - p - sz)) return -1;
    p += sz;
    for (uint64_t i = 0, at = 0; i < totd && !s->bad; i++) { int v = 0; for (int k = 0; k < nb; k++, at++) v = v << 1 | (p[at >> 3] >> (7 - (at & 7)) & 1); if (v >= asd) return -1; symbol(s, def + v * (1 + 2 * npd), npd); }
  }
  pauseMs(s, ms); return 0;
}
// how long the block at d is after its first byte (the kind), or 0 with *bad if it isn't all there
static size_t size(const uint8_t *d, size_t left, int *bad) {
  const uint8_t *b = d + 1; size_t n; left--;
  #define NEED(k) if (left < (k)) { *bad = 1; return 0; }
  switch (d[0]) {
    case 0x10: NEED(4); n = 4 + rd(b + 2, 2); break;
    case 0x11: NEED(18); n = 18 + rd(b + 15, 3); break;
    case 0x12: n = 4; break;
    case 0x13: NEED(1); n = 1 + b[0] * 2u; break;
    case 0x14: NEED(10); n = 10 + rd(b + 7, 3); break;
    case 0x15: NEED(8); n = 8 + rd(b + 5, 3); break;
    case 0x20: case 0x23: case 0x24: n = 2; break;
    case 0x21: case 0x30: NEED(1); n = 1 + b[0]; break;
    case 0x22: case 0x25: case 0x27: n = 0; break;
    case 0x26: NEED(2); n = 2 + rd(b, 2) * 2; break;
    case 0x28: case 0x32: NEED(2); n = 2 + rd(b, 2); break;
    case 0x31: NEED(2); n = 2 + b[1]; break;
    case 0x33: NEED(1); n = 1 + b[0] * 3u; break;
    case 0x34: n = 8; break;
    case 0x35: NEED(20); n = 20 + (size_t)rd(b + 16, 4); break;
    case 0x5A: n = 9; break;
    default: NEED(4); n = 4 + (size_t)rd(b, 4); break;   // (0x18, 0x19, 0x2A, 0x2B, and any later one)
  }
  NEED(n); return n;
}
static const char *tzx(sig_t *s) {
  // where each block is, for the ones that jump
  size_t *at = NULL, n = 0, cap = 0; const char *why = NULL; int bad = 0;
  for (size_t i = 10; i < s->len; ) {
    size_t k = size(s->d + i, s->len - i, &bad); if (bad) break;   // (cut short: what there is of it)
    if (n == cap) { size_t *q = realloc(at, (cap = cap ? cap * 2 : 256) * sizeof *q); if (!q) { free(at); return "no memory"; } at = q; }
    at[n++] = i; i += 1 + k;
  }
  long loopAt = -1, callAt = -1; uint32_t loops = 0, callN = 0; long steps = 0;
  for (long i = 0; i >= 0 && (size_t)i < n && !s->bad && !why; i++) {
    if (++steps > 1000000) { why = "its jumps never end"; break; }
    const uint8_t *b = s->d + at[i] + 1; size_t len = size(b - 1, s->len - at[i], &bad);
    switch (b[-1]) {
      case 0x10: standard(s, b + 4, len - 4, rd(b, 2)); break;
      case 0x11: pulses(s, rd(b, 2), rd(b + 10, 2)); pulse(s, rd(b + 2, 2)); pulse(s, rd(b + 4, 2)); bits(s, b + 18, len - 18, b[12] ? b[12] : 8, rd(b + 6, 2), rd(b + 8, 2)); pauseMs(s, rd(b + 13, 2)); break;
      case 0x12: pulses(s, rd(b, 2), rd(b + 2, 2)); break;
      case 0x13: for (int k = 0; k < b[0]; k++) pulse(s, rd(b + 1 + k * 2, 2)); break;
      case 0x14: bits(s, b + 10, len - 10, b[4] ? b[4] : 8, rd(b, 2), rd(b + 2, 2)); pauseMs(s, rd(b + 5, 2)); break;
      case 0x15: {                                   // a recording: a bit a sample
        uint32_t t = rd(b, 2); size_t m = len - 8, nb = m ? m * 8 - (8 - (b[4] ? b[4] : 8)) : 0, k = 0;
        while (k < nb && !s->bad) { int v = b[8 + (k >> 3)] >> (7 - (k & 7)) & 1; uint32_t r = 0; while (k < nb && (b[8 + (k >> 3)] >> (7 - (k & 7)) & 1) == v && r < 10000) { r++; k++; } s->level = v; hold(s, r * t); }
        pauseMs(s, rd(b + 2, 2)); break;
      }
      case 0x18: {                                   // CSW: each pulse's length in samples
        uint32_t hz = len >= 14 ? rd(b + 6, 3) : 0; if (!hz || b[9] != 1) { why = "it has a compressed recording (CSW Z-RLE)"; break; }
        for (size_t k = 14; k < len && !s->bad; ) { uint32_t v = b[k++]; if (!v) { if (len - k < 4) break; v = rd(b + k, 4); k += 4; } double t = v * 3500000.0 / hz; pulse(s, t < 1e9 ? (uint32_t)(t + 0.5) : 1000000000u); }
        pauseMs(s, rd(b + 4, 2)); break;
      }
      case 0x19: if (general(s, b + 4, len - 4)) why = "a block of it is damaged"; break;
      case 0x20: if (rd(b, 2)) pauseMs(s, rd(b, 2)); else put(s, TAPE_STOP); break;
      case 0x23: { int j = (int16_t)rd(b, 2); if (!j) why = "a block jumps to itself"; else i += j - 1; break; }
      case 0x24: loops = rd(b, 2); loopAt = i; break;
      case 0x25: if (loopAt >= 0 && loops > 1) { loops--; i = loopAt; } else loopAt = -1; break;
      case 0x26: callAt = i; callN = 0; if (rd(b, 2)) i += (int16_t)rd(b + 2, 2) - 1; break;
      case 0x27: if (callAt >= 0) { const uint8_t *c = s->d + at[callAt] + 1; if (++callN < rd(c, 2)) i = callAt + (int16_t)rd(c + 2 + callN * 2, 2) - 1; else { i = callAt; callAt = -1; } } break;
      case 0x2B: if (len >= 5) s->level = b[4] & 1; break;
      default: break;                                // (words about the tape; 0x2A, stop in 48K mode; 0x28, a choice: the first)
    }
  }
  free(at); return why;
}
static const char *tap(sig_t *s) {
  for (size_t i = 0; i + 2 <= s->len && !s->bad; ) { size_t n = rd(s->d + i, 2); i += 2; if (n > s->len - i) { if (!s->n) return "it isn't a .tap or .tzx"; n = s->len - i; } standard(s, s->d + i, n, 1000); i += n; }
  return NULL;
}
uint32_t *tape_signal(const uint8_t *d, size_t len, size_t *n, const char **why) {
  sig_t s = { 0 }; s.d = d; s.len = len;
  *why = len > 10 && !memcmp(d, "ZXTape!\x1A", 8) ? tzx(&s) : tap(&s);
  if (!*why && s.bad) *why = "it's too long";
  if (!*why && !s.n) *why = "there's nothing on it";
  if (*why) { free(s.p); *n = 0; return NULL; }
  *n = s.n; return s.p;
}
