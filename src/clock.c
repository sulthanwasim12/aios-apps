/* AIOS Clock: time, stopwatch and countdown timer (the app must stay open
 * for the timer to ring: it vibrates when time is up). */
#include "aios_app.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static lv_obj_t *now_l, *date_l, *sw_l, *sw_btn, *tm_l, *tm_btn, *tm_msg;
static uint32_t sw_start, sw_acc; static int sw_run;
static int tm_set = 300, tm_run, tm_ring; static uint32_t tm_end, tm_left_ms;

static void fmt_ms(uint32_t ms, char *b, int n, int cs)
{
	uint32_t s = ms / 1000;
	if (cs) snprintf(b, n, "%02u:%02u.%02u", s / 60, s % 60, (ms % 1000) / 10);
	else if (s >= 3600) snprintf(b, n, "%u:%02u:%02u", s / 3600, (s / 60) % 60, s % 60);
	else snprintf(b, n, "%02u:%02u", s / 60, s % 60);
}
static void set_btn(lv_obj_t *b, const char *t, uint32_t col)
{
	lv_label_set_text(lv_obj_get_child(b, 0), t);
	lv_obj_set_style_bg_color(b, lv_color_hex(col), 0);
}
static void tick(lv_timer_t *t)
{
	(void)t;
	char b[64];
	time_t now = time(NULL); struct tm tm; localtime_r(&now, &tm);
	strftime(b, sizeof b, "%H:%M:%S", &tm); lv_label_set_text(now_l, b);
	strftime(b, sizeof b, "%A %d %B %Y", &tm); lv_label_set_text(date_l, tm.tm_year < 100 ? "Clock not set" : b);
	uint32_t sw = sw_acc + (sw_run ? aios_ms() - sw_start : 0);
	fmt_ms(sw, b, sizeof b, 1); lv_label_set_text(sw_l, b);
	uint32_t left = tm_run ? (aios_ms() < tm_end ? tm_end - aios_ms() : 0) : (tm_left_ms ? tm_left_ms : tm_set * 1000u);
	if (tm_run && left == 0) { tm_run = 0; tm_ring = 1; tm_left_ms = 0; set_btn(tm_btn, LV_SYMBOL_STOP " Stop", AIOS_DANGER); lv_label_set_text(tm_msg, "Time's up!"); aios_notify("Timer", "Time's up!"); }
	fmt_ms(left + (tm_run ? 999 : 0), b, sizeof b, 0); lv_label_set_text(tm_l, b);
	static uint32_t last_buzz;
	if (tm_ring && aios_ms() - last_buzz > 1200) { last_buzz = aios_ms(); aios_app_vibrate(600); }
}
static void sw_cb(lv_event_t *e)
{
	(void)e;
	if (sw_run) { sw_acc += aios_ms() - sw_start; sw_run = 0; set_btn(sw_btn, LV_SYMBOL_PLAY " Start", AIOS_PRIMARY); }
	else { sw_start = aios_ms(); sw_run = 1; set_btn(sw_btn, LV_SYMBOL_PAUSE " Pause", AIOS_ACCENT); }
}
static void sw_reset(lv_event_t *e) { (void)e; sw_run = 0; sw_acc = 0; set_btn(sw_btn, LV_SYMBOL_PLAY " Start", AIOS_PRIMARY); }
static void tm_adj(lv_event_t *e)
{
	if (tm_run || tm_ring) return;
	int d = (int)(intptr_t)lv_event_get_user_data(e);
	tm_left_ms = 0;
	tm_set += d; if (tm_set < 10) tm_set = 10; if (tm_set > 99 * 60) tm_set = 99 * 60;
}
static void tm_cb(lv_event_t *e)
{
	(void)e;
	if (tm_ring) { tm_ring = 0; lv_label_set_text(tm_msg, ""); set_btn(tm_btn, LV_SYMBOL_PLAY " Start", AIOS_PRIMARY); return; }
	if (tm_run) { tm_left_ms = tm_end - aios_ms(); tm_run = 0; set_btn(tm_btn, LV_SYMBOL_PLAY " Resume", AIOS_PRIMARY); }
	else { tm_end = aios_ms() + (tm_left_ms ? tm_left_ms : tm_set * 1000u); tm_run = 1; set_btn(tm_btn, LV_SYMBOL_PAUSE " Pause", AIOS_ACCENT); lv_label_set_text(tm_msg, "Keep the app open; it vibrates at zero."); }
}
static void tm_reset(lv_event_t *e) { (void)e; tm_run = 0; tm_ring = 0; tm_left_ms = 0; lv_label_set_text(tm_msg, ""); set_btn(tm_btn, LV_SYMBOL_PLAY " Start", AIOS_PRIMARY); }

