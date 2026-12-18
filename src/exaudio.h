/* exaudio.h - minimal EX-word audio output for the sample app.
 *
 * Proven on CASIO EX-word XD-A4800 (DATAPLUS 5) on
 * 2026-12-18; the codec procedure was also confirmed on
 * XD-N4700 (DATAPLUS 7) the same day. See README.md and
 * AUDIO_FINDINGS.md for the full story and credits.
 *
 * Usage:
 *   int hz = exaudio_init();   // measured sample rate, 0 = silent
 *   while (exaudio_space() > 0)
 *       exaudio_push(left, right);   // signed 16-bit stereo
 *   exaudio_close();           // full restore
 *
 * If init fails at any point the app keeps running
 * silently; exaudio_push() becomes a no-op.
 */
#ifndef EXAUDIO_H
#define EXAUDIO_H

#include <stdint.h>

/* Start audio. Returns the measured sample rate in Hz
 * (about 8000 on DATAPLUS 5), or 0 if audio could not be
 * started (silent fallback). Takes about 1-2 s because
 * the real rate is measured over an RTC second window. */
int exaudio_init(void);

/* Frames that can be pushed right now without overflowing
 * the FSI FIFO. 0 when audio is off. */
int exaudio_space(void);

/* Push one stereo frame (signed 16-bit per channel).
 * Call only while exaudio_space() > 0. */
void exaudio_push(int16_t left, int16_t right);

/* Stop audio and restore every register init touched:
 * codec shutdown writes, power bits off, clocks, PFC and
 * FSI registers back to their original values. Safe to
 * call after a failed init. */
void exaudio_close(void);

/* Name of the clock configuration that was selected
 * (e.g. "C DP6 2e"), for on-screen display. */
const char *exaudio_config_name(void);

#endif
