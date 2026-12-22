/*
 * PC-98 640x400 16-color graphics access.
 *
 * VRAM is four 1bpp planes at segments A800h (B), B000h (R), B800h (G)
 * and E000h (E), 80 bytes per scanline.  This module owns the mode switch,
 * plane pointers, rectangular plane copies and the return to the text
 * screen; palette handling lives in palette.c.
 */

#include <conio.h>
#include <dos.h>
#include <string.h>

#include "video.h"

#define VRAM_SEG_B            0xA800u
#define VRAM_SEG_R            0xB000u
#define VRAM_SEG_G            0xB800u
#define VRAM_SEG_E            0xE000u

#define PORT_PALETTE_INDEX    0x0A8u
#define PORT_PALETTE_G        0x0AAu
#define PORT_PALETTE_R        0x0ACu
#define PORT_PALETTE_B        0x0AEu
#define PORT_GDC_MODE2        0x06Au
#define PORT_SHOW_PAGE        0x0A4u
#define PORT_ACCESS_PAGE      0x0A6u

#define CRT_MODE_400_COLOR    0xC0u

static unsigned char __far *vram_b;
static unsigned char __far *vram_r;
static unsigned char __far *vram_g;
static unsigned char __far *vram_e;

/* Default PC-98 analog palette, as { G, R, B } 4-bit components. */
static const unsigned char default_palette[16][3] = {
    {  0,  0,  0 }, {  0,  0,  7 }, {  0,  7,  0 }, {  0,  7,  7 },
    {  7,  0,  0 }, {  7,  0,  7 }, {  7,  7,  0 }, {  7,  7,  7 },
    {  4,  4,  4 }, {  0,  0, 15 }, {  0, 15,  0 }, {  0, 15, 15 },
    { 15,  0,  0 }, { 15,  0, 15 }, { 15, 15,  0 }, { 15, 15, 15 }
};

static void bios_int18(unsigned char ah)
{
    union REGS regs;

    regs.w.ax = (unsigned int)ah << 8;
    int86(0x18, &regs, &regs);
}

void video_begin_graphics(void)
{
    union REGS regs;

    bios_int18(0x41);       /* graphics display off */
    bios_int18(0x0D);       /* hide the text layer */

    regs.h.ah = 0x42;       /* set display area */
    regs.h.ch = CRT_MODE_400_COLOR;
    int86(0x18, &regs, &regs);

    outp(PORT_GDC_MODE2, 1);    /* analog 16-color palette mode */
    outp(PORT_ACCESS_PAGE, 0);
    outp(PORT_SHOW_PAGE, 0);

    vram_b = (unsigned char __far *)MK_FP(VRAM_SEG_B, 0);
    vram_r = (unsigned char __far *)MK_FP(VRAM_SEG_R, 0);
    vram_g = (unsigned char __far *)MK_FP(VRAM_SEG_G, 0);
    vram_e = (unsigned char __far *)MK_FP(VRAM_SEG_E, 0);
}

void video_display_on(void)
{
    bios_int18(0x40);
}

void video_end(void)
{
    unsigned char i;

    bios_int18(0x41);       /* graphics display off */

    for (i = 0; i < 16u; ++i) {
        outp(PORT_PALETTE_INDEX, i);
        outp(PORT_PALETTE_G, default_palette[i][0]);
        outp(PORT_PALETTE_R, default_palette[i][1]);
        outp(PORT_PALETTE_B, default_palette[i][2]);
    }

    /* Back to the digital 8-color palette used by the text screen. */
    outp(PORT_GDC_MODE2, 0);
    outp(PORT_PALETTE_B, 0x04);
    outp(PORT_PALETTE_R, 0x26);
    outp(PORT_PALETTE_G, 0x15);
    outp(PORT_PALETTE_INDEX, 0x37);

    bios_int18(0x0C);       /* text display on */
    bios_int18(0x11);       /* show text cursor */
}

void video_clear(void)
{
    _fmemset(vram_b, 0, VIDEO_PLANE_BYTES);
    _fmemset(vram_r, 0, VIDEO_PLANE_BYTES);
    _fmemset(vram_g, 0, VIDEO_PLANE_BYTES);
    _fmemset(vram_e, 0, VIDEO_PLANE_BYTES);
}

unsigned char __far *video_plane(unsigned char plane)
{
    switch (plane) {
    case 0:
        return vram_b;
    case 1:
        return vram_r;
    case 2:
        return vram_g;
    default:
        return vram_e;
    }
}

