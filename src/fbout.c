// fbout: the screen without SDL's window (see fbout.h).
#include "fbout.h"
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#ifndef FBIO_WAITFORVSYNC
#define FBIO_WAITFORVSYNC _IOW('F', 0x20, uint32_t)
#endif

static int scrW, scrH;
void fbout_size(int *w, int *h) { *w = scrW; *h = scrH; }
static double nowMs(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000.0 + t.tv_nsec / 1e6; }

// what the framebuffer says of itself
static int fbInfo(int fd, struct fb_var_screeninfo *v, struct fb_fix_screeninfo *f, fbout_log log) {
  memset(v, 0, sizeof *v); memset(f, 0, sizeof *f);
  if (ioctl(fd, FBIOGET_VSCREENINFO, v) || ioctl(fd, FBIOGET_FSCREENINFO, f)) { log("/dev/fb0: %s", strerror(errno)); return -1; }
  log("/dev/fb0: %.16s, %ux%u (virtual %ux%u, at %u), %u bits, red at %u, blue at %u, alpha %u at %u, %u bytes a line, %u in all", f->id,
      v->xres, v->yres, v->xres_virtual, v->yres_virtual, v->yoffset, v->bits_per_pixel, v->red.offset, v->blue.offset,
      v->transp.length, v->transp.offset, f->line_length, f->smem_len);
  return 0;
}

// ---------------------------------------------------------------------------------------------------------------------
// OpenGL ES through EGL on the framebuffer (the few types and numbers by hand, as with SDL)
// ---------------------------------------------------------------------------------------------------------------------
typedef void *EGLDisplay, *EGLConfig, *EGLSurface, *EGLContext; typedef int32_t EGLint; typedef unsigned EGLBoolean;
#define EGL_FUNCS \
  X(EGLDisplay, eglGetDisplay, (void *)) X(EGLBoolean, eglInitialize, (EGLDisplay, EGLint *, EGLint *)) \
  X(EGLBoolean, eglBindAPI, (unsigned)) X(const char *, eglQueryString, (EGLDisplay, EGLint)) \
  X(EGLBoolean, eglChooseConfig, (EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *)) \
  X(EGLSurface, eglCreateWindowSurface, (EGLDisplay, EGLConfig, void *, const EGLint *)) \
  X(EGLContext, eglCreateContext, (EGLDisplay, EGLConfig, EGLContext, const EGLint *)) \
  X(EGLBoolean, eglMakeCurrent, (EGLDisplay, EGLSurface, EGLSurface, EGLContext)) \
  X(EGLBoolean, eglQuerySurface, (EGLDisplay, EGLSurface, EGLint, EGLint *)) \
  X(EGLBoolean, eglSwapInterval, (EGLDisplay, EGLint)) X(EGLBoolean, eglSwapBuffers, (EGLDisplay, EGLSurface)) \
  X(EGLBoolean, eglDestroySurface, (EGLDisplay, EGLSurface)) X(EGLBoolean, eglDestroyContext, (EGLDisplay, EGLContext)) \
  X(EGLBoolean, eglTerminate, (EGLDisplay)) X(EGLint, eglGetError, (void))
#define X(ret, name, args) static ret (*name) args;
EGL_FUNCS
#undef X
static EGLDisplay dpy; static EGLSurface surf; static EGLContext ctx;
static struct { unsigned short width, height; } fbWin;     // (Mali's fbdev_window: what its EGL takes for a window here)
static fbout_log eglLog; static int swapBad;

void egl_close(void) {
  if (!dpy) return;
  eglMakeCurrent(dpy, NULL, NULL, NULL);
  if (ctx) eglDestroyContext(dpy, ctx);
  if (surf) eglDestroySurface(dpy, surf);
  eglTerminate(dpy);
  dpy = surf = ctx = NULL;
}

