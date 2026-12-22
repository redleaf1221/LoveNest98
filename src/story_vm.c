/*
 * Story VM for the LoveNest PC-98 first-playthrough script.
 *
 * The executable contains the frame, title graphics, avatar parts and script.
 * The eight large background images live in LOVENEST.RES and are loaded into
 * two reusable plane buffers only when the script changes scene.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "avatar_data.h"
#include "bgm.h"
#include "music.h"
#include "palette.h"
#include "scene_script.h"
#include "sfx.h"
#include "story_data.h"
#include "story_text.h"
#include "story_vm.h"
#include "system.h"
#include "timing.h"
#include "video.h"

#define BG_RESOURCE_NAME       "LOVENEST.RES"
#define BG_WIPE_STEPS          24u
#define AVATAR_REVEAL_STEPS    30u

static FILE *resource_file;

static unsigned char __far bg_a_b[STORY_BG_PLANE_BYTES];
static unsigned char __far bg_a_r[STORY_BG_PLANE_BYTES];
static unsigned char __far bg_a_g[STORY_BG_PLANE_BYTES];
static unsigned char __far bg_a_e[STORY_BG_PLANE_BYTES];
static unsigned char __far bg_b_b[STORY_BG_PLANE_BYTES];
static unsigned char __far bg_b_r[STORY_BG_PLANE_BYTES];
static unsigned char __far bg_b_g[STORY_BG_PLANE_BYTES];
static unsigned char __far bg_b_e[STORY_BG_PLANE_BYTES];

/*
 * Saved base under the avatar rectangle.  It lets an expression/blush change
 * redraw only the character area instead of rebuilding the whole screen.
 */
static unsigned char __far avatar_base_b[AVATAR_BG_WIDTH_BYTES * AVATAR_BG_HEIGHT];
static unsigned char __far avatar_base_r[AVATAR_BG_WIDTH_BYTES * AVATAR_BG_HEIGHT];
static unsigned char __far avatar_base_g[AVATAR_BG_WIDTH_BYTES * AVATAR_BG_HEIGHT];
static unsigned char __far avatar_base_e[AVATAR_BG_WIDTH_BYTES * AVATAR_BG_HEIGHT];

/* Saved base under the choice box while a choice is being displayed. */
static unsigned char __far choice_save_b[STORY_CHOICE_WIDTH_BYTES * STORY_CHOICE_HEIGHT];
static unsigned char __far choice_save_r[STORY_CHOICE_WIDTH_BYTES * STORY_CHOICE_HEIGHT];
static unsigned char __far choice_save_g[STORY_CHOICE_WIDTH_BYTES * STORY_CHOICE_HEIGHT];
static unsigned char __far choice_save_e[STORY_CHOICE_WIDTH_BYTES * STORY_CHOICE_HEIGHT];

static unsigned char __far *cur_b;
static unsigned char __far *cur_r;
static unsigned char __far *cur_g;
static unsigned char __far *cur_e;
static unsigned char __far *nxt_b;
static unsigned char __far *nxt_r;
static unsigned char __far *nxt_g;
static unsigned char __far *nxt_e;

static unsigned short current_bg;
static unsigned char have_bg;

static unsigned char avatar_visible;
static unsigned short avatar_action;
static unsigned char avatar_blush;

static unsigned short name_start;
static unsigned short name_len;

static const unsigned short __far *text_at(unsigned short start)
{
    return story_text_tokens + start;
}

static void resource_fatal(void)
{
    if (resource_file) {
        fclose(resource_file);
        resource_file = NULL;
    }
    bgm_stop();
    video_end();
    printf("LOVENEST.RES missing or corrupt\n");
    exit(1);
}

