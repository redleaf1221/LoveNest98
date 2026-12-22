/*
 * Story text overlay.
 *
 * Text is drawn over the saved base scene in the dialogue strip.  Clearing the
 * text restores that saved rectangle; the name line, body text and the small
 * Skip/heart prompt are all part of this overlay.
 */

#include <dos.h>
#include <string.h>

#include "font_data.h"
#include "scene_script.h"
#include "sfx.h"
#include "story_data.h"
#include "story_text.h"
#include "system.h"
#include "timing.h"
#include "video.h"

#define TEXT_SAVE_X_BYTE        20u     /* screen x = 160 */
#define TEXT_SAVE_Y             320u
#define TEXT_SAVE_WIDTH_BYTES   35u     /* covers x = 160..439 */
#define TEXT_SAVE_HEIGHT        64u     /* y = 320..383 */
#define TEXT_SAVE_BYTES         (TEXT_SAVE_WIDTH_BYTES * TEXT_SAVE_HEIGHT)

#define BODY_X                  161u
#define BODY_Y                  336u
#define NAME_Y                  320u
#define LINE_PITCH              16u
#define TEXT_MAX_LINES          3u
#define TEXT_MAX_WIDTH          276u
#define TEXT_PAUSE_TICKS        30u     /* 300 ms at 10 ms per tick */

#define TEXT_COLOR_INDEX        15u
#define NAME_COLOR_INDEX        3u      /* existing story pink (#aa3355) */
#define SKIP_COLOR_INDEX        14u

#define ICON_SAVE_WIDTH_BYTES   ((STORY_SKIP_WIDTH + 14u) / 8u)
#define ICON_SAVE_BYTES         (ICON_SAVE_WIDTH_BYTES * STORY_SKIP_HEIGHT)

#define MAX_EXPANDED_TOKENS     1024u
#define MAX_DATE_TOKENS         8u

#define CP_NAME_OPEN            0x3010u
#define CP_NAME_CLOSE           0x3011u
#define CP_FULLWIDTH_COLON      0xFF1Au

#define DATE_CP_CHAR            0x6708u  /* 月 */
#define DATE_CP_DAY             0x65E5u  /* 日 */

static unsigned char __far text_bg_b[TEXT_SAVE_BYTES];
static unsigned char __far text_bg_r[TEXT_SAVE_BYTES];
static unsigned char __far text_bg_g[TEXT_SAVE_BYTES];
static unsigned char __far text_bg_e[TEXT_SAVE_BYTES];

static unsigned char __far icon_bg_b[ICON_SAVE_BYTES];
static unsigned char __far icon_bg_r[ICON_SAVE_BYTES];
static unsigned char __far icon_bg_g[ICON_SAVE_BYTES];
static unsigned char __far icon_bg_e[ICON_SAVE_BYTES];

static unsigned short expanded[MAX_EXPANDED_TOKENS];

static unsigned short date_tokens[MAX_DATE_TOKENS];
static unsigned int date_token_count;

static unsigned char text_visible;
static unsigned char narration_mode;

static unsigned int cursor_x;
static unsigned int cursor_y;
static unsigned int cursor_row;

/*
 * C-side interpolations.  The compiler emits tag tokens; these values are
 * substituted here, not at compile time.  Codepoints are used so the source
 * files can stay ASCII-safe for the 16-bit compiler.
 */
/* redleaf */
#define STORY_PLAYER_TEXT_0      ((unsigned short)'r')
#define STORY_PLAYER_TEXT_1      ((unsigned short)'e')
#define STORY_PLAYER_TEXT_2      ((unsigned short)'d')
#define STORY_PLAYER_TEXT_3      ((unsigned short)'l')
#define STORY_PLAYER_TEXT_4      ((unsigned short)'e')
#define STORY_PLAYER_TEXT_5      ((unsigned short)'a')
#define STORY_PLAYER_TEXT_6      ((unsigned short)'f')
/* 他 */
#define STORY_PLAYER_PRONOUN_0   0x4ED6u

static int glyph_index(unsigned short cp)
{
    int lo = 0;
    int hi = FONT12_GLYPH_COUNT - 1;

    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        unsigned short value = font12_glyphs[mid].codepoint;

        if (value == cp) {
            return mid;
        }
        if (value < cp) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return -1;
}

