/* AIOS Calculator: + - × ÷, brackets, percent, decimal. */
#include "aios_app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static lv_obj_t *expr_l, *res_l;
static char expr[128];

/* recursive-descent evaluator */
static const char *pp; static int err;
static double p_expr(void);
static double p_atom(void)
{
	while (*pp == ' ') pp++;
	if (*pp == '(') { pp++; double v = p_expr(); if (*pp == ')') pp++; else err = 1; return v; }
	if (*pp == '-') { pp++; return -p_atom(); }
	char *e; double v = strtod(pp, &e);
	if (e == pp) { err = 1; return 0; }
	pp = e;
	if (*pp == '%') { pp++; v /= 100; }
	return v;
}
static double p_term(void)
{
	double v = p_atom();
	for (;;) {
		if (*pp == '*') { pp++; v *= p_atom(); }
		else if (*pp == '/') { pp++; double d = p_atom(); if (d == 0) err = 2; else v /= d; }
		else return v;
	}
}
static double p_expr(void)
{
	double v = p_term();
	for (;;) {
		if (*pp == '+') { pp++; v += p_term(); }
		else if (*pp == '-') { pp++; v -= p_term(); }
		else return v;
	}
}
static void show(void)
{
	/* display × and ÷ */
	char d[256] = ""; int n = 0;
	for (const char *s = expr; *s && n < 240; s++) {
		if (*s == '*') n += snprintf(d + n, sizeof d - n, " x ");
		else if (*s == '/') n += snprintf(d + n, sizeof d - n, " / ");
		else if (*s == '+' || *s == '-') n += snprintf(d + n, sizeof d - n, " %c ", *s);
		else d[n++] = *s, d[n] = 0;
	}
	lv_label_set_text(expr_l, n ? d : "0");
	if (!expr[0]) { lv_label_set_text(res_l, ""); return; }
	pp = expr; err = 0;
	double v = p_expr();
	if (*pp) err = 1;
	char r[64];
	if (err == 2) snprintf(r, sizeof r, "Can't divide by 0");
	else if (err) snprintf(r, sizeof r, "...");
	else if (fabs(v) < 1e15 && v == floor(v)) snprintf(r, sizeof r, "= %.0f", v);
	else snprintf(r, sizeof r, "= %.10g", v);
	lv_label_set_text(res_l, r);
}
static void key_cb(lv_event_t *e)
{
	const char *k = lv_event_get_user_data(e);
	size_t n = strlen(expr);
	if (!strcmp(k, "C")) expr[0] = 0;
	else if (!strcmp(k, "DEL")) { if (n) expr[n - 1] = 0; }
	else if (!strcmp(k, "=")) {
		pp = expr; err = 0; double v = p_expr();
		if (!err && !*pp) {
			if (fabs(v) < 1e15 && v == floor(v)) snprintf(expr, sizeof expr, "%.0f", v);
			else snprintf(expr, sizeof expr, "%.10g", v);
		}
	} else if (n + strlen(k) < sizeof expr - 1) strcat(expr, k);
	show();
}

int main(void)
{
	lv_obj_t *c = aios_app_begin("Calculator");
	lv_obj_t *disp = lv_obj_create(c);
	lv_obj_set_size(disp, lv_pct(100), 520);
	lv_obj_set_style_bg_color(disp, lv_color_hex(AIOS_CARD), 0);
	lv_obj_set_style_border_width(disp, 0, 0);
	lv_obj_set_style_radius(disp, 30, 0);
	lv_obj_set_style_pad_all(disp, 40, 0);
	lv_obj_remove_flag(disp, LV_OBJ_FLAG_SCROLLABLE);
	expr_l = lv_label_create(disp);
	lv_obj_set_width(expr_l, lv_pct(100));
	lv_label_set_long_mode(expr_l, LV_LABEL_LONG_WRAP);
	lv_obj_set_style_text_align(expr_l, LV_TEXT_ALIGN_RIGHT, 0);
	lv_obj_set_style_text_font(expr_l, &lv_font_montserrat_48, 0);
	lv_obj_align(expr_l, LV_ALIGN_TOP_RIGHT, 0, 0);
	res_l = lv_label_create(disp);
	lv_obj_set_width(res_l, lv_pct(100));
	lv_obj_set_style_text_align(res_l, LV_TEXT_ALIGN_RIGHT, 0);
	lv_obj_set_style_text_font(res_l, &lv_font_montserrat_48, 0);
	lv_obj_set_style_text_color(res_l, lv_color_hex(AIOS_ICON), 0);
	lv_obj_align(res_l, LV_ALIGN_BOTTOM_RIGHT, 0, 0);

	static const char *keys[] = {
		"C", "(", ")", "/",
		"7", "8", "9", "*",
		"4", "5", "6", "-",
		"1", "2", "3", "+",
		"%", "0", ".", "=",
		"DEL", NULL };
	lv_obj_t *grid = lv_obj_create(c);
	lv_obj_set_size(grid, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_bg_opa(grid, 0, 0);
	lv_obj_set_style_border_width(grid, 0, 0);
	lv_obj_set_style_pad_all(grid, 0, 0);
	lv_obj_set_style_pad_row(grid, 24, 0);
	lv_obj_set_style_pad_column(grid, 24, 0);
	lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
	lv_obj_remove_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
	for (int i = 0; keys[i]; i++) {
		lv_obj_t *b = lv_button_create(grid);
		int wide = !strcmp(keys[i], "DEL");
		lv_obj_set_size(b, wide ? 976 : 226, 200);
		lv_obj_set_style_radius(b, 30, 0);
		uint32_t col = AIOS_CARD;
		if (strchr("/*-+", keys[i][0]) && !keys[i][1]) col = AIOS_BAR;
		if (!strcmp(keys[i], "=")) col = AIOS_PRIMARY;
		if (!strcmp(keys[i], "C") || wide) col = AIOS_ACCENT;
		lv_obj_set_style_bg_color(b, lv_color_hex(col), 0);
		lv_obj_t *l = lv_label_create(b);
		const char *t = keys[i];
		if (!strcmp(t, "*")) t = "x";
		else if (!strcmp(t, "/")) t = "/";
		else if (wide) t = LV_SYMBOL_BACKSPACE " Delete";
		lv_label_set_text(l, t);
		lv_obj_set_style_text_font(l, &lv_font_montserrat_48, 0);
		lv_obj_center(l);
		lv_obj_add_event_cb(b, key_cb, LV_EVENT_CLICKED, (void *)keys[i]);
	}
	show();
#ifdef AIOS_PREVIEW
	aios_preview_save("pv-calculator-0.ppm");
	/* tap 1 2 x 3 + 4 : keys grid starts below the 520 display */
	struct { int x, y; } t[] = { {153,1580}, {403,1580}, {903,1132}, {653,1580}, {903,1580}, {153,1356} };
	for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) aios_preview_tap(t[i].x, t[i].y);
	aios_preview_save("pv-calculator-1.ppm");
	return 0;
#endif
	return aios_app_run();
}
