#ifndef STORY_DATA_H
#define STORY_DATA_H

#define STORY_SCREEN_WIDTH        640
#define STORY_SCREEN_HEIGHT       400
#define STORY_FRAME_PLANE_BYTES   32000

typedef struct {
    const unsigned char __far *b;
    const unsigned char __far *r;
    const unsigned char __far *g;
    const unsigned char __far *e;
    const unsigned char __far *mask;
    unsigned short x_byte;
    unsigned short y;
    unsigned short width_bytes;
    unsigned short height;
} StorySprite;

typedef struct {
    const unsigned char __far *b;
    const unsigned char __far *r;
    const unsigned char __far *g;
    const unsigned char __far *e;
    unsigned short x_byte;
    unsigned short y;
    unsigned short width_bytes;
    unsigned short height;
} StoryBackground;

#define STORY_BG_COUNT            8
#define STORY_BG_ROOM             0
#define STORY_BG_XM               1
#define STORY_BG_MK               2
#define STORY_BG_ZL               3
#define STORY_BG_LITANG           4
#define STORY_BG_MK2              5
#define STORY_BG_XM1              6
#define STORY_BG_QZ1              7
#define STORY_BG_BLACK            0xFF
#define STORY_BG_X_BYTE           18
#define STORY_BG_Y                14
#define STORY_BG_WIDTH_BYTES      44
#define STORY_BG_HEIGHT           294
#define STORY_BG_PLANE_BYTES      12936
#define STORY_BG_IMAGE_BYTES      51744
#define STORY_OPENING_TOP         14
#define STORY_OPENING_BOTTOM      308

extern const unsigned char __far story_frame_b[STORY_FRAME_PLANE_BYTES];
extern const unsigned char __far story_frame_r[STORY_FRAME_PLANE_BYTES];
extern const unsigned char __far story_frame_g[STORY_FRAME_PLANE_BYTES];
extern const unsigned char __far story_frame_e[STORY_FRAME_PLANE_BYTES];

extern const unsigned char __far story_palette[16][3];
extern const unsigned char __far story_logo_palette[4][3];
extern const unsigned char __far story_chapter_color[3];

#define STORY_LOGO_ENTRY_FIRST    10
#define STORY_CHAPTER_ENTRY       15

#define STORY_LOGO_X_BYTE         29
#define STORY_LOGO_Y              88
#define STORY_LOGO_WIDTH_BYTES    21
#define STORY_LOGO_HEIGHT         108
#define STORY_LOGO_PLANE_BYTES    2268
extern const unsigned char __far story_logo_b[STORY_LOGO_PLANE_BYTES];
extern const unsigned char __far story_logo_r[STORY_LOGO_PLANE_BYTES];
extern const unsigned char __far story_logo_g[STORY_LOGO_PLANE_BYTES];
extern const unsigned char __far story_logo_e[STORY_LOGO_PLANE_BYTES];

#define STORY_CHAPTER_X_BYTE      30
#define STORY_CHAPTER_Y           109
#define STORY_CHAPTER_WIDTH_BYTES 20
#define STORY_CHAPTER_HEIGHT      54
#define STORY_CHAPTER_PLANE_BYTES 1080
extern const unsigned char __far story_chapter_mask[STORY_CHAPTER_PLANE_BYTES];

/* Choice box and option text rectangles (final screen pixels). */
extern const StorySprite __far story_choice_sprite;
#define STORY_CHOICE_POS_X        518
#define STORY_CHOICE_POS_Y        114
#define STORY_CHOICE_X_BYTE       65
#define STORY_CHOICE_Y            118
#define STORY_CHOICE_WIDTH_BYTES  15
#define STORY_CHOICE_HEIGHT       190
#define STORY_CHOICE_SLOT1_X0     557
#define STORY_CHOICE_SLOT1_Y0     174
#define STORY_CHOICE_SLOT1_X1     604
#define STORY_CHOICE_SLOT1_Y1     231
#define STORY_CHOICE_SLOT2_X0     557
#define STORY_CHOICE_SLOT2_Y0     238
#define STORY_CHOICE_SLOT2_X1     604
#define STORY_CHOICE_SLOT2_Y1     295

#define STORY_SKIP_WIDTH          7
#define STORY_SKIP_HEIGHT         7
#define STORY_SKIP_WIDTH_BYTES    1
extern const unsigned char __far story_skip_mask[STORY_SKIP_WIDTH_BYTES * STORY_SKIP_HEIGHT];

#endif /* STORY_DATA_H */
