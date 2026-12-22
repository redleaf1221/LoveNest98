/*
 * PC-9801-86 86-PCM mixer for the story sound effects.
 *
 * LOVENEST.SND contains signed 8-bit mono samples at 11025 Hz.  Two effect
 * streams are read from the file and one short voice-blip overlay is mixed
 * into the same output.  The result is written as 8-bit stereo frames to
 * the 86-PCM FIFO at port 0xA46C.
 *
 * The FIFO is deliberately kept small (three 10 ms ticks of lead).  That
 * keeps newly triggered overlapping sounds close to the event that caused
 * them; the main loop services the audio timer continuously, so the FIFO
 * stays fed.  Only the background rectangle is sampled here; OPNA FM and
 * SSG audio continue independently.
 */

#include <conio.h>
#include <stdio.h>

#include "pcm86.h"
#include "sfx_data.h"

#define PCM86_BOARD_ID_PORT     0xA460u
#define PCM86_VOLUME_PORT       0xA466u
#define PCM86_CTRL_PORT         0xA468u
#define PCM86_FORMAT_PORT       0xA46Au
#define PCM86_DATA_PORT         0xA46Cu

#define PCM86_CTRL_STOP_RATE    0x04u   /* stop, IRQ disabled, rate 4 */
#define PCM86_CTRL_RESET_RATE   0x0Cu   /* FIFO reset + rate 4 */
#define PCM86_CTRL_PLAY_RATE    0x84u   /* play + rate 4 */
#define PCM86_FORMAT_8BIT_ST    0x72u   /* signed 8-bit, stereo */

#define PCM86_STREAM_VOICES     2u
#define PCM86_STREAM_BUF_BYTES  4096u
#define PCM86_PREFILL_TICKS     3u

typedef struct {
    FILE *file;
    unsigned long remaining;
    unsigned char buffer[PCM86_STREAM_BUF_BYTES];
    unsigned int buffer_pos;
    unsigned int buffer_len;
    unsigned char active;
    unsigned char priority;
    unsigned long order;
} PcmStream;

static PcmStream pcm_streams[PCM86_STREAM_VOICES];
static unsigned char pcm_voice_data[SFX_VOICE_BLIP_BYTES];
static const unsigned char *pcm_voice_ptr;
static unsigned int pcm_voice_length;
static unsigned int pcm_voice_pos;
static unsigned char pcm_voice_active;
static unsigned long pcm_stream_order;
static unsigned char pcm_data_ok;
static unsigned char pcm_hw_running;
static unsigned int pcm_phase;

static int pcm_signed_byte(unsigned char value)
{
    return (value >= 0x80u) ? ((int)value - 256) : (int)value;
}

static void pcm_stream_close(PcmStream *stream)
{
    if (stream->file != NULL) {
        fclose(stream->file);
        stream->file = NULL;
    }
    stream->remaining = 0UL;
    stream->buffer_pos = 0u;
    stream->buffer_len = 0u;
    stream->active = 0u;
}

static int pcm_stream_next(PcmStream *stream)
{
    unsigned char byte;
    int sample;
    unsigned long want;

    if (!stream->active) {
        return 0;
    }
    if (stream->remaining == 0UL) {
        pcm_stream_close(stream);
        return 0;
    }
    if (stream->buffer_pos >= stream->buffer_len) {
        size_t got;

        want = stream->remaining;
        if (want > (unsigned long)PCM86_STREAM_BUF_BYTES) {
            want = (unsigned long)PCM86_STREAM_BUF_BYTES;
        }
        got = fread(stream->buffer, 1, (size_t)want, stream->file);
        if (got == 0u) {
            pcm_stream_close(stream);
            return 0;
        }
        stream->buffer_pos = 0u;
        stream->buffer_len = (unsigned int)got;
    }

    byte = stream->buffer[stream->buffer_pos++];
    sample = pcm_signed_byte(byte);
    --stream->remaining;
    if (stream->remaining == 0UL) {
        pcm_stream_close(stream);
    }
    return sample;
}

