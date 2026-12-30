/* AIOS Calendar 1.0: month view, events per day, reminders (AIOS shows a
 * notification and vibrates at the time, even when this app is closed). */
#include "aios_app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define EMAX 500
struct ev { long t; char title[100]; int remind; };
static struct ev evs[EMAX]; static int nev;
static int vy, vm, sd;	/* viewed year, month (0-11), selected day */
static lv_obj_t *mon_l, *grid, *day_l, *list, *edit, *main_v, *ta, *rh, *rm, *rem_sw, *kb;

static void ev_path(char *p, int n) { snprintf(p, n, "%s/events", aios_app_datadir()); }
static void ev_load(void)
{
	char p[300]; ev_path(p, sizeof p); nev = 0;
	FILE *f = fopen(p, "r"); if (!f) return;
	char line[200];
	while (nev < EMAX && fgets(line, sizeof line, f)) {
		char *a = strchr(line, '|'); if (!a) continue;
		char *b = strchr(a + 1, '|'); if (!b) continue;
		evs[nev].t = atol(line); evs[nev].remind = atoi(a + 1);
		snprintf(evs[nev].title, sizeof evs[nev].title, "%s", b + 1);
		evs[nev].title[strcspn(evs[nev].title, "\n")] = 0;
		nev++;
	}
	fclose(f);
}
static void ev_save(void)
{
	char p[300], t[310]; ev_path(p, sizeof p); snprintf(t, sizeof t, "%s.tmp", p);
	FILE *f = fopen(t, "w"); if (!f) return;
	for (int i = 0; i < nev; i++) fprintf(f, "%ld|%d|%s\n", evs[i].t, evs[i].remind, evs[i].title);
	fclose(f); rename(t, p);
	/* rebuild the AIOS reminders file: future reminders only */
	FILE *r = fopen("/data/aios/reminders.tmp", "w");
	if (r) {
		time_t now = time(NULL);
		for (int i = 0; i < nev; i++) if (evs[i].remind && evs[i].t > now) fprintf(r, "%ld|%s\n", evs[i].t, evs[i].title);
		fclose(r); rename("/data/aios/reminders.tmp", "/data/aios/reminders");
	}
}
static int cmpev(const void *a, const void *b) { long d = ((struct ev *)a)->t - ((struct ev *)b)->t; return d < 0 ? -1 : d > 0; }
static int has_event(int y, int m, int d)
{
	for (int i = 0; i < nev; i++) { struct tm tm; time_t t = evs[i].t; localtime_r(&t, &tm);
		if (tm.tm_year + 1900 == y && tm.tm_mon == m && tm.tm_mday == d) return 1; }
	return 0;
}
static void draw(void);
static void day_cb(lv_event_t *e) { sd = (int)(intptr_t)lv_event_get_user_data(e); draw(); }
static void prev_cb(lv_event_t *e) { (void)e; if (--vm < 0) { vm = 11; vy--; } sd = 1; draw(); }
static void next_cb(lv_event_t *e) { (void)e; if (++vm > 11) { vm = 0; vy++; } sd = 1; draw(); }
static void del_cb(lv_event_t *e)
{
	int i = (int)(intptr_t)lv_event_get_user_data(e);
	if (i < 0 || i >= nev) return;
	memmove(&evs[i], &evs[i + 1], sizeof evs[0] * (nev - i - 1)); nev--;
	ev_save(); draw();
}
static void del_async(void *u) { int i = (int)(intptr_t)u; if (i >= 0 && i < nev) { memmove(&evs[i], &evs[i + 1], sizeof evs[0] * (nev - i - 1)); nev--; ev_save(); draw(); } }
static void del_btn_cb(lv_event_t *e) { lv_async_call(del_async, lv_event_get_user_data(e)); (void)del_cb; }
static void draw(void)
{
	static const char *mn[] = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
	lv_label_set_text_fmt(mon_l, "%s %d", mn[vm], vy);
	lv_obj_clean(grid);
	static const char *wd[] = { "Mo", "Tu", "We", "Th", "Fr", "Sa", "Su" };
	for (int i = 0; i < 7; i++) {
		lv_obj_t *l = lv_label_create(grid); lv_label_set_text(l, wd[i]);
		lv_obj_set_width(l, 132); lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
		lv_obj_set_style_text_font(l, &lv_font_montserrat_28, 0); lv_obj_set_style_text_color(l, lv_color_hex(AIOS_TEXT2), 0);
	}
	struct tm first = { .tm_year = vy - 1900, .tm_mon = vm, .tm_mday = 1, .tm_hour = 12 };
	mktime(&first);
	int lead = (first.tm_wday + 6) % 7;
	static const int dim[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	int days = dim[vm] + (vm == 1 && ((vy % 4 == 0 && vy % 100) || vy % 400 == 0));
	if (sd > days) sd = days;
	time_t now = time(NULL); struct tm tn; localtime_r(&now, &tn);
	for (int i = 0; i < lead; i++) { lv_obj_t *s = lv_obj_create(grid); lv_obj_set_size(s, 132, 120); lv_obj_set_style_bg_opa(s, 0, 0); lv_obj_set_style_border_width(s, 0, 0); }
	for (int d = 1; d <= days; d++) {
		lv_obj_t *b = lv_button_create(grid);
		lv_obj_set_size(b, 132, 120);
		lv_obj_set_style_radius(b, 24, 0);
		int today = tn.tm_year + 1900 == vy && tn.tm_mon == vm && tn.tm_mday == d;
		lv_obj_set_style_bg_color(b, lv_color_hex(d == sd ? AIOS_PRIMARY : today ? AIOS_BAR : AIOS_CARD), 0);
		lv_obj_t *l = lv_label_create(b);
		lv_label_set_text_fmt(l, "%d%s", d, has_event(vy, vm, d) ? "\n." : "");
		lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
		lv_obj_set_style_text_font(l, &lv_font_montserrat_32, 0);
		lv_obj_center(l);
		lv_obj_add_event_cb(b, day_cb, LV_EVENT_CLICKED, (void *)(intptr_t)d);
	}
	struct tm sel = { .tm_year = vy - 1900, .tm_mon = vm, .tm_mday = sd, .tm_hour = 12 };
	mktime(&sel);
	char b[64]; strftime(b, sizeof b, "%A %d %B", &sel);
	lv_label_set_text(day_l, b);
	lv_obj_clean(list);
	int any = 0;
	for (int i = 0; i < nev; i++) {
		time_t t = evs[i].t; struct tm tm; localtime_r(&t, &tm);
		if (tm.tm_year + 1900 != vy || tm.tm_mon != vm || tm.tm_mday != sd) continue;
		any = 1;
		lv_obj_t *r = aios_row(list);
		lv_obj_t *c = lv_label_create(r);
		lv_label_set_text_fmt(c, "%02d:%02d  %s%s", tm.tm_hour, tm.tm_min, evs[i].title, evs[i].remind ? "  " LV_SYMBOL_BELL : "");
		lv_label_set_long_mode(c, LV_LABEL_LONG_WRAP);
		lv_obj_set_flex_grow(c, 1);
		lv_obj_set_style_text_font(c, &lv_font_montserrat_32, 0);
		lv_obj_t *x = aios_button(r, LV_SYMBOL_TRASH, del_btn_cb, AIOS_DANGER, (void *)(intptr_t)i);
		lv_obj_set_size(x, 130, 100);
	}
	if (!any) aios_label(list, "No events.", &lv_font_montserrat_28, AIOS_TEXT2);
}
static void add_cb(lv_event_t *e)
{
	(void)e;
	lv_textarea_set_text(ta, "");
	lv_roller_set_selected(rh, 9, LV_ANIM_OFF); lv_roller_set_selected(rm, 0, LV_ANIM_OFF);
	lv_obj_add_state(rem_sw, LV_STATE_CHECKED);
	lv_obj_add_flag(main_v, LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(edit, LV_OBJ_FLAG_HIDDEN);
}
static void cancel_cb(lv_event_t *e) { (void)e; lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(edit, LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(main_v, LV_OBJ_FLAG_HIDDEN); }
static void save_cb(lv_event_t *e)
{
	const char *t = lv_textarea_get_text(ta);
	if (nev < EMAX) {
		struct tm tm = { .tm_year = vy - 1900, .tm_mon = vm, .tm_mday = sd, .tm_hour = (int)lv_roller_get_selected(rh), .tm_min = (int)lv_roller_get_selected(rm) * 5, .tm_isdst = -1 };
		evs[nev].t = (long)mktime(&tm);
		snprintf(evs[nev].title, sizeof evs[nev].title, "%s", t[0] ? t : "Event");
		for (char *c = evs[nev].title; *c; c++) if (*c == '|' || *c == '\n') *c = ' ';
		evs[nev].remind = lv_obj_has_state(rem_sw, LV_STATE_CHECKED);
		nev++;
		qsort(evs, nev, sizeof evs[0], cmpev);
		ev_save();
	}
	cancel_cb(e);
	draw();
}
static lv_obj_t *col(lv_obj_t *p)
{
	lv_obj_t *v = lv_obj_create(p);
	lv_obj_set_size(v, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_bg_opa(v, 0, 0); lv_obj_set_style_border_width(v, 0, 0); lv_obj_set_style_pad_all(v, 0, 0);
	lv_obj_set_style_pad_row(v, 24, 0); lv_obj_set_flex_flow(v, LV_FLEX_FLOW_COLUMN);
	lv_obj_remove_flag(v, LV_OBJ_FLAG_SCROLLABLE);
	return v;
}
int main(void)
{
	lv_obj_t *c = aios_app_begin("Calendar");
	ev_load();
	time_t now = time(NULL); struct tm tn; localtime_r(&now, &tn);
	vy = tn.tm_year + 1900; vm = tn.tm_mon; sd = tn.tm_mday;
	main_v = col(c);
	lv_obj_t *h = aios_row(main_v);
	lv_obj_t *pb = aios_button(h, LV_SYMBOL_LEFT, prev_cb, AIOS_CARD, NULL); lv_obj_set_size(pb, 150, 110);
	mon_l = lv_label_create(h); lv_obj_set_flex_grow(mon_l, 1); lv_obj_set_style_text_align(mon_l, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_text_font(mon_l, &lv_font_montserrat_40, 0); lv_obj_set_style_pad_top(mon_l, 30, 0);
	lv_obj_t *nb = aios_button(h, LV_SYMBOL_RIGHT, next_cb, AIOS_CARD, NULL); lv_obj_set_size(nb, 150, 110);
	grid = lv_obj_create(main_v);
	lv_obj_set_size(grid, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_bg_opa(grid, 0, 0); lv_obj_set_style_border_width(grid, 0, 0); lv_obj_set_style_pad_all(grid, 0, 0);
	lv_obj_set_style_pad_column(grid, 12, 0); lv_obj_set_style_pad_row(grid, 12, 0);
	lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
	lv_obj_remove_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
	day_l = aios_label(main_v, "", &lv_font_montserrat_40, AIOS_ICON);
	aios_button(main_v, LV_SYMBOL_PLUS "  Add event", add_cb, AIOS_PRIMARY, NULL);
	list = col(main_v);
	edit = col(c);
	ta = lv_textarea_create(edit);
	lv_textarea_set_one_line(ta, true);
	lv_textarea_set_placeholder_text(ta, "What? e.g. Dentist");
	lv_obj_set_width(ta, lv_pct(100));
	kb = aios_keyboard(ta);
	lv_obj_t *rr = aios_row(edit);
	lv_obj_set_flex_align(rr, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	static char ho[24 * 3 + 1], mo[12 * 3 + 1];
	for (int i = 0; i < 24; i++) { size_t l = strlen(ho); snprintf(ho + l, sizeof ho - l, "%s%02d", i ? "\n" : "", i); }
	for (int i = 0; i < 12; i++) { size_t l = strlen(mo); snprintf(mo + l, sizeof mo - l, "%s%02d", i ? "\n" : "", i * 5); }
	rh = lv_roller_create(rr); lv_roller_set_options(rh, ho, LV_ROLLER_MODE_INFINITE);
	lv_obj_t *cl = lv_label_create(rr); lv_label_set_text(cl, " : ");
	rm = lv_roller_create(rr); lv_roller_set_options(rm, mo, LV_ROLLER_MODE_INFINITE);
	lv_obj_t *ro[2] = { rh, rm };
	for (int k = 0; k < 2; k++) { lv_obj_set_size(ro[k], 240, 420); lv_obj_set_style_text_font(ro[k], &lv_font_montserrat_48, 0); lv_roller_set_visible_row_count(ro[k], 3); }
	lv_obj_t *sr = aios_row(edit);
	lv_obj_t *sl = lv_label_create(sr); lv_label_set_text(sl, LV_SYMBOL_BELL "  Remind me"); lv_obj_set_flex_grow(sl, 1);
	rem_sw = lv_switch_create(sr); lv_obj_set_size(rem_sw, 150, 75);
	aios_button(edit, LV_SYMBOL_OK "  Save", save_cb, AIOS_PRIMARY, NULL);
	aios_button(edit, LV_SYMBOL_CLOSE "  Cancel", cancel_cb, AIOS_BAR, NULL);
	aios_label(edit, "Reminders vibrate and notify at the time while AIOS is running.", &lv_font_montserrat_28, AIOS_TEXT2);
	lv_obj_add_flag(edit, LV_OBJ_FLAG_HIDDEN);
	draw();
#ifdef AIOS_PREVIEW
	evs[0].t = (long)now + 3600; snprintf(evs[0].title, 100, "Dentist"); evs[0].remind = 1; nev = 1; draw();
	aios_preview_save("pv-calendar.ppm");
	add_cb(NULL); aios_preview_save("pv-calendar-add.ppm");
	return 0;
#endif
	return aios_app_run();
}
