// vfat: a folder as an SD card's FAT32, made up as it's read. Nothing is copied: the card's MBR, boot sector, FAT and
// folders are built from the folder's tree when it's opened (a few K a folder), and a block of a file's data is read
// from the file itself when the card is asked for it. So NextZXOS sees the folder as it is, as its second card.
// Writes go to memory (so NextZXOS sees them at once), and with write-back on, once NextZXOS has been quiet for 2 s
// (and when the card is closed) the card's folders and FAT are read as NextZXOS left them: a file that's new or changed
// is written to the folder (a new folder made). Nothing in the folder is ever deleted (a file deleted or renamed on the
// card stays there under its old name).
// Layout: an MBR, one FAT32 partition from block 2048, 32K clusters: the free ones first (from cluster 2: NextZXOS
// looks for free clusters from the FAT's start, a block at a time, so they're found at once), then every folder and
// file in clusters of its own, one after another, the root folder first.
#include "nextcore.h"
#include "vfat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <dirent.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#define PART 2048u                             // the partition's first block
#define SPC 64u                                // blocks a cluster (32K)
#define CLUS (SPC * 512u)
#define RESV 32u                               // reserved blocks (the boot sector, FSInfo, their copies at 6 and 7)
#define MAXNODES 30000
#define MAXDEPTH 12
#define MAXOVER 32768                          // blocks written (16 MB), kept in memory

typedef struct {
  char *path;                                  // on the host
  char *name;                                  // the long name (as the host has it)
  uint8_t sfn[11];                             // the 8.3 name
  int lfn;                                     // long-name entries before it
  int dir, parent, child0, nchild;             // children: nodes child0 .. child0 + nchild - 1
  uint64_t size;                               // a file's
  uint32_t clus, nclus;                        // its clusters (none for an empty file)
  uint16_t date, time;
  uint8_t *data; uint32_t dataLen;             // a folder's entries
  uint32_t kClus, kSize;                       // the file as the folder has it (after write-back too)
} node_t;

static node_t *nodes; static int nn;
static int *runs, nruns;                       // nodes with clusters, in cluster order
static uint32_t nclusters, fatSec, dataLba;    // (dataLba: from the card's start)
static uint64_t cardBytes;
static uint32_t usedClus, freeClus;             // (the free ones: 2 .. freeClus + 1)
static FILE *fcache; static int fcacheNode = -1;
static struct { uint32_t blk; uint8_t *b; } *over; static int nover;   // (a hash table, MAXOVER * 2 slots)
static int isOpen;
static int writeBack, dirty, quiet;            // (dirty: written to since the last write-back)
static uint8_t *dirtyClus;                     // a bit a cluster: its data written to since then
typedef struct { char *path; uint32_t clus, size; } newfile_t;   // files write-back made
static newfile_t *newFiles; static int nNew, capNew;
void vfat_sync(void);

static void put16(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; }
static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

static void dosTime(time_t t, uint16_t *d, uint16_t *tm) {
  struct tm *l = localtime(&t);
  if (!l || l->tm_year < 80) { *d = (0 << 9) | (1 << 5) | 1; *tm = 0; return; }
  *d = ((l->tm_year - 80) << 9) | ((l->tm_mon + 1) << 5) | l->tm_mday;
  *tm = (l->tm_hour << 11) | (l->tm_min << 5) | (l->tm_sec / 2);
}

