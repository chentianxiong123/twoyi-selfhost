#pragma once
#include "../guest/frame_protocol.h"
#include <android/hardware_buffer.h>

typedef struct OverlayGpu OverlayGpu;
OverlayGpu *open_gpu(AHardwareBuffer *const buffers[SLOT_COUNT]);
void close_gpu(OverlayGpu *gpu);
// Execute guest GLES into a borrowed slot. Caller owns the native fence, never wait
// here: the compositor consumes it together with the rendered buffer.
int draw_gpu(OverlayGpu *gpu, unsigned slot, int channel, unsigned *draws);