static void draw_glyph(unsigned int x, unsigned int y, int index,
                       unsigned char color_index)
{
    const unsigned char __far *bitmap;
    unsigned char __far *plane_b;
    unsigned char __far *plane_r;
    unsigned char __far *plane_g;
    unsigned char __far *plane_e;
    unsigned char pb;
    unsigned char pr;
    unsigned char pg;
    unsigned char pe;
    unsigned int row;
    unsigned int x_byte;
    unsigned int shift;

    if (index < 0) {
        return;
    }

    bitmap = font12_bitmaps + (unsigned long)index * 24u;
    plane_b = video_plane(0);
    plane_r = video_plane(1);
    plane_g = video_plane(2);
    plane_e = video_plane(3);
    pb = (color_index & 0x01u) ? 0xFFu : 0x00u;
    pr = (color_index & 0x02u) ? 0xFFu : 0x00u;
    pg = (color_index & 0x04u) ? 0xFFu : 0x00u;
    pe = (color_index & 0x08u) ? 0xFFu : 0x00u;
    x_byte = x >> 3;
    shift = x & 7u;

    for (row = 0; row < 12u; ++row) {
        unsigned int word = ((unsigned int)bitmap[row * 2u] << 8) |
                            (unsigned int)bitmap[row * 2u + 1u];
        unsigned long shifted;
        unsigned int offset;
        unsigned char b0;
        unsigned char b1;
        unsigned char b2;

        if (word == 0u) {
            continue;
        }

        shifted = (unsigned long)word << (8u - shift);
        b0 = (unsigned char)((shifted >> 16) & 0xFFu);
        b1 = (unsigned char)((shifted >> 8) & 0xFFu);
        b2 = (unsigned char)(shifted & 0xFFu);
        offset = (y + row) * VIDEO_ROW_BYTES + x_byte;

        plane_b[offset] = (unsigned char)((plane_b[offset] & ~b0) | (b0 & pb));
        plane_r[offset] = (unsigned char)((plane_r[offset] & ~b0) | (b0 & pr));
        plane_g[offset] = (unsigned char)((plane_g[offset] & ~b0) | (b0 & pg));
        plane_e[offset] = (unsigned char)((plane_e[offset] & ~b0) | (b0 & pe));
        plane_b[offset + 1u] = (unsigned char)((plane_b[offset + 1u] & ~b1) | (b1 & pb));
        plane_r[offset + 1u] = (unsigned char)((plane_r[offset + 1u] & ~b1) | (b1 & pr));
        plane_g[offset + 1u] = (unsigned char)((plane_g[offset + 1u] & ~b1) | (b1 & pg));
        plane_e[offset + 1u] = (unsigned char)((plane_e[offset + 1u] & ~b1) | (b1 & pe));
        if (b2 != 0u) {
            plane_b[offset + 2u] = (unsigned char)((plane_b[offset + 2u] & ~b2) | (b2 & pb));
            plane_r[offset + 2u] = (unsigned char)((plane_r[offset + 2u] & ~b2) | (b2 & pr));
            plane_g[offset + 2u] = (unsigned char)((plane_g[offset + 2u] & ~b2) | (b2 & pg));
            plane_e[offset + 2u] = (unsigned char)((plane_e[offset + 2u] & ~b2) | (b2 & pe));
        }
    }
}

static unsigned int draw_codepoint(unsigned int x, unsigned int y,
                                   unsigned short cp,
                                   unsigned char color_index)
{
    int index = glyph_index(cp);

    if (index < 0) {
        return x;
    }
    draw_glyph(x, y, index, color_index);
    return x + (unsigned int)font12_glyphs[index].advance;
}

static void draw_name_line(const unsigned short __far *name,
                           unsigned int name_len)
{
    unsigned int x;
    unsigned int i;

    x = draw_codepoint(BODY_X, NAME_Y, CP_NAME_OPEN, NAME_COLOR_INDEX);
    for (i = 0; i < name_len; ++i) {
        unsigned short token = name[i];

        if (token < 0xFFF0u) {
            x = draw_codepoint(x, NAME_Y, token, NAME_COLOR_INDEX);
        }
    }
    x = draw_codepoint(x, NAME_Y, CP_NAME_CLOSE, NAME_COLOR_INDEX);
    (void)draw_codepoint(x, NAME_Y, CP_FULLWIDTH_COLON, NAME_COLOR_INDEX);
}

