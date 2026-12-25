#pragma once
#include <stdint.h>

// One SOCK_SEQPACKET request grants a CPU-locked slot. Echo only after writing.
// Addresses are inherited at fork; no host pointer is sent during operation.
enum { SLOT_COUNT = 2, SIDE = 256, FRAME_COUNT = 180 };
typedef struct { uint32_t sequence, slot; } FrameGrant;
