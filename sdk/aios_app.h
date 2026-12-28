/* AIOS app SDK: a full-screen LVGL 9.2 app for AIOS on the OnePlus 8.
 * The AIOS home screen pauses while an app runs; the app owns the screen
 * and touch until it returns from aios_app_run().  Power key short press
 * turns the screen off/on inside the app, as in the rest of AIOS. */
#ifndef AIOS_APP_H
#define AIOS_APP_H
#include "lvgl/lvgl.h"

/* AIOS colours */
#define AIOS_BG      0x082a31
#define AIOS_BAR     0x005365
#define AIOS_PRIMARY 0x44929f
#define AIOS_ACCENT  0xc29400
#define AIOS_CARD    0x0f4651
#define AIOS_ICON    0xdcc963
#define AIOS_TEXT2   0xc1bdb4
#define AIOS_TEXT    0xf2efe9
#define AIOS_DANGER  0x9c3d12

#define AIOS_W 1080
#define AIOS_H 2400

/* Set up screen, touch and a title bar with a Back button.
 * Returns the content area below the title bar (flex column, padded). */
lv_obj_t *aios_app_begin(const char *title);
/* Run until Back is tapped or AIOS asks the app to close. */
int aios_app_run(void);
/* Ask the app to close at the next loop. */
void aios_app_quit(void);
/* Per-app private folder (created): /data/aios/appdata/<id> */
const char *aios_app_datadir(void);
/* Short vibration (ms), if the phone has the vibrator. */
void aios_app_vibrate(int ms);
/* Standard widgets */
lv_obj_t *aios_button(lv_obj_t *parent, const char *txt, lv_event_cb_t cb, uint32_t color, void *user);
lv_obj_t *aios_row(lv_obj_t *parent);
lv_obj_t *aios_label(lv_obj_t *parent, const char *txt, const lv_font_t *font, uint32_t color);
/* On-screen keyboard bound to a text area; shown while it has focus. */
lv_obj_t *aios_keyboard(lv_obj_t *textarea);
/* Read a small text file / number from sysfs etc. */
int aios_read(const char *path, char *buf, int n);
int aios_write(const char *path, const char *val);
uint32_t aios_ms(void);
/* Post a notification to the AIOS quick panel (shown when the app closes
 * or right away on the home screen). */
void aios_notify(const char *title, const char *text);

#ifdef AIOS_PREVIEW
/* host testing: render to a PPM, simulate a tap */
void aios_preview_save(const char *ppm);
void aios_preview_tap(int x, int y);
void aios_preview_step(int ms);
#endif
#endif
