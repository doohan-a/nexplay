// crt: nexplay's picture through OpenGL ES 2 (the console's Mali-400), with a shader for a CRT's look: the screen's
// curve, scanlines that bend with it, and an RF cable's noise. The GL context is the caller's (SDL_GL_CreateContext,
// current on the calling thread); libGLESv2 is opened at run time, as SDL is.
#ifndef CRT_H
#define CRT_H
#include <stdint.h>

typedef struct {
  int curve;       // 0 flat, 1 light, 2 strong
  int scan;        // scanlines: 0 off, 1 light, 2 medium, 3 strong
  int noise;       // RF noise: 0 off, 1 light, 2 heavy
  int smooth;      // the picture's pixels: 0 sharp, 1 smoothed
} crt_look;

// 0: the shader's ready (log in crt_error() otherwise). find: where GL's functions are asked for (SDL_GL_GetProcAddress),
// or NULL for the system's libGLESv2
int crt_init(void *(*find)(const char *name));
const char *crt_error(void);
const char *crt_info(void);                              // GL's renderer and version, for the log
void crt_upload(const uint32_t *px, int w, int h);       // the picture (0xAABBGGRR, as nextcore's), w x h
// the picture drawn in the rectangle (x, y, w, h: pixels from the top left) of an output ow x oh, the rest black
void crt_draw(int ow, int oh, int x, int y, int w, int h, const crt_look *look);
#endif
