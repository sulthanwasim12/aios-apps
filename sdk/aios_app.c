#define _GNU_SOURCE
#include "aios_app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <errno.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <linux/input.h>
#include <linux/fb.h>

static volatile sig_atomic_t g_quit;
static char g_datadir[256];
static lv_obj_t *g_blackout;

uint32_t aios_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
int aios_read(const char *p, char *b, int n)
{
	int fd = open(p, O_RDONLY | O_CLOEXEC);
	if (fd < 0) { b[0] = 0; return -1; }
	int r = read(fd, b, n - 1);
	close(fd);
	if (r < 0) r = 0;
	b[r] = 0;
	while (r > 0 && (b[r - 1] == '\n' || b[r - 1] == ' ')) b[--r] = 0;
	return r;
}
int aios_write(const char *p, const char *v)
{
	int fd = open(p, O_WRONLY | O_CLOEXEC);
	if (fd < 0) return -1;
	int r = write(fd, v, strlen(v));
	close(fd);
	return r < 0 ? -1 : 0;
}
static int find_input(const char *want, char *path, int n)
{
	for (int i = 0; i < 32; i++) {
		char p[64], name[128];
		snprintf(p, sizeof p, "/sys/class/input/event%d/device/name", i);
		if (aios_read(p, name, sizeof name) > 0 && strstr(name, want)) {
			snprintf(path, n, "/dev/input/event%d", i);
			return 0;
		}
	}
	return -1;
}
void aios_app_quit(void) { g_quit = 1; }
static void on_sig(int s) { (void)s; g_quit = 1; }
const char *aios_app_datadir(void) { return g_datadir; }

/* ---- vibrator (force feedback rumble) ---- */
static int hap_fd = -1, hap_id = -1;
static void hap_open(void)
{
#ifndef AIOS_PREVIEW
	for (int i = 0; i < 32 && hap_fd < 0; i++) {
		char p[40];
		snprintf(p, sizeof p, "/dev/input/event%d", i);
		int f = open(p, O_RDWR | O_CLOEXEC);
		if (f < 0) continue;
		unsigned long ff[4] = { 0 };
		if (ioctl(f, EVIOCGBIT(EV_FF, sizeof ff), ff) > 0 &&
		    (ff[FF_RUMBLE / (8 * sizeof(long))] >> (FF_RUMBLE % (8 * sizeof(long))) & 1)) hap_fd = f;
		else close(f);
	}
#endif
}
void aios_app_vibrate(int ms)
{
	if (hap_fd < 0 || ms <= 0) return;
	struct ff_effect e;
	memset(&e, 0, sizeof e);
	e.type = FF_RUMBLE;
	e.id = hap_id;
	e.u.rumble.strong_magnitude = 0xa000;
	e.replay.length = ms > 2000 ? 2000 : ms;
	if (ioctl(hap_fd, EVIOCSFF, &e) < 0) return;
	hap_id = e.id;
	struct input_event ev;
	memset(&ev, 0, sizeof ev);
	ev.type = EV_FF; ev.code = hap_id; ev.value = 1;
	(void)!write(hap_fd, &ev, sizeof ev);
}

/* ---- touch (s6sy761, multi-touch slots) ---- */
#define MAXSLOT 16
static int ts_fd = -1, ts_slot, ts_id[MAXSLOT], ts_x[MAXSLOT], ts_y[MAXSLOT], ts_lx, ts_ly;
#ifdef AIOS_PREVIEW
static int pv_x, pv_y, pv_down;
#endif
static void ts_read(lv_indev_t *indev, lv_indev_data_t *data)
{
	(void)indev;
#ifdef AIOS_PREVIEW
	data->point.x = pv_x; data->point.y = pv_y;
	data->state = pv_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
	return;
#else
	struct input_event ev;
	while (ts_fd >= 0 && read(ts_fd, &ev, sizeof ev) == sizeof ev) {
		if (ev.type != EV_ABS) continue;
		if (ev.code == ABS_MT_SLOT) ts_slot = (ev.value >= 0 && ev.value < MAXSLOT) ? ev.value : 0;
		else if (ev.code == ABS_MT_TRACKING_ID) ts_id[ts_slot] = ev.value;
		else if (ev.code == ABS_MT_POSITION_X) ts_x[ts_slot] = ev.value;
		else if (ev.code == ABS_MT_POSITION_Y) ts_y[ts_slot] = ev.value;
	}
	int pressed = 0;
	for (int i = 0; i < MAXSLOT; i++)
		if (ts_id[i] >= 0) { ts_lx = ts_x[i]; ts_ly = ts_y[i]; pressed = 1; break; }
	/* while the screen is off, ignore touches */
	if (g_blackout && !lv_obj_has_flag(g_blackout, LV_OBJ_FLAG_HIDDEN)) pressed = 0;
	data->point.x = ts_lx < 0 ? 0 : ts_lx >= AIOS_W ? AIOS_W - 1 : ts_lx;
	data->point.y = ts_ly < 0 ? 0 : ts_ly >= AIOS_H ? AIOS_H - 1 : ts_ly;
	data->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
#endif
}