void video_blit_full(const unsigned char __far *b,
                     const unsigned char __far *r,
                     const unsigned char __far *g,
                     const unsigned char __far *e)
{
    _fmemcpy(vram_b, b, VIDEO_PLANE_BYTES);
    _fmemcpy(vram_r, r, VIDEO_PLANE_BYTES);
    _fmemcpy(vram_g, g, VIDEO_PLANE_BYTES);
    _fmemcpy(vram_e, e, VIDEO_PLANE_BYTES);
}

void video_write_region(unsigned int x_byte, unsigned int y,
                        unsigned int width_bytes, unsigned int height,
                        const unsigned char __far *b,
                        const unsigned char __far *r,
                        const unsigned char __far *g,
                        const unsigned char __far *e)
{
    unsigned int row;

    for (row = 0; row < height; ++row) {
        unsigned int dst = (y + row) * VIDEO_ROW_BYTES + x_byte;
        unsigned int src = row * width_bytes;

        _fmemcpy(vram_b + dst, b + src, width_bytes);
        _fmemcpy(vram_r + dst, r + src, width_bytes);
        _fmemcpy(vram_g + dst, g + src, width_bytes);
        _fmemcpy(vram_e + dst, e + src, width_bytes);
    }
}

void video_or_region(unsigned int x_byte, unsigned int y,
                     unsigned int width_bytes, unsigned int height,
                     const unsigned char __far *b,
                     const unsigned char __far *r,
                     const unsigned char __far *g,
                     const unsigned char __far *e)
{
    unsigned int row;
    unsigned int col;

    for (row = 0; row < height; ++row) {
        unsigned int dst = (y + row) * VIDEO_ROW_BYTES + x_byte;
        unsigned int src = row * width_bytes;

        for (col = 0; col < width_bytes; ++col) {
            vram_b[dst + col] |= b[src + col];
            vram_r[dst + col] |= r[src + col];
            vram_g[dst + col] |= g[src + col];
            vram_e[dst + col] |= e[src + col];
        }
    }
}

void video_zero_region(unsigned int x_byte, unsigned int y,
                       unsigned int width_bytes, unsigned int height)
{
    unsigned int row;

    for (row = 0; row < height; ++row) {
        unsigned int dst = (y + row) * VIDEO_ROW_BYTES + x_byte;

        _fmemset(vram_b + dst, 0, width_bytes);
        _fmemset(vram_r + dst, 0, width_bytes);
        _fmemset(vram_g + dst, 0, width_bytes);
        _fmemset(vram_e + dst, 0, width_bytes);
    }
}

void video_save_region(unsigned int x_byte, unsigned int y,
                       unsigned int width_bytes, unsigned int height,
                       unsigned char __far *b, unsigned char __far *r,
                       unsigned char __far *g, unsigned char __far *e)
{
    unsigned int row;

    for (row = 0; row < height; ++row) {
        unsigned int src = (y + row) * VIDEO_ROW_BYTES + x_byte;
        unsigned int dst = row * width_bytes;

        _fmemcpy(b + dst, vram_b + src, width_bytes);
        _fmemcpy(r + dst, vram_r + src, width_bytes);
        _fmemcpy(g + dst, vram_g + src, width_bytes);
        _fmemcpy(e + dst, vram_e + src, width_bytes);
    }
}

void video_restore_region(unsigned int x_byte, unsigned int y,
                          unsigned int width_bytes, unsigned int height,
                          const unsigned char __far *b,
                          const unsigned char __far *r,
                          const unsigned char __far *g,
                          const unsigned char __far *e)
{
    video_write_region(x_byte, y, width_bytes, height, b, r, g, e);
}

void video_or_mask_region(unsigned int x_byte, unsigned int y,
                          unsigned int width_bytes, unsigned int height,
                          const unsigned char __far *mask)
{
    unsigned int row;
    unsigned int col;

    for (row = 0; row < height; ++row) {
        unsigned int dst = (y + row) * VIDEO_ROW_BYTES + x_byte;
        unsigned int src = row * width_bytes;

        for (col = 0; col < width_bytes; ++col) {
            unsigned char value = mask[src + col];

            vram_b[dst + col] |= value;
            vram_r[dst + col] |= value;
            vram_g[dst + col] |= value;
            vram_e[dst + col] |= value;
        }
    }
}
