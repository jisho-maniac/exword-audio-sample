/* exaudio.c - EX-word audio output (sample-app edition).
 *
 * Hardware sequence proven on CASIO EX-word XD-A4800
 * (DATAPLUS 5) on 2026-12-18:
 *   codec power GPIO 2 bits on -> AK464x-family codec init
 *   over IIC0 (0x12, WAIT method) with the last two writes
 *   held back until FSI silence is clocking (click fix)
 *   -> audio clock stop bits off, divider set in two steps
 *   -> PFC FSI-A pins -> FSI port A init -> PIO supply.
 *
 * The codec identity, address, power pins and init values
 * follow the published DATAPLUS 6 Linux audio procedure
 * (hiroki147/exword-dp6-linux, GPL-2.0); the same
 * assignment was verified on DATAPLUS 5, and the codec
 * procedure on DATAPLUS 7. IIC0/FSI handling follows the
 * SH7724 manual. This file is distributed under GPL-2.0
 * (see COPYING), like the precedent it builds on.
 *
 * Sample rate: measured at startup, never assumed.
 * Candidate C (the DATAPLUS 6 divider value 0x2e) is tried
 * first and measured over an RTC second window; on
 * DATAPLUS 5 it gives about 8042 Hz. If it lands outside
 * the 7000-12000 Hz class, the remaining candidates are
 * measured the same way and the smallest rate in
 * 8000-22050 Hz is selected (else fastest below 8000,
 * else smallest above). If nothing measures, audio stays
 * off and the app runs silently.
 *
 * Shutdown runs the codec off writes, turns the power
 * bits back off and restores every touched register, so
 * stock dictionary pronunciation works as before.
 */
#include <stdint.h>
#include <sh4a/rtc.h>
#include <util/bcd.h>
#include "exaudio.h"

/* exword.ld does not align _etext; crt0 __copy_data copies
 * .data from _etext with mov.l, so an odd _etext crashes
 * before main(). Keep a 4-byte aligned pad at the end of
 * .rodata. */
static const unsigned long etext_align_pad
	__attribute__((used, aligned(4), section(".rodata.zzalign"))) = 0;

/* ---- hardware registers (SH7724 manual) ---- */
#define IIC0_ICDR (*(volatile uint8_t *)0xA4470000UL)
#define IIC0_ICCR (*(volatile uint8_t *)0xA4470004UL)
#define IIC0_ICSR (*(volatile uint8_t *)0xA4470008UL)
#define IIC0_ICIC (*(volatile uint8_t *)0xA447000CUL)
#define IIC0_ICCL (*(volatile uint8_t *)0xA4470010UL)
#define IIC0_ICCH (*(volatile uint8_t *)0xA4470014UL)
#define ICSR_SCLM 0x80
#define ICSR_SDAM 0x40
#define ICSR_BUSY 0x10
#define ICSR_AL   0x08
#define ICSR_TACK 0x04
#define ICSR_WAIT 0x02
#define ICSR_DTE  0x01
#define IIC_POLL_MAX 3000000L

#define PCDR_REG (*(volatile uint8_t *)0xA4050124UL)	/* bit1: codec power */
#define PUDR_REG (*(volatile uint8_t *)0xA4050162UL)	/* bit0: codec power */
#define PUCR_REG (*(volatile uint16_t *)0xA4050142UL)	/* PTU pin function */

#define CPG_FCLKACR  (*(volatile unsigned long *)0xA4150008UL)
#define CPG_SPUCLKCR (*(volatile unsigned long *)0xA415003CUL)
#define CPG_MSTPCR2  (*(volatile unsigned long *)0xA4150038UL)

#define FSI_REG(off) (*(volatile unsigned long *)(0xFE3C0000UL + (off)))
#define FSI_DO_FMT   0x0000
#define FSI_DOFF_CTL 0x0004
#define FSI_DOFF_ST  0x0008
#define FSI_DI_FMT   0x000C
#define FSI_CKG1     0x0018
#define FSI_CKG2     0x001C
#define FSI_DODT     0x0024
#define FSI_CLK_RST  0x0210
#define FSI_SOFT_RST 0x0214
#define FSI_FIFO_SZ  0x0218

/* AK464x-family init facts from the DP6 precedent:
 * 50 common writes, then 00=D4 (speaker/line-out/DAC
 * power), then the final speaker write 02=B1 = 52. */
