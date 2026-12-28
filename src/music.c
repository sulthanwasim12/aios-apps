/* AIOS Music: plays MP3 and WAV files from /data/home/Music through a wired
 * headset (USB-C analog adapter). */
#include "aios_app.h"
#include "aios_audio.h"
#define MINIMP3_IMPLEMENTATION
#include "minimp3.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/stat.h>

#define MUSIC_DIR "/data/home/Music"
static char files[200][256]; static int nfiles, cur = -1;
static lv_obj_t *list, *title_l, *time_l, *bar, *play_btn, *msg_l, *vol;
static volatile int playing, paused, stop_req, skip;	/* skip: +1 next, -1 prev */
static volatile long pos_ms, len_ms;
static pthread_t th; static int th_on;

static int cmpf(const void *a, const void *b) { return strcasecmp(a, b); }
static void scan(void)
{
	nfiles = 0;
	mkdir("/data/home", 0755); mkdir(MUSIC_DIR, 0755);
	DIR *d = opendir(MUSIC_DIR); struct dirent *e;
	while (d && (e = readdir(d)) && nfiles < 200) {
		const char *x = strrchr(e->d_name, '.');
		if (x && (!strcasecmp(x, ".mp3") || !strcasecmp(x, ".wav"))) snprintf(files[nfiles++], 256, "%s", e->d_name);
	}
	if (d) closedir(d);
	qsort(files, nfiles, sizeof files[0], cmpf);
}

