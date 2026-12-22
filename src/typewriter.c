/*
 * 16x16 full-width typewriter for the story screen.
 *
 * Characters are JIS X 0208 codes and are fetched on demand with the PC-98
 * BIOS font routine (INT 18h AH=14h).  That gives access to the Japanese
 * system font without bundling a glyph ROM; Chinese text will need a
 * separate font source later.
 *
 * A text box holds `columns` full-width glyphs per line and `lines` lines.
 * The background under the box is saved so a page break can clear the box
 * without destroying the frame artwork.
 */

#include <dos.h>
#include <string.h>

#include "sfx.h"
#include "system.h"
#include "timing.h"
#include "typewriter.h"
#include "video.h"

#define GLYPH_WIDTH           16u
#define GLYPH_HEIGHT          16u
#define GLYPH_BUFFER_BYTES    34u   /* 2-byte header + 16 rows * 2 bytes */
#define BACKGROUND_MAX_BYTES  4096u

static const unsigned short *tw_text;
static unsigned int tw_length;
static unsigned int tw_pos;

static unsigned int tw_x;
static unsigned int tw_y;
static unsigned int tw_columns;
static unsigned int tw_lines;
static unsigned int tw_col;
static unsigned int tw_row;

static unsigned int tw_x_byte;
static unsigned int tw_width_bytes;
static unsigned int tw_height;

static unsigned long tw_next_tick;
static unsigned char tw_started;
static unsigned char tw_waiting;
static unsigned char tw_page_break;
static unsigned char tw_finished;

static unsigned char tw_bg_b[BACKGROUND_MAX_BYTES];
static unsigned char tw_bg_r[BACKGROUND_MAX_BYTES];
static unsigned char tw_bg_g[BACKGROUND_MAX_BYTES];
static unsigned char tw_bg_e[BACKGROUND_MAX_BYTES];

static void font_read_jis(unsigned short jis, unsigned char *glyph)
{
    union REGS regs;

    regs.w.ax = 0x1400;                 /* INT 18h AH=14h */
    regs.w.bx = FP_SEG(glyph);
    regs.w.cx = FP_OFF(glyph);
    regs.w.dx = jis;
    int86(0x18, &regs, &regs);
}

static void draw_glyph(unsigned int x, unsigned int y, unsigned short jis)
{
    unsigned char glyph[GLYPH_BUFFER_BYTES];
    unsigned int row;
    unsigned int x_byte = x >> 3;
    unsigned int shift = x & 7u;
    unsigned char __far *plane_b = video_plane(0);
    unsigned char __far *plane_r = video_plane(1);
    unsigned char __far *plane_g = video_plane(2);
    unsigned char __far *plane_e = video_plane(3);

    font_read_jis(jis, glyph);

    for (row = 0; row < GLYPH_HEIGHT; ++row) {
        unsigned int word = ((unsigned int)glyph[2u + row * 2u] << 8) |
                            glyph[3u + row * 2u];
        unsigned long shifted;
        unsigned int offset = (y + row) * VIDEO_ROW_BYTES + x_byte;
        unsigned char b0;
        unsigned char b1;
        unsigned char b2;

        if (word == 0u) {
            continue;
        }

        /*
         * Place the 16-bit glyph row at the pixel offset x&7 so its MSB
         * becomes the leftmost pixel.  OR into all four planes => index 15.
         */
        shifted = (unsigned long)word << (8u - shift);
        b0 = (unsigned char)((shifted >> 16) & 0xFFu);
        b1 = (unsigned char)((shifted >> 8) & 0xFFu);
        b2 = (unsigned char)(shifted & 0xFFu);

        plane_b[offset] |= b0;
        plane_r[offset] |= b0;
        plane_g[offset] |= b0;
        plane_e[offset] |= b0;
        plane_b[offset + 1u] |= b1;
        plane_r[offset + 1u] |= b1;
        plane_g[offset + 1u] |= b1;
        plane_e[offset + 1u] |= b1;
        if (b2 != 0u) {
            plane_b[offset + 2u] |= b2;
            plane_r[offset + 2u] |= b2;
            plane_g[offset + 2u] |= b2;
            plane_e[offset + 2u] |= b2;
        }
    }
}

void typewriter_begin(const unsigned short *text, unsigned int length,
                      unsigned int x, unsigned int y,
                      unsigned int columns, unsigned int lines)
{
    tw_text = text;
    tw_length = length;
    tw_pos = 0;
    tw_x = x;
    tw_y = y;
    tw_columns = columns;
    tw_lines = lines;
    tw_col = 0;
    tw_row = 0;

    tw_x_byte = x >> 3;
    tw_width_bytes = ((x & 7u) + columns * GLYPH_WIDTH + 7u) >> 3;
    tw_height = lines * GLYPH_HEIGHT;

    tw_started = 0;
    tw_waiting = 0;
    tw_page_break = 0;
    tw_finished = 0;
    tw_next_tick = 0;

    /* The currently visible line art is the background to restore on a
     * page break. */
    video_save_region(tw_x_byte, tw_y, tw_width_bytes, tw_height,
                      tw_bg_b, tw_bg_r, tw_bg_g, tw_bg_e);
}

void typewriter_start(void)
{
    tw_started = 1;
    tw_next_tick = system_audio_ticks();
}

void typewriter_update(void)
{
    if (!tw_started || tw_waiting || tw_finished) {
        return;
    }

    while (system_audio_ticks() >= tw_next_tick) {
        unsigned short token;

        if (tw_pos >= tw_length) {
            tw_finished = 1;
            return;
        }

        token = tw_text[tw_pos];

        if (token == TW_TOKEN_WAIT) {
            ++tw_pos;
            tw_waiting = 1;
            tw_page_break = 0;
            return;
        }

        if (token == TW_TOKEN_NEWLINE) {
            ++tw_pos;
            if (tw_row + 1u >= tw_lines) {
                if (tw_pos < tw_length) {
                    tw_waiting = 1;
                    tw_page_break = 1;
                    return;
                }
                tw_finished = 1;
                return;
            }
            ++tw_row;
            tw_col = 0;
            continue;
        }

        if (tw_col >= tw_columns) {
            tw_col = 0;
            ++tw_row;
            if (tw_row >= tw_lines) {
                /* Leave the character pending for after the page break. */
                tw_waiting = 1;
                tw_page_break = 1;
                return;
            }
        }

        draw_glyph(tw_x + tw_col * GLYPH_WIDTH,
                   tw_y + tw_row * GLYPH_HEIGHT, token);
        ++tw_col;
        ++tw_pos;
        sfx_play_click();

        tw_next_tick += TYPEWRITER_TICKS_PER_CHAR;
        return;     /* at most one visible character per 50 ms slot */
    }
}

int typewriter_waiting(void)
{
    return tw_waiting != 0;
}

int typewriter_finished(void)
{
    return tw_finished != 0;
}

void typewriter_resume(void)
{
    if (!tw_waiting) {
        return;
    }

    if (tw_page_break) {
        /* Clear the box back to the frame artwork, then continue at the top. */
        video_restore_region(tw_x_byte, tw_y, tw_width_bytes, tw_height,
                             tw_bg_b, tw_bg_r, tw_bg_g, tw_bg_e);
        tw_col = 0;
        tw_row = 0;
        tw_page_break = 0;
    }

    tw_waiting = 0;
    tw_next_tick = system_audio_ticks() + TYPEWRITER_TICKS_PER_CHAR;
}
