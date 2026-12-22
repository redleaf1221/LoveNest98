/*
 * Audio engine for the title/story music and cues on the YM2608 (OPNA).
 *
 * The midi_to_bgm.py converter has already turned the MIDI files into flat
 * lists of quantized note events (src/bgm_data.h).  Each note carries the
 * FM patch chosen from its MIDI channel's GM program.  Runtime code:
 *   - programs the six 4-operator FM channels (channels 0-2 in register
 *     bank 0; channels 3-5 in OPNA register bank 1 at ports 0x18C/0x18E);
 *   - advances one event list per 10 ms tick;
 *   - fades the BGM out over 100 ticks (1 second) when requested;
 *   - keeps the SSG sound-effect sequencer on the same 10 ms timebase.
 *
 * The title music-box is patch 0 and keeps its original additive voice.  The
 * other patches are compact 4-operator approximations of the MIDI's GM
 * instruments (piano, marimba, square lead, saw lead, synth bass, FX 8).
 */

#include <conio.h>
#include <dos.h>
#include <i86.h>

#include "bgm.h"
#include "bgm_data.h"
#include "sfx.h"

#define OPNA_ADDR_PORT        0x188u
#define OPNA_DATA_PORT        0x18Au
#define OPNA_EXT_ADDR_PORT    0x18Cu
#define OPNA_EXT_DATA_PORT    0x18Eu
#define SOUND_BOARD_ID_PORT   0xA460u

#define FM_VOICE_COUNT        6u
#define FM_CHANNELS_PER_BANK  3u
#define FM_OP_COUNT           4u

#define EVENT_OFF             0u
#define EVENT_ON              1u

#define BGM_FADE_TICKS        100u   /* 100 * 10 ms = 1 second */

/*
 * Patch IDs shared with tools/midi_to_bgm.py.  Keep this order identical to
 * the patch table below.
 */
#define BGM_PATCH_MUSICBOX    0u
#define BGM_PATCH_PIANO       1u
#define BGM_PATCH_MARIMBA     2u
#define BGM_PATCH_SQUARE      3u
#define BGM_PATCH_SAW         4u
#define BGM_PATCH_BASS        5u
#define BGM_PATCH_FX8         6u
#define BGM_PATCH_COUNT       7u

/*
 * One 4-operator FM patch.  Operator arrays are in the conventional
 * OP1..OP4 order.  On OPN/OPNA the register offsets for OP1..OP4 are
 * 0x00, 0x08, 0x04, 0x0C (the hardware slot order is S1, S3, S2, S4).
 */
typedef struct {
    unsigned char algorithm;
    unsigned char feedback;
    unsigned char dt_mul[FM_OP_COUNT];
    unsigned char tl[FM_OP_COUNT];
    unsigned char ar[FM_OP_COUNT];
    unsigned char dr[FM_OP_COUNT];
    unsigned char sr[FM_OP_COUNT];
    unsigned char sl_rr[FM_OP_COUNT];
} FmPatch;

static const unsigned char fm_op_offset[FM_OP_COUNT] = {
    0x00, 0x08, 0x04, 0x0C
};

