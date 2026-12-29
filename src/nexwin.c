// nexwin: nextcore in a window on Windows, with nothing but what Windows has (GDI for the picture, waveOut for the
// sound, XInput for a game pad if there is one): for trying games on a PC while working on the emulator.
//   nexwin [game.nex]     no game: a file picker. Esc quits. F2 picks another game.
// Keys as nexplay: letters and digits, SPACE, ENTER, Shift as CAPS SHIFT, Ctrl as SYMBOL SHIFT, Backspace as DELETE,
// the arrows as the Spectrum's cursor keys. A game pad (XInput) is the Kempston joystick: the d-pad or left stick,
// and A B X Y as fire. The mouse is the Kempston mouse: click the picture to capture it (the cursor hides and stays in
// the window; that click isn't the game's), F1 or switching away lets it go. The Spectrum's 48K ROM (48.rom: in
// %NEXT_ROM%, beside nexwin.exe, or beside the game) is there for programs that call it.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <commdlg.h>
#include <stdio.h>
#include <string.h>
#include "nextcore.h"
#include "nextpi.h"
#include "pishell.h"
#include "nextmp3.h"
#include "esp.h"

static HWND win;
static BITMAPINFO bmi;
static uint32_t frameBuf[NX_W2 * NX_H]; static int frameW = NX_W;   // (640 across: the tilemap's 80 columns, Layer 2's 640x256)        // (GDI's order: B G R in memory)
static char gamePath[MAX_PATH];

// ---------- keys: Windows virtual keys -> Spectrum keys ----------
typedef struct { int8_t k[2]; } bind_t;
static bind_t keyBind[256];
static int keyDown[256];
static int specHeld[64];
static void bindVk(int vk, const char *a, const char *b) { keyBind[vk].k[0] = a ? nx_key_index(a) : -1; keyBind[vk].k[1] = b ? nx_key_index(b) : -1; }
static void setupKeys(void) {
  for (int i = 0; i < 256; i++) keyBind[i].k[0] = keyBind[i].k[1] = -1;
  for (char c = 'A'; c <= 'Z'; c++) { char n[2] = { (char)(c + 32), 0 }; bindVk(c, n, NULL); }
  for (char c = '0'; c <= '9'; c++) { char n[2] = { c, 0 }; bindVk(c, n, NULL); }
  bindVk(VK_SPACE, "space", NULL); bindVk(VK_RETURN, "enter", NULL);
  bindVk(VK_SHIFT, "caps", NULL); bindVk(VK_CONTROL, "symbol", NULL); bindVk(VK_BACK, "caps", "0");
  for (int i = 0; i < 10; i++) { char n[2] = { (char)('0' + i), 0 }; bindVk(VK_NUMPAD0 + i, n, NULL); }
  bindVk(VK_LEFT, "caps", "5"); bindVk(VK_DOWN, "caps", "6"); bindVk(VK_UP, "caps", "7"); bindVk(VK_RIGHT, "caps", "8");
}
// The PC's punctuation keys (and the number pad's): the character the key types in Windows's keyboard layout, as SYMBOL
// SHIFT and the Spectrum's key for it. With Shift held (? is Shift and /), CAPS SHIFT is let go meanwhile: both shifts
// together are EXTEND MODE. One at a time: the next key down lets it go first, so quick typing isn't taken as SYMBOL
// SHIFT and that key.
static int symVk = -1, symMod, symKey;
static int isPunct(int vk) { return (vk >= 0xBA && vk <= 0xC0) || (vk >= 0xDB && vk <= 0xDF) || vk == 0xE2 || (vk >= VK_MULTIPLY && vk <= VK_DIVIDE); }
static void symUp(void) {
  if (symVk < 0) return;
  symVk = -1;
  if (!specHeld[symKey]) nx_key(symKey, 0);
  if (!specHeld[symMod]) nx_key(symMod, 0);
  int caps = nx_key_index("caps"); if (specHeld[caps]) nx_key(caps, 1);
}
static void symDown(int vk) {
  BYTE st[256]; memset(st, 0, sizeof st); if (keyDown[VK_SHIFT]) st[VK_SHIFT] = 0x80;
  WCHAR c[8]; int n = ToUnicode(vk, MapVirtualKeyA(vk, MAPVK_VK_TO_VSC), st, c, 8, 4);   // (4: a dead key isn't kept for the next)
  int mod, key; if (!n || c[0] > 126 || nx_char_keys(c[0], &mod, &key) || mod != nx_key_index("symbol")) return;
  symVk = vk; symMod = mod; symKey = key;
  nx_key(nx_key_index("caps"), 0); nx_key(mod, 1); nx_key(key, 1);
}
static void press(int vk, int down) {
  if (vk < 0 || vk > 255 || keyDown[vk] == down) return;
  keyDown[vk] = down;
  if (down || vk == symVk) symUp();
  if (isPunct(vk)) { if (down && !keyDown[VK_CONTROL]) symDown(vk); return; }
  for (int i = 0; i < 2; i++) {
    int k = keyBind[vk].k[i]; if (k < 0) continue;
    if (down) { if (specHeld[k]++ == 0) nx_key(k, 1); } else if (specHeld[k] > 0 && --specHeld[k] == 0) nx_key(k, 0);
  }
}
static void releaseAll(void) {
  symUp();
  for (int k = 0; k < 64; k++) if (specHeld[k]) { specHeld[k] = 0; nx_key(k, 0); }
  memset(keyDown, 0, sizeof keyDown);
  nx_joy(0x1F, 0);
}

