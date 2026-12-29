// crt: nexplay's picture through OpenGL ES 2, with a CRT's look (see crt.h).
// Made for the Mali-400: its fragment shaders work in 16-bit floats (no highp), too coarse to find a pixel's place in
// the Next's 256 lines by arithmetic, and it's slow at sin/pow and at texture reads from coordinates worked out in the
// shader. So what depends only on the line (the scanlines' darkness, an RF cable's jitter, wobble and hum bar) is
// worked out on the CPU each frame into a 1 x 2048 texture (8 texels a line: R the line's sideways shift, G its
// brightness), read once a pixel; the static is a 64 x 64 random texture whose coordinates come from the vertex shader
// (no per-pixel arithmetic before the read); the colour bleed is one more read of the picture. With any effect on (the
// scanlines too), the shader draws at half the width into a texture of its own, and a plain pass stretches that onto the
// screen: half the shader's work, the lines (and the scanlines) still at the screen's full height.
#include "crt.h"
#ifdef _WIN32
#include "winport.h"
#else
#include <dlfcn.h>
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int GLuint, GLenum, GLbitfield; typedef int GLint, GLsizei; typedef float GLfloat; typedef char GLchar;
typedef unsigned char GLboolean;
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_TEXTURE_2D 0x0DE1
#define GL_TEXTURE0 0x84C0
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_REPEAT 0x2901
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_RGBA 0x1908
#define GL_LUMINANCE 0x1909
#define GL_UNSIGNED_BYTE 0x1401
#define GL_FLOAT 0x1406
#define GL_TRIANGLE_STRIP 0x0005
#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_FRAMEBUFFER 0x8D40
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5

#define GL_FUNCS \
  X(GLuint, glCreateShader, (GLenum)) X(void, glShaderSource, (GLuint, GLsizei, const GLchar *const *, const GLint *)) \
  X(void, glCompileShader, (GLuint)) X(void, glGetShaderiv, (GLuint, GLenum, GLint *)) \
  X(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *)) X(GLuint, glCreateProgram, (void)) \
  X(void, glAttachShader, (GLuint, GLuint)) X(void, glBindAttribLocation, (GLuint, GLuint, const GLchar *)) \
  X(void, glLinkProgram, (GLuint)) X(void, glGetProgramiv, (GLuint, GLenum, GLint *)) \
  X(void, glGetProgramInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *)) X(void, glUseProgram, (GLuint)) \
  X(GLint, glGetUniformLocation, (GLuint, const GLchar *)) X(void, glUniform1i, (GLint, GLint)) \
  X(void, glUniform1f, (GLint, GLfloat)) X(void, glUniform2f, (GLint, GLfloat, GLfloat)) \
  X(void, glGenTextures, (GLsizei, GLuint *)) X(void, glBindTexture, (GLenum, GLuint)) \
  X(void, glTexParameteri, (GLenum, GLenum, GLint)) \
  X(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)) \
  X(void, glTexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *)) \
  X(void, glActiveTexture, (GLenum)) X(void, glViewport, (GLint, GLint, GLsizei, GLsizei)) \
  X(void, glClearColor, (GLfloat, GLfloat, GLfloat, GLfloat)) X(void, glClear, (GLbitfield)) \
  X(void, glVertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *)) \
  X(void, glEnableVertexAttribArray, (GLuint)) X(void, glDrawArrays, (GLenum, GLint, GLsizei)) \
  X(void, glPixelStorei, (GLenum, GLint)) X(const unsigned char *, glGetString, (GLenum)) \
  X(void, glGenFramebuffers, (GLsizei, GLuint *)) X(void, glBindFramebuffer, (GLenum, GLuint)) \
  X(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint)) X(GLenum, glCheckFramebufferStatus, (GLenum))
#define X(ret, name, args) static ret (*name) args;
GL_FUNCS
#undef X

static char err[1024], info[256];
const char *crt_error(void) { return err; }
const char *crt_info(void) { return info; }

static const char *VS =
  "attribute vec2 aPos; attribute vec2 aUv;\n"
  "uniform vec2 uNoiseScale, uNoiseOff;\n"
  "varying vec2 vUv, vNoiseUv;\n"
  "void main() { vUv = aUv; vNoiseUv = aUv * uNoiseScale + uNoiseOff; gl_Position = vec4(aPos, 0.0, 1.0); }\n";

