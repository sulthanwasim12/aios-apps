/* AIOS Weather: current weather and 7-day forecast from Open-Meteo
 * (free, no account). Type a city once; it is remembered. */
#include "aios_app.h"
#include "aios_net.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>

static lv_obj_t *city_ta, *kb, *status_l, *now_l, *now_big, *days;
static char city[96], country[64]; static double lat, lon; static int have_city;
static volatile int busy, done; static int job;	/* 1 = geocode, 2 = forecast */
static char job_q[128], err[200];
static char *buf;

static const char *wmo(int c)
{
	if (c == 0) return "Clear";
	if (c <= 2) return "Partly cloudy";
	if (c == 3) return "Cloudy";
	if (c == 45 || c == 48) return "Fog";
	if (c >= 51 && c <= 57) return "Drizzle";
	if (c >= 61 && c <= 67) return "Rain";
	if (c >= 71 && c <= 77) return "Snow";
	if (c >= 80 && c <= 82) return "Showers";
	if (c >= 85 && c <= 86) return "Snow showers";
	if (c >= 95) return "Thunderstorm";
	return "-";
}
/* tiny JSON helpers (Open-Meteo replies are flat and predictable) */
static const char *jkey(const char *s, const char *k)
{
	char p[64]; snprintf(p, sizeof p, "\"%s\":", k);
	const char *r = s ? strstr(s, p) : NULL;
	return r ? r + strlen(p) : NULL;
}
static double jnum(const char *s, const char *k, double def) { const char *r = jkey(s, k); return r ? atof(r) : def; }
static int jstr(const char *s, const char *k, char *o, int n)
{
	const char *r = jkey(s, k); if (!r || *r != '"') return -1;
	r++; int i = 0; while (*r && *r != '"' && i < n - 1) o[i++] = *r++; o[i] = 0; return 0;
}
static int jarr(const char *s, const char *k, double *o, int n)	/* numbers */
{
	const char *r = jkey(s, k); if (!r || *r != '[') return 0;
	r++; int i = 0;
	while (*r && *r != ']' && i < n) { o[i++] = atof(r); while (*r && *r != ',' && *r != ']') r++; if (*r == ',') r++; }
	return i;
}
static int jarrs(const char *s, const char *k, char o[][16], int n)	/* strings */
{
	const char *r = jkey(s, k); if (!r || *r != '[') return 0;
	r++; int i = 0;
	while (*r && *r != ']' && i < n) { if (*r == '"') { r++; int j = 0; while (*r && *r != '"' && j < 15) o[i][j++] = *r++; o[i][j] = 0; i++; } r++; }
	return i;
}
static void urlenc(const char *in, char *o, int n)
{
	int j = 0;
	for (; *in && j < n - 4; in++) {
		unsigned char c = *in;
		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.') o[j++] = c;
		else j += snprintf(o + j, n - j, "%%%02X", c);
	}
	o[j] = 0;
}
static void *worker(void *u)
{
	(void)u;
	char url[512];
	if (job == 1) {
		char q[256]; urlenc(job_q, q, sizeof q);
		snprintf(url, sizeof url, "https://geocoding-api.open-meteo.com/v1/search?name=%s&count=1&language=en&format=json", q);
	} else
		snprintf(url, sizeof url, "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
			 "&current=temperature_2m,apparent_temperature,relative_humidity_2m,weather_code,wind_speed_10m"
			 "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max"
			 "&timezone=auto&forecast_days=7", lat, lon);
	long r = aios_https_get(url, buf, 65536, err, sizeof err);
	if (r < 0) buf[0] = 0;
	done = 1;
	return NULL;
}
static void start(int j)
{
	if (busy) return;
	busy = 1; done = 0; job = j; err[0] = 0;
	lv_label_set_text(status_l, j == 1 ? "Looking up the city..." : "Getting the forecast...");
	pthread_t t; pthread_create(&t, NULL, worker, NULL); pthread_detach(t);
}
static void save_city(void)
{
	char p[300]; snprintf(p, sizeof p, "%s/city", aios_app_datadir());
	FILE *f = fopen(p, "w"); if (f) { fprintf(f, "%s\n%s\n%.5f\n%.5f\n", city, country, lat, lon); fclose(f); }
}
static void load_city(void)
{
	char p[300]; snprintf(p, sizeof p, "%s/city", aios_app_datadir());
	FILE *f = fopen(p, "r"); if (!f) return;
	char a[96] = "", b[64] = "", c[32] = "", d[32] = "";
	if (fgets(a, sizeof a, f) && fgets(b, sizeof b, f) && fgets(c, sizeof c, f) && fgets(d, sizeof d, f)) {
		a[strcspn(a, "\n")] = 0; b[strcspn(b, "\n")] = 0;
		snprintf(city, sizeof city, "%s", a); snprintf(country, sizeof country, "%s", b);
		lat = atof(c); lon = atof(d); have_city = 1;
	}
	fclose(f);
}
static void show_forecast(void)
{
	const char *cur = strstr(buf, "\"current\":");
	if (!cur) { lv_label_set_text(status_l, "Unexpected answer from the weather service."); return; }
	double t = jnum(cur, "temperature_2m", -99), fl = jnum(cur, "apparent_temperature", -99);
	int code = (int)jnum(cur, "weather_code", -1);
	double hum = jnum(cur, "relative_humidity_2m", -1), wind = jnum(cur, "wind_speed_10m", -1);
	char b[200];
	snprintf(b, sizeof b, "%.0f C", t); lv_label_set_text(now_big, b);
	snprintf(b, sizeof b, "%s\nFeels like %.0f C\nHumidity %.0f%%   Wind %.0f km/h", wmo(code), fl, hum, wind);
	lv_label_set_text(now_l, b);
	const char *dl = strstr(buf, "\"daily\":");
	lv_obj_clean(days);
	char dt[8][16]; double wc[8], mx[8], mn[8], pp[8];
	int n = jarrs(dl, "time", dt, 8);
	jarr(dl, "weather_code", wc, 8); jarr(dl, "temperature_2m_max", mx, 8); jarr(dl, "temperature_2m_min", mn, 8);
	int np = jarr(dl, "precipitation_probability_max", pp, 8);
	for (int i = 0; i < n; i++) {
		struct tm tm = { 0 };
		strptime(dt[i], "%Y-%m-%d", &tm);
		char dn[20]; strftime(dn, sizeof dn, i == 0 ? "Today" : "%a %d", &tm);
		lv_obj_t *r = lv_obj_create(days);
		lv_obj_set_size(r, lv_pct(100), 110);
		lv_obj_set_style_bg_color(r, lv_color_hex(AIOS_CARD), 0);
		lv_obj_set_style_border_width(r, 0, 0);
		lv_obj_set_style_radius(r, 22, 0);
		lv_obj_set_style_pad_hor(r, 30, 0);
		lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
		lv_obj_t *a = lv_label_create(r); lv_label_set_text(a, dn); lv_obj_align(a, LV_ALIGN_LEFT_MID, 0, 0);
		lv_obj_set_style_text_font(a, &lv_font_montserrat_32, 0);
		lv_obj_t *c = lv_label_create(r); lv_label_set_text(c, wmo((int)wc[i])); lv_obj_align(c, LV_ALIGN_LEFT_MID, 230, 0);
		lv_obj_set_style_text_font(c, &lv_font_montserrat_28, 0); lv_obj_set_style_text_color(c, lv_color_hex(AIOS_TEXT2), 0);
		lv_obj_t *d = lv_label_create(r);
		char tt[48];
		if (i < np) snprintf(tt, sizeof tt, "%.0f / %.0f C  %.0f%%", mx[i], mn[i], pp[i]);
		else snprintf(tt, sizeof tt, "%.0f / %.0f C", mx[i], mn[i]);
		lv_label_set_text(d, tt); lv_obj_align(d, LV_ALIGN_RIGHT_MID, 0, 0);
		lv_obj_set_style_text_font(d, &lv_font_montserrat_32, 0); lv_obj_set_style_text_color(d, lv_color_hex(AIOS_ICON), 0);
	}
	time_t now = time(NULL); struct tm lt; localtime_r(&now, &lt);
	char ts[16]; strftime(ts, sizeof ts, "%H:%M", &lt);
	snprintf(b, sizeof b, "%s, %s  -  updated %s  (Open-Meteo)", city, country, ts);
	lv_label_set_text(status_l, b);
}
static void poll(lv_timer_t *t)
{
	(void)t;
	if (!busy || !done) return;
	busy = 0;
	if (!buf[0]) { lv_label_set_text_fmt(status_l, "%s. Connect to Wi-Fi and try again.", err[0] ? err : "Failed"); return; }
	if (job == 1) {
		const char *res = strstr(buf, "\"results\":");
		if (!res || jstr(res, "name", city, sizeof city)) { lv_label_set_text(status_l, "City not found. Check the spelling."); return; }
		jstr(res, "country", country, sizeof country);
		lat = jnum(res, "latitude", 0); lon = jnum(res, "longitude", 0); have_city = 1;
		save_city();
		start(2);
	} else show_forecast();
}
static void search_cb(lv_event_t *e)
{
	(void)e;
	const char *q = lv_textarea_get_text(city_ta);
	if (!q[0]) return;
	lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
	snprintf(job_q, sizeof job_q, "%s", q);
	start(1);
}
static void refresh_cb(lv_event_t *e) { (void)e; if (have_city) start(2); else lv_label_set_text(status_l, "Type a city and tap Search."); }
static void kb_ready(lv_event_t *e) { if (lv_event_get_code(e) == LV_EVENT_READY) search_cb(e); }

