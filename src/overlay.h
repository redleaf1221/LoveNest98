#ifndef OVERLAY_H
#define OVERLAY_H

/* Load the font, preserve the background under the prompt and draw it. */
void overlay_init(void);

/*
 * Redraw "~PRESS ANY BUTTON~" with the given opacity.
 * opacity_q8 is 0..256 (0.0 .. 1.0).  No true alpha is available in the
 * 16-color PC-98 graphics mode, so opacity is rendered with a 16x16 ordered
 * dither and the white palette index.
 */
void overlay_set_opacity(unsigned int opacity_q8);

#endif /* OVERLAY_H */