// the long name as UCS-2 (UTF-8 decoded; a byte that isn't UTF-8 as Latin-1)
static int ucs2(const char *s, uint16_t *out, int max) {
  int n = 0; const uint8_t *p = (const uint8_t *)s;
  while (*p && n < max) {
    uint32_t c = *p;
    if (c >= 0xC0 && c < 0xE0 && (p[1] & 0xC0) == 0x80) { c = ((c & 0x1F) << 6) | (p[1] & 0x3F); p += 2; }
    else if (c >= 0xE0 && c < 0xF0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) { c = ((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); p += 3; }
    else if (c >= 0xF0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80) { c = '_'; p += 4; }
    else p++;
    out[n++] = (uint16_t)c;
  }
  return n;
}

static int sfnChar(int c) {
  if (c >= 'a' && c <= 'z') return c - 32;
  if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || (c && strchr("$%'-_@~`!(){}^#&", c))) return c;
  return c >= 0x80 ? '_' : c == ' ' || c == '.' ? 0 : '_';
}
// is the name its own 8.3 name (capitals, one dot at most, 8 and 3)? then no long-name entries
static int plain83(const char *s, uint8_t *sfn) {
  memset(sfn, ' ', 11);
  const char *dot = strchr(s, '.'); int bl = dot ? (int)(dot - s) : (int)strlen(s);
  if (bl < 1 || bl > 8 || (dot && (strchr(dot + 1, '.') || strlen(dot + 1) > 3 || !dot[1]))) return 0;
  for (int i = 0; i < bl; i++) { int c = (uint8_t)s[i]; if (sfnChar(c) != c) return 0; sfn[i] = c; }
  if (dot) for (int i = 0; dot[1 + i]; i++) { int c = (uint8_t)dot[1 + i]; if (sfnChar(c) != c) return 0; sfn[8 + i] = c; }
  return 1;
}
static int sfnTaken(int parent, int upto, const uint8_t *sfn) {
  for (int i = nodes[parent].child0; i < upto; i++) if (!memcmp(nodes[i].sfn, sfn, 11)) return 1;
  return 0;
}
static void makeSfn(int k) {
  node_t *o = &nodes[k]; const char *s = o->name;
  uint8_t sfn[11];
  if (plain83(s, sfn) && !sfnTaken(o->parent, k, sfn)) { memcpy(o->sfn, sfn, 11); o->lfn = 0; return; }
  char base[16] = "", ext[4] = ""; int bl = 0, el = 0;
  const char *dot = strrchr(s, '.'); if (dot == s) dot = NULL;
  for (const char *p = s; *p && (!dot || p < dot) && bl < 8; p++) { int c = sfnChar((uint8_t)*p); if (c) base[bl++] = c; }
  if (dot) for (const char *p = dot + 1; *p && el < 3; p++) { int c = sfnChar((uint8_t)*p); if (c) ext[el++] = c; }
  if (!bl) base[bl++] = '_';
  for (int n = 1; n < 1000000; n++) {
    char tail[10]; int tl = snprintf(tail, sizeof tail, "~%d", n);
    int keep = bl < 8 - tl ? bl : 8 - tl;
    memset(sfn, ' ', 11); memcpy(sfn, base, keep); memcpy(sfn + keep, tail, tl); memcpy(sfn + 8, ext, el);
    if (!sfnTaken(o->parent, k, sfn)) break;
  }
  if (sfn[0] == 0xE5) sfn[0] = 0x05;
  memcpy(o->sfn, sfn, 11);
  uint16_t u[260]; int n = ucs2(s, u, 255); o->lfn = (n + 12) / 13;
}

static int byName(const void *a, const void *b) { return strcasecmp(((const node_t *)a)->name, ((const node_t *)b)->name); }

// the tree, a folder at a time (breadth first: each folder's children together, so child0 and nchild say them)
static int scan(const char *root) {
  nodes = calloc(MAXNODES, sizeof *nodes); if (!nodes) return -1;
  nodes[0].path = strdup(root); nodes[0].name = strdup(""); nodes[0].dir = 1; nodes[0].parent = 0; nn = 1;
  int depth[MAXNODES]; depth[0] = 0;
  { struct stat st; if (stat(root, &st) || !S_ISDIR(st.st_mode)) return -1; dosTime(st.st_mtime, &nodes[0].date, &nodes[0].time); }
  for (int k = 0; k < nn; k++) {
    if (!nodes[k].dir) continue;
    nodes[k].child0 = nn;
    if (depth[k] >= MAXDEPTH) continue;
    DIR *d = opendir(nodes[k].path); if (!d) continue;
    struct dirent *e;
    while ((e = readdir(d)) && nn < MAXNODES) {
      if (e->d_name[0] == '.') continue;     // (., .., and hidden files)
      size_t pl = strlen(nodes[k].path) + strlen(e->d_name) + 2;
      char *p = malloc(pl); snprintf(p, pl, "%s/%s", nodes[k].path, e->d_name);
      struct stat st; if (stat(p, &st)) { free(p); continue; }
      if (!S_ISDIR(st.st_mode) && (!S_ISREG(st.st_mode) || (uint64_t)st.st_size > 0xFFFFFFFFull)) { free(p); continue; }
      node_t *o = &nodes[nn]; memset(o, 0, sizeof *o);
      o->path = p; o->name = strdup(e->d_name); o->dir = S_ISDIR(st.st_mode); o->parent = k;
      o->size = o->dir ? 0 : (uint64_t)st.st_size;
      dosTime(st.st_mtime, &o->date, &o->time);
      depth[nn] = depth[k] + 1; nn++;
    }
    closedir(d);
    nodes[k].nchild = nn - nodes[k].child0;
    // in name order (the Browser lists them as the folder has them); depth is the same for all of them
    qsort(nodes + nodes[k].child0, nodes[k].nchild, sizeof *nodes, byName);
    for (int i = nodes[k].child0; i < nn; i++) makeSfn(i);
  }
  return 0;
}

