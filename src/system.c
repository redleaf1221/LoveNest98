/*
 * Shared runtime services for the scene system.
 *
 * The audio engine's interval timer keeps running throughout the story, so
 * every scene must pump bgm_service() frequently.  Doing that here also lets
 * one-shot scenes wait for VSync without blocking keyboard input or SFX.
 */

#include <conio.h>
#include <dos.h>
#include <stdlib.h>

#include "bgm.h"
#include "system.h"
#include "video.h"

static unsigned long frame_counter;
static unsigned char last_vsync;
static unsigned char key_pending;
static unsigned char key_ascii;
static unsigned char key_scan;

static int bios_key_ready(void)
{
    union REGS regs;

    regs.w.ax = 0x0100;     /* INT 18h AH=01h: check keyboard buffer */
    int86(0x18, &regs, &regs);
    return regs.h.bh != 0;
}

static void bios_read_key(unsigned char *ascii, unsigned char *scan)
{
    union REGS regs;

    regs.w.ax = 0x0000;     /* INT 18h AH=00h: read a key */
    int86(0x18, &regs, &regs);
    *ascii = regs.h.al;
    *scan = regs.h.ah;
}

static void exit_to_dos(void)
{
    bgm_stop();
    video_end();
    exit(0);
}

static void poll_keyboard(void)
{
    if (key_pending) {
        return;
    }
    if (bios_key_ready()) {
        bios_read_key(&key_ascii, &key_scan);
        if (key_ascii == 0x1Bu) {
            exit_to_dos();
        }
        key_pending = 1;
    }
}

void system_init(void)
{
    frame_counter = 0;
    last_vsync = (inp(0xA0) & 0x20u) ? 1u : 0u;
    key_pending = 0;
}

void system_service(void)
{
    unsigned char now_vsync;

    bgm_service();
    poll_keyboard();

    /* PC-98 GDC status bit 5 is the VSync state. */
    now_vsync = (inp(0xA0) & 0x20u) ? 1u : 0u;
    if (now_vsync && !last_vsync) {
        ++frame_counter;
    }
    last_vsync = now_vsync;
}

void system_wait_frame(void)
{
    unsigned long start = frame_counter;

    while (frame_counter == start) {
        system_service();
    }
}

void system_wait_frames(unsigned int frames)
{
    while (frames--) {
        system_wait_frame();
    }
}

unsigned long system_audio_ticks(void)
{
    return bgm_audio_ticks();
}

int system_take_key(unsigned char *ascii, unsigned char *scan)
{
    if (!key_pending) {
        return 0;
    }
    if (ascii) {
        *ascii = key_ascii;
    }
    if (scan) {
        *scan = key_scan;
    }
    key_pending = 0;
    return 1;
}

void system_flush_keys(void)
{
    key_pending = 0;
    while (bios_key_ready()) {
        unsigned char ascii;
        unsigned char scan;

        bios_read_key(&ascii, &scan);
        if (ascii == 0x1Bu) {
            exit_to_dos();
        }
    }
}
