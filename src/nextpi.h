// nextpi: the Spectrum Next's Raspberry Pi, for its programs that do their work there (RainSPI and the like). On Linux
// the Pi's own program runs as it is, on another of this machine's cores, its SPI link and its sound caught (nextpi.c).
#ifndef NEXTPI_H
#define NEXTPI_H
#include <stddef.h>

// start the Pi program `prog` (an ARM Linux program, or this machine's) with the arguments in `args` ("spiserve"), in
// the folder it's in: 0 if it was started. It's started again if it stops by itself. One at a time.
int pi_start(const char *prog, const char *args, void (*log)(const char *line));
void pi_stop(void);
// the Pi program for a .nex: the file beside it with its name and no extension (RainSPI.nex: rainspi), if it's a program
// this machine can run: 1 and its path
int pi_find(const char *nexPath, char *out, size_t n);
// its sound, added to the next n samples (mono, at rate)
void pi_sound(float *buf, int n, int rate);
// main() calls this first: if this process was started as the Pi program's "aplay", it plays (to pi_sound) and exits
void pi_aplay_main(int argc, char **argv);
#endif