static int pcm_voice_next(void)
{
    unsigned char byte;
    int sample;

    if (!pcm_voice_active) {
        return 0;
    }
    byte = pcm_voice_ptr[pcm_voice_pos++];
    sample = pcm_signed_byte(byte);
    if (pcm_voice_pos >= pcm_voice_length) {
        pcm_voice_active = 0u;
    }
    return sample;
}

static unsigned char pcm_any_active(void)
{
    return (unsigned char)(pcm_streams[0].active |
                           pcm_streams[1].active |
                           pcm_voice_active);
}

static void pcm_hw_stop(void)
{
    /* Stop, reset the queued bytes and leave the control register clear. */
    outp(PCM86_CTRL_PORT, PCM86_CTRL_RESET_RATE);
    outp(PCM86_CTRL_PORT, PCM86_CTRL_STOP_RATE);
    pcm_hw_running = 0u;
    pcm_phase = 0u;
}

/*
 * Generate one 10 ms tick.  The hardware rate is 11025 Hz; one tick is
 * 110.25 frames, so the fractional phase selects 110 or 111 frames and the
 * long-term average is exact.
 */
static void pcm_write_tick(void)
{
    unsigned int frames;
    unsigned int i;

    pcm_phase += 25u;
    frames = 110u + (pcm_phase / 100u);
    pcm_phase %= 100u;

    for (i = 0; i < frames; ++i) {
        int mix = 0;
        unsigned char byte;

        if (pcm_streams[0].active) {
            mix += pcm_stream_next(&pcm_streams[0]);
        }
        if (pcm_streams[1].active) {
            mix += pcm_stream_next(&pcm_streams[1]);
        }
        if (pcm_voice_active) {
            mix += pcm_voice_next();
        }

        if (mix > 127) {
            mix = 127;
        } else if (mix < -128) {
            mix = -128;
        }
        byte = (unsigned char)(mix & 0xFF);

        /* 8-bit interleaved stereo: the same mono sample on both sides. */
        outp(PCM86_DATA_PORT, byte);
        outp(PCM86_DATA_PORT, byte);
    }
}

static void pcm_hw_start(void)
{
    unsigned int tick;

    outp(PCM86_CTRL_PORT, PCM86_CTRL_STOP_RATE);
    outp(PCM86_FORMAT_PORT, PCM86_FORMAT_8BIT_ST);
    outp(PCM86_CTRL_PORT, PCM86_CTRL_RESET_RATE);
    outp(PCM86_CTRL_PORT, PCM86_CTRL_STOP_RATE);

    pcm_phase = 0u;
    for (tick = 0; tick < PCM86_PREFILL_TICKS; ++tick) {
        if (!pcm_any_active()) {
            break;
        }
        pcm_write_tick();
    }
    outp(PCM86_CTRL_PORT, PCM86_CTRL_PLAY_RATE);
    pcm_hw_running = 1u;
}

static void pcm_begin_stream(unsigned char voice, unsigned char sample_id)
{
    const SfxSampleDesc *descriptor;
    PcmStream *stream;
    FILE *file;

    descriptor = &sfx_sample_descs[sample_id];
    stream = &pcm_streams[voice];

    pcm_stream_close(stream);

    file = fopen("LOVENEST.SND", "rb");
    if (file == NULL) {
        return;
    }
    if (fseek(file, (long)descriptor->offset, SEEK_SET) != 0) {
        fclose(file);
        return;
    }

    stream->file = file;
    stream->remaining = descriptor->length;
    stream->buffer_pos = 0u;
    stream->buffer_len = 0u;
    stream->active = 1u;
    stream->priority = (unsigned char)
        ((sample_id == PCM_SAMPLE_CLOCK_BELL ||
          sample_id == PCM_SAMPLE_CHURCH_BELL) ? 2u : 1u);
    stream->order = ++pcm_stream_order;
}

