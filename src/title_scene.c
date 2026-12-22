/*
 * Title scene.
 *
 * Startup fades the title screen in from black over 2 seconds with no
 * sound at all; the BGM starts only after the fade-in.  The prompt then
 * breathes until a key is pressed.  The key press keeps the old placeholder
 * exit transition (BGM fade, prompt flashes, GB item jingle) and then fades
 * the title to black over 2 seconds while the first NES sweep plays.
 * The story scene that follows immediately meets the black screen.
 */

#include <dos.h>
#include <string.h>

#include "bgm.h"
#include "overlay.h"
#include "palette.h"
#include "scene.h"
#include "sfx.h"
#include "system.h"
#include "timing.h"
#include "title_scene.h"
#include "title_screen.h"
#include "video.h"

#define SCREEN_WIDTH          640u
#define SCREEN_HEIGHT         400u
#define SCREEN_ROW_BYTES      (SCREEN_WIDTH / 8u)
#define VRAM_PLANE_BYTES      (SCREEN_ROW_BYTES * SCREEN_HEIGHT)

#define BREATH_PERIOD_FRAMES  200u
#define BREATH_PEAK_Q8        256u
#define BREATH_TROUGH_Q8      77u     /* about 0.30 */
#define FLASH_HALF_FRAMES     10u     /* period 20 frames = 10 on + 10 off */
#define FLASH_TOTAL_FRAMES    60u     /* three flashes */

#define SCALE_SRC_GROUP       5
#define SCALE_DST_GROUP       8

/* 5 source pixels -> bits 7..0: p0,p0,p1,p1,p2,p3,p3,p4 (MSB = left). */
static const unsigned char expand_masks[SCALE_SRC_GROUP] = {
    0xC0, 0x30, 0x08, 0x06, 0x01
};

/* First destination row for each source row within an 8-row group. */
static const unsigned char row_starts[SCALE_SRC_GROUP] = {
    0, 2, 4, 5, 7
};

static unsigned char __far *vram_b;
static unsigned char __far *vram_r;
static unsigned char __far *vram_g;
static unsigned char __far *vram_e;

/* Expand one 400-pixel source row to one 640-pixel destination row. */
static void expand_source_row(unsigned int source_y,
                              unsigned char *out_b, unsigned char *out_r,
                              unsigned char *out_g, unsigned char *out_e)
{
    unsigned int group;
    unsigned int source_row;

    source_row = source_y * TITLE_ROW_BYTES;

    for (group = 0; group < SCREEN_ROW_BYTES; ++group) {
        unsigned char mb = 0;
        unsigned char mr = 0;
        unsigned char mg = 0;
        unsigned char me = 0;
        unsigned int source_x = group * SCALE_SRC_GROUP;
        unsigned int j;

        for (j = 0; j < SCALE_SRC_GROUP; ++j) {
            unsigned int x = source_x + j;
            unsigned int offset = source_row + (x >> 3);
            unsigned char bit = (unsigned char)(0x80u >> (x & 7u));
            unsigned char mask = expand_masks[j];

            if (title_plane_b[offset] & bit) {
                mb |= mask;
            }
            if (title_plane_r[offset] & bit) {
                mr |= mask;
            }
            if (title_plane_g[offset] & bit) {
                mg |= mask;
            }
            if (title_plane_e[offset] & bit) {
                me |= mask;
            }
        }

        out_b[group] = mb;
        out_r[group] = mr;
        out_g[group] = mg;
        out_e[group] = me;
    }
}

static void store_screen_row(unsigned int y,
                             const unsigned char *row_b,
                             const unsigned char *row_r,
                             const unsigned char *row_g,
                             const unsigned char *row_e)
{
    unsigned int offset = y * SCREEN_ROW_BYTES;

    _fmemcpy(vram_b + offset, row_b, SCREEN_ROW_BYTES);
    _fmemcpy(vram_r + offset, row_r, SCREEN_ROW_BYTES);
    _fmemcpy(vram_g + offset, row_g, SCREEN_ROW_BYTES);
    _fmemcpy(vram_e + offset, row_e, SCREEN_ROW_BYTES);
}

