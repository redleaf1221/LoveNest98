#ifndef TYPEWRITER_H
#define TYPEWRITER_H

/* Text tokens understood by the typewriter (JIS codes are 0x2121..0x7E7E). */
#define TW_TOKEN_NEWLINE 0xFFFEu
#define TW_TOKEN_WAIT    0xFFFFu

/*
 * Set up a text box and save the background under it.  Glyphs are 16x16
 * full-width JIS characters read through the PC-98 BIOS font routine.
 */
void typewriter_begin(const unsigned short *text, unsigned int length,
                      unsigned int x, unsigned int y,
                      unsigned int columns, unsigned int lines);

/* Start scheduling characters at 50 ms intervals. */
void typewriter_start(void);

/* Service the typewriter from the main loop. */
void typewriter_update(void);

int typewriter_waiting(void);
int typewriter_finished(void);

/* Continue after a WAIT token (or a page break); waits for the next click. */
void typewriter_resume(void);

#endif /* TYPEWRITER_H */