static int load_background(unsigned short index,
                           unsigned char __far *b, unsigned char __far *r,
                           unsigned char __far *g, unsigned char __far *e)
{
    long offset = (long)index * (long)STORY_BG_IMAGE_BYTES;
    unsigned int i;

    if (index == STORY_BG_BLACK) {
        for (i = 0; i < STORY_BG_PLANE_BYTES; ++i) {
            b[i] = 0;
            r[i] = 0;
            g[i] = 0;
            e[i] = 0;
        }
        return 1;
    }

    if (!resource_file) {
        return 0;
    }
    if (fseek(resource_file, offset, SEEK_SET) != 0) {
        return 0;
    }
    if (fread(b, 1, STORY_BG_PLANE_BYTES, resource_file) !=
        (size_t)STORY_BG_PLANE_BYTES) {
        return 0;
    }
    if (fread(r, 1, STORY_BG_PLANE_BYTES, resource_file) !=
        (size_t)STORY_BG_PLANE_BYTES) {
        return 0;
    }
    if (fread(g, 1, STORY_BG_PLANE_BYTES, resource_file) !=
        (size_t)STORY_BG_PLANE_BYTES) {
        return 0;
    }
    if (fread(e, 1, STORY_BG_PLANE_BYTES, resource_file) !=
        (size_t)STORY_BG_PLANE_BYTES) {
        return 0;
    }
    return 1;
}

static void swap_background_buffers(void)
{
    unsigned char __far *t;

    t = cur_b; cur_b = nxt_b; nxt_b = t;
    t = cur_r; cur_r = nxt_r; nxt_r = t;
    t = cur_g; cur_g = nxt_g; nxt_g = t;
    t = cur_e; cur_e = nxt_e; nxt_e = t;
}

typedef struct {
    unsigned int x0;
    unsigned int x1;
    unsigned int y0;
    unsigned int y1;
} AvatarBox;

static const AvatarAction __far *find_avatar_action(unsigned short action)
{
    unsigned int i;

    for (i = 0; i < AVATAR_ACTION_COUNT; ++i) {
        if (avatar_actions[i].action == action) {
            return &avatar_actions[i];
        }
    }
    return NULL;
}

/*
 * Draw one sprite inside a rectangle.  Avatar sprites pass mask_frame=1 so
 * frame art is never overwritten even for a moment; the choice box passes 0.
 */
static void draw_sprite_clip(const StorySprite __far *sprite,
                             unsigned int clip_x_byte,
                             unsigned int clip_width_bytes,
                             unsigned int clip_y0, unsigned int clip_y1,
                             unsigned char mask_frame)
{
    unsigned char __far *plane_b = video_plane(0);
    unsigned char __far *plane_r = video_plane(1);
    unsigned char __far *plane_g = video_plane(2);
    unsigned char __far *plane_e = video_plane(3);
    unsigned int sprite_x1 = sprite->x_byte + sprite->width_bytes;
    unsigned int clip_x1 = clip_x_byte + clip_width_bytes;
    unsigned int x0 = (sprite->x_byte > clip_x_byte) ?
                      sprite->x_byte : clip_x_byte;
    unsigned int x1 = (sprite_x1 < clip_x1) ? sprite_x1 : clip_x1;
    unsigned int col_start;
    unsigned int col_count;
    unsigned int row;
    unsigned int col;

    if (x0 >= x1 || clip_y0 >= clip_y1) {
        return;
    }
    col_start = x0 - sprite->x_byte;
    col_count = x1 - x0;

    for (row = 0; row < sprite->height; ++row) {
        unsigned int dest_y = (unsigned int)sprite->y + row;
        unsigned int src_row;
        unsigned int dest_row;

        if (dest_y < clip_y0 || dest_y >= clip_y1 ||
            dest_y >= STORY_SCREEN_HEIGHT) {
            continue;
        }
        src_row = row * sprite->width_bytes;
        dest_row = dest_y * VIDEO_ROW_BYTES + x0;

        for (col = 0; col < col_count; ++col) {
            unsigned int src_col = col_start + col;
            unsigned char mask = sprite->mask[src_row + src_col];
            unsigned int dest = dest_row + col;

            if (mask_frame) {
                unsigned char fmask = (unsigned char)
                    (story_frame_b[dest] | story_frame_r[dest] |
                     story_frame_g[dest] | story_frame_e[dest]);

                mask = (unsigned char)(mask & ~fmask);
            }
            if (mask == 0u) {
                continue;
            }
            plane_b[dest] = (unsigned char)((plane_b[dest] & ~mask) |
                                            (sprite->b[src_row + src_col] & mask));
            plane_r[dest] = (unsigned char)((plane_r[dest] & ~mask) |
                                            (sprite->r[src_row + src_col] & mask));
            plane_g[dest] = (unsigned char)((plane_g[dest] & ~mask) |
                                            (sprite->g[src_row + src_col] & mask));
            plane_e[dest] = (unsigned char)((plane_e[dest] & ~mask) |
                                            (sprite->e[src_row + src_col] & mask));
        }
    }
}

