/* EX Sample (APPID EXSMP) - sound + no-dim sample app.
 *
 * Shows, on a real EX-word, that homebrew can play sound
 * and keep the screen bright past the stock 30 s dimming:
 * an original picture (starry sky, moon, music notes and
 * a waveform) stays on screen with an elapsed-seconds
 * counter, while an original short melody loops in
 * stereo. Page up/down changes volume, Power (or closing
 * the lid) exits with full restore.
 *
 * The picture, melody and the tiny 5x7 font below are
 * original to this sample; no external assets, ROM, BIOS
 * or font files are included. Audio uses exaudio.c (see
 * AUDIO_FINDINGS.md). Anti-dim masks the RTC periodic
 * interrupt (IMR10 bit1), the proven BLProbe/ExMemo
 * method, and unmasks it on exit.
 *
 * Unofficial homebrew, not affiliated with CASIO.
 * Use at your own risk.
 */
#include <graphics/drawing.h>
#include <graphics/color.h>
#include <graphics/lcdc.h>
#include <sh4a/input/keypad.h>
#include <sh4a/input/exword_keys.h>
#include <stdint.h>
#include "exaudio.h"

#define SCREEN_W 528
#define SCREEN_H 320
/* Stock touch-button column overlays the right edge;
 * keep content left of SAFE_RIGHT. */
#define SAFE_RIGHT 460

#define COL_BG     create_rgb16(8, 12, 48)
#define COL_WHITE  create_rgb16(255, 255, 255)
#define COL_AMBER  create_rgb16(255, 176, 64)
#define COL_GRAY   create_rgb16(170, 180, 210)
#define COL_GREEN  create_rgb16(120, 255, 140)
#define COL_CYAN   create_rgb16(110, 220, 255)
#define COL_PINK   create_rgb16(255, 150, 200)
#define COL_MOON   create_rgb16(255, 240, 180)
#define COL_HILL   create_rgb16(16, 70, 60)
#define COL_HILL2  create_rgb16(10, 48, 44)

/* ---- anti-dim: mask RTC periodic interrupt PRI ----
 * Stock 30 s dimming runs under RTC PRI (proven on
 * XD-A4800, 2026-12-17). Mask only IMR10 bit1, unmask
 * via IMCR10 on exit. If it was already masked on
 * entry, leave it masked. While masked, lid-close
 * screen-off does not work, so the lid is polled. */
#define IMR10_REG  (*(volatile uint8_t *)0xA40800A8UL)
#define IMCR10_REG (*(volatile uint8_t *)0xA40800E8UL)
#define RTC_PRI_BIT 0x02u
static int rtc_masked_by_us;

static void anti_dim_start(void)
{
	rtc_masked_by_us = 0;
	if (!(IMR10_REG & RTC_PRI_BIT)) {
		IMR10_REG = RTC_PRI_BIT; /* 1 bits only take effect */
		if (IMR10_REG & RTC_PRI_BIT)
			rtc_masked_by_us = 1;
	}
}
static void anti_dim_reassert(void)
{
	if (rtc_masked_by_us && !(IMR10_REG & RTC_PRI_BIT))
		IMR10_REG = RTC_PRI_BIT;
}
static void anti_dim_stop(void)
{
	if (rtc_masked_by_us) {
		int tries;
		for (tries = 0; tries < 2; tries++) {
			IMCR10_REG = RTC_PRI_BIT;
			if (!(IMR10_REG & RTC_PRI_BIT))
				break;
		}
		rtc_masked_by_us = 0;
	}
}

/* ---- lid switch: PSDR bit4, open=1, closed=0.
 * Monitoring arms only after the open state has been
 * seen, so a polarity surprise cannot exit at startup.
 * Closed must persist for a while (debounce). ---- */
#define PSDR_REG (*(volatile uint8_t *)0xA405013EUL)
#define LID_BIT 0x10u
static int lid_armed;
static int lid_closed_polls;

static int lid_close_confirmed(void)
{
	if (PSDR_REG & LID_BIT) {
		lid_armed = 1;
		lid_closed_polls = 0;
		return 0;
	}
	if (!lid_armed)
		return 0;
	return ++lid_closed_polls >= 2000;
}

