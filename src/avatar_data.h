#ifndef AVATAR_DATA_H
#define AVATAR_DATA_H

#include "story_data.h"

#define AVATAR_CATEGORY_COUNT     6
#define AVATAR_SPRITE_COUNT       45
#define AVATAR_ACTION_COUNT       17
#define AVATAR_KIRA_ACTION_COUNT  10
#define AVATAR_SPRITE_BODY        1
#define AVATAR_SPRITE_ARM         2
#define AVATAR_TALK_FIRST         36
#define AVATAR_TALK_COUNT         3
#define AVATAR_KIRA_FIRST         39
#define AVATAR_KIRA_COUNT         5
#define AVATAR_SPRITE_RED         44
#define AVATAR_BG_X_BYTE          26
#define AVATAR_BG_Y               13
#define AVATAR_BG_WIDTH_BYTES     27
#define AVATAR_BG_HEIGHT          337

typedef struct {
    unsigned short action;
    unsigned short parts[AVATAR_CATEGORY_COUNT];
} AvatarAction;

extern const StorySprite __far avatar_sprites[AVATAR_SPRITE_COUNT];
extern const AvatarAction __far avatar_actions[AVATAR_ACTION_COUNT];
extern const unsigned short __far avatar_kira_actions[AVATAR_KIRA_ACTION_COUNT];

#endif /* AVATAR_DATA_H */