static void draw_sprite_full(const StorySprite __far *sprite)
{
    draw_sprite_clip(sprite, sprite->x_byte, sprite->width_bytes,
                     0u, STORY_SCREEN_HEIGHT, 0u);
}

static void draw_avatar_parts_rect(unsigned int x_byte,
                                   unsigned int width_bytes,
                                   unsigned int y0, unsigned int y1)
{
    const AvatarAction __far *action;
    unsigned int i;

    if (!avatar_visible) {
        return;
    }

    draw_sprite_clip(&avatar_sprites[AVATAR_SPRITE_BODY],
                     x_byte, width_bytes, y0, y1, 1u);
    draw_sprite_clip(&avatar_sprites[AVATAR_SPRITE_ARM],
                     x_byte, width_bytes, y0, y1, 1u);

    action = find_avatar_action(avatar_action);
    if (action != NULL) {
        for (i = 0; i < AVATAR_CATEGORY_COUNT; ++i) {
            unsigned short id = action->parts[i];

            if (id != 0u) {
                draw_sprite_clip(&avatar_sprites[id],
                                 x_byte, width_bytes, y0, y1, 1u);
            }
        }
    }
    if (avatar_blush) {
        draw_sprite_clip(&avatar_sprites[AVATAR_SPRITE_RED],
                         x_byte, width_bytes, y0, y1, 1u);
    }
}

static void avatar_box_clear(AvatarBox *box)
{
    box->x0 = 0xFFFFu;
    box->x1 = 0u;
    box->y0 = 0xFFFFu;
    box->y1 = 0u;
}

static void avatar_box_add_sprite(AvatarBox *box,
                                  const StorySprite __far *sprite)
{
    unsigned int x1;

    if (sprite->width_bytes == 0u || sprite->height == 0u) {
        return;
    }
    x1 = sprite->x_byte + sprite->width_bytes;
    if (sprite->x_byte < box->x0) {
        box->x0 = sprite->x_byte;
    }
    if (x1 > box->x1) {
        box->x1 = x1;
    }
    if (sprite->y < box->y0) {
        box->y0 = sprite->y;
    }
    if (sprite->y + sprite->height > box->y1) {
        box->y1 = sprite->y + sprite->height;
    }
}

static void avatar_box_add_action_diff(AvatarBox *box,
                                       unsigned short old_action,
                                       unsigned short new_action)
{
    const AvatarAction __far *old_entry = find_avatar_action(old_action);
    const AvatarAction __far *new_entry = find_avatar_action(new_action);
    unsigned int i;

    for (i = 0; i < AVATAR_CATEGORY_COUNT; ++i) {
        unsigned short old_id = (old_entry != NULL) ? old_entry->parts[i] : 0u;
        unsigned short new_id = (new_entry != NULL) ? new_entry->parts[i] : 0u;

        if (old_id != new_id) {
            if (old_id != 0u) {
                avatar_box_add_sprite(box, &avatar_sprites[old_id]);
            }
            if (new_id != 0u) {
                avatar_box_add_sprite(box, &avatar_sprites[new_id]);
            }
        }
    }
}

static void avatar_box_add_red(AvatarBox *box, unsigned char on)
{
    if (on) {
        avatar_box_add_sprite(box, &avatar_sprites[AVATAR_SPRITE_RED]);
    }
}

