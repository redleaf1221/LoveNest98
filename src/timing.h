#ifndef TIMING_H
#define TIMING_H

/* PC-98 400-line mode VSync is about 56 Hz. */
#define VSYNC_FRAMES_PER_SECOND 56u

#define FRAMES_HALF_SECOND (VSYNC_FRAMES_PER_SECOND / 2u)
#define FRAMES_ONE_SECOND  VSYNC_FRAMES_PER_SECOND
#define FRAMES_TWO_SECONDS (VSYNC_FRAMES_PER_SECOND * 2u)

/* The audio timer runs at 10 ms; the typewriter uses 50 ms per character. */
#define TYPEWRITER_TICKS_PER_CHAR 5u

#endif /* TIMING_H */