static void append_date_number(unsigned int value)
{
    if (value >= 10u) {
        date_tokens[date_token_count++] = (unsigned short)('0' + value / 10u);
        date_tokens[date_token_count++] = (unsigned short)('0' + value % 10u);
    } else {
        date_tokens[date_token_count++] = (unsigned short)('0' + value);
    }
}

void story_text_init(void)
{
    struct dosdate_t date;

    _dos_getdate(&date);
    date_token_count = 0;
    append_date_number((unsigned int)date.month);
    date_tokens[date_token_count++] = DATE_CP_CHAR;
    append_date_number((unsigned int)date.day);
    date_tokens[date_token_count++] = DATE_CP_DAY;
    story_text_reset();
}

void story_text_reset(void)
{
    text_visible = 0;
}

static void save_text_background(void)
{
    video_save_region(TEXT_SAVE_X_BYTE, TEXT_SAVE_Y,
                      TEXT_SAVE_WIDTH_BYTES, TEXT_SAVE_HEIGHT,
                      text_bg_b, text_bg_r, text_bg_g, text_bg_e);
    text_visible = 1;
}

static void restore_text_background(void)
{
    if (!text_visible) {
        return;
    }
    video_restore_region(TEXT_SAVE_X_BYTE, TEXT_SAVE_Y,
                         TEXT_SAVE_WIDTH_BYTES, TEXT_SAVE_HEIGHT,
                         text_bg_b, text_bg_r, text_bg_g, text_bg_e);
    text_visible = 0;
}

void story_text_clear(void)
{
    restore_text_background();
}

static void save_icon_background(unsigned int x_byte, unsigned int y)
{
    video_save_region(x_byte, y, ICON_SAVE_WIDTH_BYTES, STORY_SKIP_HEIGHT,
                      icon_bg_b, icon_bg_r, icon_bg_g, icon_bg_e);
}

static void restore_icon_background(unsigned int x_byte, unsigned int y)
{
    video_restore_region(x_byte, y, ICON_SAVE_WIDTH_BYTES, STORY_SKIP_HEIGHT,
                         icon_bg_b, icon_bg_r, icon_bg_g, icon_bg_e);
}

static void draw_skip_icon(unsigned int x, unsigned int y)
{
    unsigned char __far *plane_b = video_plane(0);
    unsigned char __far *plane_r = video_plane(1);
    unsigned char __far *plane_g = video_plane(2);
    unsigned char __far *plane_e = video_plane(3);
    unsigned int row;
    unsigned int col;

    for (row = 0; row < STORY_SKIP_HEIGHT; ++row) {
        for (col = 0; col < STORY_SKIP_WIDTH; ++col) {
            unsigned int mask_index = row * STORY_SKIP_WIDTH_BYTES + (col >> 3);
            unsigned char src_bit = (unsigned char)(0x80u >> (col & 7u));

            if ((story_skip_mask[mask_index] & src_bit) == 0u) {
                continue;
            }
            {
                unsigned int dest_x = x + col;
                unsigned int offset = (y + row) * VIDEO_ROW_BYTES + (dest_x >> 3);
                unsigned char dest_bit = (unsigned char)(0x80u >> (dest_x & 7u));

                /* Palette index 14 (dark red): B=0, R=1, G=1, E=1. */
                plane_b[offset] &= (unsigned char)~dest_bit;
                plane_r[offset] |= dest_bit;
                plane_g[offset] |= dest_bit;
                plane_e[offset] |= dest_bit;
            }
        }
    }
}

static void wait_for_key(unsigned int x, unsigned int y)
{
    unsigned int icon_x = x + 2u;
    unsigned int icon_y = y;
    unsigned int x_byte;

    if (icon_x > 624u) {
        icon_x = 624u;
    }
    if (icon_y > 386u) {
        icon_y = 386u;
    }

    system_flush_keys();
    x_byte = icon_x >> 3;
    save_icon_background(x_byte, icon_y);
    draw_skip_icon(icon_x, icon_y);

    for (;;) {
        unsigned char ascii;
        unsigned char scan;

        system_wait_frame();
        if (system_take_key(&ascii, &scan)) {
            break;
        }
    }

    restore_icon_background(x_byte, icon_y);
}