// a folder's entries: (the volume's name in the root) . and .. , then each child's long name and 8.3 entry
static void entry(uint8_t *e, const uint8_t *sfn, int attr, uint32_t clus, uint32_t size, uint16_t date, uint16_t tm) {
  memcpy(e, sfn, 11); e[11] = attr;
  put16(e + 14, tm); put16(e + 16, date); put16(e + 18, date);
  put16(e + 20, clus >> 16); put16(e + 22, tm); put16(e + 24, date); put16(e + 26, clus & 0xFFFF); put32(e + 28, size);
}
static uint32_t dirBytes(int k) {
  uint32_t n = k ? 2 : 1;
  for (int i = 0; i < nodes[k].nchild; i++) n += 1 + nodes[nodes[k].child0 + i].lfn;
  return (n + 1) * 32;                          // (and an end)
}
static void buildDir(int k) {
  node_t *o = &nodes[k];
  o->dataLen = (dirBytes(k) + 511) & ~511u; o->data = calloc(1, o->dataLen); uint8_t *e = o->data;
  if (!k) { uint8_t lab[11]; memcpy(lab, "NEXT GAMES ", 11); entry(e, lab, 0x08, 0, 0, o->date, o->time); e += 32; }
  else {
    uint8_t dot[11], dd[11]; memset(dot, ' ', 11); memset(dd, ' ', 11); dot[0] = dd[0] = dd[1] = '.';
    entry(e, dot, 0x10, o->clus, 0, o->date, o->time); e += 32;
    entry(e, dd, 0x10, o->parent ? nodes[o->parent].clus : 0, 0, o->date, o->time); e += 32;
  }
  for (int i = 0; i < o->nchild; i++) {
    node_t *c = &nodes[o->child0 + i];
    if (c->lfn) {
      uint16_t u[260]; int n = ucs2(c->name, u, 255);
      uint8_t sum = 0; for (int j = 0; j < 11; j++) sum = (uint8_t)(((sum & 1) << 7) + (sum >> 1) + c->sfn[j]);
      for (int s = c->lfn; s >= 1; s--) {
        uint16_t ch[13]; for (int j = 0; j < 13; j++) { int at = (s - 1) * 13 + j; ch[j] = at < n ? u[at] : at == n ? 0 : 0xFFFF; }
        e[0] = s | (s == c->lfn ? 0x40 : 0); e[11] = 0x0F; e[12] = 0; e[13] = sum; put16(e + 26, 0);
        for (int j = 0; j < 5; j++) put16(e + 1 + j * 2, ch[j]);
        for (int j = 0; j < 6; j++) put16(e + 14 + j * 2, ch[5 + j]);
        for (int j = 0; j < 2; j++) put16(e + 28 + j * 2, ch[11 + j]);
        e += 32;
      }
    }
    entry(e, c->sfn, c->dir ? 0x10 : 0x20, c->clus, c->dir ? 0 : (uint32_t)c->size, c->date, c->time); e += 32;
  }
}