static const char *FS =
  "precision mediump float;\n"
  "varying vec2 vUv, vNoiseUv;\n"
  "uniform sampler2D uTex, uRowTex, uNoiseTex;\n"
  "uniform float uCurve, uVig, uBleed, uStatic, uBleedDx;\n"
  "void main() {\n"
  "  vec2 uv = vUv;\n"
  "  if (uCurve > 0.0) {                       // the screen's curve: further out the further from the middle\n"
  "    vec2 c = uv * 2.0 - 1.0;\n"
  "    c *= 1.0 + uCurve * dot(c, c);\n"
  "    uv = c * 0.5 + 0.5;\n"
  "    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) { gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0); return; }\n"
  "  }\n"
  "  lowp vec4 row = texture2D(uRowTex, vec2(0.5, uv.y));   // the line's shift (R) and brightness (G)\n"
  "  uv.x += (row.r - 0.5) * 0.02;\n"
  "  lowp vec3 col = texture2D(uTex, uv).rgb;\n"
  "  if (uBleed > 0.0) {                       // colour bleeding rightwards (its brightness kept), and static\n"
  "    lowp vec3 c1 = texture2D(uTex, vec2(uv.x - uBleedDx, uv.y)).rgb;\n"
  "    lowp vec3 sm = mix(col, c1, 0.45);\n"
  "    col = mix(col, sm + dot(col - sm, vec3(0.299, 0.587, 0.114)), uBleed);\n"
  "    col += (texture2D(uNoiseTex, vNoiseUv).r - 0.5) * uStatic;\n"
  "  }\n"
  "  col *= row.g;\n"
  "  if (uCurve > 0.0) { vec2 v = uv * (1.0 - uv); col *= min(v.x * v.y * uVig, 1.0); }   // darker at the edges\n"
  "  gl_FragColor = vec4(col, 1.0);\n"
  "}\n";

static const char *VS2 =
  "attribute vec2 aPos; attribute vec2 aUv; varying vec2 vUv;\n"
  "void main() { vUv = aUv; gl_Position = vec4(aPos, 0.0, 1.0); }\n";
static const char *FS2 =
  "precision mediump float; varying vec2 vUv; uniform sampler2D uTex;\n"
  "void main() { gl_FragColor = texture2D(uTex, vUv); }\n";
static GLuint prog, prog2, texPic, texRow, texNoise, fbo, texHalf; static int halfW, halfH, fboBad;
static GLint uCurve, uVig, uBleed, uStatic, uBleedDx, uNoiseScale, uNoiseOff;
static int picW, picH, smoothNow = -1;
enum { ROWS = 2048 };
static float profile[ROWS]; static int profileForH = -1;
static uint8_t rowPx[ROWS * 4], rowSent[ROWS * 4];
static float phase; static uint32_t rnd = 0x9E3779B9;
static uint32_t rand32(void) { rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5; return rnd; }

static int desktop;                                      // (OpenGL 2, not ES: no precisions in its shader language)
static GLuint shader(GLenum type, const char *src) {
  const char *part[2] = { desktop ? "#version 120\n#define lowp\n" : "", src }; static const char P[] = "precision mediump float;";
  if (desktop && !strncmp(src, P, sizeof P - 1)) part[1] += sizeof P - 1;
  GLuint s = glCreateShader(type); glShaderSource(s, 2, part, NULL); glCompileShader(s);
  GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char log[700] = ""; glGetShaderInfoLog(s, sizeof log, NULL, log); snprintf(err, sizeof err, "%s shader: %s", type == GL_VERTEX_SHADER ? "vertex" : "fragment", log); return 0; }
  return s;
}
static void texParams(int filter, int wrap) {
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
}