// ---------- a game pad, through XInput (loaded if it's there) ----------
typedef struct { WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; } xpad_t;
typedef struct { DWORD packet; xpad_t pad; } xstate_t;
static DWORD (WINAPI *xGetState)(DWORD, xstate_t *);
static int padBits;
static void pollPad(void) {
  if (!xGetState) return;
  xstate_t st; memset(&st, 0, sizeof st);
  int bits = 0;
  if (xGetState(0, &st) == 0) {
    WORD b = st.pad.buttons;
    if ((b & 0x0001) || st.pad.ly > 16000) bits |= NX_JOY_UP;
    if ((b & 0x0002) || st.pad.ly < -16000) bits |= NX_JOY_DOWN;
    if ((b & 0x0004) || st.pad.lx < -16000) bits |= NX_JOY_LEFT;
    if ((b & 0x0008) || st.pad.lx > 16000) bits |= NX_JOY_RIGHT;
    if (b & 0xF000) bits |= NX_JOY_FIRE;
  }
  if (bits != padBits) { nx_joy(padBits & ~bits, 0); nx_joy(bits & ~padBits, 1); padBits = bits; }
}

// ---------- sound: each frame's samples, queued to waveOut in a ring of small buffers ----------
#define RATE 44100
#define NBUF 8
#define BUFN 882                                 // (a frame's worth at 50 a second)
static HWAVEOUT wo;
static WAVEHDR hdr[NBUF];
static int16_t pcm[NBUF][BUFN];
static int nextBuf;
static void soundInit(void) {
  WAVEFORMATEX wf = { WAVE_FORMAT_PCM, 1, RATE, RATE * 2, 2, 16, 0 };
  if (waveOutOpen(&wo, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) { wo = NULL; return; }
  for (int i = 0; i < NBUF; i++) { hdr[i].lpData = (LPSTR)pcm[i]; hdr[i].dwBufferLength = BUFN * 2; waveOutPrepareHeader(wo, &hdr[i], sizeof hdr[i]); hdr[i].dwFlags |= WHDR_DONE; }
}
static void frameSound(void) {
  static float buf[BUFN];
  nx_sound(buf, BUFN, RATE); pi_sound(buf, BUFN, RATE);
  if (!wo) return;
  WAVEHDR *h = &hdr[nextBuf];
  if (!(h->dwFlags & WHDR_DONE)) return;          // (sound behind: this frame's is dropped)
  for (int i = 0; i < BUFN; i++) { float s = buf[i] * 32767.0f; pcm[nextBuf][i] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s); }
  h->dwFlags &= ~WHDR_DONE;
  waveOutWrite(wo, h, sizeof *h);
  nextBuf = (nextBuf + 1) % NBUF;
}

