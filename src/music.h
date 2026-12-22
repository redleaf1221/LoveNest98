#ifndef MUSIC_H
#define MUSIC_H

/*
 * Story music hooks.  The source MIDI files are PC98_zhuanchang.mid (logo
 * cue) and kaichang5-1.mid (chapter title cue), played once by the shared
 * OPNA BGM engine.
 */
void music_play_logo(void);
void music_play_chapter(void);

#endif /* MUSIC_H */