void vfat_close(void) {
  if (isOpen) vfat_sync();
  free(dirtyClus); dirtyClus = NULL; dirty = 0;
  for (int i = 0; i < nNew; i++) free(newFiles[i].path);
  free(newFiles); newFiles = NULL; nNew = capNew = 0;
  if (fcache) fclose(fcache); fcache = NULL; fcacheNode = -1;
  for (int i = 0; i < nn; i++) { free(nodes[i].path); free(nodes[i].name); free(nodes[i].data); }
  free(nodes); nodes = NULL; nn = 0; free(runs); runs = NULL; nruns = 0;
  if (over) for (int i = 0; i < MAXOVER * 2; i++) free(over[i].b);
  free(over); over = NULL; nover = 0; isOpen = 0;
}

int vfat_open(const char *dir) {
  vfat_close();
  if (scan(dir)) { vfat_close(); return -1; }
  runs = malloc(nn * sizeof *runs);
  usedClus = 0;
  for (int k = 0; k < nn; k++) {
    node_t *o = &nodes[k];
    uint64_t bytes = o->dir ? dirBytes(k) : o->size;
    o->nclus = (uint32_t)((bytes + CLUS - 1) / CLUS);
    if (o->dir && !o->nclus) o->nclus = 1;
    usedClus += o->nclus;
  }
  // free room too (NextZXOS may write; and FAT32 needs 65525 clusters at least)
  nclusters = usedClus + usedClus / 8 + 1024; if (nclusters < 66000) nclusters = 66000;
  fatSec = (nclusters + 2 + 127) / 128;
  uint64_t blocks = PART + RESV + 2ull * fatSec + (uint64_t)nclusters * SPC;
  blocks = (blocks + 2047) & ~2047ull;           // (whole megabytes: the CSD gives the size in 512K units)
  nclusters = (uint32_t)((blocks - PART - RESV - 2ull * fatSec) / SPC);
  if ((nclusters + 2 + 127) / 128 > fatSec) nclusters = fatSec * 128 - 2;
  dataLba = PART + RESV + 2 * fatSec;
  freeClus = nclusters - usedClus;
  uint32_t c = 2 + freeClus;
  for (int k = 0; k < nn; k++) if (nodes[k].nclus) { nodes[k].clus = c; c += nodes[k].nclus; runs[nruns++] = k; }
  for (int k = 0; k < nn; k++) if (nodes[k].dir) buildDir(k);
  cardBytes = blocks * 512;
  over = calloc(MAXOVER * 2, sizeof *over);
  dirtyClus = calloc((nclusters + 2 + 7) / 8, 1);
  for (int k = 0; k < nn; k++) { nodes[k].kClus = nodes[k].clus; nodes[k].kSize = (uint32_t)nodes[k].size; }
  static int atExit; if (!atExit) { atExit = 1; atexit(vfat_sync); }
  isOpen = 1;
  return 0;
}

int vfat_is_open(void) { return isOpen; }
uint64_t vfat_size(void) { return cardBytes; }
int vfat_files(void) { return nn - 1; }

static int runOf(uint32_t clus) {               // the node whose clusters have this one, or -1
  int lo = 0, hi = nruns - 1;
  while (lo <= hi) {
    int m = (lo + hi) / 2; node_t *o = &nodes[runs[m]];
    if (clus < o->clus) hi = m - 1; else if (clus >= o->clus + o->nclus) lo = m + 1; else return runs[m];
  }
  return -1;
}

static void bootSector(uint8_t *b) {
  static const uint8_t jmp[3] = { 0xEB, 0x58, 0x90 };
  memcpy(b, jmp, 3); memcpy(b + 3, "MSWIN4.1", 8);
  put16(b + 11, 512); b[13] = SPC; put16(b + 14, RESV); b[16] = 2; b[21] = 0xF8;
  put16(b + 24, 63); put16(b + 26, 255); put32(b + 28, PART);
  put32(b + 32, (uint32_t)(cardBytes / 512 - PART)); put32(b + 36, fatSec);
  put32(b + 44, nodes[0].clus); put16(b + 48, 1); put16(b + 50, 6);
  b[64] = 0x80; b[66] = 0x29; put32(b + 67, 0x4E455854); memcpy(b + 71, "NEXT GAMES ", 11); memcpy(b + 82, "FAT32   ", 8);
  b[510] = 0x55; b[511] = 0xAA;
}

