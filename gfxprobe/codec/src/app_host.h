#pragma once
#include <stdbool.h>
#include <sys/types.h>
#include <android/hardware_buffer.h>
#include "frame_protocol.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct AppCodecGroup AppCodecGroup;
AppCodecGroup *app_codec_group_open(void);
void app_codec_group_close(AppCodecGroup *);
bool app_codec_publish(AppCodecGroup *, AHardwareBuffer *, const RegisteredBuffer *, int lease);
void app_codec_forget(AppCodecGroup *, unsigned slot);
// Borrowed authenticated control FD. Owns received stream/pixel/lease FDs.
bool app_codec_serve(AppCodecGroup *, int control, pid_t pid, uint64_t start, int journal);
#ifdef __cplusplus
}
#endif