static const FmPatch fm_patches[BGM_PATCH_COUNT] = {
    /*
     * 0: Music box (title BGM / Hotaru_No_Hikari-MB01).
     *    Algorithm 7, four carriers adding 1x..4x partials.  Upper partials
     *    start quieter and decay faster, leaving the fundamental to ring.
     */
    {
        7, 0,
        { 0x01, 0x02, 0x03, 0x04 },
        { 8, 20, 28, 38 },
        { 0x1F, 0x1F, 0x1F, 0x1F },
        { 13, 14, 15, 16 },
        { 0, 0, 0, 0 },
        { 0xF6, 0xF7, 0xF7, 0xF8 }
    },
    /*
     * 1: GM 0 Acoustic Grand Piano.
     *    Algorithm 5: OP1 (feedback) modulates three carriers at 1x, 2x and
     *    4x.  The fundamental has the slowest decay; the upper carriers and
     *    the modulator provide the hammer attack.
     */
    {
        5, 4,
        { 0x01, 0x01, 0x02, 0x04 },
        { 24, 0, 18, 26 },
        { 0x1F, 0x1F, 0x1F, 0x1F },
        { 14, 8, 12, 16 },
        { 0, 0, 0, 0 },
        { 0xF6, 0xF6, 0xF7, 0xF8 }
    },
    /*
     * 2: GM 12 Marimba.
     *    Algorithm 5 with 1x, 4x and 10x carriers gives the hollow wooden
     *    mallet tone; every carrier has a percussive decay.
     */
    {
        5, 3,
        { 0x01, 0x01, 0x04, 0x0A },
        { 22, 0, 16, 30 },
        { 0x1F, 0x1F, 0x1F, 0x1F },
        { 18, 10, 16, 24 },
        { 0, 0, 0, 0 },
        { 0xF8, 0xF8, 0xF8, 0xF8 }
    },
    /*
     * 3: GM 80 Lead 1 (square).
     *    Algorithm 7 additive square: odd harmonics 1, 3, 5 and 7 with
     *    amplitudes falling as 1/n (TL 16, 22, 26).
     */
    {
        7, 0,
        { 0x01, 0x03, 0x05, 0x07 },
        { 0, 16, 22, 26 },
        { 0x1F, 0x1F, 0x1F, 0x1F },
        { 0, 0, 0, 0 },
        { 0, 0, 0, 0 },
        { 0x04, 0x04, 0x04, 0x04 }
    },
    /*
     * 4: GM 81 Lead 2 (sawtooth).
     *    Algorithm 7 additive saw: harmonics 1, 2, 3 and 4 with TL
     *    0, 8, 13 and 16 (about 1/n amplitude).
     */
    {
        7, 0,
        { 0x01, 0x02, 0x03, 0x04 },
        { 0, 8, 13, 16 },
        { 0x1F, 0x1F, 0x1F, 0x1F },
        { 0, 0, 0, 0 },
        { 0, 0, 0, 0 },
        { 0x04, 0x04, 0x04, 0x04 }
    },
    /*
     * 5: GM synth bass (the MIDI file uses program 39).
     *    A bright additive saw with a little OP1 feedback for bite.
     */
    {
        7, 3,
        { 0x01, 0x02, 0x03, 0x04 },
        { 0, 10, 14, 18 },
        { 0x1F, 0x1F, 0x1F, 0x1F },
        { 0, 0, 0, 0 },
        { 0, 0, 0, 0 },
        { 0x04, 0x04, 0x04, 0x04 }
    },
    /*
     * 6: GM 98 FX 8 (sci-fi).
     *    Algorithm 5 with inharmonic 7x and 11x carriers gives a short
     *    metallic shimmer rather than a pitched lead.
     */
    {
        5, 4,
        { 0x01, 0x01, 0x07, 0x0B },
        { 22, 0, 18, 26 },
        { 0x1F, 0x1F, 0x1F, 0x1F },
        { 15, 11, 17, 21 },
        { 0, 0, 0, 0 },
        { 0xF8, 0xF8, 0xF8, 0xF8 }
    }
};

/*
 * One-second fade-out curve.  Each entry is an FM total-level attenuation
 * (0.75 dB per step) for a linear amplitude ramp to zero:
 *   attenuation = round(-20 * log10(1 - tick / 100) / 0.75)
 * Step 100 is not in the table; the BGM is silenced there.
 */
static const unsigned char fade_tl_table[BGM_FADE_TICKS] = {
      0,   0,   0,   0,   0,   1,   1,   1,   1,   1,
      1,   1,   1,   2,   2,   2,   2,   2,   2,   2,
      3,   3,   3,   3,   3,   3,   3,   4,   4,   4,
      4,   4,   4,   5,   5,   5,   5,   5,   6,   6,
      6,   6,   6,   7,   7,   7,   7,   7,   8,   8,
      8,   8,   9,   9,   9,   9,  10,  10,  10,  10,
     11,  11,  11,  12,  12,  12,  12,  13,  13,  14,
     14,  14,  15,  15,  16,  16,  17,  17,  18,  18,
     19,  19,  20,  21,  21,  22,  23,  24,  25,  26,
     27,  28,  29,  31,  33,  35,  37,  41,  45,  53
};

static volatile unsigned char timer_fired;
static unsigned long audio_tick_count;

static unsigned char bgm_running;
static unsigned char bgm_ended;
static unsigned char bgm_fading;
static unsigned short bgm_tick_counter;
static unsigned short bgm_event_index;
static unsigned short bgm_fade_step;
static unsigned char bgm_fade_tl;
static unsigned char voice_tl_add[FM_VOICE_COUNT];
static unsigned char voice_patch[FM_VOICE_COUNT];

static const BgmEvent __far *song_events;
static unsigned int song_event_count;
static unsigned char song_loop;