static void readBlock(uint32_t blk, uint8_t *b) {
  memset(b, 0, 512);
  if (blk == 0) {                                // the MBR: one partition, FAT32 (LBA)
    uint8_t *p = b + 446;
    p[0] = 0x00; p[1] = 0xFE; p[2] = 0xFF; p[3] = 0xFF; p[4] = 0x0C; p[5] = 0xFE; p[6] = 0xFF; p[7] = 0xFF;
    put32(p + 8, PART); put32(p + 12, (uint32_t)(cardBytes / 512 - PART));
    put32(b + 440, 0x4E455854); b[510] = 0x55; b[511] = 0xAA; return;
  }
  if (blk < PART) return;
  uint32_t r = blk - PART;
  if (r < RESV) {
    if (r == 0 || r == 6) bootSector(b);
    else if (r == 1 || r == 7) {                 // FSInfo
      put32(b, 0x41615252); put32(b + 484, 0x61417272);
      put32(b + 488, freeClus); put32(b + 492, 2); put32(b + 508, 0xAA550000);
    } else if (r == 2 || r == 8) { b[510] = 0x55; b[511] = 0xAA; }
    return;
  }
  if (blk < dataLba) {                           // the FATs (both the same)
    uint32_t first = ((r - RESV) % fatSec) * 128;
    for (int i = 0; i < 128; i++) {
      uint32_t c = first + i, v = 0;
      if (c == 0) v = 0x0FFFFFF8; else if (c == 1) v = 0x0FFFFFFF;
      else if (c >= freeClus + 2 && c < nclusters + 2) { int k = runOf(c); if (k >= 0) v = c + 1 == nodes[k].clus + nodes[k].nclus ? 0x0FFFFFFF : c + 1; }
      put32(b + i * 4, v);
    }
    return;
  }
  uint32_t c = (blk - dataLba) / SPC + 2, in = (blk - dataLba) % SPC;
  int k = runOf(c); if (k < 0) return;
  node_t *o = &nodes[k];
  uint64_t off = (uint64_t)(c - o->clus) * CLUS + in * 512;
  if (o->dir) { if (off < o->dataLen) memcpy(b, o->data + off, 512); return; }
  if (off >= o->size) return;
  if (fcacheNode != k) { if (fcache) fclose(fcache); fcache = fopen(o->path, "rb"); fcacheNode = fcache ? k : -1; }
  if (!fcache) return;
#ifdef _WIN32
  _fseeki64(fcache, (long long)off, SEEK_SET);
#else
  fseeko(fcache, (off_t)off, SEEK_SET);
#endif
  size_t got = fread(b, 1, 512, fcache); (void)got;
}

static int overSlot(uint32_t blk) {             // its slot, or the empty one where it would go
  uint32_t i = (blk * 2654435761u) & (MAXOVER * 2 - 1);
  while (over[i].b && over[i].blk != blk) i = (i + 1) & (MAXOVER * 2 - 1);
  return (int)i;
}

void vfat_read(uint32_t blk, uint8_t *b) {
  if (!isOpen) { memset(b, 0, 512); return; }
  int i = overSlot(blk);
  if (over[i].b) memcpy(b, over[i].b, 512); else readBlock(blk, b);
}
void vfat_write(uint32_t blk, const uint8_t *b) {
  if (!isOpen) return;
  int i = overSlot(blk);
  if (!over[i].b) {
    if (nover >= MAXOVER || !(over[i].b = malloc(512))) { static int said; if (!said++) fprintf(stderr, "vfat: more than %d MB written: the rest is lost\n", MAXOVER / 2048); return; }
    over[i].blk = blk; nover++;
  }
  memcpy(over[i].b, b, 512);
  dirty = 1; quiet = 0;
  if (blk >= dataLba) { uint32_t c = (blk - dataLba) / SPC + 2; if (c < nclusters + 2) dirtyClus[c >> 3] |= 1 << (c & 7); }
}

// ---------- write-back: the card as NextZXOS left it, back to the folder ----------
void vfat_set_writeback(int on) { writeBack = on; }
void vfat_tick(void) { if (dirty && writeBack && ++quiet >= 100) vfat_sync(); }   // (each frame: 2 s quiet)

