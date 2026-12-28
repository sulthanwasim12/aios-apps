/* AIOS Torch: turns the rear LED on (torch brightness) and off.
 * It switches itself off after 10 minutes and when the app closes. */
#include "aios_app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>

static char led[256];
static int on, maxb;
static uint32_t on_at;
static lv_obj_t *btn, *bulb, *msg;

static void find_led(void)
{
	DIR *d = opendir("/sys/class/leds");
	struct dirent *e;
	char best[200] = "";
	while (d && (e = readdir(d))) {
		if (e->d_name[0] == '.') continue;
		if (strstr(e->d_name, "torch")) { snprintf(best, sizeof best, "%s", e->d_name); break; }
		if (strstr(e->d_name, "flash") && !best[0]) snprintf(best, sizeof best, "%s", e->d_name);
	}
	if (d) closedir(d);
	if (!best[0]) return;
	snprintf(led, sizeof led, "/sys/class/leds/%s/brightness", best);
	char p[300], b[32];
	snprintf(p, sizeof p, "/sys/class/leds/%s/max_brightness", best);
	if (aios_read(p, b, sizeof b) > 0) maxb = atoi(b);
	if (maxb <= 0) maxb = 1;
}
static void set(int v)
{
	on = v;
	if (led[0]) {
		char b[16]; snprintf(b, sizeof b, "%d", v ? maxb : 0);
		aios_write(led, b);
	}
	on_at = aios_ms();
	lv_label_set_text(lv_obj_get_child(btn, 0), v ? "Turn off" : "Turn on");
	lv_obj_set_style_bg_color(btn, lv_color_hex(v ? AIOS_ACCENT : AIOS_PRIMARY), 0);
	lv_obj_set_style_text_color(bulb, lv_color_hex(v ? 0xfff3b0 : 0x3d6a73), 0);
	lv_obj_set_style_bg_color(lv_obj_get_parent(bulb), lv_color_hex(v ? 0x6b5a00 : AIOS_CARD), 0);
}
static void tog(lv_event_t *e) { (void)e; set(!on); }
static void tick(lv_timer_t *t) { (void)t; if (on && aios_ms() - on_at > 10 * 60 * 1000) { set(0); lv_label_set_text(msg, "Switched off after 10 minutes."); } }

int main(void)
{
	lv_obj_t *c = aios_app_begin("Torch");
	find_led();
	lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_t *circle = lv_obj_create(c);
	lv_obj_set_size(circle, 600, 600);
	lv_obj_set_style_radius(circle, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_border_width(circle, 0, 0);
	lv_obj_set_style_margin_top(circle, 200, 0);
	lv_obj_set_style_margin_bottom(circle, 120, 0);
	lv_obj_remove_flag(circle, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_add_flag(circle, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_add_event_cb(circle, tog, LV_EVENT_CLICKED, NULL);
	bulb = lv_label_create(circle);
	lv_label_set_text(bulb, LV_SYMBOL_CHARGE);
	lv_obj_set_style_text_font(bulb, &lv_font_montserrat_48, 0);
	lv_obj_set_style_transform_scale(bulb, 1024, 0);
	lv_obj_set_style_transform_pivot_x(bulb, lv_pct(50), 0);
	lv_obj_set_style_transform_pivot_y(bulb, lv_pct(50), 0);
	lv_obj_center(bulb);
	btn = aios_button(c, "Turn on", tog, AIOS_PRIMARY, NULL);
	msg = aios_label(c, led[0] ? "" : "No flash LED found on this phone.", &lv_font_montserrat_32, AIOS_TEXT2);
	lv_obj_set_style_text_align(msg, LV_TEXT_ALIGN_CENTER, 0);
	set(0);
	lv_timer_create(tick, 1000, NULL);
#ifdef AIOS_PREVIEW
	aios_preview_save("pv-torch-0.ppm");
	set(1);
	aios_preview_save("pv-torch-1.ppm");
	return 0;
#endif
	int r = aios_app_run();
	set(0);
	return r;
}