static void __interrupt __far timer_isr(void)
{
    timer_fired = 1;
}

static void fm_write_bank(unsigned char bank,
                          unsigned char reg, unsigned char value)
{
    unsigned short addr_port = bank ? OPNA_EXT_ADDR_PORT : OPNA_ADDR_PORT;
    unsigned short data_port = bank ? OPNA_EXT_DATA_PORT : OPNA_DATA_PORT;

    while (inp(addr_port) & 0x80u) {
    }
    outp(addr_port, reg);

    while (inp(addr_port) & 0x80u) {
    }
    outp(data_port, value);
}

static void fm_write_bank0(unsigned char reg, unsigned char value)
{
    fm_write_bank(0u, reg, value);
}

static void fm_write_voice(unsigned char voice,
                           unsigned char reg, unsigned char value)
{
    unsigned char bank = (voice >= FM_CHANNELS_PER_BANK) ? 1u : 0u;

    fm_write_bank(bank, reg, value);
}

static unsigned char fm_voice_channel_bits(unsigned char voice)
{
    if (voice < FM_CHANNELS_PER_BANK) {
        return voice;
    }
    return (unsigned char)(0x04u | (voice - FM_CHANNELS_PER_BANK));
}

static void fm_key_off(unsigned char voice)
{
    fm_write_bank0(0x28u, fm_voice_channel_bits(voice));
}

static void fm_key_on(unsigned char voice)
{
    fm_write_bank0(0x28u,
                   (unsigned char)(0xF0u | fm_voice_channel_bits(voice)));
}

/*
 * Programme one voice with a patch.  TL is written separately so that the
 * current fade attenuation and per-note polyphony attenuation are included.
 */
static void fm_program_voice(unsigned char voice, unsigned char patch_id)
{
    const FmPatch __far *patch = &fm_patches[patch_id];
    unsigned char channel =
        (unsigned char)(voice % FM_CHANNELS_PER_BANK);
    unsigned int op;

    for (op = 0; op < FM_OP_COUNT; ++op) {
        unsigned char offset =
            (unsigned char)(fm_op_offset[op] + channel);

        fm_write_voice(voice, (unsigned char)(0x30u + offset),
                       patch->dt_mul[op]);
        fm_write_voice(voice, (unsigned char)(0x50u + offset),
                       patch->ar[op]);
        fm_write_voice(voice, (unsigned char)(0x60u + offset),
                       patch->dr[op]);
        fm_write_voice(voice, (unsigned char)(0x70u + offset),
                       patch->sr[op]);
        fm_write_voice(voice, (unsigned char)(0x80u + offset),
                       patch->sl_rr[op]);
        fm_write_voice(voice, (unsigned char)(0x90u + offset), 0x00u);
    }

    fm_write_voice(voice, (unsigned char)(0xB0u + channel),
                   (unsigned char)((patch->feedback << 3) |
                                  patch->algorithm));
}

static void fm_update_voice_tl(unsigned char voice)
{
    unsigned char patch_id = voice_patch[voice];
    const FmPatch __far *patch;
    unsigned char channel;
    unsigned int op;

    if (patch_id >= BGM_PATCH_COUNT) {
        return;
    }
    patch = &fm_patches[patch_id];
    channel = (unsigned char)(voice % FM_CHANNELS_PER_BANK);

    for (op = 0; op < FM_OP_COUNT; ++op) {
        unsigned int tl = (unsigned int)patch->tl[op] +
                          (unsigned int)voice_tl_add[voice] +
                          (unsigned int)bgm_fade_tl;
        unsigned char offset =
            (unsigned char)(fm_op_offset[op] + channel);

        if (tl > 0x7Fu) {
            tl = 0x7Fu;
        }
        fm_write_voice(voice, (unsigned char)(0x40u + offset),
                       (unsigned char)tl);
    }
}

static void fm_set_frequency(unsigned char voice,
                             unsigned char block, unsigned short fnum)
{
    unsigned char channel =
        (unsigned char)(voice % FM_CHANNELS_PER_BANK);

    fm_write_voice(voice, (unsigned char)(0xA4u + channel),
                   (unsigned char)((block << 3) |
                                  ((fnum >> 8) & 0x07u)));
    fm_write_voice(voice, (unsigned char)(0xA0u + channel),
                   (unsigned char)(fnum & 0xFFu));
}