static const uint8_t codec_init_tbl[51][2] = {
	{0x04,0x32},{0x05,0x04},{0x00,0x40},{0x01,0x01},
	{0x02,0x21},{0x06,0x10},{0x0A,0xA9},{0x0B,0x2A},
	{0x07,0xCD},{0x03,0x42},{0x1C,0xF0},{0x1D,0x1F},
	{0x1E,0xE0},{0x1F,0x1F},{0x2C,0xB4},{0x2D,0x1F},
	{0x2E,0x67},{0x2F,0x1F},{0x32,0x9C},{0x33,0xFC},
	{0x34,0x38},{0x35,0x39},{0x36,0xC6},{0x37,0xE6},
	{0x38,0x32},{0x39,0x06},{0x3A,0xE9},{0x3B,0x2A},
	{0x3C,0x64},{0x3D,0xEC},{0x3E,0x00},{0x3F,0x00},
	{0x40,0x8B},{0x41,0x2B},{0x42,0x6B},{0x43,0xE2},
	{0x44,0x00},{0x45,0x00},{0x46,0x91},{0x47,0x17},
	{0x48,0x6B},{0x49,0xE2},{0x4A,0x00},{0x4B,0x00},
	{0x4C,0x00},{0x4D,0x00},{0x4E,0x6B},{0x4F,0xE2},
	{0x11,0x30},{0x30,0x1F},{0x00,0xD4}
};
static const uint8_t codec_final_tbl[1][2] = {{0x02,0xB1}};
static const uint8_t codec_off_tbl[5][2] = {
	{0x02,0x21},{0x02,0x01},{0x00,0x40},{0x01,0x00},{0x00,0x00}
};

static int audio_on;
static int clocks_touched;
static int power_touched;
static int fifo_frames;
static int fifo_limit;
static long pushed_frames;
static const char *config_name = "-";

/* Saved originals for restore. */
static uint8_t orig_pcdr, orig_pudr;
static unsigned long orig_fclk, orig_spu, orig_mstp;
static uint16_t orig_pucr;
static unsigned long orig_do_fmt, orig_di_fmt;
static unsigned long orig_ckg1, orig_ckg2;
static unsigned long orig_doff_ctl, orig_clk_rst, orig_soft_rst;

static void delay_loops(long n)
{
	volatile long i;
	for (i = 0; i < n; i++) ;
}
static void delay_1ms(void) { delay_loops(200000L); }

/* ---- IIC0 codec writes (WAIT method) ---- */
static int bus_idle(void)
{
	uint8_t st = IIC0_ICSR;
	return !(st & ICSR_BUSY) && (st & ICSR_SCLM) && (st & ICSR_SDAM);
}

static int wait_bus_idle(long max)
{
	long n;
	for (n = 0; n < max; n++)
		if (bus_idle()) return 1;
	return bus_idle();
}

static int iic_poll(uint8_t mask)
{
	long n;
	uint8_t st = 0;
	for (n = 0; n < IIC_POLL_MAX; n++) {
		st = IIC0_ICSR;
		if (st & ICSR_AL) break;
		if (mask ? (st & mask) : !(st & ICSR_BUSY)) break;
	}
	if (n < IIC_POLL_MAX && !(st & ICSR_AL)) return 0;
	return 1;
}

static void iic_abort(void)
{
	IIC0_ICCR = 0x90;
	IIC0_ICSR = 0x00;	/* clear AL/TACK/WAIT */
	if (!wait_bus_idle(200000L))
		IIC0_ICCR = 0x01;	/* ICE=0: release bus */
}

/* One codec register write: [0x24][reg][val] with STOP.
 * WAIT must be cleared only after it rises (falling edge
 * of the 8th clock); for the final byte, issue STOP while
 * WAIT is asserted, then clear it. Clearing too early, or
 * never clearing the final WAIT, times the transfer out.
 * Original IIC0 registers are restored on every path. */