// ---------- the picture ----------
static void paint(HDC dc) {
  RECT r; GetClientRect(win, &r);
  int cw = r.right, ch = r.bottom;
  double s = (double)cw / NX_W < (double)ch / NX_H ? (double)cw / NX_W : (double)ch / NX_H;
  int w = (int)(NX_W * s), h = (int)(NX_H * s), x = (cw - w) / 2, y = (ch - h) / 2;
  SetStretchBltMode(dc, COLORONCOLOR);
  bmi.bmiHeader.biWidth = frameW;
  StretchDIBits(dc, x, y, w, h, 0, 0, frameW, NX_H, frameBuf, &bmi, DIB_RGB_COLORS, SRCCOPY);
  HBRUSH black = (HBRUSH)GetStockObject(BLACK_BRUSH);
  RECT b1 = { 0, 0, cw, y }, b2 = { 0, y + h, cw, ch }, b3 = { 0, y, x, y + h }, b4 = { x + w, y, cw, y + h };
  FillRect(dc, &b1, black); FillRect(dc, &b2, black); FillRect(dc, &b3, black); FillRect(dc, &b4, black);
}
static void render(void) {
  const uint32_t *px = nx_render_wide(&frameW);
  for (int i = 0; i < frameW * NX_H; i++) { uint32_t v = px[i]; frameBuf[i] = (v & 0xFF00FF00u) | ((v & 0xFF) << 16) | ((v >> 16) & 0xFF); }
  HDC dc = GetDC(win); paint(dc); ReleaseDC(win, dc);
}