static unsigned char avatar_box_valid(const AvatarBox *box)
{
    return (unsigned char)(box->x0 < box->x1 && box->y0 < box->y1);
}

/*
 * Draw only a band of the background opening.  Frame art and background are
 * composed in the same write; the old implementation first put the frame's
 * black opening back and then re-ORed the background, which exposed a black
 * hole while the screen was scanned out.
 */
static void draw_background_band(unsigned int start_row, unsigned int height,
                                 const unsigned char __far *b,
                                 const unsigned char __far *r,
                                 const unsigned char __far *g,
                                 const unsigned char __far *e)
{
    unsigned char __far *plane_b = video_plane(0);
    unsigned char __far *plane_r = video_plane(1);
    unsigned char __far *plane_g = video_plane(2);
    unsigned char __far *plane_e = video_plane(3);
    unsigned int row;

    for (row = 0; row < height; ++row) {
        unsigned int bg_row = start_row + row;
        unsigned int dest = (STORY_BG_Y + bg_row) * VIDEO_ROW_BYTES +
                            STORY_BG_X_BYTE;
        unsigned int src = bg_row * STORY_BG_WIDTH_BYTES;
        unsigned int col;

        for (col = 0; col < STORY_BG_WIDTH_BYTES; ++col) {
            unsigned int d = dest + col;
            unsigned int s = src + col;

            plane_b[d] = (unsigned char)(story_frame_b[d] | b[s]);
            plane_r[d] = (unsigned char)(story_frame_r[d] | r[s]);
            plane_g[d] = (unsigned char)(story_frame_g[d] | g[s]);
            plane_e[d] = (unsigned char)(story_frame_e[d] | e[s]);
        }
    }
}

/*
 * Cache frame + current background for the avatar rectangle without looking
 * at the screen.  Expression change rectangles restore from this cache.
 */
static void refresh_avatar_base(void)
{
    unsigned int row;

    for (row = 0; row < AVATAR_BG_HEIGHT; ++row) {
        unsigned int screen_y = AVATAR_BG_Y + row;
        unsigned int screen_base = screen_y * VIDEO_ROW_BYTES +
                                   AVATAR_BG_X_BYTE;
        unsigned int cache_base = row * AVATAR_BG_WIDTH_BYTES;
        unsigned char has_bg_row = 0u;
        unsigned int bg_row = 0;
        unsigned int col;

        if (have_bg && screen_y >= STORY_BG_Y &&
            screen_y < STORY_BG_Y + STORY_BG_HEIGHT) {
            has_bg_row = 1u;
            bg_row = screen_y - STORY_BG_Y;
        }

        for (col = 0; col < AVATAR_BG_WIDTH_BYTES; ++col) {
            unsigned int i = screen_base + col;
            unsigned int c = cache_base + col;
            unsigned char bv = story_frame_b[i];
            unsigned char rv = story_frame_r[i];
            unsigned char gv = story_frame_g[i];
            unsigned char ev = story_frame_e[i];

            if (has_bg_row) {
                unsigned int bg_col = (AVATAR_BG_X_BYTE - STORY_BG_X_BYTE) + col;
                unsigned int bg_i = bg_row * STORY_BG_WIDTH_BYTES + bg_col;

                bv = (unsigned char)(bv | cur_b[bg_i]);
                rv = (unsigned char)(rv | cur_r[bg_i]);
                gv = (unsigned char)(gv | cur_g[bg_i]);
                ev = (unsigned char)(ev | cur_e[bg_i]);
            }
            avatar_base_b[c] = bv;
            avatar_base_r[c] = rv;
            avatar_base_g[c] = gv;
            avatar_base_e[c] = ev;
        }
    }
}

static void restore_avatar_rect(unsigned int x_byte, unsigned int y,
                                unsigned int width_bytes, unsigned int height)
{
    unsigned int offset = (y - AVATAR_BG_Y) * AVATAR_BG_WIDTH_BYTES +
                          (x_byte - AVATAR_BG_X_BYTE);

    video_restore_region(x_byte, y, width_bytes, height,
                         avatar_base_b + offset, avatar_base_r + offset,
                         avatar_base_g + offset, avatar_base_e + offset);
}

