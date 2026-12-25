#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>

int main(int argc, char **argv) {
    static const unsigned char colors[3][3] = {
        {17, 83, 201}, {41, 177, 93}, {211, 67, 29}
    };
    if (argc != 7) return 110;
    for (size_t frame = 0; frame < 3; frame++) {
        uintptr_t address = (uintptr_t)strtoull(argv[1 + frame * 2], NULL, 0);
        size_t stride = (size_t)strtoull(argv[2 + frame * 2], NULL, 0);
        if (!address || stride < 64) return 109;
        unsigned char *pixels = (unsigned char *)address;
        for (size_t y = 0; y < 64; y++) {
            for (size_t x = 0; x < 64; x++) {
                size_t i = (y * stride + x) * 4;
                pixels[i + 0] = colors[frame][0];
                pixels[i + 1] = colors[frame][1];
                pixels[i + 2] = colors[frame][2];
                pixels[i + 3] = 255;
            }
        }
        unsigned char completed = (unsigned char)frame;
        if (write(STDOUT_FILENO, &completed, 1) != 1) return 111;
    }
    return 0;
}