/* ---- tiny original 5x7 font (uppercase ASCII subset).
 * Each glyph is 7 rows of 5 bits. ---- */
static const char font_chars[] =
	"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 :+-/.!?";
static const uint8_t font_data[][7] = {
	{0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, /* A */
	{0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, /* B */
	{0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, /* C */
	{0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}, /* D */
	{0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, /* E */
	{0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, /* F */
	{0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, /* G */
	{0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, /* H */
	{0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, /* I */
	{0x07,0x02,0x02,0x02,0x02,0x12,0x0C}, /* J */
	{0x11,0x12,0x14,0x18,0x14,0x12,0x11}, /* K */
	{0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, /* L */
	{0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, /* M */
	{0x11,0x19,0x15,0x13,0x11,0x11,0x11}, /* N */
	{0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, /* O */
	{0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, /* P */
	{0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, /* Q */
	{0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, /* R */
	{0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, /* S */
	{0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, /* T */
	{0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, /* U */
	{0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, /* V */
	{0x11,0x11,0x11,0x15,0x15,0x1B,0x11}, /* W */
	{0x11,0x0A,0x04,0x04,0x04,0x0A,0x11}, /* X */
	{0x11,0x0A,0x04,0x04,0x04,0x04,0x04}, /* Y */
	{0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}, /* Z */
	{0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, /* 0 */
	{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, /* 1 */
	{0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, /* 2 */
	{0x0E,0x11,0x01,0x06,0x01,0x11,0x0E}, /* 3 */
	{0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, /* 4 */
	{0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, /* 5 */
	{0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, /* 6 */
	{0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, /* 7 */
	{0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, /* 8 */
	{0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, /* 9 */
	{0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* space */
	{0x00,0x04,0x00,0x00,0x00,0x04,0x00}, /* : */
	{0x00,0x04,0x04,0x1F,0x04,0x04,0x00}, /* + */
	{0x00,0x00,0x00,0x1F,0x00,0x00,0x00}, /* - */
	{0x01,0x01,0x02,0x04,0x08,0x10,0x10}, /* / */
	{0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}, /* . */
	{0x04,0x04,0x04,0x04,0x04,0x00,0x04}, /* ! */
	{0x0E,0x11,0x01,0x02,0x04,0x00,0x04}, /* ? */
};

static void draw_char(int x, int y, char c, int scale, uint16_t color)
{
	int i, xx, yy, sx, sy;
	for (i = 0; font_chars[i]; i++)
		if (font_chars[i] == c)
			break;
	if (!font_chars[i])
		i = 36;	/* space */
	for (yy = 0; yy < 7; yy++)
		for (xx = 0; xx < 5; xx++)
			if (font_data[i][yy] & (0x10 >> xx))
				for (sy = 0; sy < scale; sy++)
					for (sx = 0; sx < scale; sx++)
						set_pixel(x + xx * scale + sx,
							  y + yy * scale + sy,
							  color);
}

static void draw_text(int x, int y, const char *s, int scale,
		      uint16_t color)
{
	while (*s && x + 6 * scale <= SAFE_RIGHT) {
		draw_char(x, y, *s, scale, color);
		x += 6 * scale;
		s++;
	}
}

static void fill_rect(int x, int y, int w, int h, uint16_t color)
{
	set_pen(color);
	draw_rect(x, y, w, h);
}

static void fill_circle(int cx, int cy, int r, uint16_t color)
{
	int x, y;
	for (y = -r; y <= r; y++)
		for (x = -r; x <= r; x++)
			if (x * x + y * y <= r * r)
				set_pixel(cx + x, cy + y, color);
}

/* Deterministic pseudo-random for stars. */
static unsigned long rng_state = 123456789UL;
static unsigned rng_next(void)
{
	rng_state = rng_state * 1103515245UL + 12345UL;
	return (unsigned)(rng_state >> 16) & 0x7FFF;
}

/* ---- original melody ----
 * A gentle loop in C major, composed for this sample.
 * Each entry: melody Hz (0 = rest), bass Hz, length in
 * eighth notes. The melody pans left/right alternately
 * so the stereo output is easy to hear. */
struct note { int hz; int bass; int len; };
static const struct note melody[] = {
	{523, 131, 2}, {659, 131, 2}, {784, 196, 2}, {659, 196, 2},
	{880, 220, 2}, {784, 220, 2}, {659, 165, 2}, {587, 147, 2},
	{523, 131, 2}, {659, 131, 2}, {784, 196, 2}, {1047, 262, 2},
	{988, 247, 2}, {880, 220, 2}, {784, 196, 4},
	{659, 165, 2}, {587, 147, 2}, {523, 131, 2}, {587, 147, 2},
	{659, 165, 2}, {784, 196, 2}, {659, 165, 2}, {523, 131, 2},
	{440, 110, 2}, {523, 131, 2}, {587, 147, 2}, {659, 165, 2},
	{587, 147, 2}, {523, 131, 6}, {0, 0, 2},
};
#define NNOTES ((int)(sizeof(melody) / sizeof(melody[0])))

static int sample_hz;
static int vol_level = 3;	/* 0..5 */
static long total_frames;	/* frames generated so far */

/* Triangle-ish wave from a 16-bit phase, plus a softer
 * octave-up component. Returns about -12000..12000. */
static int wave(unsigned phase)
{
	int p = (int)(phase >> 8) & 0xFF;	/* 0..255 */
	int tri = p < 128 ? (p * 2 - 128) : (384 - p * 2);
	int p2 = (int)(phase >> 7) & 0xFF;
	int tri2 = p2 < 128 ? (p2 * 2 - 128) : (384 - p2 * 2);
	return tri * 72 + tri2 * 24;
}

struct voice {
	unsigned phase;
	unsigned step;		/* phase increment per frame */
	long left;		/* frames left in this note */
	int note_index;
	int pan;		/* 0 = left-ish, 1 = right-ish */
};
static struct voice mel_voice;
static struct voice bass_voice;

static void voice_start(struct voice *v, int hz, long frames)
{
	v->phase = 0;
	v->step = hz > 0 && sample_hz > 0
		? (unsigned)((long)hz * 65536L / sample_hz) : 0;
	v->left = frames;
}

/* Generate one stereo frame of the looping melody. */
static void next_frame(int16_t *out_l, int16_t *out_r)
{
	long eighth = sample_hz > 0 ? sample_hz / 4 : 2000;
	int mel = 0, bass = 0, env, l, r, gain;

	if (mel_voice.left <= 0) {
		const struct note *n = &melody[mel_voice.note_index];
		voice_start(&mel_voice, n->hz, eighth * n->len);
		voice_start(&bass_voice, n->bass, eighth * n->len);
		mel_voice.pan = mel_voice.note_index & 1;
		mel_voice.note_index =
			(mel_voice.note_index + 1) % NNOTES;
	}
	/* Simple envelope: quick attack, gentle decay. */
	env = 256;
	if (mel_voice.left < eighth / 2)
		env = (int)(mel_voice.left * 512 / eighth);
	if (env > 256) env = 256;

	if (mel_voice.step) {
		mel = wave(mel_voice.phase) * env / 256;
		mel_voice.phase += mel_voice.step;
	}
	if (bass_voice.step) {
		bass = wave(bass_voice.phase) / 2 * env / 256;
		bass_voice.phase += bass_voice.step;
	}
	mel_voice.left--;
	bass_voice.left--;

	/* Pan the melody, keep the bass in the middle. */
	if (mel_voice.pan) {
		l = mel / 3 + bass;
		r = mel + bass;
	} else {
		l = mel + bass;
		r = mel / 3 + bass;
	}
	/* Volume: level 0..5 -> gain 1,2,3,4,6,8 (of 16).
	 * Default level 3 keeps peaks near 1/8 full scale. */
	{
		static const int gains[6] = {1, 2, 3, 4, 6, 8};
		gain = gains[vol_level];
	}
	l = l * gain / 16;
	r = r * gain / 16;
	if (l > 30000) l = 30000;
	if (l < -30000) l = -30000;
	if (r > 30000) r = 30000;
	if (r < -30000) r = -30000;
	*out_l = (int16_t)l;
	*out_r = (int16_t)r;
	total_frames++;
}

/* ---- picture ---- */
static char *cat_str(char *dst, const char *s)
{
	while (*s) *dst++ = *s++;
	*dst = 0;
	return dst;
}
static char *cat_num(char *dst, long v)
{
	char tmp[12];
	int i = 0;
	if (!v) tmp[i++] = '0';
	while (v) { tmp[i++] = (char)('0' + (v % 10)); v /= 10; }
	while (i) *dst++ = tmp[--i];
	*dst = 0;
	return dst;
}

static void draw_note_shape(int x, int y, uint16_t color)
{
	/* A simple eighth-note: head, stem and flag. */
	fill_circle(x, y, 7, color);
	fill_rect(x + 5, y - 34, 3, 34, color);
	fill_rect(x + 5, y - 34, 12, 6, color);
	fill_rect(x + 14, y - 34, 3, 12, color);
}

static void draw_scene(long elapsed_sec, int audio_ok)
{
	int i;
	char buf[64];
	char *p;

	fill_rect(0, 0, SCREEN_W, SCREEN_H, COL_BG);

	/* Stars (same layout every frame). Kept in the
	 * middle band so they never sit behind the text
	 * block at the top. */
	rng_state = 123456789UL;
	for (i = 0; i < 90; i++) {
		int x = rng_next() % SAFE_RIGHT;
		int y = 142 + rng_next() % 72;
		int tw = (int)((elapsed_sec + i) & 3);
		uint16_t c = tw == 0 ? COL_WHITE : COL_GRAY;
		set_pixel(x, y, c);
		if (tw == 0) {
			set_pixel(x + 1, y, c);
			set_pixel(x, y + 1, c);
		}
	}

	/* Moon with a soft bite, clear of the text block
	 * (which ends before x=320) and of SAFE_RIGHT. */
	fill_circle(402, 50, 26, COL_MOON);
	fill_circle(416, 42, 22, COL_BG);

	/* Hills, below the waveform bars. */
	for (i = 0; i < SAFE_RIGHT; i++) {
		int h1 = 264 + (i * i) / 9000;
		int h2 = 290 - (i * i) / 14000;
		if (h1 < 320)
			fill_rect(i, h1, 1, 320 - h1, COL_HILL2);
		if (h2 < 320)
			fill_rect(i, h2, 1, 320 - h2, COL_HILL);
	}

	/* Music notes drifting in their own band between
	 * the text block (ends y=138) and the waveform
	 * bars (start y=219). Note shape spans y-34..y+7,
	 * so head y in 180..205 keeps stems below 146. */
	for (i = 0; i < 5; i++) {
		int x = 56 + i * 82;
		int y = 205 - (int)((elapsed_sec * 5 + i * 11) % 26);
		uint16_t c = i & 1 ? COL_PINK : COL_CYAN;
		draw_note_shape(x, y, c);
	}

	/* Waveform bars along the bottom of the sky. */
	for (i = 0; i < 36; i++) {
		int phase = (int)(elapsed_sec * 3 + i * 2);
		int h = 6 + ((phase * phase) % 29);
		fill_rect(16 + i * 12, 252 - h, 7, h, COL_GREEN);
	}

	/* Text block. Scale 2 = 12 px/char, 14 px tall;
	 * scale 3 = 18x21; scale 4 = 24x28. Lines are
	 * spaced so glyphs never touch, and every line
	 * ends well left of SAFE_RIGHT (460) and of the
	 * moon (x>=376). */
	draw_text(16, 12, "EX SAMPLE", 3, COL_AMBER);
	draw_text(16, 40, "SOUND + NO DIM", 2, COL_WHITE);
	if (audio_ok > 0) {
		/* Config name shortened to its letter so the
		 * line stays clear of the moon. */
		p = cat_str(buf, "AUDIO ");
		p = cat_num(p, sample_hz);
		p = cat_str(p, " HZ CFG ");
		*p++ = exaudio_config_name()[0];
		*p = 0;
		draw_text(16, 60, buf, 2, COL_GREEN);
	} else if (audio_ok == 0) {
		draw_text(16, 60, "AUDIO FAILED - SILENT", 2, COL_PINK);
	} else {
		draw_text(16, 60, "STARTING AUDIO...", 2, COL_GRAY);
	}

	/* Elapsed seconds: past 30 with no dimming is the
	 * point of the sample, so make it big. */
	p = cat_str(buf, "TIME ");
	p = cat_num(p, elapsed_sec);
	cat_str(p, " S");
	draw_text(16, 84, buf, 4, COL_WHITE);
	if (elapsed_sec >= 30)
		draw_text(16, 120, "PAST 30 S - STILL BRIGHT!", 2,
			  COL_AMBER);

	/* Bottom hints in three separated columns:
	 * "VOL 3/5" 84 px, "PAGE UP/DOWN" 144 px,
	 * "POWER: EXIT" 132 px ending at x=448. */
	p = cat_str(buf, "VOL ");
	p = cat_num(p, vol_level);
	cat_str(p, "/5");
	draw_text(16, 298, buf, 2, COL_GRAY);
	draw_text(140, 298, "PAGE UP/DOWN", 2, COL_GRAY);
	draw_text(316, 298, "POWER: EXIT", 2, COL_GRAY);

	lcdc_copy_vram();
}

int main(void *ptr)
{
	int audio_ok;
	long last_draw_sec = -1;
	long idle_polls = 0;
	int prev_page_up = 0, prev_page_down = 0;

	if (*(long *)ptr == 1)
		return -1;

	anti_dim_start();

	/* Draw once before the (1-2 s) audio measurement so
	 * the screen is never blank while starting. */
	sample_hz = 0;
	draw_scene(0, -1);

	sample_hz = exaudio_init();
	audio_ok = sample_hz > 0;
	if (!audio_ok)
		sample_hz = 8000;	/* timing only; silent */
	mel_voice.left = 0;
	mel_voice.note_index = 0;
	total_frames = 0;
	draw_scene(0, audio_ok);

	for (;;) {
		long elapsed_sec;
		int page_up, page_down;

		keypad_read();
		if (get_key_state(KEY_POWER) || get_key_state(KEY_BACK))
			break;
		if (lid_close_confirmed())
			break;

		page_up = !!get_key_state(KEY_PAGE_UP);
		page_down = !!get_key_state(KEY_PAGE_DOWN);
		if (page_up && !prev_page_up && vol_level < 5)
			vol_level++;
		if (page_down && !prev_page_down && vol_level > 0)
			vol_level--;
		prev_page_up = page_up;
		prev_page_down = page_down;

		if (audio_ok > 0) {
			int space = exaudio_space();
			int i;
			for (i = 0; i < space; i++) {
				int16_t l, r;
				next_frame(&l, &r);
				exaudio_push(l, r);
			}
			if (space == 0) {
				/* FIFO full: brief pause so the
				 * key/lid polls stay responsive
				 * without busy-spinning. */
				volatile long n;
				for (n = 0; n < 20000L; n++) ;
			}
		} else {
			/* Silent fallback: advance the clock by
			 * polling, roughly 8000 frames/s. */
			volatile long n;
			for (n = 0; n < 60000L; n++) ;
			total_frames += 160;
		}

		elapsed_sec = total_frames / sample_hz;
		if (elapsed_sec != last_draw_sec) {
			last_draw_sec = elapsed_sec;
			anti_dim_reassert();
			draw_scene(elapsed_sec, audio_ok);
		}
		if (++idle_polls > 100000L) {
			idle_polls = 0;
			anti_dim_reassert();
		}
	}

	/* Full restore: audio first, then the anti-dim mask,
	 * so stock pronunciation and dimming behave as
	 * before. Return -2, not 0: on EX-word, -2 is the
	 * "exit to the stock OS" result used by the template
	 * and every device-proven homebrew here (AUProbe,
	 * ExMemo, Gnuboy EX, typing). Returning 0 made the
	 * OS call main() again, so Power/Back only paused
	 * the music for a moment and the sample restarted
	 * (reported on XD-A4800, 2026-12-18). */
	exaudio_close();
	anti_dim_stop();
	return -2;
}
