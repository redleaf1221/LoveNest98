#ifndef SFX_H
#define SFX_H

/* Initialise the YM2608 SSG channels and the 86-PCM story sample engine. */
void sfx_init(void);

/* Start the GB-style ascending "item" jingle (SSG channel A). */
void sfx_play_gb(void);

/* Start the NES-style pitch-sweep effect (SSG channels A + B). */
void sfx_play_nes(void);

/* Advance the SFX sequencers by one 10 ms audio tick. */
void sfx_tick(void);

/* Play the narration typewriter "滴" click (all three SSG channels). */
void sfx_play_click(void);

/* Play the synthesized girl-voice syllable for Aoi's typewriter. */
void sfx_play_voice(void);

/* Dispatch a story `play sound` ID (NES on SSG, the rest on 86-PCM). */
void sfx_play_story_se(unsigned char id);

/* Stop all SSG and PCM story sound effects immediately. */
void sfx_stop(void);

#endif /* SFX_H */
