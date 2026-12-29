// stick: THESpectrum's USB stick, if it drops out while nexplay runs (a dip in the USB power, a poor contact). The games,
// the saves and nexplay itself are on it, so without this nothing more would load or be saved until a restart. A thread
// looks at it twice a second; when it's gone or doesn't answer, it's mounted again as soon as it's back, and what the
// kernel said about it is kept in nexplay-usb.txt at the top of the stick.
#ifndef STICK_H
#define STICK_H
#ifdef _WIN32                              // (a console's matter)
static inline int stick_lost(void) { return 0; }
static inline int stick_wait(double seconds) { (void)seconds; return 0; }
static inline void stick_why(char *out, int n) { if (n) *out = 0; }
#else
// watch the stick mounted at mount, which has the folder games on it; log: a line for the log; back: called (on the
// watching thread) when it's mounted again. Does nothing if nothing is mounted there from a USB device.
void stick_start(const char *mount, const char *games, void (*log)(const char *fmt, ...), void (*back)(void));
int  stick_lost(void);                                    // 1: it isn't there now
int  stick_wait(double seconds);                          // up to so long for it to be back: 0 if it is
void stick_why(char *out, int n);                         // the kernel's last words about it, or ""
#endif
#endif
