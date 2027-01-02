#pragma once
#include <stdint.h>
#include "frame_protocol.h"

// Authenticated seqpacket control; GLES bytes use a separate SOCK_STREAM FD.
// The guest waits for a codec finish roundtrip before changing the target.
enum { APP_GPU_INFO = 0x20000, APP_GPU_OPEN, APP_GPU_BIND, APP_GPU_UNBIND, APP_GPU_FINISH, APP_GPU_IMAGE,
    APP_GPU_TEXTURE_IMAGE_CREATE, APP_GPU_TEXTURE_IMAGE_TARGET, APP_GPU_TEXTURE_IMAGE_DESTROY,
    APP_GPU_POST };
enum { APP_GPU_VERSION = 1 };
enum { APP_GPU_RGB8_RGBA8 = 1u << 0, APP_GPU_EGL_IMAGE = 1u << 1,
    APP_GPU_POST_SUPPORTED = 1u << 2 };
typedef struct {
    uint32_t version, context;
    uint32_t max_attribs, max_units, max_texture, max_cube, max_renderbuffer;
    uint32_t features;
} AppGpuCaps;
