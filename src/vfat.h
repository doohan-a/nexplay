// vfat: a folder as an SD card's FAT32, made up as it's read (NextZXOS's second card: the games folder)
#ifndef VFAT_H
#define VFAT_H
#include <stdint.h>
int vfat_open(const char *dir);                 // 0 if the folder could be read
void vfat_close(void);
int vfat_is_open(void);
uint64_t vfat_size(void);                       // the card's size in bytes
int vfat_files(void);                           // files and folders on it
void vfat_read(uint32_t blk, uint8_t *b);       // a 512-byte block
void vfat_write(uint32_t blk, const uint8_t *b);   // (kept in memory; to the folder with write-back)
void vfat_set_writeback(int on);                // new and changed files to the folder (off: memory only)
void vfat_tick(void);                           // each frame: writes back once NextZXOS has been quiet 2 s
void vfat_sync(void);                           // writes back now
#endif
