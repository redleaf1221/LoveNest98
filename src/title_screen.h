/* Generated from title_screen.png by tools/png_to_pc98.py. Do not edit. */
#ifndef TITLE_SCREEN_H
#define TITLE_SCREEN_H

#define TITLE_WIDTH       400
#define TITLE_HEIGHT      250
#define TITLE_ROW_BYTES   50
#define TITLE_PLANE_BYTES 12500

/* Each plane is 1bpp, MSB = leftmost pixel, rows top to bottom. */
extern const unsigned char __far title_plane_b[TITLE_PLANE_BYTES];
extern const unsigned char __far title_plane_r[TITLE_PLANE_BYTES];
extern const unsigned char __far title_plane_g[TITLE_PLANE_BYTES];
extern const unsigned char __far title_plane_e[TITLE_PLANE_BYTES];

/* PC-98 analog palette, quantized to 4 bits per component: { G, R, B }. */
extern const unsigned char __far title_palette[16][3];

#endif /* TITLE_SCREEN_H */
