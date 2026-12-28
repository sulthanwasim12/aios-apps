/* AIOS QR code: type text or a link and show it as a QR code. */
#include "aios_app.h"
#include "qrcodegen.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static lv_obj_t *ta, *img, *msg_l, *kb;
static lv_image_dsc_t dsc;
static uint32_t *px;
#define SIDE 900

static void make(void)
{
	const char *t = lv_textarea_get_text(ta);
	static uint8_t qr[qrcodegen_BUFFER_LEN_MAX], tmp[qrcodegen_BUFFER_LEN_MAX];
	if (!t[0]) { lv_obj_add_flag(img, LV_OBJ_FLAG_HIDDEN); lv_label_set_text(msg_l, "Type something above."); return; }
	if (!qrcodegen_encodeText(t, tmp, qr, qrcodegen_Ecc_MEDIUM, qrcodegen_VERSION_MIN, qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true)) {
		lv_label_set_text(msg_l, "Too long for a QR code."); return; }
	int n = qrcodegen_getSize(qr), q = n + 8, s = SIDE / q, off = (SIDE - s * q) / 2;
	for (int y = 0; y < SIDE; y++)
		for (int x = 0; x < SIDE; x++) {
			int mx = (x - off) / s - 4, my = (y - off) / s - 4;
			int dark = x >= off && y >= off && mx >= 0 && my >= 0 && mx < n && my < n && qrcodegen_getModule(qr, mx, my);
			px[y * SIDE + x] = dark ? 0xff000000 : 0xffffffff;
		}
	lv_image_cache_drop(&dsc);
	lv_obj_invalidate(img);
	lv_obj_remove_flag(img, LV_OBJ_FLAG_HIDDEN);
	lv_label_set_text_fmt(msg_l, "%d x %d modules. Scan it with another phone's camera.", n, n);
	char p[300]; snprintf(p, sizeof p, "%s/last.txt", aios_app_datadir());
	FILE *f = fopen(p, "w"); if (f) { fputs(t, f); fclose(f); }
}
static void ta_cb(lv_event_t *e) { if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) make(); }
int main(void)
{
	lv_obj_t *c = aios_app_begin("QR code");
	lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	ta = lv_textarea_create(c);
	lv_obj_set_size(ta, lv_pct(100), 200);
	lv_textarea_set_placeholder_text(ta, "Text or link, e.g. https://example.com");
	lv_obj_set_style_text_font(ta, &lv_font_montserrat_32, 0);
	kb = aios_keyboard(ta);
	px = malloc(SIDE * SIDE * 4);
	memset(&dsc, 0, sizeof dsc);
	dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
	dsc.header.cf = LV_COLOR_FORMAT_XRGB8888;
	dsc.header.w = SIDE; dsc.header.h = SIDE; dsc.header.stride = SIDE * 4;
	dsc.data = (const uint8_t *)px; dsc.data_size = SIDE * SIDE * 4;
	img = lv_image_create(c);
	lv_image_set_src(img, &dsc);
	lv_obj_set_style_margin_top(img, 40, 0);
	lv_obj_add_flag(img, LV_OBJ_FLAG_HIDDEN);
	msg_l = aios_label(c, "", &lv_font_montserrat_28, AIOS_TEXT2);
	lv_obj_set_style_text_align(msg_l, LV_TEXT_ALIGN_CENTER, 0);
	char p[300], b[1024] = ""; snprintf(p, sizeof p, "%s/last.txt", aios_app_datadir());
	FILE *f = fopen(p, "r"); if (f) { size_t n = fread(b, 1, sizeof b - 1, f); b[n] = 0; fclose(f); }
	lv_textarea_set_text(ta, b);
	lv_obj_add_event_cb(ta, ta_cb, LV_EVENT_VALUE_CHANGED, NULL);
	make();
#ifdef AIOS_PREVIEW
	lv_textarea_set_text(ta, "https://github.com/sulthanwasim12/aios-apps");
	aios_preview_save("pv-qrcode.ppm");
	return 0;
#endif
	return aios_app_run();
}