static uint8_t fatBuf[512]; static uint32_t fatBlk = 0xFFFFFFFF;
static uint32_t fatNext(uint32_t c) {
  uint32_t blk = PART + RESV + c / 128;
  if (blk != fatBlk) { vfat_read(blk, fatBuf); fatBlk = blk; }
  const uint8_t *p = fatBuf + (c % 128) * 4;
  return (p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24) & 0x0FFFFFFF;
}
static int clusOk(uint32_t c) { return c >= 2 && c < nclusters + 2; }

// the file's data, cluster by cluster, to out; or (out NULL) 1 if any of its clusters were written to
static int chain(uint32_t c, uint32_t size, FILE *out) {
  uint8_t b[512]; uint32_t left = size;
  for (uint32_t n = 0; left && clusOk(c) && n <= nclusters; n++) {
    if (!out) { if (dirtyClus[c >> 3] & (1 << (c & 7))) return 1; left -= left < CLUS ? left : CLUS; }
    else for (uint32_t i = 0; i < SPC && left; i++) {
      vfat_read(dataLba + (c - 2) * SPC + i, b);
      uint32_t k = left < 512 ? left : 512; if (fwrite(b, 1, k, out) != k) return -1; left -= k;
    }
    c = fatNext(c);
  }
  return out && left ? -1 : 0;
}

static int nameOk(const char *n) {
  if (!n[0] || !strcmp(n, ".") || !strcmp(n, "..")) return 0;
  for (const char *p = n; *p; p++) if (*p == '/' || *p == '\\' || *p == ':' || (uint8_t)*p < 32) return 0;
  return 1;
}
static void utf8(const uint16_t *u, int n, char *out, int max) {
  int o = 0;
  for (int i = 0; i < n && u[i] && u[i] != 0xFFFF && o < max - 4; i++) {
    uint16_t c = u[i];
    if (c < 0x80) out[o++] = (char)c;
    else if (c < 0x800) { out[o++] = 0xC0 | (c >> 6); out[o++] = 0x80 | (c & 0x3F); }
    else { out[o++] = 0xE0 | (c >> 12); out[o++] = 0x80 | ((c >> 6) & 0x3F); out[o++] = 0x80 | (c & 0x3F); }
  }
  out[o] = 0;
}
static void sfnName(const uint8_t *e, char *out) {       // NAME.EXT (lower case where NT's flags say so)
  int o = 0;
  for (int i = 0; i < 8 && e[i] != ' '; i++) { int c = i == 0 && e[0] == 0x05 ? 0xE5 : e[i]; out[o++] = (e[12] & 0x08) && c >= 'A' && c <= 'Z' ? c + 32 : c; }
  if (e[8] != ' ') { out[o++] = '.'; for (int i = 8; i < 11 && e[i] != ' '; i++) out[o++] = (e[12] & 0x10) && e[i] >= 'A' && e[i] <= 'Z' ? e[i] + 32 : e[i]; }
  out[o] = 0;
}

static int writeFile(const char *path, uint32_t clus, uint32_t size) {
  size_t pl = strlen(path) + 16; char *tmp = malloc(pl); snprintf(tmp, pl, "%s.nexplay-tmp", path);
  FILE *fp = fopen(tmp, "wb"); int r = -1;
  if (fp) { r = chain(clus, size, fp); if (fclose(fp)) r = -1; }
  if (!r) { remove(path); if (rename(tmp, path)) r = -1; else nx_wrote++; }
  if (r) remove(tmp);
  fprintf(stderr, "vfat: %s %s (%u bytes)\n", r ? "couldn't write" : "wrote", path, size);
  free(tmp); return r;
}