// ---------- a game ----------
static int pickGame(void) {
  OPENFILENAMEA of; memset(&of, 0, sizeof of);
  char path[MAX_PATH] = "";
  of.lStructSize = sizeof of; of.hwndOwner = win; of.lpstrFilter = "Spectrum Next games (*.nex), NextZXOS card images (*.img)\0*.nex;*.img\0All files\0*.*\0";
  of.lpstrFile = path; of.nMaxFile = sizeof path; of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST; of.lpstrTitle = "A Spectrum Next game";
  if (!GetOpenFileNameA(&of)) return 0;
  snprintf(gamePath, sizeof gamePath, "%s", path);
  return 1;
}
static void speedFromKeys(void); static void speedTitle(void);
static int piOff;                          // ("pi = none": no Pi)
static int wifiOff;                         // ("wifi = off" in the .keys file)
static int speedSet = -1;                   // the CPU speed forced (F3, or the .keys line): -1 the game's own
static void piLog(const char *l) {           // (the Pi's program, if the game has one: its log, beside nexwin.exe)
  char p[MAX_PATH + 16]; GetModuleFileNameA(NULL, p, MAX_PATH); char *sl = strrchr(p, '\\'); strcpy(sl ? sl + 1 : p, "nextpi-log.txt");
  FILE *f = fopen(p, "a"); if (f) { fputs(l, f); fputc(10, f); fclose(f); }
}
static int piLine(const char *l) { return mp3_shell(l, gamePath, piLog); }   // (what the shell doesn't know: an MP3?)
// the Pi's shell, for a game that sends its Pi program over: always there with pi-qemu, as what it's sent runs in a
// computer of its own, with none of this one's files or network
static void piShell(void) {
  if (piOff || !pi_apart()) return;
  char t[MAX_PATH + 32]; DWORD n = GetTempPathA(MAX_PATH, t); snprintf(t + n, sizeof t - n, "nexplay-pi/ram");
  pish_start(t, piLine, piLog);
}
static int loadGame(void) {
  pish_stop(); pi_stop(); mp3_stop(); esp_stop();
  char saves[MAX_PATH + 16]; snprintf(saves, sizeof saves, "%s", gamePath);
  char *sl = strrchr(saves, '\\'), *fs = strrchr(saves, '/'); if (fs > sl) sl = fs;
  if (sl) strcpy(sl + 1, "saves"); else strcpy(saves, "saves");
  CreateDirectoryA(saves, NULL);
  releaseAll();
  const char *dot = strrchr(gamePath, '.');
  if (dot && !_stricmp(dot, ".img")) {         // NextZXOS: enNextZX.rom and enNxtmmc.rom beside the card image
    char rom[MAX_PATH + 16], mmc[MAX_PATH + 16];
    int dl = sl ? (int)(sl - saves + 1) : 0;   // (the folder: as far as the saves' slash)
    snprintf(rom, sizeof rom, "%.*senNextZX.rom", dl, gamePath); snprintf(mmc, sizeof mmc, "%.*senNxtmmc.rom", dl, gamePath);
    char folder[MAX_PATH + 16]; snprintf(folder, sizeof folder, "%.*s", dl ? dl - 1 : 0, gamePath);   // (the second card: the folder
    char *up = strrchr(folder, '\\'), *up2 = strrchr(folder, '/'); if (up2 > up) up = up2;          //  above the image's, the games)
    if (up) *up = 0; else snprintf(folder, sizeof folder, "..");
    if (nx_load_rom(rom) || nx_boot_os(mmc, gamePath, 1, folder)) { MessageBoxA(win, gamePath, "nexwin: NextZXOS needs enNextZX.rom and enNxtmmc.rom beside the card image", MB_ICONERROR); return 0; }
    speedFromKeys(); nx_set_speed(speedSet); speedTitle(); if (!wifiOff) esp_start(NULL);
    piShell(); return 1;
  }
  { // the ROM: %NEXT_ROM%, 48.rom beside nexwin.exe, or beside the game
    char rp[MAX_PATH + 16]; int got = 0; const char *env = getenv("NEXT_ROM");
    if (env && !nx_load_rom(env)) got = 1;
    if (!got && GetModuleFileNameA(NULL, rp, MAX_PATH)) { char *sl = strrchr(rp, '\\'); if (sl) { strcpy(sl + 1, "48.rom"); got = !nx_load_rom(rp); } }
    if (!got) { snprintf(rp, sizeof rp, "%s", gamePath); char *sl = strrchr(rp, '\\'); if (!sl) sl = strrchr(rp, '/'); if (sl) { strcpy(sl + 1, "48.rom"); nx_load_rom(rp); } }
  }
  if (nx_load_file(gamePath, saves)) { MessageBoxA(win, gamePath, "nexwin: not a .nex (or it can't be read)", MB_ICONERROR); return 0; }
  const char *base = strrchr(gamePath, '\\'); base = base ? base + 1 : gamePath;
  (void)base; speedFromKeys(); nx_set_speed(speedSet); speedTitle(); if (!wifiOff) esp_start(NULL);   // (the title: the game and its CPU speed)
  { char prog[MAX_PATH + 16]; if (!piOff && pi_find(gamePath, prog, sizeof prog)) pi_start(prog, "spiserve", piLog); else piShell(); }
  return 1;
}