static unsigned int expand_body(const unsigned short __far *body,
                                unsigned int body_len)
{
    unsigned int out = 0;
    unsigned int i;

    for (i = 0; i < body_len; ++i) {
        unsigned short token = body[i];

        if (token == STORY_TEXT_DATE) {
            unsigned int j;

            for (j = 0; j < date_token_count && out < MAX_EXPANDED_TOKENS; ++j) {
                expanded[out++] = date_tokens[j];
            }
        } else if (token == STORY_TEXT_PLAYER) {
            if (out + 7u <= MAX_EXPANDED_TOKENS) {
                expanded[out++] = STORY_PLAYER_TEXT_0;
                expanded[out++] = STORY_PLAYER_TEXT_1;
                expanded[out++] = STORY_PLAYER_TEXT_2;
                expanded[out++] = STORY_PLAYER_TEXT_3;
                expanded[out++] = STORY_PLAYER_TEXT_4;
                expanded[out++] = STORY_PLAYER_TEXT_5;
                expanded[out++] = STORY_PLAYER_TEXT_6;
            }
        } else if (token == STORY_TEXT_PRONOUN) {
            if (out < MAX_EXPANDED_TOKENS) {
                expanded[out++] = STORY_PLAYER_PRONOUN_0;
            }
        } else {
            if (out < MAX_EXPANDED_TOKENS) {
                expanded[out++] = token;
            }
        }
    }
    return out;
}

static int has_text_after(unsigned int pos, unsigned int length)
{
    unsigned int i;

    for (i = pos; i < length; ++i) {
        unsigned short token = expanded[i];

        if (token < 0xFFF0u) {
            return 1;
        }
    }
    return 0;
}

/*
 * Aoi's typewriter voice is a spell of short vowel syllables, not a reading
 * of punctuation.  Keep punctuation and spaces silent so her voice has a
 * more speech-like cadence.
 */
static unsigned char is_voiced_glyph(unsigned short token)
{
    if (token >= 0x4E00u && token <= 0x9FFFu) {
        return 1u;                       /* CJK ideographs */
    }
    if (token >= 0x3040u && token <= 0x30FFu) {
        return 1u;                       /* kana */
    }
    if ((token >= (unsigned short)'A' && token <= (unsigned short)'Z') ||
        (token >= (unsigned short)'a' && token <= (unsigned short)'z') ||
        (token >= (unsigned short)'0' && token <= (unsigned short)'9')) {
        return 1u;
    }
    if (token >= 0xFF10u && token <= 0xFF19u) {
        return 1u;                       /* fullwidth digits */
    }
    if ((token >= 0xFF21u && token <= 0xFF3Au) ||
        (token >= 0xFF41u && token <= 0xFF5Au)) {
        return 1u;                       /* fullwidth Latin letters */
    }
    return 0u;
}

static unsigned char wait_typing_delay(unsigned long target)
{
    unsigned char ascii;
    unsigned char scan;

    while (system_audio_ticks() < target) {
        system_wait_frame();
        if (system_take_key(&ascii, &scan)) {
            return 1u;
        }
    }
    return 0u;
}

static void page_break(unsigned int x, unsigned int y,
                       const unsigned short __far *name,
                       unsigned int name_len)
{
    wait_for_key(x, y);
    restore_text_background();
    save_text_background();
    if (name_len != 0u) {
        draw_name_line(name, name_len);
    }
    cursor_x = BODY_X;
    cursor_y = BODY_Y;
    cursor_row = 0;
}

static unsigned int draw_centered_line(unsigned int x0, unsigned int y,
                                       const unsigned short *line,
                                       unsigned int count)
{
    unsigned int width = 0;
    unsigned int i;
    unsigned int x;

    for (i = 0; i < count; ++i) {
        int index = glyph_index(line[i]);

        if (index >= 0) {
            width += (unsigned int)font12_glyphs[index].advance;
        }
    }
    x = x0 + ((width < 47u) ? ((47u - width) / 2u) : 0u);
    for (i = 0; i < count; ++i) {
        int index = glyph_index(line[i]);

        if (index >= 0) {
            draw_glyph(x, y, index, TEXT_COLOR_INDEX);
            x += (unsigned int)font12_glyphs[index].advance;
        }
    }
    return width;
}

