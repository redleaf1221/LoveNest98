#ifndef VIDEO_H
#define VIDEO_H

#define VIDEO_WIDTH       640u
#define VIDEO_HEIGHT      400u
#define VIDEO_ROW_BYTES   (VIDEO_WIDTH / 8u)
#define VIDEO_PLANE_BYTES (VIDEO_ROW_BYTES * VIDEO_HEIGHT)

/* Set up the 640x400 16-color graphics mode with the display left off. */
void video_begin_graphics(void);
void video_display_on(void);

/* Restore the default analog/digital palettes and the text screen. */
void video_end(void);

void video_clear(void);

/* Plane order: 0=B, 1=R, 2=G, 3=E. */
unsigned char __far *video_plane(unsigned char plane);

/* Copy four full-screen planes into VRAM. */
void video_blit_full(const unsigned char __far *b,
                     const unsigned char __far *r,
                     const unsigned char __far *g,
                     const unsigned char __far *e);

/*
 * Byte-aligned rectangular plane operations.  Source arrays are row-major
 * with exactly width_bytes bytes per row for each plane.
 */
void video_write_region(unsigned int x_byte, unsigned int y,
                        unsigned int width_bytes, unsigned int height,
                        const unsigned char __far *b,
                        const unsigned char __far *r,
                        const unsigned char __far *g,
                        const unsigned char __far *e);

void video_or_region(unsigned int x_byte, unsigned int y,
                     unsigned int width_bytes, unsigned int height,
                     const unsigned char __far *b,
                     const unsigned char __far *r,
                     const unsigned char __far *g,
                     const unsigned char __far *e);

void video_zero_region(unsigned int x_byte, unsigned int y,
                       unsigned int width_bytes, unsigned int height);

void video_save_region(unsigned int x_byte, unsigned int y,
                       unsigned int width_bytes, unsigned int height,
                       unsigned char __far *b, unsigned char __far *r,
                       unsigned char __far *g, unsigned char __far *e);

void video_restore_region(unsigned int x_byte, unsigned int y,
                          unsigned int width_bytes, unsigned int height,
                          const unsigned char __far *b,
                          const unsigned char __far *r,
                          const unsigned char __far *g,
                          const unsigned char __far *e);

/* OR one 1bpp mask into all four planes (used for index-15 text pixels). */
void video_or_mask_region(unsigned int x_byte, unsigned int y,
                          unsigned int width_bytes, unsigned int height,
                          const unsigned char __far *mask);

#endif /* VIDEO_H */
