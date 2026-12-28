#include "aios_audio.h"
#include <stdio.h>
#include <string.h>
#ifndef AIOS_NO_AUDIO
#include <tinyalsa/asoundlib.h>
static struct pcm *pout, *pin;
static char aerr[160];
static int vol_pct = 70;
static void mset(struct mixer *m, const char *n, const char *v)
{
	struct mixer_ctl *c = mixer_get_ctl_by_name(m, n);
	if (!c) return;
	if (mixer_ctl_get_type(c) == MIXER_CTL_TYPE_ENUM) mixer_ctl_set_enum_by_string(c, v);
	else { int x = 0; sscanf(v, "%d", &x); for (unsigned i = 0; i < mixer_ctl_get_num_values(c); i++) mixer_ctl_set_value(c, i, x); }
}
static void route_out(int on)
{
	struct mixer *m = mixer_open(0);
	if (!m) return;
	if (on) {
		mset(m, "RX_CODEC_DMA_RX_0 Audio Mixer MultiMedia1", "1");
		mset(m, "RX_MACRO RX0 MUX", "AIF1_PB"); mset(m, "RX_MACRO RX1 MUX", "AIF1_PB");
		mset(m, "RX INT0_1 MIX1 INP0", "RX0"); mset(m, "RX INT1_1 MIX1 INP0", "RX1");
		mset(m, "RX INT0 DEM MUX", "CLSH_DSM_OUT"); mset(m, "RX INT1 DEM MUX", "CLSH_DSM_OUT");
		mset(m, "HPHL_RDAC Switch", "1"); mset(m, "HPHR_RDAC Switch", "1");
		mset(m, "HPHL Switch", "1"); mset(m, "HPHR Switch", "1"); mset(m, "CLSH Switch", "1");
		mset(m, "HPHL Volume", "18"); mset(m, "HPHR Volume", "18");
		char v[8]; snprintf(v, sizeof v, "%d", 40 + vol_pct * 44 / 100);	/* digital 40..84 (84 = 0 dB) */
		mset(m, "RX_RX0 Digital Volume", v); mset(m, "RX_RX1 Digital Volume", v);
	} else {
		mset(m, "HPHL Switch", "0"); mset(m, "HPHR Switch", "0");
		mset(m, "RX_CODEC_DMA_RX_0 Audio Mixer MultiMedia1", "0");
	}
	mixer_close(m);
}
void aios_set_volume(int pct)
{
	vol_pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
	if (!pout) return;
	struct mixer *m = mixer_open(0);
	if (!m) return;
	char v[8]; snprintf(v, sizeof v, "%d", vol_pct ? 40 + vol_pct * 44 / 100 : 0);
	mset(m, "RX_RX0 Digital Volume", v); mset(m, "RX_RX1 Digital Volume", v);
	mixer_close(m);
}
int aios_play_open(void)
{
	if (pout) return 0;
	route_out(1);
	struct pcm_config c = { .channels = 2, .rate = 48000, .period_size = 1536, .period_count = 4, .format = PCM_FORMAT_S16_LE };
	pout = pcm_open(0, 0, PCM_OUT, &c);
	if (!pout || !pcm_is_ready(pout)) {
		snprintf(aerr, sizeof aerr, "sound output: %s", pout ? pcm_get_error(pout) : "no device");
		if (pout) pcm_close(pout);
		pout = NULL; route_out(0); return -1;
	}
	return 0;
}
int aios_play_write(const int16_t *f, int n) { return pout ? pcm_writei(pout, f, n) : -1; }
void aios_play_close(void) { if (pout) { pcm_close(pout); pout = NULL; route_out(0); } }
static void route_in(int on)
{
	struct mixer *m = mixer_open(0);
	if (!m) return;
	if (on) {
		mset(m, "MultiMedia3 Mixer VA_CODEC_DMA_TX_0", "1"); mset(m, "VA_AIF1_CAP Mixer DEC0", "1");
		mset(m, "VA DEC0 MUX", "VA_DMIC"); mset(m, "VA DMIC MUX0", "DMIC2"); mset(m, "VA_DEC0 Volume", "108");
	} else { mset(m, "VA_AIF1_CAP Mixer DEC0", "0"); mset(m, "MultiMedia3 Mixer VA_CODEC_DMA_TX_0", "0"); }
	mixer_close(m);
}
int aios_rec_open(void)
{
	if (pin) return 0;
	route_in(1);
	struct pcm_config c = { .channels = 1, .rate = 48000, .period_size = 1024, .period_count = 4, .format = PCM_FORMAT_S16_LE };
	pin = pcm_open(0, 2, PCM_IN, &c);
	if (!pin || !pcm_is_ready(pin)) {
		snprintf(aerr, sizeof aerr, "microphone: %s", pin ? pcm_get_error(pin) : "no device");
		if (pin) pcm_close(pin);
		pin = NULL; route_in(0); return -1;
	}
	return 0;
}
int aios_rec_read(int16_t *f, int n) { return pin ? pcm_readi(pin, f, n) : -1; }
void aios_rec_close(void) { if (pin) { pcm_close(pin); pin = NULL; route_in(0); } }
const char *aios_audio_error(void) { return aerr; }
#else	/* host preview: no sound */
#include <unistd.h>
int aios_play_open(void) { return 0; }
int aios_play_write(const int16_t *f, int n) { (void)f; usleep(n * 1000000LL / 48000); return n; }
void aios_play_close(void) {}
void aios_set_volume(int p) { (void)p; }
int aios_rec_open(void) { return 0; }
int aios_rec_read(int16_t *f, int n) { for (int i = 0; i < n; i++) f[i] = (int16_t)((i * 37) % 4000 - 2000); usleep(n * 1000000LL / 48000); return n; }
void aios_rec_close(void) {}
const char *aios_audio_error(void) { return ""; }
#endif