int crt_init(void *(*find)(const char *)) {
  void *lib = NULL;
  if (!find) {
    lib = dlopen("libGLESv2.so.2", RTLD_NOW); if (!lib) lib = dlopen("libGLESv2.so", RTLD_NOW); if (!lib) lib = dlopen("libMali.so", RTLD_NOW);
    if (!lib) { snprintf(err, sizeof err, "no libGLESv2 (%s)", dlerror()); return -1; }
  }
#define X(ret, name, args) name = (ret (*) args)(find ? find(#name) : dlsym(lib, #name)); if (!name) { snprintf(err, sizeof err, "OpenGL has no %s", #name); return -1; }
  GL_FUNCS
#undef X
  snprintf(info, sizeof info, "%s, %s", (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));
  { const char *v = (const char *)glGetString(GL_VERSION); desktop = v && strncmp(v, "OpenGL ES", 9); }
  GLuint vs = shader(GL_VERTEX_SHADER, VS), fs = vs ? shader(GL_FRAGMENT_SHADER, FS) : 0;
  if (!vs || !fs) return -1;
  prog = glCreateProgram(); glAttachShader(prog, vs); glAttachShader(prog, fs);
  glBindAttribLocation(prog, 0, "aPos"); glBindAttribLocation(prog, 1, "aUv");
  glLinkProgram(prog);
  GLint ok = 0; glGetProgramiv(prog, GL_LINK_STATUS, &ok);
  if (!ok) { char log[700] = ""; glGetProgramInfoLog(prog, sizeof log, NULL, log); snprintf(err, sizeof err, "link: %s", log); return -1; }
  GLuint vs2 = shader(GL_VERTEX_SHADER, VS2), fs2 = vs2 ? shader(GL_FRAGMENT_SHADER, FS2) : 0;
  if (!vs2 || !fs2) return -1;
  prog2 = glCreateProgram(); glAttachShader(prog2, vs2); glAttachShader(prog2, fs2);
  glBindAttribLocation(prog2, 0, "aPos"); glBindAttribLocation(prog2, 1, "aUv");
  glLinkProgram(prog2); glGetProgramiv(prog2, GL_LINK_STATUS, &ok);
  if (!ok) { snprintf(err, sizeof err, "link (copy)"); return -1; }
  glUseProgram(prog2); glUniform1i(glGetUniformLocation(prog2, "uTex"), 3);
  glUseProgram(prog);
  glUniform1i(glGetUniformLocation(prog, "uTex"), 0);
  glUniform1i(glGetUniformLocation(prog, "uRowTex"), 1);
  glUniform1i(glGetUniformLocation(prog, "uNoiseTex"), 2);
  uCurve = glGetUniformLocation(prog, "uCurve"); uVig = glGetUniformLocation(prog, "uVig");
  uBleed = glGetUniformLocation(prog, "uBleed"); uStatic = glGetUniformLocation(prog, "uStatic");
  uBleedDx = glGetUniformLocation(prog, "uBleedDx");
  uNoiseScale = glGetUniformLocation(prog, "uNoiseScale"); uNoiseOff = glGetUniformLocation(prog, "uNoiseOff");
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  GLuint t[4]; glGenTextures(4, t); texPic = t[0]; texRow = t[1]; texNoise = t[2]; texHalf = t[3];
  glGenFramebuffers(1, &fbo);
  static uint8_t nz[64 * 64];
  for (int i = 0; i < 64 * 64; i++) nz[i] = (uint8_t)rand32();
  glActiveTexture(GL_TEXTURE0 + 2); glBindTexture(GL_TEXTURE_2D, texNoise); texParams(GL_NEAREST, GL_REPEAT);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, 64, 64, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, nz);
  for (int i = 0; i < ROWS; i++) { rowPx[i * 4] = 128; rowPx[i * 4 + 1] = 255; rowPx[i * 4 + 2] = 0; rowPx[i * 4 + 3] = 255; }
  memcpy(rowSent, rowPx, sizeof rowSent);
  glActiveTexture(GL_TEXTURE0 + 1); glBindTexture(GL_TEXTURE_2D, texRow); texParams(GL_LINEAR, GL_CLAMP_TO_EDGE);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, ROWS, 0, GL_RGBA, GL_UNSIGNED_BYTE, rowPx);
  glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, texPic); texParams(GL_NEAREST, GL_CLAMP_TO_EDGE);
  return 0;
}

void crt_upload(const uint32_t *px, int w, int h) {
  glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, texPic);
  if (w != picW || h != picH) { glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px); picW = w; picH = h; profileForH = -1; }
  else glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
}

// the scanlines' darkness for a picture dh pixels high on the screen: 1 - sin^2 of where in its line (0 in the middle,
// 1 at the edges), averaged over a screen pixel's height, 8 entries a line
static void scanProfile(int dh) {
  if (dh == profileForH || dh <= 0 || picH <= 0) return;
  profileForH = dh;
  double foot = (double)picH / dh;
  for (int t = 0; t < ROWS; t++) {
    double at = (t + 0.5) / ROWS * picH, sum = 0;
    for (int k = 0; k < 16; k++) {
      double f = at + (k + 0.5) / 16 * foot - foot / 2; f -= floor(f);
      double b = sin(M_PI * f); sum += 1 - b * b;
    }
    profile[t] = (float)(sum / 16);
  }
}

