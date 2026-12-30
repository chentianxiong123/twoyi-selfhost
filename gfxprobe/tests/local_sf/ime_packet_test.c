#include "ime_packet.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    int32_t p[IME_HEADER + IME_TEXT] = {IME_MAGIC, IME_COMMIT, 65537, 1};
    assert(ime_valid(p, IME_HEADER, 0));
    assert(!ime_valid(p, IME_HEADER - 1, 0));
    assert(!ime_valid(p, IME_HEADER + IME_TEXT + 1, 0));
    p[12] = 4; p[16] = 0x4f60; p[17] = 0x597d; p[18] = 0xd83d; p[19] = 0xde42;
    assert(ime_valid(p, 20, 0)); // Chinese + UTF-16 surrogate pair, with no transcoding.
    assert(!ime_valid(p, 19, 0));
    p[19] = 65536; assert(!ime_valid(p, 20, 0)); p[19] = 0xde42;
    p[13] = 1; assert(!ime_valid(p, 20, 0)); p[13] = 0;
    p[2] = 0; assert(!ime_valid(p, 20, 0)); p[2] = 65537;
    p[3] = -1; assert(!ime_valid(p, 20, 0)); p[3] = 1;
    p[1] = IME_HIDE; assert(!ime_valid(p, 20, 0));
    p[1] = IME_STATE; assert(ime_valid(p, 20, 1)); assert(!ime_valid(p, 20, 0));
    p[12] = IME_TEXT;
    memset(p + IME_HEADER, 0, IME_TEXT * sizeof(*p));
    assert(ime_valid(p, IME_HEADER + IME_TEXT, 1));
    puts("IME bounded packet checks passed");
}