static int speedByName(const char *v) {      // "3.5", "7", "14", "28" (MHz): 0-3; "game": as the program says (-1)
  if (!strcmp(v, "3.5") || !strcmp(v, "3")) return 0;
  if (!strcmp(v, "7")) return 1;
  if (!strcmp(v, "14")) return 2;
  if (!strcmp(v, "28")) return 3;
  return -1;
}
// the CPU's speed: the game's .keys "speed = ..." line, then F3 goes round game's own, 3.5, 7, 14, 28 MHz
static void speedTitle(void) {
  static const char *N[] = { "3.5 MHz", "7 MHz", "14 MHz", "28 MHz" };
  const char *base = strrchr(gamePath, '\\'); base = base ? base + 1 : gamePath;
  char title[MAX_PATH + 64];
  snprintf(title, sizeof title, "nexwin - %s - %s%s", base, N[nx_speed()], speedSet < 0 ? " (the game's)" : " (F3)");
  SetWindowTextA(win, title);
}
static void speedFromKeys(void) {           // "speed = 14" in game.keys beside the game
  char path[MAX_PATH + 8]; snprintf(path, sizeof path, "%s", gamePath);
  char *dot = strrchr(path, '.'); if (dot) strcpy(dot, ".keys"); else strcat(path, ".keys");
  speedSet = -1; wifiOff = piOff = 0;
  FILE *fp = fopen(path, "r"); if (!fp) return;
  char ln[256];
  while (fgets(ln, sizeof ln, fp)) {
    char *hash = strchr(ln, '#'); if (hash) *hash = 0;
    char *eq = strchr(ln, '='); if (!eq) continue; *eq = 0;
    char k[64] = "", v[64] = ""; sscanf(ln, " %63s", k); sscanf(eq + 1, " %63s", v);
    if (!_stricmp(k, "speed")) speedSet = speedByName(v);
    if (!_stricmp(k, "wifi")) wifiOff = !_stricmp(v, "off") || !_stricmp(v, "none");   // (no ESP-01: esp.c)
    if (!_stricmp(k, "pi")) piOff = !_stricmp(v, "off") || !_stricmp(v, "none");
  }
  fclose(fp);
}
// ---------- the mouse: captured (hidden, kept in the window), its raw movement in the Next's pixels ----------
static int mouseCaptured;
static void mouseCapture(int on) {
  if (on == mouseCaptured) return;
  mouseCaptured = on;
  if (on) { RECT r; GetClientRect(win, &r); MapWindowPoints(win, NULL, (POINT *)&r, 2); ClipCursor(&r); while (ShowCursor(FALSE) >= 0) {} }
  else { ClipCursor(NULL); while (ShowCursor(TRUE) < 0) {} nx_mouse_press(7, 0); }
}
static double pictureScale(void) {          // (window pixels to one of the Next's, as paint() draws it)
  RECT r; GetClientRect(win, &r);
  double s = (double)r.right / NX_W < (double)r.bottom / NX_H ? (double)r.right / NX_W : (double)r.bottom / NX_H;
  return s > 0 ? s : 1;
}
static void rawMouse(LPARAM l) {
  RAWINPUT ri; UINT sz = sizeof ri;
  if (GetRawInputData((HRAWINPUT)l, RID_INPUT, &ri, &sz, sizeof ri.header) == (UINT)-1 || ri.header.dwType != RIM_TYPEMOUSE) return;
  if (!mouseCaptured) return;
  const RAWMOUSE *m = &ri.data.mouse;
  if (!(m->usFlags & MOUSE_MOVE_ABSOLUTE)) { double s = pictureScale(); nx_mouse_rel(m->lLastX / s, m->lLastY / s); }
  USHORT fl = m->usButtonFlags;                // (the Kempston's bits: 2 left, 1 right, 4 middle)
  if (fl & RI_MOUSE_LEFT_BUTTON_DOWN) nx_mouse_press(2, 1);
  if (fl & RI_MOUSE_LEFT_BUTTON_UP) nx_mouse_press(2, 0);
  if (fl & RI_MOUSE_RIGHT_BUTTON_DOWN) nx_mouse_press(1, 1);
  if (fl & RI_MOUSE_RIGHT_BUTTON_UP) nx_mouse_press(1, 0);
  if (fl & RI_MOUSE_MIDDLE_BUTTON_DOWN) nx_mouse_press(4, 1);
  if (fl & RI_MOUSE_MIDDLE_BUTTON_UP) nx_mouse_press(4, 0);
}

static LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  switch (m) {
    case WM_INPUT: rawMouse(l); break;
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: if (!mouseCaptured) mouseCapture(1); return 0;
    case WM_SIZE: case WM_MOVE: if (mouseCaptured) { mouseCapture(0); mouseCapture(1); } break;
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
      if (w == VK_ESCAPE) { PostQuitMessage(0); return 0; }
      if (w == VK_F2) { mouseCapture(0); if (pickGame()) loadGame(); return 0; }
      if (w == VK_F1) { mouseCapture(0); return 0; }
      if (w == VK_F3) { speedSet = speedSet >= 3 ? -1 : speedSet + 1; nx_set_speed(speedSet); speedTitle(); return 0; }
      if (!(l & (1 << 30))) press((int)w, 1);       // (not the key's own repeats)
      return 0;
    case WM_KEYUP: case WM_SYSKEYUP: press((int)w, 0); return 0;
    case WM_KILLFOCUS: releaseAll(); mouseCapture(0); return 0;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); paint(dc); EndPaint(h, &ps); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_DESTROY: PostQuitMessage(0); return 0;
  }
  return DefWindowProcA(h, m, w, l);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show) {
  (void)prev; (void)show;
  WNDCLASSA wc; memset(&wc, 0, sizeof wc);
  wc.lpfnWndProc = wndProc; wc.hInstance = inst; wc.lpszClassName = "nexwin"; wc.hCursor = LoadCursor(NULL, IDC_ARROW);
  wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
  RegisterClassA(&wc);
  RECT r = { 0, 0, NX_W * 3, NX_H * 3 }; AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
  win = CreateWindowA("nexwin", "nexwin", WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL);
  bmi.bmiHeader.biSize = sizeof bmi.bmiHeader; bmi.bmiHeader.biWidth = NX_W; bmi.bmiHeader.biHeight = -NX_H;
  bmi.bmiHeader.biPlanes = 1; bmi.bmiHeader.biBitCount = 32; bmi.bmiHeader.biCompression = BI_RGB;
  setupKeys();
  { RAWINPUTDEVICE rid = { 1, 2, 0, win }; RegisterRawInputDevices(&rid, 1, sizeof rid); }   // (the mouse's raw movement)
  HMODULE xi = LoadLibraryA("xinput1_4.dll"); if (!xi) xi = LoadLibraryA("xinput9_1_0.dll");
  if (xi) xGetState = (DWORD (WINAPI *)(DWORD, xstate_t *))GetProcAddress(xi, "XInputGetState");
  soundInit();

  // the game: from the command line (quotes taken off), or picked
  if (cmd && *cmd) { snprintf(gamePath, sizeof gamePath, "%s", cmd[0] == '"' ? cmd + 1 : cmd); char *q = strrchr(gamePath, '"'); if (q) *q = 0;
    for (char *e = gamePath + strlen(gamePath); e > gamePath && (e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0; }   // (and spaces after it)
  else if (!pickGame()) return 0;
  if (!loadGame()) return 1;

  LARGE_INTEGER freq, last, now; QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&last);
  double owed = 0;
  timeBeginPeriod(1);
  for (;;) {
    MSG msg;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) { if (msg.message == WM_QUIT) goto done; TranslateMessage(&msg); DispatchMessageA(&msg); }
    QueryPerformanceCounter(&now);
    double ms = (double)(now.QuadPart - last.QuadPart) * 1000.0 / (double)freq.QuadPart; last = now;
    owed += ms > 100 ? 100 : ms;
    int ran = 0;
    while (owed >= 20 && ran < 4) { pollPad(); nx_frame(); frameSound(); owed -= 20; ran++; char ln[256]; if (nx_pi_line(ln, sizeof ln)) mp3_shell(ln, gamePath, piLog); }
    if (ran) render(); else Sleep(1);
  }
done:
  pish_stop(); pi_stop(); mp3_stop(); esp_stop();
  timeEndPeriod(1);
  if (wo) { waveOutReset(wo); waveOutClose(wo); }
  return 0;
}