/* ---- power key: short press = screen off/on ---- */
static int pwr_fd = -1;
static uint32_t pwr_down;
static void poll_power(void)
{
	struct input_event ev;
	while (pwr_fd >= 0 && read(pwr_fd, &ev, sizeof ev) == sizeof ev) {
		if (ev.type != EV_KEY || ev.code != KEY_POWER) continue;
		if (ev.value == 1) pwr_down = aios_ms();
		else if (ev.value == 0 && pwr_down) {
			if (aios_ms() - pwr_down < 1500) {
				if (lv_obj_has_flag(g_blackout, LV_OBJ_FLAG_HIDDEN)) lv_obj_remove_flag(g_blackout, LV_OBJ_FLAG_HIDDEN);
				else lv_obj_add_flag(g_blackout, LV_OBJ_FLAG_HIDDEN);
			}
			pwr_down = 0;
		}
	}
}

#ifdef AIOS_PREVIEW
static uint8_t pv_fb[AIOS_W * AIOS_H * 3];
static void pv_flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
	int w = lv_area_get_width(a);
	for (int y = a->y1; y <= a->y2; y++)
		for (int x = a->x1; x <= a->x2; x++) {
			uint8_t *s = px + ((y - a->y1) * w + (x - a->x1)) * 4;
			uint8_t *o = pv_fb + (y * AIOS_W + x) * 3;
			o[0] = s[2]; o[1] = s[1]; o[2] = s[0];
		}
	lv_display_flush_ready(d);
}
void aios_preview_step(int ms)
{
	for (int i = 0; i < ms / 10 + 1; i++) { lv_tick_inc(10); lv_timer_handler(); }
}
void aios_preview_save(const char *n)
{
	lv_obj_invalidate(lv_screen_active());
	aios_preview_step(30);
	FILE *f = fopen(n, "wb");
	fprintf(f, "P6\n%d %d\n255\n", AIOS_W, AIOS_H);
	fwrite(pv_fb, 1, sizeof pv_fb, f);
	fclose(f);
}
void aios_preview_tap(int x, int y)
{
	pv_x = x; pv_y = y; pv_down = 1; aios_preview_step(80);
	pv_down = 0; aios_preview_step(80);
}
#endif

static void back_cb(lv_event_t *e) { (void)e; g_quit = 1; }
static void swallow_cb(lv_event_t *e) { (void)e; }

static void apply_theme_basics(lv_obj_t *scr)
{
	lv_obj_set_style_bg_color(scr, lv_color_hex(AIOS_BG), 0);
	lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
	lv_obj_set_style_text_color(scr, lv_color_hex(AIOS_TEXT), 0);
}

