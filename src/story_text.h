#ifndef STORY_TEXT_H
#define STORY_TEXT_H

/*
 * Story text overlay: name line, 12px body text, typewriter timing, text tags,
 * skip/heart prompt and the 3-line page break.  The base scene is restored
 * from a saved screen rectangle whenever text is cleared for a new line.
 */

void story_text_init(void);

/* Forget any text currently owned by the overlay without touching VRAM. */
void story_text_reset(void);

/* Restore the screen under the current text box, if visible. */
void story_text_clear(void);

/*
 * Clear the previous text, draw the current name line and type `body` from the
 * expanded token stream.  `name_len == 0` means narration and plays the
 * per-character click; named dialogue (Aoi) plays the synthesized girl-voice
 * syllable instead.  Returns after the final line and leaves the full text
 * on screen.
 */
void story_text_play(const unsigned short __far *name, unsigned int name_len,
                     const unsigned short __far *body, unsigned int body_len);

/* Draw a menu label centered in a screen rectangle (no wrapping). */
void story_text_draw_centered(unsigned int x0, unsigned int y0,
                              unsigned int x1, unsigned int y1,
                              const unsigned short __far *text,
                              unsigned int length);

#endif /* STORY_TEXT_H */
