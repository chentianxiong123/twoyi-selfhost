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
bool direct_checksum_oriented(AHardwareBuffer *buffer, uint64_t *value, bool flip_y);
bool direct_command(DirectDisplay *d, RenderMessage *m);
bool direct_hwc_present(DirectDisplay *d, RenderMessage *m, bool *cached);
void direct_close(DirectDisplay *d);