static int iic_write_codec(uint8_t reg, uint8_t val)
{
	uint8_t orig_iccr, orig_icic, orig_iccl, orig_icch;
	uint8_t bytes[3];
	uint8_t st;
	int i, r = 0;

	bytes[0] = 0x24; bytes[1] = reg; bytes[2] = val;
	if (!bus_idle()) return 5;	/* touch nothing */
	orig_iccr = IIC0_ICCR;
	orig_icic = IIC0_ICIC;
	orig_iccl = IIC0_ICCL;
	orig_icch = IIC0_ICCH;
	IIC0_ICCR = 0x91;		/* ICE=1 first */
	IIC0_ICIC = 0x0E;		/* ALE|TACKE|WAITE */
	IIC0_ICCL = 0xAF;
	IIC0_ICCH = 0x9B;
	IIC0_ICSR = 0x00;		/* clear AL/TACK/WAIT */
	IIC0_ICCR = 0x94;		/* start */
	r = iic_poll(ICSR_DTE);
	if (r) { iic_abort(); goto restore; }
	for (i = 0; i < 3; i++) {
		IIC0_ICDR = bytes[i];
		r = iic_poll(ICSR_WAIT);
		if (r) { iic_abort(); goto restore; }
		st = IIC0_ICSR;
		if (i >= 1 && (st & ICSR_TACK)) {
			r = 1;		/* previous byte NACKed */
			IIC0_ICCR = 0x90;
			IIC0_ICSR = (uint8_t)(st & 0x0C);
			iic_poll(0);
			if (!bus_idle()) iic_abort();
			goto restore;
		}
		if (i == 2)
			IIC0_ICCR = 0x90;	/* stop, in WAIT period */
		/* clear WAIT, preserve AL/TACK (write 1 = keep) */
		IIC0_ICSR = (uint8_t)(st & 0x0C);
	}
	r = iic_poll(0);		/* BUSY fall */
	if (r) { iic_abort(); goto restore; }
	if (IIC0_ICSR & ICSR_TACK)
		r = 1;			/* value byte NACK */
restore:
	wait_bus_idle(200000L);
	IIC0_ICSR = 0x00;
	IIC0_ICCR = orig_iccr;
	if (orig_iccr & 0x80) {
		IIC0_ICCL = orig_iccl;
		IIC0_ICCH = orig_icch;
		IIC0_ICIC = orig_icic;
	}
	return r;
}

static int codec_seq(const uint8_t (*tbl)[2], int n)
{
	int i;
	for (i = 0; i < n; i++)
		if (iic_write_codec(tbl[i][0], tbl[i][1]))
			return i;
	return n;
}

/* ---- FSI ---- */
static void fsi_init_ckg(unsigned long ckg1)
{
	FSI_REG(FSI_CLK_RST) = 1;
	delay_1ms();
	FSI_REG(FSI_SOFT_RST) = 0x11;
	delay_1ms();
	FSI_REG(FSI_SOFT_RST) = 0x111;
	FSI_REG(FSI_SOFT_RST) = 0x110;
	delay_1ms();
	FSI_REG(FSI_SOFT_RST) = 0x111;
	delay_1ms();
	FSI_REG(FSI_DO_FMT) = 0x20;	/* 24bit PCM left-justified */
	FSI_REG(FSI_DI_FMT) = 0x20;
	FSI_REG(FSI_CKG1) = ckg1;	/* 256fs/64fs (E: 128fs) */
	FSI_REG(FSI_CKG2) = 0x1100;
	FSI_REG(FSI_CLK_RST) = 0;	/* not started yet */
	delay_1ms();
}

static int fifo_level(void)
{
	return (int)((FSI_REG(FSI_DOFF_ST) >> 8) & 0x1FF);
}

void exaudio_push(int16_t left, int16_t right)
{
	if (!audio_on)
		return;
	FSI_REG(FSI_DODT) = (unsigned long)(uint16_t)left << 8;
	FSI_REG(FSI_DODT) = (unsigned long)(uint16_t)right << 8;
	pushed_frames++;
}

int exaudio_space(void)
{
	int space;
	if (!audio_on)
		return 0;
	space = fifo_limit - fifo_level();
	return space > 0 ? space : 0;
}

const char *exaudio_config_name(void)
{
	return config_name;
}

/* Keep the FIFO near full with silence (bounded). */
static void feed_silence(void)
{
	int pushed = 0;
	while (fifo_level() < fifo_limit && pushed < 4096) {
		FSI_REG(FSI_DODT) = 0;
		FSI_REG(FSI_DODT) = 0;
		pushed_frames++;
		pushed++;
	}
}

static void settle_silence(long loops)
{
	long i;
	for (i = 0; i < loops; i += 200000L) {
		feed_silence();
		delay_loops(200000L);
	}
	feed_silence();
}

/* Restore everything init touched, in reverse order.
 * Safe to call when partially initialised. */