static int writes;
static void walk(uint32_t dc, const char *host, int orig, int depth) {
  if (depth > MAXDEPTH) return;
  uint8_t b[512]; uint16_t lfn[260]; int lfnN = 0; uint8_t lfnSum = 0;
  static const int at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
  for (uint32_t n = 0; clusOk(dc) && n < 4096; n++) {
    for (uint32_t i = 0; i < SPC; i++) {
      vfat_read(dataLba + (dc - 2) * SPC + i, b);
      for (int j = 0; j < 512; j += 32) {
        const uint8_t *e = b + j;
        if (e[0] == 0) return;
        if (e[0] == 0xE5) { lfnN = 0; continue; }
        if (e[11] == 0x0F) {                       // a long name's part (the last part first)
          int ord = e[0] & 0x3F; if (ord < 1 || ord > 20) { lfnN = 0; continue; }
          if (e[0] & 0x40) { lfnN = ord * 13; lfnSum = e[13]; for (int k = 0; k < lfnN; k++) lfn[k] = 0xFFFF; }
          if (!lfnN || e[13] != lfnSum) { lfnN = 0; continue; }
          for (int k = 0; k < 13; k++) lfn[(ord - 1) * 13 + k] = e[at[k]] | e[at[k] + 1] << 8;
          continue;
        }
        if (e[11] & 0x08) { lfnN = 0; continue; }    // (the volume's name)
        char name[800];
        uint8_t sum = 0; for (int k = 0; k < 11; k++) sum = (uint8_t)(((sum & 1) << 7) + (sum >> 1) + e[k]);
        if (lfnN && sum == lfnSum) utf8(lfn, lfnN, name, sizeof name); else sfnName(e, name);
        lfnN = 0;
        if (!nameOk(name)) continue;
        uint32_t clus = (uint32_t)(e[20] | e[21] << 8) << 16 | e[26] | e[27] << 8;
        uint32_t size = e[28] | e[29] << 8 | e[30] << 16 | (uint32_t)e[31] << 24;
        int k = -1;                                // the folder's own child of that name (as it was)
        if (orig >= 0) for (int c = nodes[orig].child0; c < nodes[orig].child0 + nodes[orig].nchild; c++) if (!strcasecmp(nodes[c].name, name)) { k = c; break; }
        size_t pl = strlen(host) + strlen(name) + 2; char *path = malloc(pl); snprintf(path, pl, "%s/%s", host, name);
        if (e[11] & 0x10) {
          if (k >= 0 && !nodes[k].dir) k = -1;
          struct stat st;
          if (k < 0 && stat(path, &st)) {
#ifdef _WIN32
            mkdir(path);
#else
            mkdir(path, 0777);
#endif
            fprintf(stderr, "vfat: made the folder %s\n", path);
          }
          walk(clus, path, k, depth + 1);
        } else {
          uint32_t *kc = NULL, *ks = NULL;
          if (k >= 0 && !nodes[k].dir) { kc = &nodes[k].kClus; ks = &nodes[k].kSize; }
          else for (int f = 0; f < nNew; f++) if (!strcasecmp(newFiles[f].path, path)) { kc = &newFiles[f].clus; ks = &newFiles[f].size; break; }
          int changed = !kc || *kc != clus || *ks != size || chain(clus, size, NULL);
          if (changed && !writeFile(path, clus, size)) {
            writes++;
            if (!kc) {
              if (nNew == capNew) { capNew = capNew ? capNew * 2 : 16; newFiles = realloc(newFiles, capNew * sizeof *newFiles); }
              newFiles[nNew].path = strdup(path); kc = &newFiles[nNew].clus; ks = &newFiles[nNew].size; nNew++;
            }
            *kc = clus; *ks = size;
          }
        }
        free(path);
      }
    }
    dc = fatNext(dc);
  }
}

void vfat_sync(void) {
  if (!isOpen || !dirty || !writeBack) return;
  if (fcache) { fclose(fcache); fcache = NULL; fcacheNode = -1; }   // (a file about to be replaced isn't kept open)
  fatBlk = 0xFFFFFFFF; writes = 0;
  uint8_t vbr[512]; vfat_read(PART, vbr);
  uint32_t root = vbr[44] | vbr[45] << 8 | vbr[46] << 16 | (uint32_t)vbr[47] << 24;
  walk(root, nodes[0].path, 0, 0);
  memset(dirtyClus, 0, (nclusters + 2 + 7) / 8); dirty = 0; quiet = 0;
#ifndef _WIN32
  if (writes) sync();
#endif
}
