#include "bgm.h"
#include "music.h"

void music_play_logo(void)
{
    bgm_start_song(BGM_SONG_LOGO);
}

void music_play_chapter(void)
{
    bgm_start_song(BGM_SONG_CHAPTER);
}
