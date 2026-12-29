// tape: a .tap or .tzx file as the signal a tape recorder gives, for nx_tape (nextcore.h): what tape2wav does on NextPi
#ifndef TAPE_H
#define TAPE_H
#include <stddef.h>
#include <stdint.h>
// the stretches of the signal (malloc'd, *n of them; NULL: not a tape, *why says why): each its length in the
// Spectrum's 3.5 MHz T-states, with TAPE_HIGH if the signal is high in it. TAPE_STOP: the tape stops till it's listened to
#define TAPE_HIGH 0x80000000u
#define TAPE_STOP 0x40000000u
uint32_t *tape_signal(const uint8_t *d, size_t len, size_t *n, const char **why);
#endif
