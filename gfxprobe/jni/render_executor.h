#pragma once
#include <stdbool.h>
#include "../guest/render_wire.h"

void render_reset(void);
bool render_gles(RenderMessage *m);
int render_into_current(int fd);
