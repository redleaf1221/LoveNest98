/*
 * PC-98 analog palette access and fade helpers.
 *
 * The 16-color analog palette is programmed through ports A8h (index),
 * AAh (green), ACh (red) and AEh (blue); each component is 4 bits.
 * A fade is just a sequence of scaled palette writes, which keeps the CPU
 * free for the 10 ms audio timer.
 */

#include <conio.h>

#include "palette.h"

#define PORT_PALETTE_INDEX    0x0A8u
#define PORT_PALETTE_G        0x0AAu
#define PORT_PALETTE_R        0x0ACu
#define PORT_PALETTE_B        0x0AEu

void palette_set_entry(unsigned char index,
                       unsigned char g, unsigned char r, unsigned char b)
{
    outp(PORT_PALETTE_INDEX, index);
    outp(PORT_PALETTE_G, g);
    outp(PORT_PALETTE_R, r);
    outp(PORT_PALETTE_B, b);
}

void palette_apply_scaled(const unsigned char __far *base,
                          unsigned char first, unsigned char count,
                          unsigned int level, unsigned int total)
{
    unsigned int i;

    if (total == 0u) {
        return;
    }
    for (i = 0; i < count; ++i) {
        const unsigned char __far *color = base + i * 3u;
        unsigned int g = ((unsigned int)color[0] * level + total / 2u) / total;
        unsigned int r = ((unsigned int)color[1] * level + total / 2u) / total;
        unsigned int b = ((unsigned int)color[2] * level + total / 2u) / total;

        palette_set_entry((unsigned char)(first + i),
                          (unsigned char)g, (unsigned char)r, (unsigned char)b);
    }
}

void palette_clear(void)
{
    unsigned char i;

    for (i = 0; i < 16u; ++i) {
        palette_set_entry(i, 0, 0, 0);
    }
}