int main(void)
{
	buf = malloc(65536);
	lv_obj_t *c = aios_app_begin("Weather");
	lv_obj_t *r = aios_row(c);
	city_ta = lv_textarea_create(r);
	lv_textarea_set_one_line(city_ta, true);
	lv_textarea_set_placeholder_text(city_ta, "City, e.g. Perth");
	lv_obj_set_flex_grow(city_ta, 1);
	lv_obj_t *sb = aios_button(r, LV_SYMBOL_GPS " Search", search_cb, AIOS_PRIMARY, NULL);
	lv_obj_set_width(sb, 300); lv_obj_set_height(sb, 110);
	kb = aios_keyboard(city_ta);
	lv_obj_add_event_cb(kb, kb_ready, LV_EVENT_READY, NULL);
	now_big = lv_label_create(c);
	lv_label_set_text(now_big, "--");
	lv_obj_set_style_text_font(now_big, &lv_font_montserrat_48, 0);
	lv_obj_set_style_transform_scale(now_big, 640, 0);
	lv_obj_set_style_margin_top(now_big, 30, 0);
	lv_obj_set_style_margin_bottom(now_big, 50, 0);
	now_l = aios_label(c, "", &lv_font_montserrat_40, AIOS_TEXT);
	days = lv_obj_create(c);
	lv_obj_set_size(days, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_bg_opa(days, 0, 0); lv_obj_set_style_border_width(days, 0, 0); lv_obj_set_style_pad_all(days, 0, 0);
	lv_obj_set_style_pad_row(days, 16, 0);
	lv_obj_set_flex_flow(days, LV_FLEX_FLOW_COLUMN);
	lv_obj_remove_flag(days, LV_OBJ_FLAG_SCROLLABLE);
	aios_button(c, LV_SYMBOL_REFRESH " Refresh", refresh_cb, AIOS_BAR, NULL);
	status_l = aios_label(c, "", &lv_font_montserrat_28, AIOS_TEXT2);
	lv_timer_create(poll, 100, NULL);
	load_city();
	if (have_city) { lv_textarea_set_text(city_ta, city); start(2); }
	else lv_label_set_text(status_l, "Type a city and tap Search.");
#ifdef AIOS_PREVIEW
	if (getenv("SAMPLE")) {
		FILE *f = fopen(getenv("SAMPLE"), "r"); size_t n = fread(buf, 1, 65535, f); buf[n] = 0; fclose(f);
		snprintf(city, sizeof city, "Perth"); snprintf(country, sizeof country, "Australia");
		show_forecast(); aios_preview_save("pv-weather.ppm"); return 0;
	}
	for (int i = 0; i < 300 && busy; i++) { aios_preview_step(100); usleep(50000); }
	if (!have_city) { snprintf(job_q, sizeof job_q, "Perth"); start(1); for (int i = 0; i < 300 && (busy || job == 1); i++) { aios_preview_step(100); usleep(50000); } }
	for (int i = 0; i < 300 && busy; i++) { aios_preview_step(100); usleep(50000); }
	aios_preview_save("pv-weather.ppm");
	return 0;
#endif
	return aios_app_run();
}
