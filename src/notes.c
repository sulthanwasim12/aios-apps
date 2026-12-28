/* AIOS Notes: simple text notes saved in the app's private folder. */
#include "aios_app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <time.h>
#include <unistd.h>

static lv_obj_t *list_view, *list, *edit_view, *ta, *kb, *del_btn;
static char cur[300];	/* file being edited, "" = new */
static int del_armed;

static int cmp(const void *a, const void *b) { return strcmp(*(char **)b, *(char **)a); } /* newest first */
static void open_cb(lv_event_t *e);
static void refresh(void)
{
	lv_obj_clean(list);
	DIR *d = opendir(aios_app_datadir());
	char *names[500]; int n = 0;
	struct dirent *de;
	while (d && (de = readdir(d)) && n < 500)
		if (!strncmp(de->d_name, "note-", 5) && strstr(de->d_name, ".txt")) names[n++] = strdup(de->d_name);
	if (d) closedir(d);
	qsort(names, n, sizeof *names, cmp);
	if (!n) aios_label(list, "No notes yet. Tap \"New note\".", &lv_font_montserrat_32, AIOS_TEXT2);
	for (int i = 0; i < n; i++) {
		char p[400], first[80] = "";
		snprintf(p, sizeof p, "%s/%s", aios_app_datadir(), names[i]);
		FILE *f = fopen(p, "r");
		if (f) { if (!fgets(first, sizeof first, f)) first[0] = 0; fclose(f); }
		first[strcspn(first, "\n")] = 0;
		if (!first[0]) snprintf(first, sizeof first, "(empty)");
		time_t t = atol(names[i] + 5);
		struct tm tm; localtime_r(&t, &tm);
		char when[40]; strftime(when, sizeof when, "%d %b %Y %H:%M", &tm);
		lv_obj_t *b = lv_button_create(list);
		lv_obj_set_size(b, lv_pct(100), 170);
		lv_obj_set_style_radius(b, 26, 0);
		lv_obj_set_style_bg_color(b, lv_color_hex(AIOS_CARD), 0);
		lv_obj_t *l1 = lv_label_create(b);
		lv_label_set_text(l1, first);
		lv_label_set_long_mode(l1, LV_LABEL_LONG_DOT);
		lv_obj_set_width(l1, lv_pct(100));
		lv_obj_align(l1, LV_ALIGN_TOP_LEFT, 0, 0);
		lv_obj_t *l2 = lv_label_create(b);
		lv_label_set_text(l2, when);
		lv_obj_set_style_text_font(l2, &lv_font_montserrat_28, 0);
		lv_obj_set_style_text_color(l2, lv_color_hex(AIOS_TEXT2), 0);
		lv_obj_align(l2, LV_ALIGN_BOTTOM_LEFT, 0, 0);
		lv_obj_add_event_cb(b, open_cb, LV_EVENT_CLICKED, NULL);
		lv_obj_set_user_data(b, names[i]);	/* kept for the life of the list */
	}
}
static void show_edit(int on)
{
	if (on) { lv_obj_add_flag(list_view, LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(edit_view, LV_OBJ_FLAG_HIDDEN); }
	else { lv_obj_add_flag(edit_view, LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(list_view, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN); refresh(); }
	del_armed = 0;
	lv_label_set_text(lv_obj_get_child(del_btn, 0), LV_SYMBOL_TRASH " Delete");
}
static void new_cb(lv_event_t *e) { (void)e; cur[0] = 0; lv_textarea_set_text(ta, ""); show_edit(1); }
static void open_cb(lv_event_t *e)
{
	const char *n = lv_obj_get_user_data(lv_event_get_target(e));
	snprintf(cur, sizeof cur, "%s/%s", aios_app_datadir(), n);
	FILE *f = fopen(cur, "r");
	static char buf[16384]; size_t r = 0;
	if (f) { r = fread(buf, 1, sizeof buf - 1, f); fclose(f); }
	buf[r] = 0;
	lv_textarea_set_text(ta, buf);
	show_edit(1);
}
static void save_cb(lv_event_t *e)
{
	(void)e;
	const char *t = lv_textarea_get_text(ta);
	if (!cur[0]) {
		if (!t[0]) { show_edit(0); return; }
		snprintf(cur, sizeof cur, "%s/note-%ld.txt", aios_app_datadir(), (long)time(NULL));
	}
	char tmp[320]; snprintf(tmp, sizeof tmp, "%s.tmp", cur);
	FILE *f = fopen(tmp, "w");
	if (f) { fputs(t, f); fflush(f); fsync(fileno(f)); fclose(f); rename(tmp, cur); }
	show_edit(0);
}
static void del_cb(lv_event_t *e)
{
	(void)e;
	if (!del_armed) { del_armed = 1; lv_label_set_text(lv_obj_get_child(del_btn, 0), "Sure? Tap again"); return; }
	if (cur[0]) unlink(cur);
	show_edit(0);
}

int main(void)
{
	lv_obj_t *c = aios_app_begin("Notes");
	list_view = lv_obj_create(c);
	edit_view = lv_obj_create(c);
	lv_obj_t *v[2] = { list_view, edit_view };
	for (int i = 0; i < 2; i++) {
		lv_obj_set_size(v[i], lv_pct(100), lv_pct(100));
		lv_obj_set_style_bg_opa(v[i], 0, 0);
		lv_obj_set_style_border_width(v[i], 0, 0);
		lv_obj_set_style_pad_all(v[i], 0, 0);
		lv_obj_set_style_pad_row(v[i], 30, 0);
		lv_obj_set_flex_flow(v[i], LV_FLEX_FLOW_COLUMN);
	}
	aios_button(list_view, LV_SYMBOL_PLUS " New note", new_cb, AIOS_PRIMARY, NULL);
	list = lv_obj_create(list_view);
	lv_obj_set_width(list, lv_pct(100));
	lv_obj_set_flex_grow(list, 1);
	lv_obj_set_style_bg_opa(list, 0, 0);
	lv_obj_set_style_border_width(list, 0, 0);
	lv_obj_set_style_pad_all(list, 0, 0);
	lv_obj_set_style_pad_row(list, 20, 0);
	lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);

	lv_obj_t *r = aios_row(edit_view);
	lv_obj_t *bs = aios_button(r, LV_SYMBOL_SAVE " Save", save_cb, AIOS_PRIMARY, NULL);
	lv_obj_set_flex_grow(bs, 1);
	del_btn = aios_button(r, LV_SYMBOL_TRASH " Delete", del_cb, AIOS_DANGER, NULL);
	lv_obj_set_flex_grow(del_btn, 1);
	ta = lv_textarea_create(edit_view);
	lv_obj_set_width(ta, lv_pct(100));
	lv_obj_set_height(ta, 860);
	lv_textarea_set_placeholder_text(ta, "Write your note...");
	lv_obj_set_style_text_font(ta, &lv_font_montserrat_40, 0);
	lv_obj_set_style_bg_color(ta, lv_color_hex(AIOS_CARD), 0);
	kb = aios_keyboard(ta);
	lv_obj_add_flag(edit_view, LV_OBJ_FLAG_HIDDEN);
	refresh();
#ifdef AIOS_PREVIEW
	aios_preview_save("pv-notes-0.ppm");
	aios_preview_tap(540, 345);	/* New note */
	lv_textarea_set_text(ta, "Shopping\nmilk, bread");
	aios_preview_tap(540, 900);	/* focus -> keyboard */
	aios_preview_save("pv-notes-1.ppm");
	aios_preview_tap(260, 345);	/* Save */
	aios_preview_save("pv-notes-2.ppm");
	return 0;
#endif
	return aios_app_run();
}