lv_obj_t *aios_app_begin(const char *title)
{
	signal(SIGTERM, on_sig);
	signal(SIGINT, on_sig);
	signal(SIGPIPE, SIG_IGN);
	const char *id = getenv("AIOS_APP_ID");
	const char *root = getenv("AIOS_DATA_ROOT");
	if (!root || !*root) root = "/data/aios/appdata";
	snprintf(g_datadir, sizeof g_datadir, "%s/%s", root, id && *id ? id : "unknown");
	mkdir(root, 0700);
	mkdir(g_datadir, 0700);
	char tz[64];
	if (aios_read("/data/aios/tz", tz, sizeof tz) > 0) setenv("TZ", tz, 1);
	else setenv("TZ", "AWST-8", 1);
	tzset();

	lv_init();
	lv_tick_set_cb(aios_ms);
#ifdef AIOS_PREVIEW
	lv_tick_set_cb(NULL);
	lv_display_t *disp = lv_display_create(AIOS_W, AIOS_H);
	static uint8_t buf[AIOS_W * 200 * 4];
	lv_display_set_color_format(disp, LV_COLOR_FORMAT_XRGB8888);
	lv_display_set_buffers(disp, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL);
	lv_display_set_flush_cb(disp, pv_flush);
#else
	lv_display_t *disp = lv_linux_fbdev_create();
	lv_linux_fbdev_set_file(disp, "/dev/fb0");
#endif
	lv_theme_t *th = lv_theme_default_init(disp, lv_color_hex(AIOS_PRIMARY), lv_color_hex(AIOS_ACCENT), true,
					       &lv_font_montserrat_40);
	lv_display_set_theme(disp, th);

	for (int i = 0; i < MAXSLOT; i++) ts_id[i] = -1;
#ifndef AIOS_PREVIEW
	char p[64];
	if (find_input("s6sy761", p, sizeof p) == 0) ts_fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (find_input("pwrkey", p, sizeof p) == 0) pwr_fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
#endif
	lv_indev_t *in = lv_indev_create();
	lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
	lv_indev_set_read_cb(in, ts_read);
	hap_open();

	lv_obj_t *scr = lv_screen_active();
	apply_theme_basics(scr);
	lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

	/* title bar: the top-left corner has the camera hole, so Back sits
	 * below the status-bar height on the left */
	lv_obj_t *bar = lv_obj_create(scr);
	lv_obj_set_size(bar, AIOS_W, 230);
	lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 0);
	lv_obj_set_style_radius(bar, 0, 0);
	lv_obj_set_style_border_width(bar, 0, 0);
	lv_obj_set_style_bg_color(bar, lv_color_hex(AIOS_BAR), 0);
	lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_t *bk = lv_button_create(bar);
	lv_obj_set_size(bk, 200, 100);
	lv_obj_align(bk, LV_ALIGN_BOTTOM_LEFT, 0, 0);
	lv_obj_set_style_radius(bk, 24, 0);
	lv_obj_set_style_bg_color(bk, lv_color_hex(AIOS_BG), 0);
	lv_obj_t *bl = lv_label_create(bk);
	lv_label_set_text(bl, LV_SYMBOL_LEFT " Back");
	lv_obj_set_style_text_font(bl, &lv_font_montserrat_32, 0);
	lv_obj_center(bl);
	lv_obj_add_event_cb(bk, back_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *tl = lv_label_create(bar);
	lv_label_set_text(tl, title);
	lv_obj_set_style_text_font(tl, &lv_font_montserrat_48, 0);
	lv_obj_set_style_text_color(tl, lv_color_hex(AIOS_ICON), 0);
	lv_obj_align(tl, LV_ALIGN_BOTTOM_LEFT, 240, -20);

	lv_obj_t *c = lv_obj_create(scr);
	lv_obj_set_size(c, AIOS_W, AIOS_H - 230);
	lv_obj_align(c, LV_ALIGN_BOTTOM_MID, 0, 0);
	lv_obj_set_style_radius(c, 0, 0);
	lv_obj_set_style_border_width(c, 0, 0);
	lv_obj_set_style_bg_color(c, lv_color_hex(AIOS_BG), 0);
	lv_obj_set_style_pad_all(c, 40, 0);
	lv_obj_set_style_pad_row(c, 30, 0);
	lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);

	g_blackout = lv_obj_create(lv_layer_top());
	lv_obj_set_size(g_blackout, lv_pct(100), lv_pct(100));
	lv_obj_set_style_radius(g_blackout, 0, 0);
	lv_obj_set_style_border_width(g_blackout, 0, 0);
	lv_obj_set_style_bg_color(g_blackout, lv_color_hex(0), 0);
	lv_obj_set_style_bg_opa(g_blackout, LV_OPA_COVER, 0);
	lv_obj_add_flag(g_blackout, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
	lv_obj_add_event_cb(g_blackout, swallow_cb, LV_EVENT_CLICKED, NULL);
	return c;
}

int aios_app_run(void)
{
	while (!g_quit) {
		poll_power();
		uint32_t d = lv_timer_handler();
		if (d > 20) d = 20;
		usleep(d * 1000);
	}
	return 0;
}

lv_obj_t *aios_button(lv_obj_t *parent, const char *txt, lv_event_cb_t cb, uint32_t color, void *user)
{
	lv_obj_t *b = lv_button_create(parent);
	lv_obj_set_width(b, lv_pct(100));
	lv_obj_set_height(b, 150);
	lv_obj_set_style_radius(b, 30, 0);
	if (color) lv_obj_set_style_bg_color(b, lv_color_hex(color), 0);
	lv_obj_t *l = lv_label_create(b);
	lv_label_set_text(l, txt);
	lv_obj_center(l);
	if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
	return b;
}
lv_obj_t *aios_row(lv_obj_t *parent)
{
	lv_obj_t *r = lv_obj_create(parent);
	lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_bg_opa(r, 0, 0);
	lv_obj_set_style_border_width(r, 0, 0);
	lv_obj_set_style_pad_all(r, 0, 0);
	lv_obj_set_style_pad_column(r, 30, 0);
	lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
	lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
	return r;
}
lv_obj_t *aios_label(lv_obj_t *parent, const char *txt, const lv_font_t *font, uint32_t color)
{
	lv_obj_t *l = lv_label_create(parent);
	lv_label_set_text(l, txt);
	lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(l, lv_pct(100));
	if (font) lv_obj_set_style_text_font(l, font, 0);
	if (color) lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
	return l;
}
static void kb_ev(lv_event_t *e)
{
	lv_obj_t *kb = lv_event_get_user_data(e);
	lv_event_code_t c = lv_event_get_code(e);
	if (c == LV_EVENT_FOCUSED || c == LV_EVENT_CLICKED) lv_obj_remove_flag(kb, LV_OBJ_FLAG_HIDDEN);
	else if (c == LV_EVENT_DEFOCUSED) lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
}
static void kb_self(lv_event_t *e)
{
	lv_event_code_t c = lv_event_get_code(e);
	if (c == LV_EVENT_READY || c == LV_EVENT_CANCEL) lv_obj_add_flag(lv_event_get_target(e), LV_OBJ_FLAG_HIDDEN);
}
static const char *kb_lower[] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
	"q", "w", "e", "r", "t", "y", "u", "i", "o", "p", LV_SYMBOL_BACKSPACE, "\n",
	"ABC", "a", "s", "d", "f", "g", "h", "j", "k", "l", LV_SYMBOL_NEW_LINE, "\n",
	"_", "-", "z", "x", "c", "v", "b", "n", "m", ".", ",", ":", "\n",
	LV_SYMBOL_KEYBOARD, "1#", LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, "" };