static void restore_avatar_base(void)
{
    restore_avatar_rect(AVATAR_BG_X_BYTE, AVATAR_BG_Y,
                        AVATAR_BG_WIDTH_BYTES, AVATAR_BG_HEIGHT);
}

static void redraw_avatar_box(const AvatarBox *box)
{
    if (!avatar_box_valid(box)) {
        return;
    }
    restore_avatar_rect(box->x0, box->y0,
                        box->x1 - box->x0, box->y1 - box->y0);
    draw_avatar_parts_rect(box->x0, box->x1 - box->x0, box->y0, box->y1);
}

static void redraw_avatar_region(void)
{
    AvatarBox box = {
        AVATAR_BG_X_BYTE,
        AVATAR_BG_X_BYTE + AVATAR_BG_WIDTH_BYTES,
        AVATAR_BG_Y,
        AVATAR_BG_Y + AVATAR_BG_HEIGHT
    };

    redraw_avatar_box(&box);
}

static void opening_frame(void)
{
    unsigned int frame;

    palette_clear();
    video_blit_full(story_frame_b, story_frame_r, story_frame_g, story_frame_e);
    sfx_play_nes();
    for (frame = 1; frame <= FRAMES_TWO_SECONDS; ++frame) {
        system_wait_frame();
        palette_apply_scaled((const unsigned char __far *)story_palette,
                             0, 10, frame, FRAMES_TWO_SECONDS);
    }
}

static void opening_logo(void)
{
    const unsigned char __far *logo_palette =
        (const unsigned char __far *)story_logo_palette;
    unsigned int frame;

    palette_apply_scaled(logo_palette, STORY_LOGO_ENTRY_FIRST, 4, 0, 1);
    video_or_region(STORY_LOGO_X_BYTE, STORY_LOGO_Y,
                    STORY_LOGO_WIDTH_BYTES, STORY_LOGO_HEIGHT,
                    story_logo_b, story_logo_r, story_logo_g, story_logo_e);
    music_play_logo();

    for (frame = 1; frame <= FRAMES_ONE_SECOND; ++frame) {
        system_wait_frame();
        palette_apply_scaled(logo_palette, STORY_LOGO_ENTRY_FIRST, 4,
                             frame, FRAMES_ONE_SECOND);
    }
    system_wait_frames(FRAMES_ONE_SECOND * 3u);
    for (frame = 1; frame <= FRAMES_ONE_SECOND; ++frame) {
        system_wait_frame();
        palette_apply_scaled(logo_palette, STORY_LOGO_ENTRY_FIRST, 4,
                             FRAMES_ONE_SECOND - frame, FRAMES_ONE_SECOND);
    }

    video_zero_region(STORY_LOGO_X_BYTE, STORY_LOGO_Y,
                      STORY_LOGO_WIDTH_BYTES, STORY_LOGO_HEIGHT);
    palette_apply_scaled(logo_palette, STORY_LOGO_ENTRY_FIRST, 4, 0, 1);
}

static void opening_chapter(void)
{
    const unsigned char __far *chapter_color =
        (const unsigned char __far *)story_chapter_color;
    unsigned int frame;

    palette_apply_scaled(chapter_color, STORY_CHAPTER_ENTRY, 1, 0, 1);
    video_or_mask_region(STORY_CHAPTER_X_BYTE, STORY_CHAPTER_Y,
                         STORY_CHAPTER_WIDTH_BYTES, STORY_CHAPTER_HEIGHT,
                         story_chapter_mask);
    music_play_chapter();

    for (frame = 1; frame <= FRAMES_ONE_SECOND; ++frame) {
        system_wait_frame();
        palette_apply_scaled(chapter_color, STORY_CHAPTER_ENTRY, 1,
                             frame, FRAMES_ONE_SECOND);
    }
    system_wait_frames(FRAMES_ONE_SECOND * 4u);
    for (frame = 1; frame <= FRAMES_ONE_SECOND; ++frame) {
        system_wait_frame();
        palette_apply_scaled(chapter_color, STORY_CHAPTER_ENTRY, 1,
                             FRAMES_ONE_SECOND - frame, FRAMES_ONE_SECOND);
    }

    video_zero_region(STORY_CHAPTER_X_BYTE, STORY_CHAPTER_Y,
                      STORY_CHAPTER_WIDTH_BYTES, STORY_CHAPTER_HEIGHT);
    palette_apply_scaled(chapter_color, STORY_CHAPTER_ENTRY, 1, 0, 1);
}

