// fbout: the screen without SDL's window, for a console whose SDL2 has no OpenGL (THESpectrum's later firmware, whose
// video driver is "malifb"). Two ways: OpenGL ES through the Mali library's own EGL on the framebuffer (crt.c draws, as
// ever), or the picture scaled by the CPU straight into /dev/fb0 (no OpenGL at all: no curve, no noise). SDL still does
// the keys, the joysticks and the sound.
#ifndef FBOUT_H
#define FBOUT_H
#include <stdint.h>

typedef void (*fbout_log)(const char *fmt, ...);

#ifdef _WIN32                              // (a console's matter)
static inline int egl_open(fbout_log log) { (void)log; return -1; }
static inline void egl_swap(void) { }
static inline int egl_take(void) { return -1; }
static inline void egl_give(void) { }
static inline void egl_close(void) { }
static inline int fb_open(fbout_log log) { (void)log; return -1; }
static inline void fb_upload(const uint32_t *px, int w, int h) { (void)px; (void)w; (void)h; }
static inline void fb_show(int x, int y, int w, int h, int scan, int smooth) { (void)x; (void)y; (void)w; (void)h; (void)scan; (void)smooth; }
static inline void fb_stats(char *out, int n) { if (n) *out = 0; }
static inline void fb_close(void) { }
static inline void fbout_size(int *w, int *h) { *w = *h = 0; }
#else
// OpenGL ES on the framebuffer: 0 and its context is current on this thread, or -1 (the log says why)
int  egl_open(fbout_log log);
void egl_swap(void);
int  egl_take(void);                                      // its context to this thread (0), once the one that had it has let go:
void egl_give(void);
void egl_close(void);

// The framebuffer itself: 0, or -1 (the log says why). A thread of its own scales each picture and waits for the screen.
int  fb_open(fbout_log log);
void fb_upload(const uint32_t *px, int w, int h);         // the picture (0xAABBGGRR), up to 640 x 256: copied
void fb_show(int x, int y, int w, int h, int scan, int smooth);   // it, in this rectangle; scan 0-3 as crt_look's
void fb_stats(char *out, int n);                          // since the last call, for the log
void fb_close(void);

void fbout_size(int *w, int *h);                          // the screen, whichever is open

// (the scaling alone, for tests: into any 32-bit picture; swapRB: blue in the low byte)
void fb_scale(uint32_t *out, int stride, const uint32_t *px, int pw, int ph, int w, int h, int scan, int smooth, int swapRB);
#endif
#endif
