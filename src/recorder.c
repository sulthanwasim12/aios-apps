/* AIOS Recorder: records from the main microphone to WAV (48 kHz mono) and
 * plays recordings back through a wired headset. */
#include "aios_app.h"
#include "aios_audio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <pthread.h>
#include <unistd.h>
#include <time.h>
#include <math.h>

static lv_obj_t *rec_btn, *time_l, *meter, *list, *msg_l;
static volatile int recording, playing, stop_req;
static volatile long rec_frames; static volatile int level;
static pthread_t th; static int th_on;
static char cur_path[300];
static char names[200][64]; static int nn;
static int del_armed = -1;

static void wav_header(FILE *f, long frames)
{
	long data = frames * 2;
	uint8_t h[44] = "RIFF____WAVEfmt ";
	uint32_t v;
	v = 36 + data; memcpy(h + 4, &v, 4);
	v = 16; memcpy(h + 16, &v, 4);
	uint16_t s = 1; memcpy(h + 20, &s, 2); s = 1; memcpy(h + 22, &s, 2);
	v = 48000; memcpy(h + 24, &v, 4); v = 96000; memcpy(h + 28, &v, 4);
	s = 2; memcpy(h + 32, &s, 2); s = 16; memcpy(h + 34, &s, 2);
	memcpy(h + 36, "data", 4); v = data; memcpy(h + 40, &v, 4);
	fseek(f, 0, SEEK_SET); fwrite(h, 1, 44, f);
}
static void *rec_thread(void *u)
{
	(void)u;
	FILE *f = fopen(cur_path, "wb");
	if (!f) { recording = 0; return NULL; }
	wav_header(f, 0);
	static int16_t b[1024];
	rec_frames = 0;
	while (!stop_req) {
		int r = aios_rec_read(b, 1024);
		if (r < 0) break;
		int pk = 0; for (int i = 0; i < 1024; i++) { int a = abs(b[i]); if (a > pk) pk = a; }
		level = pk;
		fwrite(b, 2, 1024, f);
		rec_frames += 1024;
		if (rec_frames > 48000L * 60 * 60) break;	/* 1 hour max */
	}
	aios_rec_close();
	wav_header(f, rec_frames);
	fflush(f); fsync(fileno(f)); fclose(f);
	recording = 0;
	return NULL;
}
static void *play_thread(void *u)
{
	(void)u;
	FILE *f = fopen(cur_path, "rb");
	if (f) {
		fseek(f, 44, SEEK_SET);
		static int16_t m[2048], s[4096];
		size_t n;
		while (!stop_req && (n = fread(m, 2, 2048, f)) > 0) {
			for (size_t i = 0; i < n; i++) s[2 * i] = s[2 * i + 1] = m[i];
			if (aios_play_write(s, n) < 0) break;
		}
		fclose(f);
	}
	aios_play_close();
	playing = 0;
	return NULL;
}
static void stop_all(void) { if (th_on) { stop_req = 1; pthread_join(th, NULL); th_on = 0; stop_req = 0; } }
static int cmpn(const void *a, const void *b) { return strcmp(b, a); }
static void play_cb(lv_event_t *e);
static void del_cb(lv_event_t *e);
static void refresh(void)
{
	nn = 0;
	DIR *d = opendir(aios_app_datadir()); struct dirent *e;
	while (d && (e = readdir(d)) && nn < 200) if (!strncmp(e->d_name, "rec-", 4) && strstr(e->d_name, ".wav")) snprintf(names[nn++], 64, "%s", e->d_name);
	if (d) closedir(d);
	qsort(names, nn, sizeof names[0], cmpn);
	lv_obj_clean(list);
	for (int i = 0; i < nn; i++) {
		char p[400]; snprintf(p, sizeof p, "%s/%s", aios_app_datadir(), names[i]);
		FILE *f = fopen(p, "rb"); long sz = 0; if (f) { fseek(f, 0, SEEK_END); sz = ftell(f); fclose(f); }
		long secs = sz > 44 ? (sz - 44) / 96000 : 0;
		lv_obj_t *r = aios_row(list);
		lv_obj_t *b = aios_button(r, "", play_cb, AIOS_CARD, (void *)(intptr_t)i);
		lv_obj_set_flex_grow(b, 1); lv_obj_set_height(b, 120);
		char t[96]; /* rec-YYYYmmdd-HHMMSS.wav */
		snprintf(t, sizeof t, LV_SYMBOL_PLAY "  %.4s-%.2s-%.2s %.2s:%.2s  (%ld:%02ld)", names[i] + 4, names[i] + 8, names[i] + 10,
			 names[i] + 13, names[i] + 15, secs / 60, secs % 60);
		lv_label_set_text(lv_obj_get_child(b, 0), t);
		lv_obj_set_style_text_font(lv_obj_get_child(b, 0), &lv_font_montserrat_32, 0);
		lv_obj_t *x = aios_button(r, i == del_armed ? "Sure?" : LV_SYMBOL_TRASH, del_cb, AIOS_DANGER, (void *)(intptr_t)i);
		lv_obj_set_width(x, 170); lv_obj_set_height(x, 120);
	}
	if (!nn) aios_label(list, "No recordings yet.", &lv_font_montserrat_32, AIOS_TEXT2);
}
static void rec_cb(lv_event_t *e)
{
	(void)e;
	if (recording) { stop_all(); refresh(); return; }
	stop_all();
	if (aios_rec_open()) { lv_label_set_text_fmt(msg_l, "Cannot record: %s", aios_audio_error()); return; }
	time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm);
	char ts[32]; strftime(ts, sizeof ts, "%Y%m%d-%H%M%S", &tm);
	snprintf(cur_path, sizeof cur_path, "%s/rec-%s.wav", aios_app_datadir(), ts);
	recording = 1; del_armed = -1;
	pthread_create(&th, NULL, rec_thread, NULL); th_on = 1;
}
static void play_cb(lv_event_t *e)
{
	int i = (int)(intptr_t)lv_event_get_user_data(e);
	int was = playing;
	stop_all();
	if (was) return;	/* tap again = stop */
	if (aios_play_open()) { lv_label_set_text_fmt(msg_l, "Cannot play: %s", aios_audio_error()); return; }
	snprintf(cur_path, sizeof cur_path, "%s/%s", aios_app_datadir(), names[i]);
	playing = 1;
	pthread_create(&th, NULL, play_thread, NULL); th_on = 1;
}
static void del_do(void *u)
{
	int i = (int)(intptr_t)u;
	if (del_armed != i) { del_armed = i; refresh(); return; }
	char p[400]; snprintf(p, sizeof p, "%s/%s", aios_app_datadir(), names[i]);
	stop_all(); unlink(p); del_armed = -1; refresh();
}
static void del_cb(lv_event_t *e) { lv_async_call(del_do, lv_event_get_user_data(e)); }
static void tick(lv_timer_t *t)
{
	(void)t;
	static int was = -1;
	if (recording != was) {
		was = recording;
		lv_label_set_text(lv_obj_get_child(rec_btn, 0), recording ? LV_SYMBOL_STOP "  Stop" : LV_SYMBOL_AUDIO "  Record");
		lv_obj_set_style_bg_color(rec_btn, lv_color_hex(recording ? AIOS_DANGER : AIOS_PRIMARY), 0);
		if (!recording) refresh();
	}
	long s = rec_frames / 48000;
	if (recording) lv_label_set_text_fmt(time_l, "%ld:%02ld", s / 60, s % 60);
	else lv_label_set_text(time_l, playing ? "Playing (tap the recording to stop)" : "");
	lv_bar_set_value(meter, recording ? (int)(level > 0 ? 20 * log10(level / 32768.0) + 60 : 0) : 0, LV_ANIM_OFF);
}
int main(void)
{
	lv_obj_t *c = aios_app_begin("Recorder");
	rec_btn = aios_button(c, LV_SYMBOL_AUDIO "  Record", rec_cb, AIOS_PRIMARY, NULL);
	lv_obj_set_height(rec_btn, 220);
	time_l = aios_label(c, "", &lv_font_montserrat_48, AIOS_TEXT);
	lv_obj_set_style_text_align(time_l, LV_TEXT_ALIGN_CENTER, 0);
	meter = lv_bar_create(c);
	lv_obj_set_size(meter, lv_pct(100), 30);
	lv_bar_set_range(meter, 0, 60);
	list = lv_obj_create(c);
	lv_obj_set_width(list, lv_pct(100)); lv_obj_set_flex_grow(list, 1);
	lv_obj_set_style_bg_opa(list, 0, 0); lv_obj_set_style_border_width(list, 0, 0); lv_obj_set_style_pad_all(list, 0, 0);
	lv_obj_set_style_pad_row(list, 16, 0); lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
	msg_l = aios_label(c, "Recordings stay on the phone. Playback needs a wired headset (USB-C adapter).", &lv_font_montserrat_28, AIOS_TEXT2);
	refresh();
	lv_timer_create(tick, 100, NULL);
#ifdef AIOS_PREVIEW
	aios_preview_tap(540, 410);
	aios_preview_step(1500);
	aios_preview_save("pv-recorder-1.ppm");
	aios_preview_tap(540, 410);
	aios_preview_step(300);
	aios_preview_save("pv-recorder-2.ppm");
	return 0;
#endif
	int rc = aios_app_run();
	stop_all();
	return rc;
}