int egl_open(fbout_log log) {
  eglLog = log;
  int fd = open("/dev/fb0", O_RDWR);
  if (fd < 0) { log("/dev/fb0: %s", strerror(errno)); return -1; }
  struct fb_var_screeninfo v; struct fb_fix_screeninfo f;
  int bad = fbInfo(fd, &v, &f, log);
  close(fd);
  if (bad) return -1;
  const char *names[] = { "libEGL.so.1", "libEGL.so", "libMali.so", NULL }; void *lib = NULL; const char *from = NULL;
  for (int i = 0; names[i] && !lib; i++) { lib = dlopen(names[i], RTLD_NOW); if (lib) from = names[i]; else log("EGL: %s", dlerror()); }
  if (!lib) return -1;
#define X(ret, name, args) name = (ret (*) args)dlsym(lib, #name); if (!name) { log("EGL: %s has no %s", from, #name); return -1; }
  EGL_FUNCS
#undef X
  EGLint major = 0, minor = 0, n = 0;
#define FAIL(what) do { log("EGL: %s failed (0x%x)", what, eglGetError()); egl_close(); return -1; } while (0)
  dpy = eglGetDisplay(NULL);
  if (!dpy) { log("EGL: no display (0x%x)", eglGetError()); return -1; }
  if (!eglInitialize(dpy, &major, &minor)) { log("EGL: eglInitialize failed (0x%x)", eglGetError()); dpy = NULL; return -1; }
  const char *vendor = eglQueryString(dpy, 0x3053), *ver = eglQueryString(dpy, 0x3054);
  log("EGL: %s, %d.%d (%s, %s)", from, major, minor, vendor ? vendor : "?", ver ? ver : "?");
  eglBindAPI(0x30A0 /* EGL_OPENGL_ES_API */);
  EGLConfig cfg = NULL;
  for (int alpha = 8; alpha >= 0 && !n; alpha -= 8) {
    const EGLint want[] = { 0x3024, 8, 0x3023, 8, 0x3022, 8, 0x3021, alpha, 0x3033 /* SURFACE_TYPE */, 4 /* WINDOW */,
                            0x3040 /* RENDERABLE_TYPE */, 4 /* ES2 */, 0x3038 };
    if (!eglChooseConfig(dpy, want, &cfg, 1, &n)) n = 0;
  }
  if (!n) FAIL("eglChooseConfig");
  fbWin.width = (unsigned short)v.xres; fbWin.height = (unsigned short)v.yres;
  surf = eglCreateWindowSurface(dpy, cfg, &fbWin, NULL);
  if (!surf) FAIL("eglCreateWindowSurface");
  const EGLint es2[] = { 0x3098 /* CONTEXT_CLIENT_VERSION */, 2, 0x3038 };
  ctx = eglCreateContext(dpy, cfg, NULL, es2);
  if (!ctx) FAIL("eglCreateContext");
  if (!eglMakeCurrent(dpy, surf, surf, ctx)) FAIL("eglMakeCurrent");
  if (!eglSwapInterval(dpy, 1)) log("EGL: no vsync (0x%x)", eglGetError());
  EGLint w = 0, h = 0;
  eglQuerySurface(dpy, surf, 0x3057, &w); eglQuerySurface(dpy, surf, 0x3056, &h);
  scrW = w > 0 ? w : (int)v.xres; scrH = h > 0 ? h : (int)v.yres;
  swapBad = 0;
  return 0;
#undef FAIL
}
int  egl_take(void) { return eglMakeCurrent(dpy, surf, surf, ctx) ? 0 : -1; }
void egl_give(void) { eglMakeCurrent(dpy, NULL, NULL, NULL); }
void egl_swap(void) {
  if (!eglSwapBuffers(dpy, surf) && !swapBad) { swapBad = 1; eglLog("EGL: eglSwapBuffers failed (0x%x)", eglGetError()); }
}

