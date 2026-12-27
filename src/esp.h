// esp: the Next's ESP-01, its WiFi: the AT commands of Espressif's own firmware, on this machine's network (esp.c)
#ifndef ESP_H
#define ESP_H
#include "nextcore.h"

// fit one (after nx_load_file, which takes the last game's off): log (or NULL) hears what it connects to
void esp_start(void (*log)(const char *line));
void esp_stop(void);                       // its connections closed, and off
int esp_online(void);                      // is there a connection, or one being made: then the time outside matters
#endif