static void opening_room(void)
{
    const unsigned char __far *room_palette =
        (const unsigned char __far *)(story_palette + 10);
    unsigned int total = STORY_BG_HEIGHT;
    unsigned int step;
    unsigned int prev_split;

    if (!load_background(STORY_BG_ROOM, bg_a_b, bg_a_r, bg_a_g, bg_a_e)) {
        resource_fatal();
    }
    cur_b = bg_a_b;
    cur_r = bg_a_r;
    cur_g = bg_a_g;
    cur_e = bg_a_e;
    nxt_b = bg_b_b;
    nxt_r = bg_b_r;
    nxt_g = bg_b_g;
    nxt_e = bg_b_e;
    current_bg = STORY_BG_ROOM;
    have_bg = 0;

    palette_apply_scaled((const unsigned char __far *)story_palette,
                         0, 10, 1, 1);
    palette_apply_scaled(room_palette, 10, 5, 1, 1);
    palette_set_entry(15, story_palette[15][0], story_palette[15][1],
                      story_palette[15][2]);

    /*
     * Begin with the frame and its black opening, then reveal only the
     * background rectangle from black.  The frame border is never wiped.
     */
    video_blit_full(story_frame_b, story_frame_r, story_frame_g,
                    story_frame_e);
    video_zero_region(STORY_BG_X_BYTE, STORY_BG_Y,
                      STORY_BG_WIDTH_BYTES, STORY_BG_HEIGHT);

    sfx_play_nes();
    prev_split = total;
    for (step = 1; step <= BG_WIPE_STEPS; ++step) {
        unsigned int split = total - (total * step) / BG_WIPE_STEPS;
        unsigned int height = prev_split - split;

        if (height != 0u) {
            draw_background_band(split, height,
                                 cur_b, cur_r, cur_g, cur_e);
        }
        prev_split = split;
        system_wait_frame();
    }

    have_bg = 1;
    refresh_avatar_base();
}

static void show_avatar(unsigned char effect)
{
    unsigned int step;
    unsigned int total = AVATAR_BG_HEIGHT;
    unsigned int prev_split;

    story_text_clear();
    if (avatar_visible) {
        return;
    }
    avatar_visible = 1;

    if (effect == 0u) {
        redraw_avatar_region();
        return;
    }

    /*
     * The character does not move.  Its rectangle is revealed a strip at a
     * time from the bottom row upward; rows already shown are never touched
     * again.
     */
    prev_split = total;
    for (step = 1; step <= AVATAR_REVEAL_STEPS; ++step) {
        unsigned int split = total - (total * step) / AVATAR_REVEAL_STEPS;
        unsigned int y0 = AVATAR_BG_Y + split;
        unsigned int y1 = AVATAR_BG_Y + prev_split;

        if (y0 < y1) {
            draw_avatar_parts_rect(AVATAR_BG_X_BYTE,
                                   AVATAR_BG_WIDTH_BYTES, y0, y1);
        }
        prev_split = split;
        system_wait_frame();
    }
}

static void hide_avatar(void)
{
    if (!avatar_visible) {
        return;
    }
    story_text_clear();
    avatar_visible = 0;
    restore_avatar_base();
}

