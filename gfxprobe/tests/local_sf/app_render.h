#pragma once
#include <stdbool.h>
#include "identities.h"
#include "../../codec/src/app_host.h"

typedef struct AppRenderGroup AppRenderGroup;
AppRenderGroup *app_render_open(int journal, const GuestIdentities *identities);
bool app_render_accept(AppRenderGroup *group, int listener);
void app_render_close(AppRenderGroup *group);
AppCodecGroup *app_render_codecs(AppRenderGroup *group);
