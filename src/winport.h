// winport: what nexplay (nexplay.c, crt.c) needs of Linux, on Windows. Only for them; the other files see to themselves.
#ifndef WINPORT_H
#define WINPORT_H
#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#include <io.h>
#include <direct.h>
#include <stdio.h>
#define RTLD_NOW 0
#define dlopen(name, how) ((void *)LoadLibraryA(name))
#define dlsym(lib, name) ((void *)GetProcAddress((HMODULE)(lib), name))
static inline const char *dlerror(void) { static char b[40]; snprintf(b, sizeof b, "Windows error %lu", GetLastError()); return b; }
#define mkdir(path, mode) _mkdir(path)
#define fsync(fd) _commit(fd)
#define sync() ((void)0)
#undef near
#undef far
#endif
#endif