void crt_draw(int ow, int oh, int x, int y, int w, int h, const crt_look *look) {
  static const float CURVE[] = { 0, 0.035f, 0.08f }, VIG[] = { 0, 140, 90 }, SCAN[] = { 0, 0.3f, 0.5f, 0.75f }, NOISE[] = { 0, 0.35f, 0.8f };
  int cv = look->curve < 0 || look->curve > 2 ? 0 : look->curve, sc = look->scan < 0 || look->scan > 3 ? 0 : look->scan;
  int nzl = look->noise < 0 || look->noise > 2 ? 0 : look->noise;
  float noise = NOISE[nzl], scan = SCAN[sc];
  // the lines: shift (R: 128 none, +-127 is +-1% of the width) and brightness (G)
  if (scan > 0) scanProfile(h);
  phase += 0.003f; if (phase >= 1) phase -= 1;
  int lines = picH > 0 ? picH : 256, per = ROWS / lines;
  for (int l = 0; l < lines; l++) {
    float shift = 0, bright = 1;
    if (noise > 0) {
      float j = ((int)(rand32() & 255) - 128) / 128.0f;                         // (a line out of place, now and then more)
      if ((rand32() & 63) == 0) j *= 3;
      shift = j * noise * 0.25f + sinf((float)l / lines * 31.0f + phase * 6.2832f) * noise * 0.06f;
      float hum = 0.5f + 0.5f * sinf(((float)l / lines - phase) * 6.2832f);     // (the hum bar, rolling up the screen)
      bright = 1 - noise * 0.07f * hum;
    }
    int r = 128 + (int)(shift * 127); r = r < 0 ? 0 : r > 255 ? 255 : r;
    for (int k = 0; k < per; k++) {
      int t = l * per + k; float b = bright * (1 - scan * profile[t]);
      int g = (int)(b * 255 + 0.5f); g = g < 0 ? 0 : g > 255 ? 255 : g;
      rowPx[t * 4] = (uint8_t)r; rowPx[t * 4 + 1] = (uint8_t)g;
    }
  }
  // where the shader draws: the screen's rectangle, or (curve, noise) a half-width texture of that rectangle
  // (not for a 640-wide picture where half the width is fewer pixels than it has: its detail would go)
  int half = (cv || nzl || sc) && !fboBad && (w + 1) / 2 >= picW;
  int fw = half ? (w + 1) / 2 : w, fh = h;
  if (half && (fw != halfW || fh != halfH)) {
    glActiveTexture(GL_TEXTURE0 + 3); glBindTexture(GL_TEXTURE_2D, texHalf); texParams(GL_LINEAR, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, fw, fh, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texHalf, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { fboBad = 1; half = 0; fw = w; snprintf(err, sizeof err, "no framebuffer: the shader at full width"); }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    halfW = fw; halfH = fh;
  }
  glBindFramebuffer(GL_FRAMEBUFFER, half ? fbo : 0);
  if (half) glViewport(0, 0, fw, fh);
  else { glViewport(0, 0, ow, oh); glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT); }
  glUseProgram(prog);
  glActiveTexture(GL_TEXTURE0 + 1); glBindTexture(GL_TEXTURE_2D, texRow);
  if (memcmp(rowPx, rowSent, sizeof rowPx)) { glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, ROWS, GL_RGBA, GL_UNSIGNED_BYTE, rowPx); memcpy(rowSent, rowPx, sizeof rowSent); }
  glActiveTexture(GL_TEXTURE0 + 2); glBindTexture(GL_TEXTURE_2D, texNoise);
  glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, texPic);
  if (look->smooth != smoothNow) { smoothNow = look->smooth; texParams(smoothNow ? GL_LINEAR : GL_NEAREST, GL_CLAMP_TO_EDGE); }
  glUniform1f(uCurve, CURVE[cv]); glUniform1f(uVig, VIG[cv]);
  glUniform1f(uBleed, noise > 0 ? (noise * 1.2f > 1 ? 1 : noise * 1.2f) : 0);
  glUniform1f(uStatic, noise * 0.16f);
  glUniform1f(uBleedDx, 2.0f / 320);                                   // (the Next's 320 across, whatever the texture's width)
  glUniform2f(uNoiseScale, fw / 64.0f, fh / 64.0f);                   // (one noise texel a pixel drawn)
  glUniform2f(uNoiseOff, (float)(rand32() & 63) / 64, (float)(rand32() & 63) / 64);
  float x0 = 2.0f * x / ow - 1, x1 = 2.0f * (x + w) / ow - 1, y0 = 1 - 2.0f * y / oh, y1 = 1 - 2.0f * (y + h) / oh;
  const float pos[] = { x0, y0, x1, y0, x0, y1, x1, y1 }, uvs[] = { 0, 0, 1, 0, 0, 1, 1, 1 };
  // (into the texture: the whole of it, the picture's top at its row 0, as the picture's own texture has it)
  const float posAll[] = { -1, -1, 1, -1, -1, 1, 1, 1 }, uvsHalf[] = { 0, 0, 1, 0, 0, 1, 1, 1 };
  glVertexAttribPointer(0, 2, GL_FLOAT, 0, 0, half ? posAll : pos); glEnableVertexAttribArray(0);
  glVertexAttribPointer(1, 2, GL_FLOAT, 0, 0, half ? uvsHalf : uvs); glEnableVertexAttribArray(1);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  if (half) {                                    // the half-width picture stretched onto the screen
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, ow, oh); glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(prog2);
    glActiveTexture(GL_TEXTURE0 + 3); glBindTexture(GL_TEXTURE_2D, texHalf); glActiveTexture(GL_TEXTURE0);
    glVertexAttribPointer(0, 2, GL_FLOAT, 0, 0, pos); glVertexAttribPointer(1, 2, GL_FLOAT, 0, 0, uvs);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }
}