// ---------------------------------------------------------------------------------------------------------------------
// The scaling: a line at a time in ordinary memory (the framebuffer's is slow to read), then copied across
// ---------------------------------------------------------------------------------------------------------------------
enum { MAXW = 4096, MAXPW = 640, MAXPH = 256 };
static inline uint32_t mix(uint32_t a, uint32_t b, uint32_t t) {      // a to b by t of 256, the four bytes at once
  uint32_t s = 256 - t;
  return ((((a & 0xFF00FF) * s + (b & 0xFF00FF) * t) >> 8) & 0xFF00FF) | ((((a >> 8) & 0xFF00FF) * s + ((b >> 8) & 0xFF00FF) * t) & 0xFF00FF00);
}
static uint16_t xAt[MAXW], xPart[MAXW], dimRow[MAXW]; static int mapW = -1, mapPw = -1, mapSmooth = -1, dimH = -1, dimScan = -1, dimPh = -1;

static void scaleLine(uint32_t *restrict out, const uint32_t *px, int pw, int w, int smooth, int swapRB) {
  uint32_t src[MAXPW + 1];
  if (swapRB) for (int i = 0; i < pw; i++) { uint32_t p = px[i]; src[i] = 0xFF000000 | (p & 0xFF00) | (p & 0xFF) << 16 | ((p >> 16) & 0xFF); }
  else for (int i = 0; i < pw; i++) src[i] = px[i] | 0xFF000000;
  src[pw] = src[pw - 1];
  if (smooth) for (int i = 0; i < w; i++) out[i] = mix(src[xAt[i]], src[xAt[i] + 1], xPart[i]);
  else for (int i = 0; i < w; i++) out[i] = src[xAt[i]];
}
// where an output pixel's middle falls in the source: which pixel, and (smooth) how far on to the next, of 256
static void place(int i, int out, int in, int smooth, int *at, int *part) {
  if (!smooth) { *at = (int)(((int64_t)i * 2 + 1) * in / (out * 2)); *part = 0; return; }
  int64_t p = ((int64_t)i * 2 + 1) * in * 128 / out - 128; if (p < 0) p = 0;
  *at = (int)(p >> 8); *part = (int)(p & 255);
  if (*at >= in - 1) { *at = in - 1; *part = 0; }
}
void fb_scale(uint32_t *out, int stride, const uint32_t *px, int pw, int ph, int w, int h, int scan, int smooth, int swapRB) {
  if (w <= 0 || h <= 0 || w > MAXW || h > MAXW || pw <= 0 || pw > MAXPW || ph <= 0) return;
  if (mapW != w || mapPw != pw || mapSmooth != smooth) {
    for (int i = 0; i < w; i++) { int a, p; place(i, w, pw, smooth, &a, &p); xAt[i] = (uint16_t)a; xPart[i] = (uint16_t)p; }
    mapW = w; mapPw = pw; mapSmooth = smooth;
  }
  if (scan && (dimH != h || dimScan != scan || dimPh != ph)) {        // (each row's brightness: as nexplay.c's scanlineTexture)
    static const double STRENGTH[] = { 0, 0.3, 0.5, 0.75 };
    for (int y = 0; y < h; y++) {
      double a = 0;
      for (int k = 0; k < 8; k++) { double f = (y + (k + 0.5) / 8) * ph / h; f -= floor(f); double b = sin(M_PI * f); a += 1 - b * b; }
      dimRow[y] = (uint16_t)(256 - (int)(STRENGTH[scan & 3] * a / 8 * 256 + 0.5));
    }
    dimH = h; dimScan = scan; dimPh = ph;
  }
  static uint32_t lineA[MAXW], lineB[MAXW], work[MAXW];
  uint32_t *la = lineA, *lb = lineB; int inA = -1, inB = -1;          // (which source lines they hold, scaled across)
  for (int y = 0; y < h; y++) {
    int at, part; place(y, h, ph, smooth, &at, &part);
    if (inA != at) {
      if (inB == at) { uint32_t *t = la; la = lb; lb = t; inB = inA; inA = at; }
      else { scaleLine(la, px + (size_t)at * pw, pw, w, smooth, swapRB); inA = at; }
    }
    const uint32_t *line = la;
    if (part) {
      if (inB != at + 1) { scaleLine(lb, px + (size_t)(at + 1) * pw, pw, w, smooth, swapRB); inB = at + 1; }
      for (int i = 0; i < w; i++) work[i] = mix(la[i], lb[i], part);
      line = work;
    }
    if (scan && dimRow[y] < 256) {
      uint32_t d = dimRow[y];
      for (int i = 0; i < w; i++) { uint32_t p = line[i]; work[i] = 0xFF000000 | ((((p & 0xFF00FF) * d) >> 8) & 0xFF00FF) | ((((p & 0xFF00) * d) >> 8) & 0xFF00); }
      line = work;
    }
    memcpy(out + (size_t)y * stride, line, (size_t)w * 4);
  }
}

