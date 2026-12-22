#ifndef SYSTEM_H
#define SYSTEM_H

/*
 * Shared runtime services: audio timer pumping, keyboard edges and VSync
 * frame counting.  Scenes call system_wait_frame() (or loop on
 * system_service()) and never need to touch the BIOS or sound timer.
 */

void system_init(void);
void system_service(void);

/* Wait for the next VSync edge while continuing to service audio/input. */
void system_wait_frame(void);
void system_wait_frames(unsigned int frames);

/* Total 10 ms audio ticks serviced since bgm_start(). */
unsigned long system_audio_ticks(void);

/* Consume the single pending key event, if any. */
int system_take_key(unsigned char *ascii, unsigned char *scan);

/* Discard pending keys so a click made during a fade cannot skip text. */
void system_flush_keys(void);

#endif /* SYSTEM_H */
