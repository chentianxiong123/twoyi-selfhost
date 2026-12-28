#pragma once
#include <stdbool.h>
#include "../guest/render_wire.h"

void render_reset(void);
bool render_import_external(unsigned w, unsigned h, const void *pixels, bool opaque);
bool render_gles(RenderMessage *m);
#ifdef __ANDROID__
#include <android/hardware_buffer.h>
bool render_sample_ahb(AHardwareBuffer *buffer);
bool render_bind_ahb(AHardwareBuffer *buffer, unsigned texture);
#endif
bool render_attachment(unsigned fbo, unsigned texture);
typedef bool (*BindTarget)(void *data, unsigned texture);
int render_target(int fd, unsigned slot, BindTarget bind, void *data);