// ---------------------------------------------------------------------------------------------------------------------
// /dev/fb0: two pages if it has them, drawn in turn and shown at the screen's next refresh
// ---------------------------------------------------------------------------------------------------------------------
typedef struct { int x, y, w, h, scan, smooth; } where_t;
static int fbFd = -1, pages, page, swapBR, stridePx, panWaits, vsyncOk, firstOffset;
static uint8_t *fbMem; static size_t fbLen; static struct fb_var_screeninfo var;
static uint32_t picA[MAXPW * MAXPH], picB[MAXPW * MAXPH], *pend = picA, *mine = picB; static int pendW, pendH;
static where_t pendAt, pageAt[2]; static int have, quitting, running;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t cv = PTHREAD_COND_INITIALIZER; static pthread_t th;
static int nShown, nDropped; static double msDraw, msWait;

static int vsync(void) { uint32_t z = 0; return ioctl(fbFd, FBIO_WAITFORVSYNC, &z); }
static int pan(int p) { var.yoffset = p * var.yres; return ioctl(fbFd, FBIOPAN_DISPLAY, &var); }
static void clearPage(uint32_t *to) { for (size_t i = 0, n = (size_t)stridePx * scrH; i < n; i++) to[i] = 0xFF000000; }

static void *fbThread(void *u) {
  (void)u;
  pthread_mutex_lock(&mu);
  for (;;) {
    while (!have && !quitting) pthread_cond_wait(&cv, &mu);
    if (!have) break;                                      // (closing: the last picture asked for is shown first)
    uint32_t *t = pend; pend = mine; mine = t;
    int pw = pendW, ph = pendH; where_t at = pendAt; have = 0;
    pthread_mutex_unlock(&mu);
    double t0 = nowMs(), w0 = 0;
    if (pages == 1 && vsyncOk) { vsync(); w0 = nowMs() - t0; }        // (one page: drawn as the refresh starts, the best it can do)
    int p = pages == 2 ? !page : 0;
    uint32_t *to = (uint32_t *)fbMem + (size_t)stridePx * scrH * p;
    if (memcmp(&pageAt[p], &at, 4 * sizeof(int))) { clearPage(to); pageAt[p] = at; }   // (a new place: the border black)
    fb_scale(to + (size_t)at.y * stridePx + at.x, stridePx, mine, pw, ph, at.w, at.h, at.scan, at.smooth, swapBR);
    double t1 = nowMs();
    if (pages == 2) { pan(p); page = p; if (!panWaits && vsyncOk) vsync(); }
    double t2 = nowMs();
    pthread_mutex_lock(&mu);
    nShown++; msDraw += t1 - t0 - w0; msWait += t2 - t1 + w0;
  }
  pthread_mutex_unlock(&mu);
  return NULL;
}