static void set_avatar_action(unsigned short action)
{
    AvatarBox box;

    if (avatar_action == action) {
        return;
    }
    if (avatar_visible) {
        avatar_box_clear(&box);
        avatar_box_add_action_diff(&box, avatar_action, action);
        story_text_clear();
        avatar_action = action;
        redraw_avatar_box(&box);
    } else {
        avatar_action = action;
    }
}

static void set_avatar_blush(unsigned char on)
{
    unsigned char next = on ? 1u : 0u;
    AvatarBox box;

    if (avatar_blush == next) {
        return;
    }
    if (avatar_visible) {
        avatar_box_clear(&box);
        avatar_box_add_red(&box, avatar_blush);
        avatar_box_add_red(&box, next);
        story_text_clear();
        avatar_blush = next;
        redraw_avatar_box(&box);
    } else {
        avatar_blush = next;
    }
}

static void change_scene(unsigned short index, unsigned char effect)
{
    unsigned int total = STORY_BG_HEIGHT;
    unsigned int step;

    story_text_clear();
    if (!load_background(index, nxt_b, nxt_r, nxt_g, nxt_e)) {
        resource_fatal();
    }

    if (effect == 1u && have_bg) {
        unsigned int prev_split = total;

        for (step = 1; step <= BG_WIPE_STEPS; ++step) {
            unsigned int split = total - (total * step) / BG_WIPE_STEPS;
            unsigned int height = prev_split - split;

            if (height != 0u) {
                draw_background_band(split, height,
                                     nxt_b, nxt_r, nxt_g, nxt_e);
                if (avatar_visible) {
                    unsigned int y0 = STORY_BG_Y + split;
                    unsigned int y1 = STORY_BG_Y + prev_split;

                    draw_avatar_parts_rect(AVATAR_BG_X_BYTE,
                                           AVATAR_BG_WIDTH_BYTES, y0, y1);
                }
            }
            prev_split = split;
            system_wait_frame();
        }
    } else {
        draw_background_band(0, total, nxt_b, nxt_r, nxt_g, nxt_e);
        if (avatar_visible) {
            unsigned int y0 = STORY_BG_Y;
            unsigned int y1 = STORY_BG_Y + total;

            draw_avatar_parts_rect(AVATAR_BG_X_BYTE,
                                   AVATAR_BG_WIDTH_BYTES, y0, y1);
        }
    }

    swap_background_buffers();
    current_bg = index;
    have_bg = 1;
    refresh_avatar_base();
}

static void story_fade_out(void)
{
    unsigned int frame;

    /* The original story stops the BGM at this point before returning to
     * the title screen. */
    bgm_start_fade();
    for (frame = 1u; frame <= FRAMES_TWO_SECONDS; ++frame) {
        system_wait_frame();
        palette_apply_scaled((const unsigned char __far *)story_palette,
                             0u, 16u, FRAMES_TWO_SECONDS - frame,
                             FRAMES_TWO_SECONDS);
    }
    palette_clear();
}

static unsigned short run_choice(unsigned short choice_index)
{
    const StoryChoice __far *choice;
    const StoryChoiceOption __far *options;
    unsigned int count;
    unsigned int selected = 0;

    choice = &story_choices[choice_index];
    options = &story_choice_options[choice->option_start];
    count = choice->option_count;

    story_text_clear();
    video_save_region(STORY_CHOICE_X_BYTE, STORY_CHOICE_Y,
                      STORY_CHOICE_WIDTH_BYTES, STORY_CHOICE_HEIGHT,
                      choice_save_b, choice_save_r,
                      choice_save_g, choice_save_e);

    draw_sprite_full(&story_choice_sprite);
    if (count >= 1u) {
        story_text_draw_centered(STORY_CHOICE_SLOT1_X0, STORY_CHOICE_SLOT1_Y0,
                                 STORY_CHOICE_SLOT1_X1, STORY_CHOICE_SLOT1_Y1,
                                 text_at(options[0].text_start),
                                 options[0].text_length);
    }
    if (count >= 2u) {
        story_text_draw_centered(STORY_CHOICE_SLOT2_X0, STORY_CHOICE_SLOT2_Y0,
                                 STORY_CHOICE_SLOT2_X1, STORY_CHOICE_SLOT2_Y1,
                                 text_at(options[1].text_start),
                                 options[1].text_length);
    }

    system_flush_keys();
    for (;;) {
        unsigned char ascii;
        unsigned char scan;

        system_wait_frame();
        if (!system_take_key(&ascii, &scan)) {
            continue;
        }
        if (count == 1u) {
            selected = 0;
            break;
        }
        if (ascii >= '1' && ascii <= '3') {
            unsigned int pick = (unsigned int)(ascii - '1');

            if (pick < count) {
                selected = pick;
                break;
            }
        }
        if (ascii == 0x0Du || ascii == ' ') {
            selected = 0;
            break;
        }
    }

    video_restore_region(STORY_CHOICE_X_BYTE, STORY_CHOICE_Y,
                         STORY_CHOICE_WIDTH_BYTES, STORY_CHOICE_HEIGHT,
                         choice_save_b, choice_save_r,
                         choice_save_g, choice_save_e);
    return options[selected].target;
}