static void fm_note_on(unsigned char voice, unsigned char patch_id,
                       unsigned char block, unsigned short fnum,
                       unsigned char tl_add)
{
    voice_tl_add[voice] = tl_add;

    fm_key_off(voice);

    if (patch_id < BGM_PATCH_COUNT && voice_patch[voice] != patch_id) {
        fm_program_voice(voice, patch_id);
        voice_patch[voice] = patch_id;
    }

    fm_update_voice_tl(voice);
    fm_set_frequency(voice, block, fnum);
    fm_key_on(voice);
}

static void fm_silence(void)
{
    unsigned int voice;
    unsigned int op;

    for (voice = 0; voice < FM_VOICE_COUNT; ++voice) {
        unsigned char channel =
            (unsigned char)(voice % FM_CHANNELS_PER_BANK);

        fm_key_off((unsigned char)voice);
        for (op = 0; op < FM_OP_COUNT; ++op) {
            unsigned char offset =
                (unsigned char)(fm_op_offset[op] + channel);

            fm_write_voice((unsigned char)voice,
                           (unsigned char)(0x40u + offset), 0x7Fu);
        }
    }
}

/*
 * PC-9801-86 board register 0xA460 bit 0 gates the OPNA upper register bank
 * (ports 0x18C/0x18E) and switches the OPNA to six FM channels.  Bit 1
 * mutes FM output.  Preserve the other bits (board ID / DIP switches) and
 * enable the bank before touching channels 3-5.
 */
static void sound_board_enable_extended(void)
{
    unsigned char value = inp(SOUND_BOARD_ID_PORT);

    value = (unsigned char)((value | 0x01u) & 0xFDu);
    outp(SOUND_BOARD_ID_PORT, value);
}

/*
 * Reset the FM section.  The board-level extended-bank enable must come
 * first.  Register 0x29 bit 7 also enables six-channel OPNA mode; its low
 * five bits mask OPNA IRQs, because this program uses the PC-98 interval
 * timer instead of the chip's own timer interrupt.
 */
static void fm_reset(void)
{
    unsigned int voice;
    unsigned int op;

    sound_board_enable_extended();

    fm_write_bank0(0x27u, 0x00u);   /* stop OPNA timers, normal ch3 mode */
    fm_write_bank0(0x22u, 0x00u);   /* LFO off */
    fm_write_bank0(0x29u, 0x80u);   /* 6 FM channels, OPNA IRQs masked */

    for (voice = 0; voice < FM_VOICE_COUNT; ++voice) {
        unsigned char channel =
            (unsigned char)(voice % FM_CHANNELS_PER_BANK);

        fm_key_off((unsigned char)voice);
        for (op = 0; op < FM_OP_COUNT; ++op) {
            unsigned char offset =
                (unsigned char)(fm_op_offset[op] + channel);

            fm_write_voice((unsigned char)voice,
                           (unsigned char)(0x40u + offset), 0x7Fu);
            fm_write_voice((unsigned char)voice,
                           (unsigned char)(0x80u + offset), 0x0Fu);
            fm_write_voice((unsigned char)voice,
                           (unsigned char)(0x90u + offset), 0x00u);
        }
        fm_write_voice((unsigned char)voice,
                       (unsigned char)(0xB0u + channel), 0x07u);
        fm_write_voice((unsigned char)voice,
                       (unsigned char)(0xB4u + channel), 0xC0u);

        voice_patch[voice] = 0xFFu;
        voice_tl_add[voice] = 0u;
    }
}

static void apply_fade_volume(void)
{
    unsigned int voice;

    for (voice = 0; voice < FM_VOICE_COUNT; ++voice) {
        if (voice_patch[voice] < BGM_PATCH_COUNT) {
            fm_update_voice_tl((unsigned char)voice);
        }
    }
}

static void arm_timer(unsigned int ticks)
{
    union REGS regs;
    struct SREGS sregs;
    void (__interrupt __far *isr)(void) = timer_isr;

    if (ticks == 0u) {
        ticks = 1u;
    }

    timer_fired = 0;

    segread(&sregs);
    sregs.es = FP_SEG(isr);
    regs.w.ax = 0x0200;          /* INT 1Ch AH=02h: single interval timer */
    regs.w.cx = ticks;           /* in 10 ms units */
    regs.w.bx = FP_OFF(isr);
    int86x(0x1C, &regs, &regs, &sregs);
}

static void apply_event(const BgmEvent __far *event)
{
    if (event->kind == EVENT_ON) {
        fm_note_on(event->voice, event->patch, event->block,
                   event->fnum, event->tl_add);
    } else {
        fm_key_off(event->voice);
    }
}