int fb_open(fbout_log log) {
  fbFd = open("/dev/fb0", O_RDWR);
  if (fbFd < 0) { log("/dev/fb0: %s", strerror(errno)); return -1; }
  struct fb_fix_screeninfo fix;
  if (fbInfo(fbFd, &var, &fix, log)) goto no;
  if (var.bits_per_pixel != 32 || !((var.red.offset == 16 && var.blue.offset == 0) || (var.red.offset == 0 && var.blue.offset == 16)) ||
      !var.xres || !var.yres || var.xres > MAXW || var.yres > MAXW || fix.line_length < var.xres * 4) { log("/dev/fb0: not a screen nexplay can draw on"); goto no; }
  scrW = var.xres; scrH = var.yres; stridePx = fix.line_length / 4; swapBR = var.red.offset == 16; firstOffset = var.yoffset;
  size_t one = (size_t)fix.line_length * var.yres;
  if (fix.smem_len < one) { log("/dev/fb0: too little memory"); goto no; }
  pages = var.yres_virtual >= var.yres * 2 && fix.smem_len >= one * 2 ? 2 : 1;
  fbLen = one * pages;
  fbMem = mmap(NULL, fbLen, PROT_READ | PROT_WRITE, MAP_SHARED, fbFd, 0);
  if (fbMem == MAP_FAILED) { log("/dev/fb0: mmap: %s", strerror(errno)); fbMem = NULL; goto no; }
  for (int p = 0; p < pages; p++) clearPage((uint32_t *)fbMem + (size_t)stridePx * scrH * p);
  if (pan(0)) { if (pages == 2) log("/dev/fb0: no page flipping (%s): one page", strerror(errno)); pages = 1; }
  page = 0; memset(pageAt, 0, sizeof pageAt);
  // does showing a page wait for the refresh itself, as some drivers' does? (waiting twice would halve the pictures)
  double t0 = nowMs(); vsyncOk = 1;
  for (int i = 0; i < 6 && vsyncOk; i++) if (vsync()) { vsyncOk = 0; log("/dev/fb0: can't wait for the refresh (%s)", strerror(errno)); }
  double tv = (nowMs() - t0) / 6, tp = 0;
  if (pages == 2) { t0 = nowMs(); for (int i = 0; i < 6; i++) pan(i & 1 ? 0 : 1); tp = (nowMs() - t0) / 6; }
  panWaits = tp > 5;
  have = quitting = 0;
  if (pthread_create(&th, NULL, fbThread, NULL)) { log("/dev/fb0: no thread for it"); goto no; }
  running = 1;
  log("/dev/fb0: %d page%s, a refresh %.1f ms, showing a page %.1f ms%s", pages, pages == 1 ? "" : "s", tv, tp, panWaits ? " (it waits for the refresh)" : "");
  return 0;
no:
  if (fbMem) munmap(fbMem, fbLen);
  fbMem = NULL; close(fbFd); fbFd = -1;
  return -1;
}
void fb_upload(const uint32_t *px, int w, int h) {
  if (w > MAXPW || h > MAXPH) return;
  pthread_mutex_lock(&mu);
  if (have) { have = 0; nDropped++; }                      // (the one before never got its turn: this one instead)
  memcpy(pend, px, (size_t)w * h * 4); pendW = w; pendH = h;
  pthread_mutex_unlock(&mu);
}
void fb_show(int x, int y, int w, int h, int scan, int smooth) {
  if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > scrW || y + h > scrH) return;
  pthread_mutex_lock(&mu);
  pendAt = (where_t){ x, y, w, h, scan, smooth }; have = 1;
  pthread_cond_signal(&cv);
  pthread_mutex_unlock(&mu);
}
void fb_stats(char *out, int n) {
  pthread_mutex_lock(&mu);
  snprintf(out, n, "%d pictures on the screen, %.1f ms to draw one, %.1f ms waiting; %d passed over", nShown,
           nShown ? msDraw / nShown : 0, nShown ? msWait / nShown : 0, nDropped);
  nShown = nDropped = 0; msDraw = msWait = 0;
  pthread_mutex_unlock(&mu);
}
void fb_close(void) {
  if (!running) return;
  pthread_mutex_lock(&mu); quitting = 1; pthread_cond_signal(&cv); pthread_mutex_unlock(&mu);
  pthread_join(th, NULL); running = 0;
  for (int p = 0; p < pages; p++) clearPage((uint32_t *)fbMem + (size_t)stridePx * scrH * p);
  var.yoffset = firstOffset; ioctl(fbFd, FBIOPAN_DISPLAY, &var);
  munmap(fbMem, fbLen); fbMem = NULL; close(fbFd); fbFd = -1;
}