void story_vm_init(void)
{
    story_text_init();
}

void story_vm_run(void)
{
    unsigned short pc = 0;

    story_text_reset();
    name_start = 0;
    name_len = 0;
    avatar_visible = 0;
    avatar_action = 2;
    avatar_blush = 0;
    current_bg = 0;
    have_bg = 0;
    cur_b = cur_r = cur_g = cur_e = NULL;
    nxt_b = nxt_r = nxt_g = nxt_e = NULL;

    resource_file = fopen(BG_RESOURCE_NAME, "rb");
    if (!resource_file) {
        resource_fatal();
    }

    for (;;) {
        const StoryCommand __far *cmd = &story_commands[pc];

        switch (cmd->op) {
        case STORY_OP_END:
            story_fade_out();
            story_text_clear();
            fclose(resource_file);
            resource_file = NULL;
            return;

        case STORY_OP_FRAME:
            opening_frame();
            break;

        case STORY_OP_LOGO:
            opening_logo();
            break;

        case STORY_OP_WAIT:
            system_wait_frames(cmd->a);
            break;

        case STORY_OP_CHAPTER:
            opening_chapter();
            break;

        case STORY_OP_ROOM:
            opening_room();
            break;

        case STORY_OP_SCENE:
            change_scene(cmd->a, cmd->arg);
            break;

        case STORY_OP_SHOW_AVATAR:
            show_avatar(cmd->arg);
            break;

        case STORY_OP_HIDE_AVATAR:
            hide_avatar();
            break;

        case STORY_OP_AVATAR_ACTION:
            set_avatar_action(cmd->a);
            break;

        case STORY_OP_AVATAR_BLUSH:
            set_avatar_blush(cmd->arg);
            break;

        case STORY_OP_NAME:
            name_start = cmd->a;
            name_len = cmd->b;
            break;

        case STORY_OP_SAY:
            story_text_play(name_len ? text_at(name_start) : NULL, name_len,
                            text_at(cmd->a), cmd->b);
            break;

        case STORY_OP_CHOICE:
            pc = run_choice(cmd->a);
            continue;

        case STORY_OP_JUMP:
            pc = cmd->a;
            continue;

        case STORY_OP_PLAY_BGM:
            if (cmd->a == STORY_BGM_OJOSAMA_DAILY_LIFE) {
                bgm_start_song(BGM_SONG_OJOSAMA);
            } else if (cmd->a == STORY_BGM_HOTARU_MB02) {
                bgm_start_song(BGM_SONG_MB02);
            } else if (cmd->a == STORY_BGM_HOTARU_MB01) {
                bgm_start_song(BGM_SONG_TITLE);
            }
            break;

        case STORY_OP_STOP_BGM:
            bgm_start_fade();
            break;

        case STORY_OP_PLAY_SE:
            sfx_play_story_se(cmd->a);
            break;

        case STORY_OP_STOP_SE:
            sfx_stop();
            break;

        default:
            break;
        }
        ++pc;
    }
}