/* write samples (any rate, 1-2 ch) as 48 kHz stereo */
static int16_t obuf[4096 * 2];
static double rpos; static int16_t lastl, lastr;
static int out_pcm(const int16_t *in, int n, int ch, int rate)
{
	double step = (double)rate / 48000.0;
	int o = 0;
	while (rpos < n) {
		int i = (int)rpos; double f = rpos - i;
		int16_t l0 = i == 0 ? lastl : in[(i - 1) * ch], r0 = i == 0 ? lastr : in[(i - 1) * ch + (ch > 1)];
		int16_t l1 = in[i * ch], r1 = in[i * ch + (ch > 1)];
		obuf[o * 2] = (int16_t)(l0 + (l1 - l0) * f);
		obuf[o * 2 + 1] = (int16_t)(r0 + (r1 - r0) * f);
		if (++o == 4096) { if (aios_play_write(obuf, o) < 0) return -1; o = 0; }
		rpos += step;
	}
	rpos -= n;
	lastl = in[(n - 1) * ch]; lastr = in[(n - 1) * ch + (ch > 1)];
	if (o && aios_play_write(obuf, o) < 0) return -1;
	return 0;
}
static void *player(void *u)
{
	(void)u;
	while (!stop_req && cur >= 0 && cur < nfiles) {
		char p[400]; snprintf(p, sizeof p, "%s/%s", MUSIC_DIR, files[cur]);
		FILE *f = fopen(p, "rb");
		if (!f) break;
		fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
		if (sz <= 0 || sz > 200L * 1024 * 1024) { fclose(f); break; }
		uint8_t *data = malloc(sz);
		if (!data || fread(data, 1, sz, f) != (size_t)sz) { fclose(f); free(data); break; }
		fclose(f);
		rpos = 0; lastl = lastr = 0; pos_ms = 0; len_ms = 0; skip = 0;
		const char *x = strrchr(files[cur], '.');
		if (x && !strcasecmp(x, ".wav") && sz > 44 && !memcmp(data, "RIFF", 4)) {
			int ch = data[22], rate = data[24] | data[25] << 8 | data[26] << 16, bits = data[34];
			/* find the data chunk */
			long off = 12; long dlen = 0;
			while (off + 8 < sz) { long cl = data[off+4] | data[off+5] << 8 | data[off+6] << 16 | (long)data[off+7] << 24;
				if (!memcmp(data + off, "data", 4)) { dlen = cl; off += 8; break; } off += 8 + cl; }
			if (bits == 16 && ch >= 1 && ch <= 2 && rate > 0 && dlen > 0) {
				if (off + dlen > sz) dlen = sz - off;
				long frames = dlen / (2 * ch);
				len_ms = frames * 1000 / rate;
				for (long i = 0; i < frames && !stop_req && !skip; ) {
					if (paused) { usleep(50000); continue; }
					long n = frames - i > 2048 ? 2048 : frames - i;
					if (out_pcm((int16_t *)(data + off) + i * ch, n, ch, rate) < 0) { stop_req = 1; break; }
					i += n; pos_ms = i * 1000 / rate;
				}
			}
		} else {
			static mp3dec_t dec; mp3dec_init(&dec);
			mp3dec_frame_info_t info; static int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
			/* estimate the length from the first frame's bitrate */
			long o = 0; int first = 1; long done = 0;
			while (o < sz && !stop_req && !skip) {
				if (paused) { usleep(50000); continue; }
				int s = mp3dec_decode_frame(&dec, data + o, sz - o, pcm, &info);
				if (!info.frame_bytes) break;
				o += info.frame_bytes;
				if (!s) continue;
				if (first && info.bitrate_kbps) { len_ms = sz * 8 / info.bitrate_kbps; first = 0; }
				if (out_pcm(pcm, s, info.channels, info.hz) < 0) { stop_req = 1; break; }
				done += s; pos_ms = done * 1000 / info.hz;
			}
		}
		free(data);
		if (stop_req) break;
		int sk = skip;
		cur = sk < 0 ? (cur > 0 ? cur - 1 : 0) : cur + 1;	/* end of song or next */
		if (cur >= nfiles) { cur = -1; break; }
	}
	aios_play_close();
	playing = 0;
	return NULL;
}
static void stop_thread(void)
{
	if (!th_on) return;
	stop_req = 1; pthread_join(th, NULL); th_on = 0; stop_req = 0;
}
static void play_index(int i)
{
	stop_thread();
	if (i < 0 || i >= nfiles) return;
	if (aios_play_open()) { lv_label_set_text_fmt(msg_l, "Cannot play: %s", aios_audio_error()); return; }
	cur = i; paused = 0; playing = 1;
	pthread_create(&th, NULL, player, NULL); th_on = 1;
}
static void item_cb(lv_event_t *e) { play_index((int)(intptr_t)lv_event_get_user_data(e)); }
static void play_cb(lv_event_t *e) { (void)e; if (!playing) play_index(cur >= 0 ? cur : 0); else paused = !paused; }
static void next_cb(lv_event_t *e) { (void)e; if (playing) skip = 1; }
static void prev_cb(lv_event_t *e) { (void)e; if (playing) { if (pos_ms > 3000) play_index(cur); else skip = -1; } }
static void vol_cb(lv_event_t *e) { (void)e; aios_set_volume(lv_slider_get_value(vol)); }
static void tick(lv_timer_t *t)
{
	(void)t;
	static int lastcur = -2;
	if (cur != lastcur) {
		lastcur = cur;
		lv_label_set_text(title_l, cur >= 0 ? files[cur] : (nfiles ? "Tap a song" : "No music yet"));
		for (int i = 0; i < (int)lv_obj_get_child_count(list); i++) {
			lv_obj_t *b = lv_obj_get_child(list, i);
			lv_obj_set_style_bg_color(b, lv_color_hex(i == cur ? AIOS_BAR : AIOS_CARD), 0);
		}
	}
	lv_label_set_text(lv_obj_get_child(play_btn, 0), playing && !paused ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
	char b[64];
	snprintf(b, sizeof b, "%ld:%02ld / %ld:%02ld", pos_ms / 60000, (pos_ms / 1000) % 60, len_ms / 60000, (len_ms / 1000) % 60);
	lv_label_set_text(time_l, playing ? b : "");
	lv_bar_set_value(bar, len_ms > 0 ? (int)(pos_ms * 1000 / len_ms) : 0, LV_ANIM_OFF);
}
static lv_obj_t *ctl(lv_obj_t *r, const char *s, lv_event_cb_t cb, uint32_t col)
{
	lv_obj_t *b = aios_button(r, s, cb, col, NULL);
	lv_obj_set_flex_grow(b, 1);
	lv_obj_set_style_text_font(b, &lv_font_montserrat_48, 0);
	return b;
}
int main(void)
{
	lv_obj_t *c = aios_app_begin("Music");
	scan();
	title_l = aios_label(c, "", &lv_font_montserrat_40, AIOS_ICON);
	lv_label_set_long_mode(title_l, LV_LABEL_LONG_DOT);
	bar = lv_bar_create(c);
	lv_obj_set_size(bar, lv_pct(100), 24);
	lv_bar_set_range(bar, 0, 1000);
	time_l = aios_label(c, "", &lv_font_montserrat_28, AIOS_TEXT2);
	lv_obj_t *r = aios_row(c);
	ctl(r, LV_SYMBOL_PREV, prev_cb, AIOS_CARD);
	play_btn = ctl(r, LV_SYMBOL_PLAY, play_cb, AIOS_PRIMARY);
	ctl(r, LV_SYMBOL_NEXT, next_cb, AIOS_CARD);
	lv_obj_t *vr = aios_row(c);
	lv_obj_t *vl = lv_label_create(vr); lv_label_set_text(vl, LV_SYMBOL_VOLUME_MID);
	vol = lv_slider_create(vr);
	lv_obj_set_flex_grow(vol, 1); lv_obj_set_height(vol, 40);
	lv_obj_set_style_margin_top(vol, 20, 0); lv_obj_set_style_margin_right(vol, 30, 0);
	lv_slider_set_range(vol, 0, 100); lv_slider_set_value(vol, 70, LV_ANIM_OFF);
	lv_obj_add_event_cb(vol, vol_cb, LV_EVENT_VALUE_CHANGED, NULL);
	list = lv_obj_create(c);
	lv_obj_set_width(list, lv_pct(100)); lv_obj_set_flex_grow(list, 1);
	lv_obj_set_style_bg_opa(list, 0, 0); lv_obj_set_style_border_width(list, 0, 0); lv_obj_set_style_pad_all(list, 0, 0);
	lv_obj_set_style_pad_row(list, 16, 0); lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
	for (int i = 0; i < nfiles; i++) {
		lv_obj_t *b = lv_button_create(list);
		lv_obj_set_size(b, lv_pct(100), 120);
		lv_obj_set_style_radius(b, 22, 0);
		lv_obj_set_style_bg_color(b, lv_color_hex(AIOS_CARD), 0);
		lv_obj_t *l = lv_label_create(b);
		lv_label_set_text_fmt(l, LV_SYMBOL_AUDIO "  %s", files[i]);
		lv_label_set_long_mode(l, LV_LABEL_LONG_DOT); lv_obj_set_width(l, lv_pct(100));
		lv_obj_set_style_text_font(l, &lv_font_montserrat_32, 0);
		lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
		lv_obj_add_event_cb(b, item_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
	}
	msg_l = aios_label(c, nfiles ? "Plays through a wired headset (USB-C adapter). The speakers are off in AIOS."
			   : "Copy MP3 or WAV files to /data/home/Music (use RUN-copy-music.bat on the PC).\nPlays through a wired headset (USB-C adapter).",
			   &lv_font_montserrat_28, AIOS_TEXT2);
	lv_timer_create(tick, 250, NULL);
	tick(NULL);
#ifdef AIOS_PREVIEW
	aios_preview_save("pv-music.ppm");
	return 0;
#endif
	int rc = aios_app_run();
	stop_thread();
	return rc;
}
