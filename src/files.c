/* AIOS Files: browse the phone's storage, view text files, delete your own
 * files (only inside /data/home, photos and app data; system files are
 * protected). */
#include "aios_app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

static char cwd[512] = "/data";
static lv_obj_t *path_l, *list, *view, *view_ta, *view_title, *msg_l, *del_btn;
static char sel[600]; static int del_armed;
struct ent { char name[200]; int dir; long long size; };
static struct ent ents[500]; static int ne;

static int deletable(const char *p)
{
	static const char *ok[] = { "/data/home/", "/data/aios/photos/", "/data/aios/appdata/", NULL };
	if (strstr(p, "/../") || strstr(p, "/./")) return 0;
	for (int i = 0; ok[i]; i++) if (!strncmp(p, ok[i], strlen(ok[i]))) return 1;
	return 0;
}
static int cmpe(const void *a, const void *b)
{
	const struct ent *x = a, *y = b;
	if (x->dir != y->dir) return y->dir - x->dir;
	return strcasecmp(x->name, y->name);
}
static void fmt_size(long long s, char *b, int n)
{
	if (s < 1024) snprintf(b, n, "%lld B", s);
	else if (s < 1024 * 1024) snprintf(b, n, "%.1f KB", s / 1024.0);
	else snprintf(b, n, "%.1f MB", s / 1048576.0);
}
static void open_cb(lv_event_t *e);
static void load(void)
{
	ne = 0;
	DIR *d = opendir(cwd); struct dirent *de;
	while (d && (de = readdir(d)) && ne < 500) {
		if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
		char p[800]; snprintf(p, sizeof p, "%s/%s", cwd, de->d_name);
		struct stat st; if (lstat(p, &st)) continue;
		snprintf(ents[ne].name, sizeof ents[ne].name, "%s", de->d_name);
		ents[ne].dir = S_ISDIR(st.st_mode); ents[ne].size = st.st_size; ne++;
	}
	if (d) closedir(d);
	qsort(ents, ne, sizeof ents[0], cmpe);
	lv_label_set_text(path_l, cwd);
	lv_obj_clean(list);
	if (strcmp(cwd, "/data")) {
		lv_obj_t *b = aios_button(list, LV_SYMBOL_UP "  ..", open_cb, AIOS_BAR, (void *)(intptr_t)-1);
		lv_obj_set_height(b, 110);
	}
	for (int i = 0; i < ne; i++) {
		char t[300], sz[32] = "";
		if (!ents[i].dir) fmt_size(ents[i].size, sz, sizeof sz);
		snprintf(t, sizeof t, "%s  %s", ents[i].dir ? LV_SYMBOL_DIRECTORY : LV_SYMBOL_FILE, ents[i].name);
		lv_obj_t *b = aios_button(list, "", open_cb, AIOS_CARD, (void *)(intptr_t)i);
		lv_obj_set_height(b, 110);
		lv_obj_t *l = lv_obj_get_child(b, 0);
		lv_label_set_text(l, t); lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
		lv_obj_set_width(l, 700); lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
		lv_obj_set_style_text_font(l, &lv_font_montserrat_32, 0);
		if (sz[0]) { lv_obj_t *s = lv_label_create(b); lv_label_set_text(s, sz); lv_obj_align(s, LV_ALIGN_RIGHT_MID, 0, 0);
			lv_obj_set_style_text_font(s, &lv_font_montserrat_28, 0); lv_obj_set_style_text_color(s, lv_color_hex(AIOS_TEXT2), 0); }
	}
	if (!ne) aios_label(list, "(empty folder)", &lv_font_montserrat_32, AIOS_TEXT2);
	struct statvfs v;
	if (!statvfs("/data", &v)) { char a[32]; fmt_size((long long)v.f_bavail * v.f_frsize, a, sizeof a); lv_label_set_text_fmt(msg_l, "%s free on the phone's storage", a); }
}
static void show_view(int on)
{
	if (on) { lv_obj_add_flag(list, LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(view, LV_OBJ_FLAG_HIDDEN); }
	else { lv_obj_add_flag(view, LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(list, LV_OBJ_FLAG_HIDDEN); }
	del_armed = 0;
	lv_label_set_text(lv_obj_get_child(del_btn, 0), LV_SYMBOL_TRASH " Delete");
}
static void open_do(void *u)
{
	int i = (int)(intptr_t)u;
	if (i < 0) { char *s = strrchr(cwd, '/'); if (s && s != cwd) *s = 0; load(); return; }
	char p[800]; snprintf(p, sizeof p, "%s/%s", cwd, ents[i].name);
	if (ents[i].dir) { if (strlen(p) < sizeof cwd) { snprintf(cwd, sizeof cwd, "%s", p); load(); } return; }
	snprintf(sel, sizeof sel, "%s", p);
	lv_label_set_text(view_title, ents[i].name);
	static char buf[32768];
	FILE *f = fopen(p, "rb"); size_t n = 0;
	if (f) { n = fread(buf, 1, sizeof buf - 1, f); fclose(f); }
	buf[n] = 0;
	int bin = 0; for (size_t k = 0; k < n; k++) if (!buf[k] || ((unsigned char)buf[k] < 9)) { bin = 1; break; }
	char sz[32]; fmt_size(ents[i].size, sz, sizeof sz);
	if (bin) lv_textarea_set_text(view_ta, "(not a text file)");
	else lv_textarea_set_text(view_ta, buf);
	lv_obj_set_style_opa(del_btn, deletable(p) ? LV_OPA_COVER : LV_OPA_40, 0);
	show_view(1);
	lv_label_set_text_fmt(msg_l, "%s  -  %s", sz, deletable(p) ? "can be deleted" : "system file, protected");
}
static void open_cb(lv_event_t *e) { lv_async_call(open_do, lv_event_get_user_data(e)); }
static void close_cb(lv_event_t *e) { (void)e; show_view(0); load(); }
static void del_cb(lv_event_t *e)
{
	(void)e;
	if (!deletable(sel)) { lv_label_set_text(msg_l, "This is a system file and can't be deleted here."); return; }
	if (!del_armed) { del_armed = 1; lv_label_set_text(lv_obj_get_child(del_btn, 0), "Sure? Tap again"); return; }
	if (unlink(sel) == 0) { show_view(0); load(); lv_label_set_text(msg_l, "Deleted."); }
	else lv_label_set_text(msg_l, "Could not delete.");
}
int main(void)
{
	lv_obj_t *c = aios_app_begin("Files");
	path_l = aios_label(c, "", &lv_font_montserrat_32, AIOS_ICON);
	list = lv_obj_create(c);
	lv_obj_set_width(list, lv_pct(100)); lv_obj_set_flex_grow(list, 1);
	lv_obj_set_style_bg_opa(list, 0, 0); lv_obj_set_style_border_width(list, 0, 0); lv_obj_set_style_pad_all(list, 0, 0);
	lv_obj_set_style_pad_row(list, 14, 0); lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
	view = lv_obj_create(c);
	lv_obj_set_width(view, lv_pct(100)); lv_obj_set_flex_grow(view, 1);
	lv_obj_set_style_bg_opa(view, 0, 0); lv_obj_set_style_border_width(view, 0, 0); lv_obj_set_style_pad_all(view, 0, 0);
	lv_obj_set_style_pad_row(view, 20, 0); lv_obj_set_flex_flow(view, LV_FLEX_FLOW_COLUMN);
	lv_obj_remove_flag(view, LV_OBJ_FLAG_SCROLLABLE);
	view_title = aios_label(view, "", &lv_font_montserrat_40, AIOS_TEXT);
	lv_obj_t *r = aios_row(view);
	lv_obj_t *cb = aios_button(r, LV_SYMBOL_LEFT " Close", close_cb, AIOS_BAR, NULL); lv_obj_set_flex_grow(cb, 1);
	del_btn = aios_button(r, LV_SYMBOL_TRASH " Delete", del_cb, AIOS_DANGER, NULL); lv_obj_set_flex_grow(del_btn, 1);
	view_ta = lv_textarea_create(view);
	lv_obj_set_width(view_ta, lv_pct(100)); lv_obj_set_flex_grow(view_ta, 1);
	lv_obj_set_style_text_font(view_ta, &lv_font_montserrat_28, 0);
	lv_obj_remove_flag(view_ta, LV_OBJ_FLAG_CLICK_FOCUSABLE);
	lv_obj_add_flag(view, LV_OBJ_FLAG_HIDDEN);
	msg_l = aios_label(c, "", &lv_font_montserrat_28, AIOS_TEXT2);
	if (getenv("FILES_ROOT")) snprintf(cwd, sizeof cwd, "%s", getenv("FILES_ROOT"));
	load();
#ifdef AIOS_PREVIEW
	aios_preview_save("pv-files.ppm");
	return 0;
#endif
	return aios_app_run();
}
