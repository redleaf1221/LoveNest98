/*
 * GB-style item jingle generated from GB-Action01-09(Item).mid
 * by tools/midi_to_gb_sfx.py.  Do not edit by hand.
 *
 * Leading silence trimmed; times quantized to 10 ms ticks.
 * YM2608 SSG square-wave tone periods: period = 3993600 / (32 * frequency).
 * Event kind: 0 = note off, 1 = note on.
 */

#ifndef GB_SFX_DATA_H
#define GB_SFX_DATA_H

#define GB_SFX_EVENT_COUNT 12
#define GB_SFX_LAST_TICK   50

typedef struct {
    unsigned short time;
    unsigned char kind;
    unsigned short period;
    unsigned char midi_note;
} GbSfxEvent;

static const GbSfxEvent gb_sfx_events[GB_SFX_EVENT_COUNT] = {
    {   0, 1,  159,  79 },
    {   6, 0,    0,  79 },
    {   6, 1,  119,  84 },
    {  13, 0,    0,  84 },
    {  13, 1,   95,  88 },
    {  19, 0,    0,  88 },
    {  19, 1,   80,  91 },
    {  25, 0,    0,  91 },
    {  25, 1,   60,  96 },
    {  31, 0,    0,  96 },
    {  31, 1,   47, 100 },
    {  50, 0,    0, 100 },
};

#endif /* GB_SFX_DATA_H */
