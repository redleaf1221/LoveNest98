/*
 * Opening story sequence.
 *
 *   frame_scene    black -> 90galback frame in 2 s, with the NES sweep
 *   logo_scene     PC98 logo fades in/out 1 s each (placeholder music hook)
 *   chapter_scene  chapter title fades in/out 1 s each (placeholder hook)
 *   room_scene     black opening -> back_room in 1 s, with the NES sweep,
 *                  then the 16x16 typewriter at 50 ms per character
 *
 * The frame image itself uses palette indices 0..9, the room layer 10..14,
 * and the typewriter entry 15.  Logo and chapter title temporarily reuse
 * entry groups that the frame does not touch.
 */

#include "music.h"
#include "palette.h"
#include "scene.h"
#include "sfx.h"
#include "system.h"
#include "timing.h"
#include "typewriter.h"
#include "typewriter_text.h"
#include "video.h"
#include "story_data.h"
#include "story_scene.h"

/* Design (181,367) on the 720x450 canvas, rounded to the 640x400 screen. */
#define TYPEWRITER_X          161u
#define TYPEWRITER_Y          326u
#define TYPEWRITER_COLUMNS    20u
#define TYPEWRITER_LINES      3u

static void frame_enter(void)
{
    palette_clear();
    video_blit_full(story_frame_b, story_frame_r, story_frame_g, story_frame_e);
}

static void frame_run(void)
{
    unsigned int frame;

    sfx_play_nes();
    for (frame = 1; frame <= FRAMES_TWO_SECONDS; ++frame) {
        system_wait_frame();
        palette_apply_scaled((const unsigned char __far *)story_palette,
                             0, 10, frame, FRAMES_TWO_SECONDS);
    }
}

const Scene frame_scene = {
    "frame",
    frame_enter,
    frame_run,
    0
};

static void logo_enter(void)
{
    palette_apply_scaled((const unsigned char __far *)story_logo_palette,
                         STORY_LOGO_ENTRY_FIRST, 4, 0, 1);
    video_or_region(STORY_LOGO_X_BYTE, STORY_LOGO_Y,
                    STORY_LOGO_WIDTH_BYTES, STORY_LOGO_HEIGHT,
                    story_logo_b, story_logo_r, story_logo_g, story_logo_e);
    music_play_logo();
}

static void logo_run(void)
{
    unsigned int frame;

    for (frame = 1; frame <= FRAMES_ONE_SECOND; ++frame) {
        system_wait_frame();
        palette_apply_scaled((const unsigned char __far *)story_logo_palette,
                             STORY_LOGO_ENTRY_FIRST, 4,
                             frame, FRAMES_ONE_SECOND);
    }
    for (frame = 1; frame <= FRAMES_ONE_SECOND; ++frame) {
        system_wait_frame();
        palette_apply_scaled((const unsigned char __far *)story_logo_palette,
                             STORY_LOGO_ENTRY_FIRST, 4,
                             FRAMES_ONE_SECOND - frame, FRAMES_ONE_SECOND);
    }
}

static void logo_leave(void)
{
    video_zero_region(STORY_LOGO_X_BYTE, STORY_LOGO_Y,
                      STORY_LOGO_WIDTH_BYTES, STORY_LOGO_HEIGHT);
    palette_apply_scaled((const unsigned char __far *)story_logo_palette,
                         STORY_LOGO_ENTRY_FIRST, 4, 0, 1);
}

const Scene logo_scene = {
    "logo",
    logo_enter,
    logo_run,
    logo_leave
};

static void chapter_enter(void)
{
    palette_apply_scaled((const unsigned char __far *)story_chapter_color,
                         STORY_CHAPTER_ENTRY, 1, 0, 1);
    video_or_mask_region(STORY_CHAPTER_X_BYTE, STORY_CHAPTER_Y,
                         STORY_CHAPTER_WIDTH_BYTES, STORY_CHAPTER_HEIGHT,
                         story_chapter_mask);
    music_play_chapter();
}

static void chapter_run(void)
{
    unsigned int frame;

    for (frame = 1; frame <= FRAMES_ONE_SECOND; ++frame) {
        system_wait_frame();
        palette_apply_scaled((const unsigned char __far *)story_chapter_color,
                             STORY_CHAPTER_ENTRY, 1,
                             frame, FRAMES_ONE_SECOND);
    }
    for (frame = 1; frame <= FRAMES_ONE_SECOND; ++frame) {
        system_wait_frame();
        palette_apply_scaled((const unsigned char __far *)story_chapter_color,
                             STORY_CHAPTER_ENTRY, 1,
                             FRAMES_ONE_SECOND - frame, FRAMES_ONE_SECOND);
    }
}

static void chapter_leave(void)
{
    video_zero_region(STORY_CHAPTER_X_BYTE, STORY_CHAPTER_Y,
                      STORY_CHAPTER_WIDTH_BYTES, STORY_CHAPTER_HEIGHT);
    palette_apply_scaled((const unsigned char __far *)story_chapter_color,
                         STORY_CHAPTER_ENTRY, 1, 0, 1);
}

const Scene chapter_scene = {
    "chapter",
    chapter_enter,
    chapter_run,
    chapter_leave
};

static void room_enter(void)
{
    const unsigned char __far *room_palette =
        (const unsigned char __far *)(story_palette + 10);

    palette_apply_scaled(room_palette, 10, 5, 0, 1);

    /* The typewriter uses index 15; its base color is #cdbac4. */
    palette_set_entry(15, story_palette[15][0],
                      story_palette[15][1], story_palette[15][2]);

    /* OR the visible room pixels into the frame opening. */
    video_or_region(STORY_ROOM_X_BYTE, STORY_ROOM_Y,
                    STORY_ROOM_WIDTH_BYTES, STORY_ROOM_HEIGHT,
                    story_room_b, story_room_r, story_room_g, story_room_e);

    typewriter_begin(typewriter_text, TYPEWRITER_TEXT_LENGTH,
                     TYPEWRITER_X, TYPEWRITER_Y,
                     TYPEWRITER_COLUMNS, TYPEWRITER_LINES);
    sfx_play_nes();
}

static void room_run(void)
{
    const unsigned char __far *room_palette =
        (const unsigned char __far *)(story_palette + 10);
    unsigned int frame;
    unsigned char ascii;
    unsigned char scan;

    for (frame = 1; frame <= FRAMES_ONE_SECOND; ++frame) {
        system_wait_frame();
        palette_apply_scaled(room_palette, 10, 5,
                             frame, FRAMES_ONE_SECOND);
    }

    system_flush_keys();
    typewriter_start();

    for (;;) {
        system_service();

        if (system_take_key(&ascii, &scan)) {
            if (ascii == 0x1Bu) {   /* ESC: leave the story preview */
                return;
            }
            if (typewriter_waiting()) {
                typewriter_resume();
            }
        }

        typewriter_update();
    }
}

const Scene room_scene = {
    "room",
    room_enter,
    room_run,
    0
};
