// pishell: the shell on the Next's Raspberry Pi, as a program meets it down the UART (NextPi's). For games that carry
// their Pi program in the .nex: they log in, send it to /ram and start it. Only what they need is here (pishell.c).
#ifndef PISHELL_H
#define PISHELL_H
// on UART 1 from now (call it after nx_load). Files sent go in the folder `ram`; `line` gets any command not known here,
// and says 1 if it did something with it
void pish_start(const char *ram, int (*line)(const char *line), void (*log)(const char *line));
void pish_stop(void);
#endif