static void apply_events_through(unsigned short tick)
{
    while (bgm_event_index < song_event_count &&
           song_events[bgm_event_index].time <= tick) {
        apply_event(&song_events[bgm_event_index]);
        ++bgm_event_index;
    }
}

static void bgm_load_song(unsigned char song)
{
    const BgmSong __far *descriptor;
    unsigned int voice;

    if (song >= BGM_SONG_COUNT) {
        return;
    }

    descriptor = &bgm_songs[song];
    fm_silence();

    song_events = descriptor->events;
    song_event_count = descriptor->event_count;
    song_loop = descriptor->loop;

    bgm_ended = 0u;
    bgm_fading = 0u;
    bgm_tick_counter = 0u;
    bgm_event_index = 0u;
    bgm_fade_step = 0u;
    bgm_fade_tl = 0u;
    for (voice = 0; voice < FM_VOICE_COUNT; ++voice) {
        voice_tl_add[voice] = 0u;
    }

    /* First note (or notes) starts immediately. */
    apply_events_through(0u);
}

static void bgm_advance_tick(void)
{
    if (bgm_fading) {
        ++bgm_fade_step;
        if (bgm_fade_step >= BGM_FADE_TICKS) {
            fm_silence();
            bgm_fading = 0u;
            bgm_ended = 1u;
            return;
        }
        bgm_fade_tl = fade_tl_table[bgm_fade_step];
        apply_fade_volume();
    }

    ++bgm_tick_counter;
    apply_events_through(bgm_tick_counter);

    if (bgm_event_index >= song_event_count) {
        if (song_loop) {
            /* The final note-off was at the loop tick.  Wrap and start the
             * next loop at tick 0 in the same 10 ms tick. */
            bgm_tick_counter = 0u;
            bgm_event_index = 0u;
            apply_events_through(0u);
        } else {
            bgm_ended = 1u;
        }
    }
}

void bgm_start(void)
{
    unsigned int voice;

    fm_reset();
    sfx_init();

    timer_fired = 0u;
    audio_tick_count = 0u;
    bgm_running = 1u;
    bgm_ended = 0u;
    bgm_fading = 0u;
    bgm_tick_counter = 0u;
    bgm_event_index = 0u;
    bgm_fade_step = 0u;
    bgm_fade_tl = 0u;

    for (voice = 0; voice < FM_VOICE_COUNT; ++voice) {
        voice_tl_add[voice] = 0u;
    }

    bgm_load_song(BGM_SONG_TITLE);

    /* Continuous 10 ms tick: each callback is re-armed before processing. */
    arm_timer(1u);
}

/*
 * Start any song without disturbing the already-running timer or the SSG
 * sound-effect sequencer.  The title engine must keep those alive because
 * story SFX and the typewriter click share the same chip and timebase.
 */
void bgm_start_song(unsigned char song)
{
    unsigned char was_running;

    if (song >= BGM_SONG_COUNT) {
        return;
    }

    was_running = bgm_running;
    if (!was_running) {
        fm_reset();
        sfx_init();
        timer_fired = 0u;
        audio_tick_count = 0u;
    }

    bgm_load_song(song);

    if (!was_running) {
        bgm_running = 1u;
        arm_timer(1u);
    }
}

void bgm_start_music(void)
{
    bgm_start_song(BGM_SONG_TITLE);
}

void bgm_start_fade(void)
{
    if (!bgm_running || bgm_ended) {
        return;
    }
    bgm_fading = 1u;
    bgm_fade_step = 0u;
    bgm_fade_tl = 0u;
}

void bgm_service(void)
{
    if (!bgm_running || !timer_fired) {
        return;
    }

    timer_fired = 0u;
    arm_timer(1u);
    ++audio_tick_count;

    if (!bgm_ended) {
        bgm_advance_tick();
    }
    sfx_tick();
}

unsigned long bgm_audio_ticks(void)
{
    return audio_tick_count;
}

void bgm_stop(void)
{
    if (!bgm_running) {
        return;
    }

    /*
     * Replace any pending single-event timer with a final 10 ms callback
     * and wait for it.  After that callback no timer event remains, so the
     * ISR can safely disappear when the program returns to DOS.
     */
    _disable();
    arm_timer(1u);
    _enable();
    while (!timer_fired) {
    }
    timer_fired = 0u;

    bgm_running = 0u;
    fm_silence();
    sfx_stop();
}