static const char *kb_upper[] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
	"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", LV_SYMBOL_BACKSPACE, "\n",
	"abc", "A", "S", "D", "F", "G", "H", "J", "K", "L", LV_SYMBOL_NEW_LINE, "\n",
	"_", "-", "Z", "X", "C", "V", "B", "N", "M", ".", ",", ":", "\n",
	LV_SYMBOL_KEYBOARD, "1#", LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, "" };
#define KC(w) ((lv_buttonmatrix_ctrl_t)(w))
static const lv_buttonmatrix_ctrl_t kb_ctrl[] = { KC(4), KC(4), KC(4), KC(4), KC(4), KC(4), KC(4), KC(4), KC(4), KC(4),
	KC(4), KC(4), KC(4), KC(4), KC(4), KC(4), KC(4), KC(4), KC(4), KC(4), KC(7) | LV_BUTTONMATRIX_CTRL_CHECKED,
	KC(6) | LV_BUTTONMATRIX_CTRL_CHECKED, KC(3), KC(3), KC(3), KC(3), KC(3), KC(3), KC(3), KC(3), KC(3), KC(7) | LV_BUTTONMATRIX_CTRL_CHECKED,
	KC(1), KC(1), KC(1), KC(1), KC(1), KC(1), KC(1), KC(1), KC(1), KC(1), KC(1), KC(1),
	KC(2) | LV_BUTTONMATRIX_CTRL_CHECKED, KC(2) | LV_BUTTONMATRIX_CTRL_CHECKED, KC(2) | LV_BUTTONMATRIX_CTRL_CHECKED, KC(6), KC(2) | LV_BUTTONMATRIX_CTRL_CHECKED, KC(2) | LV_BUTTONMATRIX_CTRL_CHECKED };
lv_obj_t *aios_keyboard(lv_obj_t *ta)
{
	lv_obj_t *kb = lv_keyboard_create(lv_layer_top());
	lv_obj_set_size(kb, lv_pct(100), 820);
	lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
	lv_obj_set_style_text_font(kb, &lv_font_montserrat_40, 0);
	lv_obj_set_style_bg_color(kb, lv_color_hex(0x062229), 0);
	lv_obj_set_style_bg_color(kb, lv_color_hex(AIOS_CARD), LV_PART_ITEMS);
	lv_obj_set_style_bg_color(kb, lv_color_hex(AIOS_BAR), LV_PART_ITEMS | LV_STATE_CHECKED);
	lv_obj_set_style_bg_color(kb, lv_color_hex(AIOS_PRIMARY), LV_PART_ITEMS | LV_STATE_PRESSED);
	lv_obj_set_style_text_color(kb, lv_color_hex(AIOS_TEXT), LV_PART_ITEMS);
	lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_LOWER, kb_lower, kb_ctrl);
	lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_UPPER, kb_upper, kb_ctrl);
	lv_keyboard_set_textarea(kb, ta);
	lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
	lv_obj_add_event_cb(ta, kb_ev, LV_EVENT_ALL, kb);
	lv_obj_add_event_cb(kb, kb_self, LV_EVENT_ALL, NULL);
	return kb;
}

void aios_notify(const char *title, const char *text)
{
	char tmp[128], fin[128];
	mkdir("/tmp/aios-notify", 01777);
	snprintf(tmp, sizeof tmp, "/tmp/aios-notify/.%u-%d", aios_ms(), (int)getpid());
	snprintf(fin, sizeof fin, "/tmp/aios-notify/%u-%d", aios_ms(), (int)getpid());
	FILE *f = fopen(tmp, "w");
	if (!f) return;
	fprintf(f, "%s\n%s\n", title, text ? text : "");
	fclose(f);
	rename(tmp, fin);
}