static void draw_title_screen(void)
{
    unsigned char row_b[SCREEN_ROW_BYTES];
    unsigned char row_r[SCREEN_ROW_BYTES];
    unsigned char row_g[SCREEN_ROW_BYTES];
    unsigned char row_e[SCREEN_ROW_BYTES];
    unsigned int group_y;

    for (group_y = 0; group_y < TITLE_HEIGHT / SCALE_SRC_GROUP; ++group_y) {
        unsigned int j;

        for (j = 0; j < SCALE_SRC_GROUP; ++j) {
            unsigned int source_y = group_y * SCALE_SRC_GROUP + j;
            unsigned int dest_y = group_y * SCALE_DST_GROUP + row_starts[j];

            expand_source_row(source_y, row_b, row_r, row_g, row_e);
            store_screen_row(dest_y, row_b, row_r, row_g, row_e);

            /* Pattern p0,p0,p1,p1,p2,p3,p3,p4: rows 0,1,3 repeat once. */
            if ((j != 2) && (j != 4)) {
                store_screen_row(dest_y + 1, row_b, row_r, row_g, row_e);
            }
        }
    }
}

static unsigned int breath_opacity_q8(unsigned int frame)
{
    if (frame <= BREATH_PERIOD_FRAMES / 2u) {
        return BREATH_PEAK_Q8 -
               ((BREATH_PEAK_Q8 - BREATH_TROUGH_Q8) * frame) /
               (BREATH_PERIOD_FRAMES / 2u);
    }
    return BREATH_TROUGH_Q8 +
           ((BREATH_PEAK_Q8 - BREATH_TROUGH_Q8) *
            (frame - BREATH_PERIOD_FRAMES / 2u)) /
           (BREATH_PERIOD_FRAMES / 2u);
}

static void apply_title_fade(unsigned int level)
{
    palette_apply_scaled((const unsigned char __far *)title_palette,
                         0, 16, level, FRAMES_TWO_SECONDS);
}

static void title_enter(void)
{
    /* Do not let a story SE tail bleed into the new title fade-in. */
    sfx_stop();

    vram_b = video_plane(0);
    vram_r = video_plane(1);
    vram_g = video_plane(2);
    vram_e = video_plane(3);

    /* Make the palette black before touching VRAM, so returning from the
     * story (or a later title loop) never exposes a half-cleared screen. */
    apply_title_fade(0);

    video_clear();
    draw_title_screen();
    overlay_init();
    video_display_on();
}

static void title_run(void)
{
    unsigned int frame;
    unsigned int breath_frame;
    unsigned int flash_frame;
    unsigned char ascii;
    unsigned char scan;

    system_flush_keys();

    /* 2-second silent fade-in. */
    for (frame = 1; frame <= FRAMES_TWO_SECONDS; ++frame) {
        system_wait_frame();
        apply_title_fade(frame);
    }

    bgm_start();
    system_flush_keys();

    /* Normal title screen: breathing prompt, wait for any key. */
    breath_frame = 0;
    overlay_set_opacity(BREATH_PEAK_Q8);
    for (;;) {
        system_wait_frame();
        if (system_take_key(&ascii, &scan)) {
            break;
        }
        ++breath_frame;
        if (breath_frame >= BREATH_PERIOD_FRAMES) {
            breath_frame -= BREATH_PERIOD_FRAMES;
        }
        overlay_set_opacity(breath_opacity_q8(breath_frame));
    }

    overlay_set_opacity(BREATH_PEAK_Q8);

    /* Keep the placeholder exit effects: BGM fade, 3 flashes, GB jingle. */
    bgm_start_fade();
    sfx_play_gb();
    for (flash_frame = 1; flash_frame <= FLASH_TOTAL_FRAMES; ++flash_frame) {
        system_wait_frame();
        if (flash_frame < FLASH_TOTAL_FRAMES) {
            overlay_set_opacity(((flash_frame / FLASH_HALF_FRAMES) & 1u) ?
                                0u : BREATH_PEAK_Q8);
        }
    }
    overlay_set_opacity(BREATH_PEAK_Q8);

    /* 2-second title fade-out with the first NES sweep. */
    system_flush_keys();
    sfx_play_nes();
    for (frame = 1; frame <= FRAMES_TWO_SECONDS; ++frame) {
        system_wait_frame();
        apply_title_fade(FRAMES_TWO_SECONDS - frame);
    }
}

const Scene title_scene = {
    "title",
    title_enter,
    title_run,
    0
};
