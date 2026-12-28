/* AIOS Level: a bubble level from the accelerometer (lay the phone flat,
 * or stand it on an edge). */
#include "aios_app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dirent.h>

static char dir[160]; static double scale, m[9] = {1,0,0,0,1,0,0,0,1};
static lv_obj_t *ring, *bubble, *angle_l, *hint_l;
static double fx, fy, fz; static int have;

static void find_accel(void)
{
	DIR *d = opendir("/sys/bus/iio/devices");
	struct dirent *e;
	char p[300], b[160];
	while (d && (e = readdir(d))) {
		if (strncmp(e->d_name, "iio:device", 10)) continue;
		snprintf(p, sizeof p, "/sys/bus/iio/devices/%s/name", e->d_name);
		if (aios_read(p, b, sizeof b) > 0 && strstr(b, "bmi2")) { snprintf(dir, sizeof dir, "/sys/bus/iio/devices/%s", e->d_name); break; }
	}
	if (d) closedir(d);
	if (!dir[0]) return;
	snprintf(p, sizeof p, "%s/in_accel_scale", dir);
	if (aios_read(p, b, sizeof b) > 0) scale = atof(b);
	snprintf(p, sizeof p, "%s/in_accel_mount_matrix", dir);
	if (aios_read(p, b, sizeof b) > 0) {
		double t[9];
		if (sscanf(b, "%lf, %lf, %lf; %lf, %lf, %lf; %lf, %lf, %lf", &t[0], &t[1], &t[2], &t[3], &t[4], &t[5], &t[6], &t[7], &t[8]) == 9) memcpy(m, t, sizeof m);
	}
}
static void tick(lv_timer_t *t)
{
	(void)t;
	double r[3];
	if (!dir[0] || scale <= 0) { lv_label_set_text(angle_l, "No accelerometer"); return; }
	for (int i = 0; i < 3; i++) {
		char p[200], b[32];
		snprintf(p, sizeof p, "%s/in_accel_%c_raw", dir, "xyz"[i]);
		if (aios_read(p, b, sizeof b) <= 0) return;
		r[i] = atof(b) * scale;
	}
	double v[3];
	for (int i = 0; i < 3; i++) v[i] = m[3*i] * r[0] + m[3*i+1] * r[1] + m[3*i+2] * r[2];
	if (!have) { fx = v[0]; fy = v[1]; fz = v[2]; have = 1; }
	fx += 0.3 * (v[0] - fx); fy += 0.3 * (v[1] - fy); fz += 0.3 * (v[2] - fz);
	double g = sqrt(fx*fx + fy*fy + fz*fz); if (g < 1) g = 9.81;
	char b[96];
	if (fabs(fz) > 0.7 * g) {	/* flat: bubble moves opposite to the tilt */
		double ax = asin(fmax(-1, fmin(1, fx / g))) * 180 / M_PI, ay = asin(fmax(-1, fmin(1, fy / g))) * 180 / M_PI;
		int px = (int)(-ax / 20.0 * 330), py = (int)(ay / 20.0 * 330);
		double d = sqrt((double)px*px + (double)py*py); if (d > 330) { px = px * 330 / d; py = py * 330 / d; }
		lv_obj_align(bubble, LV_ALIGN_CENTER, px, py);
		double tilt = sqrt(ax*ax + ay*ay);
		snprintf(b, sizeof b, "%.1f deg", tilt);
		lv_label_set_text(hint_l, "Flat: centre the bubble");
		lv_obj_set_style_bg_color(bubble, lv_color_hex(tilt < 1.0 ? 0x5fd35f : AIOS_ICON), 0);
	} else {	/* on an edge: show the roll angle */
		double a = atan2(fx, fy) * 180 / M_PI;
		double off = fmod(a + 360 + 45, 90) - 45;
		int px = (int)(-off / 20.0 * 330); if (px > 330) px = 330; if (px < -330) px = -330;
		lv_obj_align(bubble, LV_ALIGN_CENTER, px, 0);
		snprintf(b, sizeof b, "%.1f deg", fabs(off));
		lv_label_set_text(hint_l, "On edge: keep it level");
		lv_obj_set_style_bg_color(bubble, lv_color_hex(fabs(off) < 1.0 ? 0x5fd35f : AIOS_ICON), 0);
	}
	lv_label_set_text(angle_l, b);
}

int main(void)
{
	lv_obj_t *c = aios_app_begin("Level");
	find_accel();
	lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	angle_l = lv_label_create(c);
	lv_obj_set_style_text_font(angle_l, &lv_font_montserrat_48, 0);
	lv_obj_set_style_transform_scale(angle_l, 512, 0);
	lv_obj_set_style_margin_top(angle_l, 40, 0);
	lv_obj_set_style_margin_bottom(angle_l, 60, 0);
	lv_label_set_text(angle_l, "--");
	ring = lv_obj_create(c);
	lv_obj_set_size(ring, 860, 860);
	lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_bg_color(ring, lv_color_hex(AIOS_CARD), 0);
	lv_obj_set_style_border_color(ring, lv_color_hex(AIOS_PRIMARY), 0);
	lv_obj_set_style_border_width(ring, 6, 0);
	lv_obj_remove_flag(ring, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_t *mid = lv_obj_create(ring);
	lv_obj_set_size(mid, 220, 220);
	lv_obj_set_style_radius(mid, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_bg_opa(mid, 0, 0);
	lv_obj_set_style_border_color(mid, lv_color_hex(AIOS_TEXT2), 0);
	lv_obj_set_style_border_width(mid, 4, 0);
	lv_obj_center(mid);
	bubble = lv_obj_create(ring);
	lv_obj_set_size(bubble, 160, 160);
	lv_obj_set_style_radius(bubble, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_border_width(bubble, 0, 0);
	lv_obj_set_style_bg_color(bubble, lv_color_hex(AIOS_ICON), 0);
	lv_obj_center(bubble);
	hint_l = aios_label(c, "", &lv_font_montserrat_40, AIOS_TEXT2);
	lv_obj_set_style_text_align(hint_l, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_margin_top(hint_l, 60, 0);
	lv_timer_create(tick, 60, NULL);
#ifdef AIOS_PREVIEW
	aios_preview_save("pv-level-0.ppm");
	return 0;
#endif
	return aios_app_run();
}