static void hw_restore(int codec_off_writes)
{
	if (power_touched && codec_off_writes)
		codec_seq(codec_off_tbl, 5);
	if (power_touched) {
		PCDR_REG = orig_pcdr;
		PUDR_REG = orig_pudr;
		power_touched = 0;
	}
	if (clocks_touched) {
		FSI_REG(FSI_CLK_RST) = 0;
		FSI_REG(FSI_DO_FMT) = orig_do_fmt;
		FSI_REG(FSI_DI_FMT) = orig_di_fmt;
		FSI_REG(FSI_CKG1) = orig_ckg1;
		FSI_REG(FSI_CKG2) = orig_ckg2;
		FSI_REG(FSI_DOFF_CTL) = orig_doff_ctl;
		FSI_REG(FSI_SOFT_RST) = orig_soft_rst;
		FSI_REG(FSI_CLK_RST) = orig_clk_rst;
		PUCR_REG = orig_pucr;
		CPG_MSTPCR2 = orig_mstp;
		CPG_FCLKACR = orig_fclk;
		CPG_SPUCLKCR = orig_spu;
		clocks_touched = 0;
	}
	audio_on = 0;
}

/* ---- clock candidates (measured standalone on
 * DATAPLUS 5, 2026-12-18): A stock 16000, B DIV5
 * two-step 64001, C DP6 0x2e 8042, D SRC=00 DIV=23
 * 15748, E CKG1 128fs 31999. Formulas are relative to
 * the stock divider, so other units get the same
 * relative candidates and fall back safely. ---- */
#define NCAND 5
static const char *cand_name[NCAND] = {
	"A stock", "B DIV5", "C DP6 2e", "D SRC0", "E CKG128"
};

static unsigned long cand_fclk(int cand, unsigned long stock)
{
	switch (cand) {
	case 1: return (stock & ~0x13FUL) | 0x45UL;	/* B */
	case 2: return (stock & ~0x1FFUL) | 0x2EUL;	/* C */
	case 3: return (stock & ~0x1FFUL) | 0x17UL;	/* D */
	default: return stock & ~0x100UL;		/* A, E */
	}
}

static unsigned long cand_ckg1(int cand)
{
	return cand == 4 ? 0x2111UL : 0x1111UL;	/* E: 128fs */
}

/* Run the proven chain fresh for one candidate: stop FSI,
 * codec off + power restore if it was on, FCLKACR
 * two-step (set while stopped, then run; one-step writes
 * do not latch), SPU/MSTP stop bits off, PFC FSI-A pins,
 * FSI init, codec power on, codec init with the last two
 * writes held back until silence is clocking (click fix),
 * silence prefill, start. Returns 52 on success. */
static int run_candidate_chain(int cand)
{
	unsigned long run = cand_fclk(cand, orig_fclk);
	int done, i;

	FSI_REG(FSI_CLK_RST) = 0;
	if (power_touched) {
		codec_seq(codec_off_tbl, 5);
		PCDR_REG = orig_pcdr;
		PUDR_REG = orig_pudr;
		power_touched = 0;
		delay_loops(2000000L);	/* power settle */
	}
	CPG_FCLKACR = run | 0x100UL;	/* set while stopped */
	delay_1ms();
	CPG_FCLKACR = run;		/* then run */
	CPG_SPUCLKCR = orig_spu & ~0x100UL;
	CPG_MSTPCR2 = orig_mstp & ~0x200UL;
	/* PTU1/PTU2/PTU5 -> function 00 (FSI); PTU0 stays
	 * GPIO output (codec power). */
	PUCR_REG = (uint16_t)(orig_pucr & ~0x0C3C);
	fsi_init_ckg(cand_ckg1(cand));

	power_touched = 1;
	PCDR_REG = (uint8_t)(orig_pcdr | 0x02);
	PUDR_REG = (uint8_t)(orig_pudr | 0x01);
	delay_loops(2000000L);		/* power settle */

	done = codec_seq(codec_init_tbl, 50);
	if (done != 50)
		return done;

	fifo_frames = (int)((256UL <<
		(FSI_REG(FSI_FIFO_SZ) & 7UL)) / 2UL);
	fifo_limit = fifo_frames > 4 ? fifo_frames - 4
				     : fifo_frames;
	/* FIFO clear, silence prefill, start clocks. */
	FSI_REG(FSI_DOFF_CTL) = 0x100000UL;
	FSI_REG(FSI_DOFF_CTL) = 0x100000UL | 1UL;
	for (i = 0; i < fifo_frames / 2; i++) {
		FSI_REG(FSI_DODT) = 0;
		FSI_REG(FSI_DODT) = 0;
		pushed_frames++;
	}
	FSI_REG(FSI_CLK_RST) = 1;
	delay_loops(2000000L);		/* PLL/DAC settle */
	settle_silence(4000000L);
	done += codec_seq(codec_init_tbl + 50, 1);	/* 00=D4 */
	if (done != 51)
		return done;
	settle_silence(4000000L);
	done += codec_seq(codec_final_tbl, 1);		/* 02=B1 */
	if (done != 52)
		return done;
	settle_silence(4000000L);
	return done;
}

