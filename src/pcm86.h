#ifndef PCM86_H
#define PCM86_H

/*
 * Story sound effects sampled on the PC-9801-86 86-PCM FIFO.
 *
 * The effects and the synthesized Aoi voice blips live in LOVENEST.SND.
 * pcm86.c streams two effects at a time, mixes the voice blips into the
 * same output and writes 8-bit stereo frames to the 86-PCM FIFO every audio
 * tick.  BGM and the SSG effects are independent of this module.
 */

/* Sample IDs; this order matches tools/build_sfx_samples.py. */
#define PCM_SAMPLE_CLOCK_BELL    0u
#define PCM_SAMPLE_SWITCH1       1u
#define PCM_SAMPLE_WALK          2u
#define PCM_SAMPLE_WALK2         3u
#define PCM_SAMPLE_CHURCH_BELL   4u

/* Reset the PCM engine, load the voice blip table and configure the FIFO. */
void pcm86_init(void);

/* Advance streaming/mixing by one 10 ms audio tick. */
void pcm86_service(void);

/* Start a one-shot story sound effect. */
void pcm86_play_sample(unsigned char sample_id);

/* Trigger the single synthesized girl-voice typewriter syllable. */
void pcm86_play_voice(void);

/* Stop both effect streams, the voice blip and the PCM FIFO immediately. */
void pcm86_stop_all(void);

#endif /* PCM86_H */
