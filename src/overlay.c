/*
 * Runtime-drawn "~PRESS ANY BUTTON~" prompt.
 *
 * The prompt is not baked into the title image.  PC-98 8x16 system glyphs
 * are fetched through INT 18h AH=14h, doubled to 16x32 pixels, and combined
 * with a 16x16 ordered-dither mask at runtime.  White is palette index 1
 * (the title palette's white entry).  The pixels under the prompt are saved
 * once so the text can return to the background at any opacity, or turn
 * completely off during the flash sequence.
 *
 * Whole-screen fades use the palette DAC (palette.c), not this overlay.
 */

#include <dos.h>
#include <string.h>

#include "overlay.h"

#define SCREEN_WIDTH          640u
#define SCREEN_HEIGHT         400u
#define SCREEN_ROW_BYTES      (SCREEN_WIDTH / 8u)

#define VRAM_SEG_B            0xA800u
#define VRAM_SEG_R            0xB000u
#define VRAM_SEG_G            0xB800u
#define VRAM_SEG_E            0xE000u

#define PROMPT_CHARS          18u
#define PROMPT_CHAR_WIDTH     16u
#define PROMPT_HEIGHT         32u
#define PROMPT_WIDTH          (PROMPT_CHARS * PROMPT_CHAR_WIDTH)   /* 288 */
#define PROMPT_X              ((SCREEN_WIDTH - PROMPT_WIDTH) / 2u) /* 176 */
#define PROMPT_Y              (SCREEN_HEIGHT - SCREEN_HEIGHT / 8u + \
                              ((SCREEN_HEIGHT / 8u) - PROMPT_HEIGHT) / 2u - 32u)
#define PROMPT_X_BYTE         (PROMPT_X / 8u)
#define PROMPT_ROW_BYTES      (PROMPT_WIDTH / 8u)

#define FONT_FIRST_CHAR       32u
#define FONT_CHAR_COUNT       96u
#define FONT_BYTES_PER_CHAR   18u    /* 2-byte size header + 16 glyph rows */
#define FONT_GLYPH_OFFSET     2u

static const char prompt_text[PROMPT_CHARS + 1u] = "~PRESS ANY BUTTON~";

static const unsigned char bayer8[8][8] = {
    {  0, 32,  8, 40,  2, 34, 10, 42 },
    { 48, 16, 56, 24, 50, 18, 58, 26 },
    { 12, 44,  4, 36, 14, 46,  6, 38 },
    { 60, 28, 52, 20, 62, 30, 54, 22 },
    {  3, 35, 11, 43,  1, 33,  9, 41 },
    { 51, 19, 59, 27, 49, 17, 57, 25 },
    { 15, 47,  7, 39, 13, 45,  5, 37 },
    { 63, 31, 55, 23, 61, 29, 53, 21 }
};

/* 16x16 Bayer matrix, built from bayer8: 256 opacity levels. */
static unsigned char bayer16[16][16];

static unsigned char __far *vram_b;
static unsigned char __far *vram_r;
static unsigned char __far *vram_g;
static unsigned char __far *vram_e;

static unsigned char font_glyphs[FONT_CHAR_COUNT][FONT_BYTES_PER_CHAR];

static unsigned short expand16[256];

static unsigned char bg_b[PROMPT_HEIGHT][PROMPT_ROW_BYTES];
static unsigned char bg_r[PROMPT_HEIGHT][PROMPT_ROW_BYTES];
static unsigned char bg_g[PROMPT_HEIGHT][PROMPT_ROW_BYTES];
static unsigned char bg_e[PROMPT_HEIGHT][PROMPT_ROW_BYTES];

static unsigned short last_opacity_threshold;

static void load_font(void)
{
    unsigned int ch;

    for (ch = 0; ch < FONT_CHAR_COUNT; ++ch) {
        union REGS regs;

        regs.w.ax = 0x1400;                 /* INT 18h AH=14h */
        regs.w.bx = FP_SEG(font_glyphs[ch]);
        regs.w.cx = FP_OFF(font_glyphs[ch]);
        regs.w.dx = (unsigned short)(0x8000u + FONT_FIRST_CHAR + ch);
        int86(0x18, &regs, &regs);
    }
}

static void build_expand16_table(void)
{
    unsigned int i;

    for (i = 0; i < 256u; ++i) {
        unsigned int value = 0;
        int bit;

        for (bit = 7; bit >= 0; --bit) {
            value <<= 1;
            if (i & (1u << bit)) {
                value |= 1u;
            }
            value <<= 1;
            if (i & (1u << bit)) {
                value |= 1u;
            }
        }
        expand16[i] = (unsigned short)value;
    }
}

