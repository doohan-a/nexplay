// crtshot: a screenshot (a PPM from nexplay's "shot" or nexrun) as nexplay shows it on the TV, drawn by nexplay's own
// shader (src/crt.c) with no window, for the guides' pictures. Linux (or WSL), with Mesa's libEGL:
//   zig cc -target x86_64-linux-gnu.2.31 -O2 -o build/crtshot tools/crtshot.c -ldl -lm
//   build/crtshot in.ppm out.ppm width height curve(0-2) scanlines(0-3) noise(0-2) smooth(0-1)
// (1280 x 1024 is four screen pixels to one of the Next's)
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static void *(*getProc)(const char *);
static void *glLib(const char *name, int flags) { (void)name; (void)flags; return (void *)getProc; }      // (crt.c's GL: EGL's)
static void *glSym(void *lib, const char *name) { (void)lib; return getProc(name); }
#define dlopen glLib
#define dlsym glSym
#include "../src/crt.c"
#undef dlopen
#undef dlsym

typedef void *P;
static int fail(const char *what) { fprintf(stderr, "crtshot: %s\n", what); return 1; }

int main(int argc, char **argv) {
  if (argc != 9) return fail("in.ppm out.ppm width height curve scanlines noise smooth");
  int W = atoi(argv[3]), H = atoi(argv[4]);
  crt_look look = { atoi(argv[5]), atoi(argv[6]), atoi(argv[7]), atoi(argv[8]) };
  FILE *f = fopen(argv[1], "rb"); if (!f) return fail("can't read the picture");
  int w, h; if (fscanf(f, "P6 %d %d 255", &w, &h) != 2 || w < 1 || h < 1 || w > 4096 || h > 4096) return fail("not a PPM (P6)");
  fgetc(f);
  uint32_t *px = malloc((size_t)w * h * 4);
  for (int i = 0; i < w * h; i++) { int r = fgetc(f), g = fgetc(f), b = fgetc(f); if (b == EOF) return fail("the PPM is cut short"); px[i] = 0xFF000000u | b << 16 | g << 8 | r; }
  fclose(f);

  void *egl = dlopen("libEGL.so.1", RTLD_NOW); if (!egl) return fail("no libEGL");
  getProc = (void *(*)(const char *))dlsym(egl, "eglGetProcAddress");
  P (*platformDisplay)(unsigned, P, const int *) = (P (*)(unsigned, P, const int *))getProc("eglGetPlatformDisplayEXT");
  unsigned (*init)(P, int *, int *) = (unsigned (*)(P, int *, int *))dlsym(egl, "eglInitialize");
  unsigned (*bind)(unsigned) = (unsigned (*)(unsigned))dlsym(egl, "eglBindAPI");
  unsigned (*choose)(P, const int *, P *, int, int *) = (unsigned (*)(P, const int *, P *, int, int *))dlsym(egl, "eglChooseConfig");
  P (*pbuffer)(P, P, const int *) = (P (*)(P, P, const int *))dlsym(egl, "eglCreatePbufferSurface");
  P (*context)(P, P, P, const int *) = (P (*)(P, P, P, const int *))dlsym(egl, "eglCreateContext");
  unsigned (*current)(P, P, P, P) = (unsigned (*)(P, P, P, P))dlsym(egl, "eglMakeCurrent");
  if (!platformDisplay) return fail("no eglGetPlatformDisplayEXT");
  P dpy = platformDisplay(0x31DD /* EGL_PLATFORM_SURFACELESS_MESA */, NULL, NULL);
  if (!dpy || !init(dpy, NULL, NULL) || !bind(0x30A0 /* OpenGL ES */)) return fail("EGL didn't start");
  const int want[] = { 0x3033, 1 /* pbuffers */, 0x3040, 4 /* ES 2 */, 0x3024, 8, 0x3023, 8, 0x3022, 8, 0x3038 };
  const int size[] = { 0x3057, W, 0x3056, H, 0x3038 }, ver[] = { 0x3098, 2, 0x3038 };
  P cfg; int n = 0; if (!choose(dpy, want, &cfg, 1, &n) || n < 1) return fail("no EGL config");
  P surf = pbuffer(dpy, cfg, size), ctx = context(dpy, cfg, NULL, ver);
  if (!surf || !ctx || !current(dpy, surf, surf, ctx)) return fail("no GL context");
  if (crt_init()) return fail(crt_error());
  crt_upload(px, w, h);
  for (int i = 0; i < 40; i++) crt_draw(W, H, 0, 0, W, H, &look);          // (the hum bar some way down the screen)

  void (*readPixels)(int, int, int, int, unsigned, unsigned, void *) = (void (*)(int, int, int, int, unsigned, unsigned, void *))getProc("glReadPixels");
  uint8_t *out = malloc((size_t)W * H * 4); readPixels(0, 0, W, H, 0x1908, 0x1401, out);
  f = fopen(argv[2], "wb"); if (!f) return fail("can't write the picture");
  fprintf(f, "P6\n%d %d\n255\n", W, H);
  for (int y = H - 1; y >= 0; y--) for (int x = 0; x < W; x++) fwrite(out + ((size_t)y * W + x) * 4, 1, 3, f);
  return fclose(f) ? fail("can't write the picture") : 0;
}
