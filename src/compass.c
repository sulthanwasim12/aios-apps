/* AIOS Compass: heading from the MMC5603 magnetometer. Lay the phone flat.
 * Calibrate once by turning the phone slowly in all directions. */
#include "aios_app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dirent.h>
#include <unistd.h>

static char dir[160]; static double scale = 1, m[9] = {1,0,0,0,1,0,0,0,1};
static double mn[3] = {1e9,1e9,1e9}, mx[3] = {-1e9,-1e9,-1e9}; static int calib;
static lv_obj_t *dial, *needle_l, *head_l, *dir_l, *msg_l, *cal_btn;
static double hs = -1;

static void find_mag(void)
{
	DIR *d = opendir("/sys/bus/iio/devices"); struct dirent *e; char p[300], b[160];
	while (d && (e = readdir(d))) {
		if (strncmp(e->d_name, "iio:device", 10)) continue;
		snprintf(p, sizeof p, "/sys/bus/iio/devices/%s/in_magn_x_raw", e->d_name);
		if (access(p, R_OK) == 0) { snprintf(dir, sizeof dir, "/sys/bus/iio/devices/%s", e->d_name); break; }
	}
	if (d) closedir(d);
	if (!dir[0]) return;
	snprintf(p, sizeof p, "%s/in_magn_scale", dir); if (aios_read(p, b, sizeof b) > 0) scale = atof(b);
	snprintf(p, sizeof p, "%s/in_magn_mount_matrix", dir);
	if (aios_read(p, b, sizeof b) > 0) { double t[9];
		if (sscanf(b, "%lf, %lf, %lf; %lf, %lf, %lf; %lf, %lf, %lf", &t[0],&t[1],&t[2],&t[3],&t[4],&t[5],&t[6],&t[7],&t[8]) == 9) memcpy(m, t, sizeof m); }
}
static void cal_path(char *p, int n) { snprintf(p, n, "%s/calibration", aios_app_datadir()); }
static void load_cal(void)
{
	char p[300]; cal_path(p, sizeof p);
	FILE *f = fopen(p, "r"); if (!f) return;
	if (fscanf(f, "%lf %lf %lf %lf %lf %lf", &mn[0], &mn[1], &mn[2], &mx[0], &mx[1], &mx[2]) == 6) calib = 2;
	fclose(f);
}
static void save_cal(void)
{
	char p[300]; cal_path(p, sizeof p);
	FILE *f = fopen(p, "w"); if (f) { fprintf(f, "%f %f %f %f %f %f\n", mn[0], mn[1], mn[2], mx[0], mx[1], mx[2]); fclose(f); }
}
static void cal_cb(lv_event_t *e)
{
	(void)e;
	if (calib == 1) { calib = 2; save_cal(); lv_label_set_text(lv_obj_get_child(cal_btn, 0), LV_SYMBOL_REFRESH "  Calibrate again"); return; }
	for (int i = 0; i < 3; i++) { mn[i] = 1e9; mx[i] = -1e9; }
	calib = 1;
	lv_label_set_text(lv_obj_get_child(cal_btn, 0), LV_SYMBOL_OK "  Done turning");
}
static void tick(lv_timer_t *t)
{
	(void)t;
	if (!dir[0]) { lv_label_set_text(head_l, "No compass sensor"); return; }
	double r[3];
	for (int i = 0; i < 3; i++) {
		char p[200], b[32]; snprintf(p, sizeof p, "%s/in_magn_%c_raw", dir, "xyz"[i]);
		if (aios_read(p, b, sizeof b) <= 0) return;
		r[i] = atof(b) * scale;
	}
	if (calib == 1) for (int i = 0; i < 3; i++) { if (r[i] < mn[i]) mn[i] = r[i]; if (r[i] > mx[i]) mx[i] = r[i]; }
	double c[3];
	for (int i = 0; i < 3; i++) c[i] = calib == 2 ? r[i] - (mn[i] + mx[i]) / 2 : r[i];
	double v[3];
	for (int i = 0; i < 3; i++) v[i] = m[3*i] * c[0] + m[3*i+1] * c[1] + m[3*i+2] * c[2];
	double h = atan2(-v[0], v[1]) * 180 / M_PI; if (h < 0) h += 360;
	if (hs < 0) hs = h;
	double d = h - hs; if (d > 180) d -= 360; if (d < -180) d += 360;
	hs += 0.25 * d; if (hs < 0) hs += 360; if (hs >= 360) hs -= 360;
	static const char *n8[] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
	lv_label_set_text_fmt(head_l, "%d deg", (int)(hs + 0.5) % 360);
	lv_label_set_text(dir_l, n8[(int)((hs + 22.5) / 45) % 8]);
	lv_obj_set_style_transform_rotation(dial, (int)(-hs * 10), 0);
	if (calib == 0) lv_label_set_text(msg_l, "Not calibrated: tap Calibrate, then turn the phone slowly in every direction for 20 s.");
	else if (calib == 1) lv_label_set_text(msg_l, "Turn the phone slowly in every direction (flip it over too), then tap Done.");
	else lv_label_set_text(msg_l, "Lay the phone flat, away from metal and magnets. Accuracy is rough.");
}
int main(void)
{
	lv_obj_t *c = aios_app_begin("Compass");
	find_mag(); load_cal();
	lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	head_l = lv_label_create(c);
	lv_obj_set_style_text_font(head_l, &lv_font_montserrat_48, 0);
	lv_obj_set_style_transform_scale(head_l, 420, 0);
	lv_obj_set_style_margin_top(head_l, 20, 0);
	dir_l = lv_label_create(c);
	lv_label_set_text(dir_l, "");
	lv_obj_set_style_text_font(dir_l, &lv_font_montserrat_48, 0);
	lv_obj_set_style_text_color(dir_l, lv_color_hex(AIOS_ICON), 0);
	lv_obj_set_style_margin_top(dir_l, 60, 0);
	needle_l = lv_label_create(c);
	lv_label_set_text(needle_l, LV_SYMBOL_UP);
	lv_obj_set_style_text_font(needle_l, &lv_font_montserrat_48, 0);
	lv_obj_set_style_text_color(needle_l, lv_color_hex(AIOS_DANGER), 0);
	dial = lv_obj_create(c);
	lv_obj_set_size(dial, 820, 820);
	lv_obj_set_style_radius(dial, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_bg_color(dial, lv_color_hex(AIOS_CARD), 0);
	lv_obj_set_style_border_color(dial, lv_color_hex(AIOS_PRIMARY), 0);
	lv_obj_set_style_border_width(dial, 6, 0);
	lv_obj_set_style_transform_pivot_x(dial, 410, 0);
	lv_obj_set_style_transform_pivot_y(dial, 410, 0);
	lv_obj_remove_flag(dial, LV_OBJ_FLAG_SCROLLABLE);
	static const char *cards[] = { "N", "E", "S", "W" };
	for (int i = 0; i < 4; i++) {
		lv_obj_t *l = lv_label_create(dial);
		lv_label_set_text(l, cards[i]);
		lv_obj_set_style_text_font(l, &lv_font_montserrat_48, 0);
		lv_obj_set_style_text_color(l, lv_color_hex(i == 0 ? AIOS_DANGER : AIOS_TEXT), 0);
		double a = i * M_PI / 2;
		lv_obj_align(l, LV_ALIGN_CENTER, (int)(330 * sin(a)), (int)(-330 * cos(a)));
	}
	cal_btn = aios_button(c, calib == 2 ? LV_SYMBOL_REFRESH "  Calibrate again" : LV_SYMBOL_REFRESH "  Calibrate", cal_cb, AIOS_BAR, NULL);
	lv_obj_set_style_margin_top(cal_btn, 40, 0);
	msg_l = aios_label(c, "", &lv_font_montserrat_28, AIOS_TEXT2);
	lv_obj_set_style_text_align(msg_l, LV_TEXT_ALIGN_CENTER, 0);
	lv_timer_create(tick, 100, NULL);
	tick(NULL);
#ifdef AIOS_PREVIEW
	aios_preview_save("pv-compass.ppm");
	return 0;
#endif
	return aios_app_run();
}
