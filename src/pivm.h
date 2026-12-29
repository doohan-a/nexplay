// pivm: the Pi's own programs (32-bit ARM Linux) on a machine that isn't ARM: in a small ARM computer emulated by
// qemu-system-arm, with nothing in it but the program, and no disk or network of this machine's. nextpi.h is what the
// player uses; this is behind it (Windows: all of it; Linux: when there's a pi-qemu folder, or qemu-system-arm).
#ifndef PIVM_H
#define PIVM_H
#include <stdint.h>
// The two ends talk in messages, a letter, a 32-bit length and so many bytes, over a connection qemu makes to a port of
// ours on 127.0.0.1:
//   from the ARM computer: H it's up, S an SPI transaction (answered with an S as long), A sound (44100 Hz mono 16-bit),
//   L a line for the log, T what the program wrote to its terminal, B the terminal's speed, E the program has ended
//   to it: S, T what's typed at the program, K so many of its T bytes are read, O once only (pi_once)
#define PIVM_WAY 4096                        // T bytes on their way at most
#define PIVM_MSG (1 << 17)                   // the longest message
#ifndef _WIN32
int  vm_here(void);                          // is there what it needs?
int  vm_start(const char *prog, const char *args, int tty, void (*log)(const char *));
void vm_stop(void);
void vm_put(uint8_t c);
int  vm_get(void);
int  vm_baud(void);
void vm_once(void);
int  vm_alive(void);
void vm_sound(float *buf, int n, int rate);
#endif
#endif
