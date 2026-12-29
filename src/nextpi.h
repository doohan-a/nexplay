// nextpi: the Spectrum Next's Raspberry Pi, for its programs that do their work there (RainSPI and the like). On Linux
// the Pi's own program runs as it is, on another of this machine's cores, its SPI link and its sound caught (nextpi.c).
#ifndef NEXTPI_H
#define NEXTPI_H
#include <stddef.h>
#include <stdint.h>

// start the Pi program `prog` (an ARM Linux program, or this machine's) with the arguments in `args` ("spiserve"), in
// the folder it's in: 0 if it was started. It's started again if it stops by itself. One at a time.
int pi_start(const char *prog, const char *args, void (*log)(const char *line));
void pi_stop(void);
void pi_tty(int on);                         // before pi_start: its input and output on a terminal, for the two below (pishell.c)
void pi_put(uint8_t c);                      // a byte typed at it
int pi_get(void);                            // the next byte it wrote, or -1
int pi_baud(void);                           // the speed it has set the terminal to
void pi_once(void);                          // the one running now isn't to be started again when it stops
int pi_alive(void);                          // is there one running (or about to be started again)?
// the Pi program for a .nex: the file beside it with its name and no extension (RainSPI.nex: rainspi), if it's a program
// this machine can run: 1 and its path
int pi_find(const char *nexPath, char *out, size_t n);
// can the Pi's own programs run apart from this machine, in a computer qemu emulates (pivm.c)?
int pi_apart(void);
// its sound, added to the next n samples (mono, at rate)
void pi_sound(float *buf, int n, int rate);
// main() calls this first: if this process was started as the Pi program's "aplay", it plays (to pi_sound) and exits
void pi_aplay_main(int argc, char **argv);
#endif
