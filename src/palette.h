#ifndef PALETTE_H
#define PALETTE_H

/*
 * PC-98 16-color analog palette helpers.
 * Palette entries are { G, R, B } with 4-bit components.
 */

void palette_set_entry(unsigned char index,
                       unsigned char g, unsigned char r, unsigned char b);

/*
 * Write palette entries first .. first+count-1 from `count` base colors.
 * level is 0..total and scales each component linearly toward black:
 * level == total gives the base colors, level == 0 gives black.
 */
void palette_apply_scaled(const unsigned char __far *base,
                          unsigned char first, unsigned char count,
                          unsigned int level, unsigned int total);

void palette_clear(void);

#endif /* PALETTE_H */
