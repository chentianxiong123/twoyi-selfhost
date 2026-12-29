#include "direct_decoder.h"

// Context and socket ownership stay with the embedding host.
extern "C" unsigned android_container_codec_abi() { return 1; }
