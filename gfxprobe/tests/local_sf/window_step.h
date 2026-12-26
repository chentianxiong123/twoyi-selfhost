#pragma once
#include <stdint.h>

// Native/sketch: one step per completed frame. Activity: frame is the input
// sequence and TOUCH_NONE requests lifecycle teardown. Coordinates are already
// in guest pixels. No host input device, window token or Java object crosses.
enum { TOUCH_NONE, TOUCH_DOWN, TOUCH_UP, TOUCH_MOVE, TOUCH_CANCEL, TOUCH_BACK };
typedef struct {
    uint32_t frame;
    int32_t action, x, y;
} WindowStep;