static void build_bayer16_table(void)
{
    unsigned int y;
    unsigned int x;

    for (y = 0; y < 16u; ++y) {
        for (x = 0; x < 16u; ++x) {
            unsigned char base = bayer8[y & 7u][x & 7u];
            unsigned char quadrant;

            if (y < 8u) {
                quadrant = (x < 8u) ? 0u : 2u;
            } else {
                quadrant = (x < 8u) ? 3u : 1u;
            }
            bayer16[y][x] = (unsigned char)(base * 4u + quadrant);
        }
    }
}

static void save_background(void)
{
    unsigned int row;

    for (row = 0; row < PROMPT_HEIGHT; ++row) {
        unsigned int offset = (PROMPT_Y + row) * SCREEN_ROW_BYTES +
                              PROMPT_X_BYTE;

        _fmemcpy(bg_b[row], vram_b + offset, PROMPT_ROW_BYTES);
        _fmemcpy(bg_r[row], vram_r + offset, PROMPT_ROW_BYTES);
        _fmemcpy(bg_g[row], vram_g + offset, PROMPT_ROW_BYTES);
        _fmemcpy(bg_e[row], vram_e + offset, PROMPT_ROW_BYTES);
    }
}

void overlay_init(void)
{
    vram_b = (unsigned char __far *)MK_FP(VRAM_SEG_B, 0);
    vram_r = (unsigned char __far *)MK_FP(VRAM_SEG_R, 0);
    vram_g = (unsigned char __far *)MK_FP(VRAM_SEG_G, 0);
    vram_e = (unsigned char __far *)MK_FP(VRAM_SEG_E, 0);

    load_font();
    build_expand16_table();
    build_bayer16_table();
    save_background();

    last_opacity_threshold = 0xFFFFu;
    overlay_set_opacity(256);
}

void overlay_set_opacity(unsigned int opacity_q8)
{
    unsigned short keep16[16];
    unsigned int row;
    unsigned int r;
    unsigned int x;

    if (opacity_q8 > 256u) {
        opacity_q8 = 256u;
    }
    if (opacity_q8 == last_opacity_threshold) {
        return;
    }
    last_opacity_threshold = (unsigned short)opacity_q8;

    /*
     * The prompt starts at x=176 (a multiple of 16) and every glyph cell
     * is 16 pixels wide, so one 16-bit dither mask per row residue applies
     * to every glyph cell.
     */
    for (r = 0; r < 16u; ++r) {
        unsigned short mask = 0;

        for (x = 0; x < 16u; ++x) {
            if (bayer16[r][x] < opacity_q8) {
                mask |= (unsigned short)(0x8000u >> x);
            }
        }
        keep16[r] = mask;
    }

    for (row = 0; row < PROMPT_HEIGHT; ++row) {
        unsigned int screen_y = PROMPT_Y + row;
        unsigned int glyph_row = row >> 1;
        unsigned short keep = keep16[screen_y & 15u];
        unsigned int base = screen_y * SCREEN_ROW_BYTES + PROMPT_X_BYTE;
        unsigned int i;

        for (i = 0; i < PROMPT_CHARS; ++i) {
            unsigned char glyph = font_glyphs[prompt_text[i] - FONT_FIRST_CHAR]
                                              [FONT_GLYPH_OFFSET + glyph_row];
            unsigned short white = (unsigned short)(expand16[glyph] & keep);
            unsigned char white_hi = (unsigned char)(white >> 8);
            unsigned char white_lo = (unsigned char)(white & 0xFFu);
            unsigned int col = i * 2u;

            /* Palette index 1 = white = B plane 1, R/G/E planes 0. */
            vram_b[base + col] = (unsigned char)(bg_b[row][col] | white_hi);
            vram_b[base + col + 1u] =
                (unsigned char)(bg_b[row][col + 1u] | white_lo);

            vram_r[base + col] = (unsigned char)(bg_r[row][col] & ~white_hi);
            vram_r[base + col + 1u] =
                (unsigned char)(bg_r[row][col + 1u] & ~white_lo);

            vram_g[base + col] = (unsigned char)(bg_g[row][col] & ~white_hi);
            vram_g[base + col + 1u] =
                (unsigned char)(bg_g[row][col + 1u] & ~white_lo);

            vram_e[base + col] = (unsigned char)(bg_e[row][col] & ~white_hi);
            vram_e[base + col + 1u] =
                (unsigned char)(bg_e[row][col + 1u] & ~white_lo);
        }
    }
}


