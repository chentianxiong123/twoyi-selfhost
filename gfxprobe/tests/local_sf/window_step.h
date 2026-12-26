#pragma once
#include <stdint.h>

// One local scene step per completed display frame. Coordinates are already
// in guest pixels. No host input device, window token or Java object crosses.
enum { TOUCH_NONE, TOUCH_DOWN, TOUCH_UP, TOUCH_MOVE, TOUCH_CANCEL };
typedef struct {
    uint32_t frame;
    int32_t action, x, y;
} WindowStep;
