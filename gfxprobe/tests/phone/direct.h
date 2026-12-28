#pragma once
#include <android/native_window.h>
#include <android/hardware_buffer.h>
#include <stdbool.h>
#include "render_wire.h"

typedef struct DirectDisplay DirectDisplay;
DirectDisplay *direct_open(ANativeWindow *window);
bool direct_set_window(DirectDisplay *d, ANativeWindow *window);
int64_t direct_latch(const DirectDisplay *d);
bool direct_checksum(AHardwareBuffer *buffer, uint64_t *value);
bool direct_command(DirectDisplay *d, RenderMessage *m);
bool direct_repost(DirectDisplay *d, RenderMessage *m);
void direct_close(DirectDisplay *d);