void story_text_draw_centered(unsigned int x0, unsigned int y0,
                              unsigned int x1, unsigned int y1,
                              const unsigned short __far *text,
                              unsigned int length)
{
    unsigned short lines[6][48];
    unsigned int line_lengths[6];
    unsigned int line_count = 0;
    unsigned int current = 0;
    unsigned int i;
    unsigned int total_height;
    unsigned int top;

    (void)x1;
    line_lengths[0] = 0;
    for (i = 0; i < length; ++i) {
        unsigned short token = text[i];

        if (token == STORY_TEXT_NEWLINE) {
            if (line_count < 5u) {
                ++line_count;
                line_lengths[line_count] = 0;
                current = 0;
            }
            continue;
        }
        if (token >= 0xFFF0u) {
            continue;
        }
        if (current < 48u) {
            lines[line_count][current++] = token;
            line_lengths[line_count] = current;
        }
    }
    line_count++;

    total_height = line_count * 14u;
    top = (y0 + ((y1 - y0) > total_height ?
                 (((y1 - y0) - total_height) / 2u) : 0u));
    for (i = 0; i < line_count; ++i) {
        draw_centered_line(x0, top + i * 14u, lines[i], line_lengths[i]);
    }
}

void story_text_play(const unsigned short __far *name, unsigned int name_len,
                     const unsigned short __far *body, unsigned int body_len)
{
    unsigned int total;
    unsigned int pos;
    unsigned long next_tick;
    unsigned char last_was_wait;
    unsigned char fast_forward = 0u;
    unsigned char ascii;
    unsigned char scan;

    restore_text_background();
    save_text_background();

    narration_mode = (name_len == 0u) ? 1u : 0u;
    if (name_len != 0u) {
        draw_name_line(name, name_len);
    }

    cursor_x = BODY_X;
    cursor_y = BODY_Y;
    cursor_row = 0;
    total = expand_body(body, body_len);
    next_tick = system_audio_ticks();
    last_was_wait = 0;

    for (pos = 0; pos < total; ++pos) {
        unsigned short token;

        if (!fast_forward && wait_typing_delay(next_tick)) {
            fast_forward = 1u;
        }
        if (fast_forward) {
            system_service();
        }
        token = expanded[pos];

        if (token == STORY_TEXT_PAUSE) {
            if (!fast_forward) {
                next_tick = system_audio_ticks() + TEXT_PAUSE_TICKS;
            }
            last_was_wait = 0;
            continue;
        }

        if (token == STORY_TEXT_WAIT) {
            wait_for_key(cursor_x, cursor_y);
            fast_forward = 0u;
            next_tick = system_audio_ticks();
            last_was_wait = 1;
            continue;
        }

        if (token == STORY_TEXT_NEWLINE) {
            if (!has_text_after(pos + 1u, total)) {
                last_was_wait = 0;
                continue;
            }
            if (cursor_row + 1u >= TEXT_MAX_LINES) {
                page_break(cursor_x, cursor_y, name, name_len);
                fast_forward = 0u;
                next_tick = system_audio_ticks();
            } else {
                ++cursor_row;
                cursor_x = BODY_X;
                cursor_y = BODY_Y + cursor_row * LINE_PITCH;
                next_tick = system_audio_ticks();
            }
            last_was_wait = 0;
            continue;
        }

        {
            int index = glyph_index(token);
            unsigned int advance;
            unsigned int row_retry = 1;

            if (index < 0) {
                continue;
            }
            advance = (unsigned int)font12_glyphs[index].advance;

            while (row_retry) {
                if (cursor_x + advance > BODY_X + TEXT_MAX_WIDTH) {
                    if (cursor_row + 1u >= TEXT_MAX_LINES) {
                        page_break(cursor_x, cursor_y, name, name_len);
                        fast_forward = 0u;
                    } else {
                        ++cursor_row;
                        cursor_x = BODY_X;
                        cursor_y = BODY_Y + cursor_row * LINE_PITCH;
                    }
                }
                row_retry = 0;
            }

            draw_glyph(cursor_x, cursor_y, index, TEXT_COLOR_INDEX);
            cursor_x += advance;
            if (!fast_forward) {
                if (narration_mode) {
                    sfx_play_click();
                } else if (is_voiced_glyph(token)) {
                    sfx_play_voice();
                }
            }
            next_tick = system_audio_ticks() + TYPEWRITER_TICKS_PER_CHAR;
            last_was_wait = 0;
        }
    }

    if (!last_was_wait) {
        wait_for_key(cursor_x, cursor_y);
    }
    (void)ascii;
    (void)scan;
}