void pcm86_init(void)
{
    unsigned char board;
    FILE *file;
    long size;
    size_t got;

    pcm86_stop_all();

    board = inp(PCM86_BOARD_ID_PORT);
    outp(PCM86_BOARD_ID_PORT, (unsigned char)((board | 0x01u) & 0xFDu));
    outp(PCM86_VOLUME_PORT, 0xA0u);   /* mixer channel 5, 0 dB */

    outp(PCM86_CTRL_PORT, PCM86_CTRL_STOP_RATE);
    outp(PCM86_FORMAT_PORT, PCM86_FORMAT_8BIT_ST);
    outp(PCM86_CTRL_PORT, PCM86_CTRL_RESET_RATE);
    outp(PCM86_CTRL_PORT, PCM86_CTRL_STOP_RATE);

    pcm_data_ok = 0u;
    file = fopen("LOVENEST.SND", "rb");
    if (file == NULL) {
        return;
    }
    if (fseek(file, 0L, SEEK_END) != 0) {
        fclose(file);
        return;
    }
    size = ftell(file);
    if (size != (long)SFX_DATA_TOTAL_BYTES) {
        fclose(file);
        return;
    }
    if (fseek(file, 0L, SEEK_SET) != 0) {
        fclose(file);
        return;
    }
    got = fread(pcm_voice_data, 1, (size_t)SFX_VOICE_BLIP_BYTES, file);
    fclose(file);
    if (got != (size_t)SFX_VOICE_BLIP_BYTES) {
        return;
    }
    pcm_data_ok = 1u;
}

void pcm86_play_sample(unsigned char sample_id)
{
    unsigned char voice;
    unsigned char priority;

    if (!pcm_data_ok || sample_id >= SFX_SAMPLE_COUNT) {
        return;
    }

    priority = (unsigned char)
        ((sample_id == PCM_SAMPLE_CLOCK_BELL ||
          sample_id == PCM_SAMPLE_CHURCH_BELL) ? 2u : 1u);

    if (!pcm_streams[0].active) {
        voice = 0u;
    } else if (!pcm_streams[1].active) {
        voice = 1u;
    } else if (pcm_streams[0].priority < pcm_streams[1].priority) {
        if (priority < pcm_streams[0].priority) {
            return;
        }
        voice = 0u;
    } else if (pcm_streams[1].priority < pcm_streams[0].priority) {
        if (priority < pcm_streams[1].priority) {
            return;
        }
        voice = 1u;
    } else if (pcm_streams[0].order < pcm_streams[1].order) {
        voice = 0u;
    } else {
        voice = 1u;
    }

    pcm_begin_stream(voice, sample_id);
    if (!pcm_hw_running) {
        pcm86_service();
    }
}

void pcm86_play_voice(void)
{
    const SfxSampleDesc *descriptor;

    if (!pcm_data_ok) {
        return;
    }

    descriptor = &sfx_voice_blip_descs[0];

    pcm_voice_ptr = pcm_voice_data + (unsigned int)descriptor->offset;
    pcm_voice_length = (unsigned int)descriptor->length;
    pcm_voice_pos = 0u;
    pcm_voice_active = 1u;

    if (!pcm_hw_running) {
        pcm86_service();
    }
}

void pcm86_service(void)
{
    if (!pcm_data_ok) {
        return;
    }

    if (!pcm_hw_running) {
        if (pcm_any_active()) {
            pcm_hw_start();
        }
        return;
    }

    if (pcm_any_active()) {
        pcm_write_tick();
    } else if ((inp(PCM86_VOLUME_PORT) & 0x40u) != 0u) {
        pcm_hw_stop();
    }
}

void pcm86_stop_all(void)
{
    unsigned int voice;

    for (voice = 0; voice < PCM86_STREAM_VOICES; ++voice) {
        pcm_stream_close(&pcm_streams[voice]);
    }
    pcm_voice_active = 0u;
    pcm_voice_ptr = NULL;
    pcm_voice_length = 0u;
    pcm_voice_pos = 0u;

    pcm_hw_stop();
}
