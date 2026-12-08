#ifndef VH_MENU_AUDIO_H
#define VH_MENU_AUDIO_H

/* Call from the launcher GUI thread only. Nonzero arguments enable the options.
 * Set active to zero when the launcher should be silent, including before handing
 * off to a game or child process. Restoring active does not replay old cues. */
void vh_menu_audio_set(int ambience, int effects, int active);

/* Play one selection cue (zero) or confirmation cue (nonzero) asynchronously. */
void vh_menu_audio_cue(int confirm);

/* Stop both streams on launcher destruction; safe to call repeatedly. */
void vh_menu_audio_close(void);

#endif