static int rtc_seconds(void)
{
	struct rtc_time tm;
	rtc_get_time(&tm);
	return bcd2bin(tm.seconds);
}

/* Measure fs over a 1-second RTC window: wait for a
 * second boundary while feeding silence, then count
 * consumed frames (FIFO level corrected) until the next
 * boundary. Returns fs, or -1 on failure. Poll-bounded
 * so a dead RTC cannot hang startup. */
static int measure_fs_rtc(void)
{
	int sec0, sec, lvl0;
	long pushed0, consumed, polls;

	sec0 = rtc_seconds();
	for (polls = 0; ; polls++) {
		feed_silence();
		sec = rtc_seconds();
		if (sec != sec0)
			break;
		if (polls > 30000000L)
			return -1;
	}
	pushed0 = pushed_frames;
	lvl0 = fifo_level();
	sec0 = sec;
	for (polls = 0; ; polls++) {
		feed_silence();
		sec = rtc_seconds();
		if (sec != sec0)
			break;
		if (polls > 30000000L)
			return -1;
	}
	consumed = (pushed_frames - pushed0) -
		   (fifo_level() - lvl0);
	if (consumed < 500 || consumed > 96000)
		return -1;
	return (int)consumed;
}

/* Smallest measured rate in 8000-22050 Hz; else fastest
 * below 8000; else smallest above; else -1. */
static int pick_candidate(const int fs[NCAND])
{
	int i, best = -1;
	for (i = 0; i < NCAND; i++)
		if (fs[i] >= 8000 && fs[i] <= 22050 &&
		    (best < 0 || fs[i] < fs[best]))
			best = i;
	if (best >= 0) return best;
	for (i = 0; i < NCAND; i++)
		if (fs[i] > 0 && fs[i] < 8000 &&
		    (best < 0 || fs[i] > fs[best]))
			best = i;
	if (best >= 0) return best;
	for (i = 0; i < NCAND; i++)
		if (fs[i] > 22050 &&
		    (best < 0 || fs[i] < fs[best]))
			best = i;
	return best;
}

int exaudio_init(void)
{
	static const int order[NCAND] = {2, 3, 0, 4, 1};
	int cand_fs[NCAND];
	int cand, best, oi, done;

	audio_on = 0;
	clocks_touched = 0;
	power_touched = 0;
	pushed_frames = 0;
	fifo_frames = 128;
	fifo_limit = fifo_frames - 4;
	config_name = "-";
	for (cand = 0; cand < NCAND; cand++)
		cand_fs[cand] = -1;

	/* Save every original before touching anything. */
	orig_fclk = CPG_FCLKACR;
	orig_spu = CPG_SPUCLKCR;
	orig_mstp = CPG_MSTPCR2;
	orig_pucr = PUCR_REG;
	orig_pcdr = PCDR_REG;
	orig_pudr = PUDR_REG;
	orig_do_fmt = FSI_REG(FSI_DO_FMT);
	orig_di_fmt = FSI_REG(FSI_DI_FMT);
	orig_ckg1 = FSI_REG(FSI_CKG1);
	orig_ckg2 = FSI_REG(FSI_CKG2);
	orig_doff_ctl = FSI_REG(FSI_DOFF_CTL);
	orig_clk_rst = FSI_REG(FSI_CLK_RST);
	orig_soft_rst = FSI_REG(FSI_SOFT_RST);
	clocks_touched = 1;

	/* Try candidate C first; accept at once when it
	 * measures in the 8000 Hz class (the running chain
	 * is already the proven state). Otherwise measure
	 * the rest and select. */
	best = -1;
	for (oi = 0; oi < NCAND; oi++) {
		cand = order[oi];
		done = run_candidate_chain(cand);
		if (done == 52)
			cand_fs[cand] = measure_fs_rtc();
		if (oi == 0 && cand_fs[cand] >= 7000 &&
		    cand_fs[cand] <= 12000) {
			best = cand;
			break;
		}
	}
	if (best < 0) {
		best = pick_candidate(cand_fs);
		if (best < 0) {
			hw_restore(1);
			return 0;	/* silent fallback */
		}
		/* Re-run the winner fresh so the playing
		 * state is exactly a proven state. */
		done = run_candidate_chain(best);
		if (done != 52) {
			hw_restore(1);
			return 0;
		}
	}
	config_name = cand_name[best];
	audio_on = 1;
	return cand_fs[best];
}

void exaudio_close(void)
{
	if (clocks_touched || power_touched)
		hw_restore(1);
	audio_on = 0;
}
