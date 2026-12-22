#ifndef BGM_H
#define BGM_H

/*
 * Song IDs.  The order must match the bgm_songs[] table generated into
 * src/bgm_data.h by tools/midi_to_bgm.py.
 */
#define BGM_SONG_TITLE        0u
#define BGM_SONG_OJOSAMA      1u
#define BGM_SONG_MB02         2u
#define BGM_SONG_LOGO         3u
#define BGM_SONG_CHAPTER      4u
#define BGM_SONG_COUNT        5u

/* Initialise the FM voices / SSG SFX and start the looping title BGM. */
void bgm_start(void);

/* Service the 10 ms audio tick (BGM scheduler, fade and SFX). */
void bgm_service(void);

/* Number of 10 ms audio ticks serviced since bgm_start(). */
unsigned long bgm_audio_ticks(void);

/*
 * Start a song inside an already-running story.  The interval timer and SSG
 * sound-effect sequencer are left alone; only the FM voices are replaced.
 */
void bgm_start_song(unsigned char song);

/* Start/restart the title BGM inside the story; keeps timer and SFX alive. */
void bgm_start_music(void);

/* Start the one-second BGM fade-out. */
void bgm_start_fade(void);

/* Cancel the interval timer and silence all FM/SSG channels. */
void bgm_stop(void);

#endif /* BGM_H */