static lv_obj_t *big(lv_obj_t *p, int scale)
{
	lv_obj_t *l = lv_label_create(p);
	lv_obj_set_style_text_font(l, &lv_font_montserrat_48, 0);
	lv_obj_set_style_transform_scale(l, scale, 0);
	lv_obj_set_width(l, lv_pct(100));
	lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
	lv_obj_set_style_margin_top(l, 80, 0);
	lv_obj_set_style_margin_bottom(l, 80, 0);
	return l;
}

int main(void)
{
	lv_obj_t *c = aios_app_begin("Clock");
	lv_obj_set_style_pad_all(c, 0, 0);
	lv_obj_t *tv = lv_tabview_create(c);
	lv_obj_set_size(tv, lv_pct(100), lv_pct(100));
	lv_tabview_set_tab_bar_size(tv, 140);
	lv_obj_set_style_bg_color(tv, lv_color_hex(AIOS_BG), 0);
	lv_obj_t *tb = lv_tabview_get_tab_bar(tv);
	lv_obj_set_style_bg_color(tb, lv_color_hex(AIOS_CARD), 0);
	lv_obj_set_style_text_font(tb, &lv_font_montserrat_32, 0);
	lv_obj_t *t1 = lv_tabview_add_tab(tv, "Clock");
	lv_obj_t *t2 = lv_tabview_add_tab(tv, "Stopwatch");
	lv_obj_t *t3 = lv_tabview_add_tab(tv, "Timer");
	lv_obj_t *ts[] = { t1, t2, t3 };
	for (int i = 0; i < 3; i++) { lv_obj_set_flex_flow(ts[i], LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_all(ts[i], 40, 0); lv_obj_set_style_pad_row(ts[i], 30, 0); }

	now_l = big(t1, 700);
	date_l = aios_label(t1, "", &lv_font_montserrat_40, AIOS_TEXT2);
	lv_obj_set_style_text_align(date_l, LV_TEXT_ALIGN_CENTER, 0);

	sw_l = big(t2, 560);
	lv_obj_t *r = aios_row(t2);
	sw_btn = aios_button(r, LV_SYMBOL_PLAY " Start", sw_cb, AIOS_PRIMARY, NULL); lv_obj_set_flex_grow(sw_btn, 1);
	lv_obj_t *b = aios_button(r, LV_SYMBOL_REFRESH " Reset", sw_reset, AIOS_BAR, NULL); lv_obj_set_flex_grow(b, 1);

	tm_l = big(t3, 700);
	lv_obj_t *r2 = aios_row(t3);
	static const struct { const char *t; int d; } adj[] = { {"-1 min", -60}, {"-10 s", -10}, {"+10 s", 10}, {"+1 min", 60} };
	for (int i = 0; i < 4; i++) {
		lv_obj_t *x = aios_button(r2, adj[i].t, tm_adj, AIOS_CARD, (void *)(intptr_t)adj[i].d);
		lv_obj_set_flex_grow(x, 1);
		lv_obj_set_style_text_font(x, &lv_font_montserrat_32, 0);
	}
	lv_obj_t *r3 = aios_row(t3);
	tm_btn = aios_button(r3, LV_SYMBOL_PLAY " Start", tm_cb, AIOS_PRIMARY, NULL); lv_obj_set_flex_grow(tm_btn, 1);
	lv_obj_t *b2 = aios_button(r3, LV_SYMBOL_REFRESH " Reset", tm_reset, AIOS_BAR, NULL); lv_obj_set_flex_grow(b2, 1);
	tm_msg = aios_label(t3, "", &lv_font_montserrat_40, AIOS_ICON);
	lv_obj_set_style_text_align(tm_msg, LV_TEXT_ALIGN_CENTER, 0);

	lv_timer_create(tick, 50, NULL);
	tick(NULL);
#ifdef AIOS_PREVIEW
	aios_preview_save("pv-clock-0.ppm");
	lv_tabview_set_active(tv, 2, LV_ANIM_OFF);
	aios_preview_save("pv-clock-2.ppm");
	return 0;
#endif
	return aios_app_run();
}
