#pragma once
#include <android/native_window.h>
#include <stdbool.h>
#include "render_wire.h"

typedef struct DirectDisplay DirectDisplay;
DirectDisplay *direct_open(ANativeWindow *window);
bool direct_command(DirectDisplay *d, RenderMessage *m);
void direct_close(DirectDisplay *d);
