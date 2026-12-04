// nextmp3: the MP3s a Next program has its Raspberry Pi play (nextmp3.c)
#ifndef NEXTMP3_H
#define NEXTMP3_H

// a line the program sent the Pi's shell (nx_pi_line): "mpg123 ... song.mp3" plays song.mp3 from the game's folder,
// "pkill mpg123" stops it. 1 if it was one of those, 0 if not (nothing is done then)
int mp3_shell(const char *line, const char *gamePath, void (*log)(const char *line));
void mp3_stop(void);
// its sound, added to the next n samples (mono, at rate)
void mp3_sound(float *buf, int n, int rate);
#endif
