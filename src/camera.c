/* AIOS Camera 1.1: live viewfinder with auto exposure and white balance,
 * multi-frame photos (noise averaging), full or standard resolution,
 * night mode, timer, grid, exposure compensation, torch light, and a
 * per-camera "flip" in case a photo comes out upside down.
 * Photos: /data/aios/photos/IMG-<time>-<cam>.jpg (+ .ppm for the gallery). */
#define _GNU_SOURCE
#include "aios_app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <time.h>
#include <dirent.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <linux/videodev2.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBIW_ASSERT(x)
#include "stb_image_write.h"

static const char *PHOTO_DIR = "/data/aios/photos";
#define PVW 1080
#define PVH 1440

/* ---------- settings (saved in the app's folder) ---------- */
static struct {
	int cam;	/* 0 rear wide, 1 front */
	int full;	/* 1 full resolution, 0 standard (2x2 cells, cleaner) */
	int timer;	/* 0, 3, 10 s */
	int night;
	int grid;
	int light;
	int ev;		/* -2..2 */
	int flip[2];	/* rotate 180 per camera */
} cfg = { 0, 1, 0, 0, 0, 0, 0, { 0, 0 } };
static const char *cam_id[2] = { "ultrawide", "front" };
static const char *cam_name[2] = { "Rear wide", "Front" };

static void cfg_save(void)
{
	char p[300]; snprintf(p, sizeof p, "%s/settings", aios_app_datadir());
	FILE *f = fopen(p, "w");
	if (f) { fprintf(f, "%d %d %d %d %d %d %d %d %d\n", cfg.cam, cfg.full, cfg.timer, cfg.night, cfg.grid, cfg.light, cfg.ev, cfg.flip[0], cfg.flip[1]); fclose(f); }
}
static void cfg_load(void)
{
	char p[300]; snprintf(p, sizeof p, "%s/settings", aios_app_datadir());
	FILE *f = fopen(p, "r");
	if (f) { if (fscanf(f, "%d %d %d %d %d %d %d %d %d", &cfg.cam, &cfg.full, &cfg.timer, &cfg.night, &cfg.grid, &cfg.light, &cfg.ev, &cfg.flip[0], &cfg.flip[1]) < 7) {} fclose(f); }
	if (cfg.cam < 0 || cfg.cam > 1) cfg.cam = 0;
	if (cfg.ev < -2 || cfg.ev > 2) cfg.ev = 0;
}

/* Orientation: the sensor image has to turn 90 degrees to be upright.
 * Rear: clockwise (the old viewer's anticlockwise turn showed it upside
 * down). Front: anticlockwise and mirrored in the preview (selfie view).
 * "Flip" adds 180 degrees for a camera. upright(u,v) -> sensor cell. */
static int cam_cw(int cam) { int cw = cam == 0; if (cfg.flip[cam]) cw = !cw; return cw; }

/* ---------- auto exposure / white balance ---------- */
static struct { double e, gx, emax, gxmax, dboost, wr, wb; } ae;
static int lut[1024];
static void ae_init(int emax)
{
	ae.e = 1500 < emax ? 1500 : emax; ae.gx = 1024.0 / (1024 - 700); ae.emax = emax;
	ae.gxmax = 1024.0 / (1024 - 978); ae.dboost = 1; ae.wr = 1.7; ae.wb = 1.6;
	for (int i = 0; i < 1024; i++) {	/* sRGB-like curve with a gentle S */
		double x = i / 1023.0, y = x <= 0.0031308 ? 12.92 * x : 1.055 * pow(x, 1 / 2.4) - 0.055;
		y = y + 0.08 * sin(2 * M_PI * y) * (1 - y) * y * 4 / 1.0 * 0.25;
		lut[i] = (int)(fmin(1, fmax(0, y)) * 255 + 0.5);
	}
}
static int xioctl(int fd, unsigned long r, void *a) { int k; do k = ioctl(fd, r, a); while (k < 0 && errno == EINTR); return k; }
static void set_ctrl(int sd, uint32_t id, int v) { struct v4l2_control c = { .id = id, .value = v }; if (sd >= 0) xioctl(sd, VIDIOC_S_CTRL, &c); }
static void ae_apply(int sd)
{
	int g = (int)(1024 - 1024 / ae.gx + 0.5); g = g < 0 ? 0 : g > 978 ? 978 : g;
	set_ctrl(sd, V4L2_CID_EXPOSURE, (int)ae.e);
	set_ctrl(sd, V4L2_CID_ANALOGUE_GAIN, g);
}
static void ae_update(int sd, double mr, double mg, double mb, int frame)
{
	if (mg > 0.5) {
		double wr = mr > 0.5 ? mg / mr : 1, wb = mb > 0.5 ? mg / mb : 1;
		wr = fmin(4, fmax(0.5, wr)); wb = fmin(4, fmax(0.5, wb));
		ae.wr = ae.wr * 0.85 + wr * 0.15; ae.wb = ae.wb * 0.85 + wb * 0.15;
	}
	if (frame % 3) return;
	double target = 46 * pow(2, cfg.ev * 0.5);
	double cur = mg / ae.dboost, ratio = target / (cur < 0.3 ? 0.3 : cur);
	ratio = fmin(2.5, fmax(0.5, ratio));
	if (ratio > 0.92 && ratio < 1.08) return;
	ratio = pow(ratio, 0.7);
	/* night mode allows the longest exposure before adding gain */
	/* hand-held: keep the exposure at about 1/25 s or shorter (rear wide
	 * line time ~37.6 us) and use gain instead, so photos are not shaken.
	 * Night mode allows the sensor maximum. */
	double emax = cfg.night ? ae.emax : fmin(ae.emax, cfg.cam == 0 ? 1060 : 1760);
	double B = ae.e * ae.gx * ae.dboost * ratio, e = B, gx = 1, db = 1;
	if (e > emax) { e = emax; gx = B / emax; }
	if (e < 8) e = 8;
	if (gx > ae.gxmax) { db = gx / ae.gxmax; gx = ae.gxmax; }
	if (db > 4) db = 4;
	ae.e = e; ae.gx = gx; ae.dboost = db;
	ae_apply(sd);
}

/* ---------- RAW10 helpers ---------- */
static inline int raw10(const uint8_t *row, int x)
{
	const uint8_t *g = row + (x >> 2) * 5;
	return (g[x & 3] << 2) | ((g[4] >> ((x & 3) * 2)) & 3);
}

/* ---------- preview ---------- */
static uint8_t *pv[3];	/* BGR888 PVW x PVH: shown, pending, back */
static lv_image_dsc_t pv_dsc;
static volatile int pv_new;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static char stat_txt[160];

static void preview_convert(const uint8_t *fr, long stride, int FW, int FH, int sd, int frame)
{
	int cw = FW / 2, ch = FH / 2, rot_cw = cam_cw(cfg.cam), mir = cfg.cam == 1;
	uint8_t *out = pv[2];
	double sc = 1023.0 / 959 * ae.dboost;
	int kr = (int)(ae.wr * sc * 256), kg = (int)(sc * 256), kb = (int)(ae.wb * sc * 256);
	long sr = 0, sg = 0, sb = 0, n = 0;
	/* upright pixel (u,v), u in [0,PVW), v in [0,PVH): u spans the cell rows
	 * (ch), v spans the cell columns (cw). */
	for (int v = 0; v < PVH; v++) {
		int cx = (int)((long)v * cw / PVH);
		if (!rot_cw) cx = cw - 1 - cx;
		int x0 = cx * 2;
		uint8_t *o = out + (size_t)v * PVW * 3;
		for (int u = 0; u < PVW; u++) {
			int uu = mir ? PVW - 1 - u : u;
			int cy = (int)((long)uu * ch / PVW);
			if (rot_cw) cy = ch - 1 - cy;
			const uint8_t *r0 = fr + (long)(cy * 2) * stride, *r1 = r0 + stride;
			int r = raw10(r0, x0) - 64, g = ((raw10(r0, x0 + 1) + raw10(r1, x0)) >> 1) - 64, b = raw10(r1, x0 + 1) - 64;
			if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
			if (!(v & 15) && !(u & 15)) { sr += r; sg += g; sb += b; n++; }
			int ir = (r * kr) >> 8, ig = (g * kg) >> 8, ib = (b * kb) >> 8;
			o[0] = lut[ib > 1023 ? 1023 : ib]; o[1] = lut[ig > 1023 ? 1023 : ig]; o[2] = lut[ir > 1023 ? 1023 : ir];
			o += 3;
		}
	}
	if (n) ae_update(sd, (double)sr / n / 4 * ae.dboost, (double)sg / n / 4 * ae.dboost, (double)sb / n / 4 * ae.dboost, frame);
	pthread_mutex_lock(&mu);
	uint8_t *t = pv[1]; pv[1] = pv[2]; pv[2] = t; pv_new = 1;
	pthread_mutex_unlock(&mu);
}

/* ---------- burst capture + processing ---------- */
static volatile int burst_want, burst_got;	/* frames to add / added */
static uint32_t *acc;			/* per-sample sums */
static int acc_w, acc_h;
static volatile int proc_state;		/* 0 idle, 1 capturing, 2 processing, 3 done ok, 4 failed */
static char proc_msg[200], last_ppm[256];
static double cap_wr, cap_wb, cap_boost, cap_gain;

static void burst_add(const uint8_t *fr, long stride, int FW, int FH)
{
	if (!acc) return;
	for (int y = 0; y < FH; y++) {
		const uint8_t *row = fr + (long)y * stride;
		uint32_t *a = acc + (size_t)y * FW;
		for (int g = 0; g < FW / 4; g++) {
			const uint8_t *p = row + g * 5;
			uint8_t lo = p[4];
			a[0] += (p[0] << 2) | (lo & 3);
			a[1] += (p[1] << 2) | ((lo >> 2) & 3);
			a[2] += (p[2] << 2) | ((lo >> 4) & 3);
			a[3] += (p[3] << 2) | ((lo >> 6) & 3);
			a += 4;
		}
	}
}

struct job { int y0, y1, W, H, N, full; float shade; float k[3]; float ccm[9]; uint8_t *rgb; };
static int tone[4096];
static inline float S(int x, int y, int W, int H, int N)
{
	if (x < 0) x = -x; if (y < 0) y = -y; if (x >= W) x = 2 * W - 2 - x; if (y >= H) y = 2 * H - 2 - y;
	float v = (float)acc[(size_t)y * W + x] / N - 64.0f;
	return v < 0 ? 0 : v;
}
/* demosaic (bilinear) or 2x2 cells, white balance, colour matrix, tone */
static void *proc_rows(void *u)
{
	struct job *j = u;
	int W = j->W, H = j->H, N = j->N;
	int OW = j->full ? W : W / 2;
	for (int y = j->y0; y < j->y1; y++) {
		uint8_t *o = j->rgb + (size_t)y * OW * 3;
		for (int x = 0; x < OW; x++) {
			float r, g, b;
			if (!j->full) {
				int sx = x * 2, sy = y * 2;
				r = S(sx, sy, W, H, N); g = (S(sx + 1, sy, W, H, N) + S(sx, sy + 1, W, H, N)) * 0.5f; b = S(sx + 1, sy + 1, W, H, N);
			} else {
				int ey = !(y & 1), ex = !(x & 1);	/* RGGB: R at even/even */
				if (ey && ex) { r = S(x, y, W, H, N); g = (S(x-1,y,W,H,N)+S(x+1,y,W,H,N)+S(x,y-1,W,H,N)+S(x,y+1,W,H,N))*0.25f; b = (S(x-1,y-1,W,H,N)+S(x+1,y-1,W,H,N)+S(x-1,y+1,W,H,N)+S(x+1,y+1,W,H,N))*0.25f; }
				else if (!ey && !ex) { b = S(x, y, W, H, N); g = (S(x-1,y,W,H,N)+S(x+1,y,W,H,N)+S(x,y-1,W,H,N)+S(x,y+1,W,H,N))*0.25f; r = (S(x-1,y-1,W,H,N)+S(x+1,y-1,W,H,N)+S(x-1,y+1,W,H,N)+S(x+1,y+1,W,H,N))*0.25f; }
				else if (ey) { g = S(x, y, W, H, N); r = (S(x-1,y,W,H,N)+S(x+1,y,W,H,N))*0.5f; b = (S(x,y-1,W,H,N)+S(x,y+1,W,H,N))*0.5f; }
				else { g = S(x, y, W, H, N); b = (S(x-1,y,W,H,N)+S(x+1,y,W,H,N))*0.5f; r = (S(x,y-1,W,H,N)+S(x,y+1,W,H,N))*0.5f; }
			}
			{	/* lens shading: corners are darker on these small lenses */
				float cx = (x + 0.5f) / OW - 0.5f, cy = (y + 0.5f) / (j->full ? H : H / 2) - 0.5f;
				float ls = 1 + j->shade * (cx * cx + cy * cy) * 2;
				r *= ls; g *= ls; b *= ls;
			}
			r *= j->k[0]; g *= j->k[1]; b *= j->k[2];
			float R = j->ccm[0]*r + j->ccm[1]*g + j->ccm[2]*b, G = j->ccm[3]*r + j->ccm[4]*g + j->ccm[5]*b, B = j->ccm[6]*r + j->ccm[7]*g + j->ccm[8]*b;
			int ir = (int)R, ig = (int)G, ib = (int)B;
			ir = ir < 0 ? 0 : ir > 4095 ? 4095 : ir; ig = ig < 0 ? 0 : ig > 4095 ? 4095 : ig; ib = ib < 0 ? 0 : ib > 4095 ? 4095 : ib;
			o[0] = tone[ir]; o[1] = tone[ig]; o[2] = tone[ib]; o += 3;
		}
	}
	return NULL;
}
struct sjob { int y0, y1, W, H; const uint8_t *in; uint8_t *out; };
static void *sharpen_rows(void *u)	/* unsharp mask, 3x3, amount 0.6 */
{
	struct sjob *s = u;
	for (int y = s->y0; y < s->y1; y++) {
		for (int x = 0; x < s->W; x++) {
			for (int c = 0; c < 3; c++) {
				int sum = 0, cnt = 0;
				for (int dy = -1; dy <= 1; dy++) {
					int yy = y + dy; if (yy < 0 || yy >= s->H) continue;
					for (int dx = -1; dx <= 1; dx++) { int xx = x + dx; if (xx < 0 || xx >= s->W) continue; sum += s->in[((size_t)yy * s->W + xx) * 3 + c]; cnt++; }
				}
				int p = s->in[((size_t)y * s->W + x) * 3 + c];
				int v = p + (int)(0.6f * (p - (float)sum / cnt));
				s->out[((size_t)y * s->W + x) * 3 + c] = v < 0 ? 0 : v > 255 ? 255 : v;
			}
		}
	}
	return NULL;
}

/* Noise reduction + sharpening on the 8-bit image:
 * colour noise (blotches) is removed by blurring the colour difference
 * planes; brightness noise is softened in proportion to the gain; edges
 * are sharpened on brightness only, so the colour noise is not boosted. */
static void box_blur(int16_t *p, int16_t *t, int W, int H, int r)
{
	for (int y = 0; y < H; y++) {	/* horizontal */
		int16_t *row = p + (size_t)y * W, *o = t + (size_t)y * W; int sum = 0;
		for (int x = -r; x <= r; x++) sum += row[x < 0 ? 0 : x >= W ? W - 1 : x];
		for (int x = 0; x < W; x++) {
			o[x] = (int16_t)(sum / (2 * r + 1));
			int a = x + r + 1, b = x - r; sum += row[a >= W ? W - 1 : a] - row[b < 0 ? 0 : b];
		}
	}
	for (int x = 0; x < W; x++) {	/* vertical */
		int sum = 0;
		for (int y = -r; y <= r; y++) sum += t[(size_t)(y < 0 ? 0 : y >= H ? H - 1 : y) * W + x];
		for (int y = 0; y < H; y++) {
			p[(size_t)y * W + x] = (int16_t)(sum / (2 * r + 1));
			int a = y + r + 1, b = y - r; sum += t[(size_t)(a >= H ? H - 1 : a) * W + x] - t[(size_t)(b < 0 ? 0 : b) * W + x];
		}
	}
}
static void clean_image(uint8_t *rgb, int W, int H, double noise, int full)
{
	size_t n = (size_t)W * H;
	int16_t *Y = malloc(n * 2), *U = malloc(n * 2), *V = malloc(n * 2), *T = malloc(n * 2);
	if (!Y || !U || !V || !T) { free(Y); free(U); free(V); free(T); return; }
	for (size_t i = 0; i < n; i++) {
		int r = rgb[i * 3], g = rgb[i * 3 + 1], b = rgb[i * 3 + 2];
		int y = (77 * r + 150 * g + 29 * b) >> 8;
		Y[i] = (int16_t)y; U[i] = (int16_t)((b - y) * 4); V[i] = (int16_t)((r - y) * 4);
	}
	int cr = full ? 6 : 3;
	if (noise > 3) cr += full ? 4 : 2;
	box_blur(U, T, W, H, cr); box_blur(V, T, W, H, cr);
	/* brightness: smoothed copy in T */
	memcpy(T, Y, n * 2);
	int16_t *T2 = malloc(n * 2);
	if (T2) { box_blur(T, T2, W, H, 1); free(T2); }
	float ls = (float)fmin(0.7, fmax(0.0, (noise - 1.5) * 0.12));	/* smoothing amount */
	float sh = full ? 0.7f : 0.45f; sh *= 1 - ls;				/* sharpening amount */
	for (size_t i = 0; i < n; i++) {
		float y = Y[i], m = T[i], d = y - m;
		float yn = m + d * (1 - ls);		/* soften noise */
		if (fabsf(d) > 4) yn += d * sh;	/* sharpen real edges only */
		float u = U[i] / 4.0f, v = V[i] / 4.0f;
		int r = (int)(yn + v + 0.5f), b = (int)(yn + u + 0.5f);
		int g = (int)((yn * 256 - 77 * (yn + v) - 29 * (yn + u)) / 150 + 0.5f);
		rgb[i * 3] = r < 0 ? 0 : r > 255 ? 255 : r;
		rgb[i * 3 + 1] = g < 0 ? 0 : g > 255 ? 255 : g;
		rgb[i * 3 + 2] = b < 0 ? 0 : b > 255 ? 255 : b;
	}
	free(Y); free(U); free(V); free(T);
}
static void *processor(void *u)
{
	(void)u;
	int W = acc_w, H = acc_h, N = burst_got, full = cfg.full, cam = cfg.cam;
	snprintf(proc_msg, sizeof proc_msg, "Processing %d frames...", N);
	for (int i = 0; i < 4096; i++) {
		double x = i / 4095.0, y = x <= 0.0031308 ? 12.92 * x : 1.055 * pow(x, 1 / 2.4) - 0.055;
		y = y * y * (3 - 2 * y) * 0.25 + y * 0.75;	/* mild S-curve for contrast */
		tone[i] = (int)(fmin(1, fmax(0, y)) * 255 + 0.5);
	}
	/* exposure: scale so that the preview brightness carries over (10-bit
	 * black-subtracted range 0..959 -> tone input 0..4095) */
	float base = 4095.0f / 959.0f * (float)cap_boost;
	struct job j = { .W = W, .H = H, .N = N, .full = full, .shade = cam == 0 ? 0.35f : 0.18f };
	j.k[0] = base * cap_wr; j.k[1] = base; j.k[2] = base * cap_wb;
	static const float ccm[9] = { 1.55f, -0.40f, -0.15f, -0.25f, 1.45f, -0.20f, -0.05f, -0.45f, 1.50f };
	memcpy(j.ccm, ccm, sizeof ccm);
	int OW = full ? W : W / 2, OH = full ? H : H / 2;
	uint8_t *rgb = malloc((size_t)OW * OH * 3), *rgb2 = NULL;
	if (!rgb) { snprintf(proc_msg, sizeof proc_msg, "Not enough memory."); proc_state = 4; return NULL; }
	j.rgb = rgb;
	int T = 4; pthread_t th[4]; struct job jj[4];
	for (int t = 0; t < T; t++) { jj[t] = j; jj[t].y0 = OH * t / T; jj[t].y1 = OH * (t + 1) / T; pthread_create(&th[t], NULL, proc_rows, &jj[t]); }
	for (int t = 0; t < T; t++) pthread_join(th[t], NULL);
	free(acc); acc = NULL;
	snprintf(proc_msg, sizeof proc_msg, "Reducing noise...");
	/* noise estimate: total gain divided by the square root of the frames added */
	double noise = cap_gain * cap_boost / sqrt((double)N);
	clean_image(rgb, OW, OH, noise, full);
	(void)rgb2;
	/* rotate upright: sensor (x,y) -> upright (u,v) */
	int cwr = cam_cw(cam);
	int UW = OH, UH = OW;
	uint8_t *up = malloc((size_t)UW * UH * 3);
	if (!up) { free(rgb); snprintf(proc_msg, sizeof proc_msg, "Not enough memory."); proc_state = 4; return NULL; }
	for (int y = 0; y < OH; y++)
		for (int x = 0; x < OW; x++) {
			int u = cwr ? OH - 1 - y : y, v = cwr ? x : OW - 1 - x;
			memcpy(up + ((size_t)v * UW + u) * 3, rgb + ((size_t)y * OW + x) * 3, 3);
		}
	free(rgb);
	mkdir(PHOTO_DIR, 0755);
	time_t now = time(NULL); struct tm tm; localtime_r(&now, &tm);
	char ts[32], jpg[256], tmp[260], ppm[256];
	strftime(ts, sizeof ts, "%Y%m%d-%H%M%S", &tm);
	snprintf(jpg, sizeof jpg, "%s/IMG-%s-%s.jpg", PHOTO_DIR, ts, cam_id[cam]);
	snprintf(ppm, sizeof ppm, "%s/IMG-%s-%s.ppm", PHOTO_DIR, ts, cam_id[cam]);
	snprintf(tmp, sizeof tmp, "%s.part", jpg);
	snprintf(proc_msg, sizeof proc_msg, "Saving %d x %d JPEG...", UW, UH);
	int ok = stbi_write_jpg(tmp, UW, UH, 3, up, 92) && rename(tmp, jpg) == 0;
	/* gallery index copy (small: AIOS 0.56+ shows the JPEG): fits 540x720 upright, stored turned clockwise because
	 * the AIOS photo viewer turns PPMs anticlockwise */
	int s = 1; while (UW / s > 540 || UH / s > 720) s++;
	int pw = UW / s, ph = UH / s;
	FILE *f = ok ? fopen(ppm, "wb") : NULL;
	if (f) {
		fprintf(f, "P6\n%d %d\n255\n", ph, pw);	/* stored: w = ph, h = pw */
		uint8_t *line = malloc((size_t)ph * 3);
		for (int y = 0; y < pw; y++) {	/* stored (x,y) = upright(u=y, v=ph-1-x) */
			for (int x = 0; x < ph; x++) {
				int uu = y * s, vv = (ph - 1 - x) * s;
				memcpy(line + x * 3, up + ((size_t)vv * UW + uu) * 3, 3);
			}
			fwrite(line, 3, ph, f);
		}
		free(line); fclose(f);
		snprintf(last_ppm, sizeof last_ppm, "%s", ppm);
	}
	free(up);
	sync();
	if (ok) { snprintf(proc_msg, sizeof proc_msg, "Saved %d x %d photo (%d frames).", UW, UH, N); proc_state = 3; }
	else { snprintf(proc_msg, sizeof proc_msg, "Saving failed (storage full?)."); proc_state = 4; }
	return NULL;
}

/* ---------- camera thread ---------- */
static volatile int run, restart;
static pthread_t cam_th; static int cam_th_on;
static int FWg, FHg;

static int run_capture(char *const argv[], char *out, int n)
{
	int pf[2]; if (pipe(pf)) return -1;
	pid_t p = fork();
	if (p == 0) { dup2(pf[1], 1); dup2(pf[1], 2); close(pf[0]); close(pf[1]); execv(argv[0], argv); _exit(127); }
	close(pf[1]);
	int t = 0, r;
	while (t < n - 1 && (r = read(pf[0], out + t, n - 1 - t)) > 0) t += r;
	out[t] = 0; close(pf[0]);
	int st = 0; waitpid(p, &st, 0);
	return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

#ifdef AIOS_PREVIEW
static void *cam_thread(void *u)
{
	(void)u;
	int FW = cfg.cam ? 2304 : 4656, FH = cfg.cam ? 1728 : 3496;
	char p[64]; snprintf(p, sizeof p, "/tmp/cam-%s.raw", cam_id[cfg.cam]);
	FILE *f = fopen(p, "rb");
	long stride = FW * 5 / 4, len = stride * FH;
	uint8_t *fr = malloc(len);
	if (!f || fread(fr, 1, len, f) != (size_t)len) { snprintf(stat_txt, sizeof stat_txt, "no %s", p); if (f) fclose(f); free(fr); return NULL; }
	fclose(f);
	FWg = FW; FHg = FH; ae_init(3000);
	for (int k = 0; run; k++) {
		preview_convert(fr, stride, FW, FH, -1, k);
		if (burst_want > burst_got && acc) { burst_add(fr, stride, FW, FH); burst_got++; }
		usleep(20000);
	}
	free(fr);
	return NULL;
}
#else
static void *cam_thread(void *u)
{
	(void)u;
	char out[1024], vdev[64], sdev[64];
	int FW = 0, FH = 0, fd = -1, sd = -1, mplane = 0, nbuf = 0;
	void *mem[4] = { 0 }; size_t mlen[4] = { 0 };
	enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	char *argv[] = { "/sbin/aios-camera", "setup", (char *)cam_id[cfg.cam], NULL };
	int rc = run_capture(argv, out, sizeof out);
	char *p = strstr(out, "/dev/video");
	if (rc || !p || sscanf(p, "%63s %63s %d %d", vdev, sdev, &FW, &FH) != 4) { snprintf(stat_txt, sizeof stat_txt, "Camera setup failed (%d)", rc); goto out; }
	FWg = FW; FHg = FH;
	fd = open(vdev, O_RDWR | O_CLOEXEC); sd = open(sdev, O_RDWR | O_CLOEXEC);
	if (fd < 0) { snprintf(stat_txt, sizeof stat_txt, "Cannot open %s", vdev); goto out; }
	struct v4l2_capability cap; memset(&cap, 0, sizeof cap); xioctl(fd, VIDIOC_QUERYCAP, &cap);
	uint32_t caps = cap.capabilities & V4L2_CAP_DEVICE_CAPS ? cap.device_caps : cap.capabilities;
	mplane = !(caps & V4L2_CAP_VIDEO_CAPTURE) && (caps & V4L2_CAP_VIDEO_CAPTURE_MPLANE);
	type = mplane ? V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE : V4L2_BUF_TYPE_VIDEO_CAPTURE;
	struct v4l2_format fmt; memset(&fmt, 0, sizeof fmt); fmt.type = type;
	if (mplane) { fmt.fmt.pix_mp.width = FW; fmt.fmt.pix_mp.height = FH; fmt.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_SRGGB10P; fmt.fmt.pix_mp.field = V4L2_FIELD_NONE; fmt.fmt.pix_mp.num_planes = 1; }
	else { fmt.fmt.pix.width = FW; fmt.fmt.pix.height = FH; fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_SRGGB10P; fmt.fmt.pix.field = V4L2_FIELD_NONE; }
	if (xioctl(fd, VIDIOC_S_FMT, &fmt) < 0) { snprintf(stat_txt, sizeof stat_txt, "S_FMT failed: %s", strerror(errno)); goto out; }
	long stride = mplane ? fmt.fmt.pix_mp.plane_fmt[0].bytesperline : fmt.fmt.pix.bytesperline;
	if (stride < FW * 5 / 4) stride = FW * 5 / 4;
	struct v4l2_queryctrl qc = { .id = V4L2_CID_EXPOSURE }; int emax = 1760;
	if (sd >= 0 && xioctl(sd, VIDIOC_QUERYCTRL, &qc) == 0) emax = qc.maximum;
	ae_init(emax); ae_apply(sd);
	struct v4l2_requestbuffers rb = { .count = 4, .type = type, .memory = V4L2_MEMORY_MMAP };
	if (xioctl(fd, VIDIOC_REQBUFS, &rb) < 0 || rb.count < 2) { snprintf(stat_txt, sizeof stat_txt, "No camera buffers"); goto out; }
	nbuf = rb.count > 4 ? 4 : rb.count;
	for (int i = 0; i < nbuf; i++) {
		struct v4l2_plane pl[1]; struct v4l2_buffer b; memset(&b, 0, sizeof b); memset(pl, 0, sizeof pl);
		b.type = type; b.memory = V4L2_MEMORY_MMAP; b.index = i; if (mplane) { b.m.planes = pl; b.length = 1; }
		if (xioctl(fd, VIDIOC_QUERYBUF, &b) < 0) goto out;
		mlen[i] = mplane ? pl[0].length : b.length;
		off_t off = mplane ? pl[0].m.mem_offset : b.m.offset;
		mem[i] = mmap(NULL, mlen[i], PROT_READ | PROT_WRITE, MAP_SHARED, fd, off);
		if (mem[i] == MAP_FAILED) { mem[i] = NULL; goto out; }
		if (xioctl(fd, VIDIOC_QBUF, &b) < 0) goto out;
	}
	if (xioctl(fd, VIDIOC_STREAMON, &type) < 0) { snprintf(stat_txt, sizeof stat_txt, "Camera would not start: %s", strerror(errno)); goto out; }
	int timeouts = 0;
	for (int k = 0; run; k++) {
		struct pollfd pf = { .fd = fd, .events = POLLIN };
		if (poll(&pf, 1, 600) <= 0) { if (++timeouts > 6) { snprintf(stat_txt, sizeof stat_txt, "No pictures from the camera"); break; } continue; }
		timeouts = 0;
		struct v4l2_plane pl[1]; struct v4l2_buffer b; memset(&b, 0, sizeof b); memset(pl, 0, sizeof pl);
		b.type = type; b.memory = V4L2_MEMORY_MMAP; if (mplane) { b.m.planes = pl; b.length = 1; }
		if (xioctl(fd, VIDIOC_DQBUF, &b) < 0) continue;
		if (b.index < (unsigned)nbuf && k >= 2) {
			const uint8_t *fr = mem[b.index];
			/* while a burst runs, freeze exposure (no preview AE) */
			if (burst_want > burst_got && acc) { burst_add(fr, stride, FW, FH); burst_got++; }
			else preview_convert(fr, stride, FW, FH, sd, k);
			static uint32_t t0; static int fr_n;
			fr_n++;
			if (aios_ms() - t0 >= 1000) {
				pthread_mutex_lock(&mu);
				snprintf(stat_txt, sizeof stat_txt, "%s  %d fps  exp %d  gain %.1fx%s", cam_name[cfg.cam], fr_n * 1000 / (int)(aios_ms() - t0 + 1),
					 (int)ae.e, ae.gx, ae.dboost > 1.05 ? "  (dark)" : "");
				pthread_mutex_unlock(&mu);
				t0 = aios_ms(); fr_n = 0;
			}
		}
		xioctl(fd, VIDIOC_QBUF, &b);
	}
	xioctl(fd, VIDIOC_STREAMOFF, &type);
out:
	for (int i = 0; i < 4; i++) if (mem[i]) munmap(mem[i], mlen[i]);
	if (fd >= 0) { struct v4l2_requestbuffers z = { .count = 0, .type = type, .memory = V4L2_MEMORY_MMAP }; xioctl(fd, VIDIOC_REQBUFS, &z); close(fd); }
	if (sd >= 0) close(sd);
	char *rargv[] = { "/sbin/aios-camera", "reset", NULL };
	run_capture(rargv, out, sizeof out);
	return NULL;
}
#endif
static void cam_stop(void) { if (cam_th_on) { run = 0; pthread_join(cam_th, NULL); cam_th_on = 0; } }
static void cam_start(void) { cam_stop(); run = 1; stat_txt[0] = 0; if (pthread_create(&cam_th, NULL, cam_thread, NULL) == 0) cam_th_on = 1; }

/* ---------- torch ---------- */
static char torch_path[256]; static int torch_max = 1;
static void torch_find(void)
{
	DIR *d = opendir("/sys/class/leds"); struct dirent *e; char best[200] = "";
	while (d && (e = readdir(d))) {
		if (e->d_name[0] == '.') continue;
		if (strstr(e->d_name, "torch")) { snprintf(best, sizeof best, "%s", e->d_name); break; }
		if (strstr(e->d_name, "flash") && !best[0]) snprintf(best, sizeof best, "%s", e->d_name);
	}
	if (d) closedir(d);
	if (!best[0]) return;
	snprintf(torch_path, sizeof torch_path, "/sys/class/leds/%s/brightness", best);
	char p[300], b[16]; snprintf(p, sizeof p, "/sys/class/leds/%s/max_brightness", best);
	if (aios_read(p, b, sizeof b) > 0) torch_max = atoi(b); if (torch_max < 1) torch_max = 1;
}
static void torch(int on) { if (torch_path[0]) { char b[16]; snprintf(b, sizeof b, "%d", on ? torch_max : 0); aios_write(torch_path, b); } }

/* ---------- UI ---------- */
static lv_obj_t *flip_dd;
static lv_obj_t *img, *info_l, *msg_l, *grid_l, *count_l, *sheet, *shutter;
static int countdown_ms; static uint32_t count_t0;

static void start_burst(void)
{
	if (proc_state == 1 || proc_state == 2) return;
	if (!FWg) { lv_label_set_text(msg_l, "Camera not ready yet."); return; }
	acc_w = FWg; acc_h = FHg;
	acc = calloc((size_t)acc_w * acc_h, sizeof *acc);
	if (!acc) { lv_label_set_text(msg_l, "Not enough memory."); return; }
	cap_wr = ae.wr; cap_wb = ae.wb; cap_boost = ae.dboost; cap_gain = ae.gx;
	burst_got = 0;
	burst_want = cfg.night ? 8 : (cfg.cam == 0 ? 4 : 6);
	proc_state = 1;
	lv_label_set_text(msg_l, "Hold still...");
}
static void shutter_cb(lv_event_t *e)
{
	(void)e;
	if (proc_state == 1 || proc_state == 2 || countdown_ms) return;
	if (cfg.light) torch(1);
	if (cfg.timer) { countdown_ms = cfg.timer * 1000; count_t0 = aios_ms(); lv_obj_remove_flag(count_l, LV_OBJ_FLAG_HIDDEN); return; }
	start_burst();
}
static void switch_cb(lv_event_t *e) { (void)e; if (proc_state == 1) return; cfg.cam = !cfg.cam; cfg_save(); if (flip_dd) lv_dropdown_set_selected(flip_dd, cfg.flip[cfg.cam]); lv_label_set_text(info_l, "Switching camera..."); cam_start(); }
static void sheet_cb(lv_event_t *e) { (void)e; if (lv_obj_has_flag(sheet, LV_OBJ_FLAG_HIDDEN)) lv_obj_remove_flag(sheet, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(sheet, LV_OBJ_FLAG_HIDDEN); }
static void apply_grid(void) { if (cfg.grid) lv_obj_remove_flag(grid_l, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(grid_l, LV_OBJ_FLAG_HIDDEN); }
static void dd_cb(lv_event_t *e)
{
	int which = (int)(intptr_t)lv_event_get_user_data(e), v = lv_dropdown_get_selected(lv_event_get_target(e));
	switch (which) {
	case 0: cfg.full = v == 0; break;
	case 1: cfg.timer = v == 0 ? 0 : v == 1 ? 3 : 10; break;
	case 2: cfg.night = v; break;
	case 3: cfg.grid = v; apply_grid(); break;
	case 4: cfg.light = v; break;
	case 5: cfg.ev = v - 2; break;
	case 6: cfg.flip[cfg.cam] = v; break;
	}
	cfg_save();
}
static void row_dd(lv_obj_t *p, const char *label, const char *opts, int sel, int which)
{
	lv_obj_t *r = lv_obj_create(p);
	lv_obj_set_size(r, lv_pct(100), 120);
	lv_obj_set_style_bg_opa(r, 0, 0); lv_obj_set_style_border_width(r, 0, 0); lv_obj_set_style_pad_all(r, 0, 0);
	lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_t *l = lv_label_create(r); lv_label_set_text(l, label); lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
	lv_obj_set_style_text_font(l, &lv_font_montserrat_32, 0);
	lv_obj_t *dd = lv_dropdown_create(r);
	lv_dropdown_set_options(dd, opts); lv_dropdown_set_selected(dd, sel);
	lv_obj_set_width(dd, 460); lv_obj_align(dd, LV_ALIGN_RIGHT_MID, 0, 0);
	lv_obj_set_style_text_font(dd, &lv_font_montserrat_32, 0);
	lv_obj_set_style_text_font(lv_dropdown_get_list(dd), &lv_font_montserrat_40, 0);
	lv_obj_add_event_cb(dd, dd_cb, LV_EVENT_VALUE_CHANGED, (void *)(intptr_t)which);
	if (which == 6) flip_dd = dd;
}
static void tick(lv_timer_t *t)
{
	(void)t;
	pthread_mutex_lock(&mu);
	int got = pv_new;
	if (got) { memcpy(pv[0], pv[1], (size_t)PVW * PVH * 3); pv_new = 0; }
	char st[160]; snprintf(st, sizeof st, "%s", stat_txt);
	pthread_mutex_unlock(&mu);
	if (got) { lv_image_cache_drop(&pv_dsc); lv_obj_invalidate(img); }
	if (strcmp(lv_label_get_text(info_l), st)) lv_label_set_text(info_l, st);
	if (countdown_ms) {
		int left = countdown_ms - (int)(aios_ms() - count_t0);
		if (left <= 0) { countdown_ms = 0; lv_obj_add_flag(count_l, LV_OBJ_FLAG_HIDDEN); start_burst(); }
		else lv_label_set_text_fmt(count_l, "%d", (left + 999) / 1000);
	}
	if (proc_state == 1 && burst_got >= burst_want) {
		burst_want = 0; proc_state = 2;
		torch(0);
		aios_app_vibrate(30);
		pthread_t th; pthread_create(&th, NULL, processor, NULL); pthread_detach(th);
	}
	if (proc_state >= 2) {
		if (strcmp(lv_label_get_text(msg_l), proc_msg)) lv_label_set_text(msg_l, proc_msg);
		if (proc_state == 3 || proc_state == 4) proc_state = 0;
	}
	lv_obj_set_style_opa(shutter, proc_state ? LV_OPA_50 : LV_OPA_COVER, 0);
}

int main(void)
{
	lv_obj_t *c = aios_app_begin("Camera");
	cfg_load(); torch_find();
	if (getenv("AIOS_PHOTO_DIR")) PHOTO_DIR = getenv("AIOS_PHOTO_DIR");
	lv_obj_set_style_pad_all(c, 0, 0);
	lv_obj_set_style_bg_color(c, lv_color_black(), 0);
	lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(c, 0, 0);
	for (int i = 0; i < 3; i++) pv[i] = calloc((size_t)PVW * PVH, 3);
	memset(&pv_dsc, 0, sizeof pv_dsc);
	pv_dsc.header.magic = LV_IMAGE_HEADER_MAGIC; pv_dsc.header.cf = LV_COLOR_FORMAT_RGB888;
	pv_dsc.header.w = PVW; pv_dsc.header.h = PVH; pv_dsc.header.stride = PVW * 3;
	pv_dsc.data_size = PVW * PVH * 3; pv_dsc.data = pv[0];
	lv_obj_t *box = lv_obj_create(c);
	lv_obj_set_size(box, PVW, PVH);
	lv_obj_set_style_pad_all(box, 0, 0); lv_obj_set_style_border_width(box, 0, 0); lv_obj_set_style_radius(box, 0, 0);
	lv_obj_set_style_bg_color(box, lv_color_black(), 0);
	lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
	img = lv_image_create(box); lv_image_set_src(img, &pv_dsc); lv_obj_align(img, LV_ALIGN_TOP_LEFT, 0, 0);
	/* rule-of-thirds grid */
	grid_l = lv_obj_create(box);
	lv_obj_set_size(grid_l, PVW, PVH); lv_obj_set_style_bg_opa(grid_l, 0, 0); lv_obj_set_style_border_width(grid_l, 0, 0);
	lv_obj_set_style_pad_all(grid_l, 0, 0); lv_obj_remove_flag(grid_l, LV_OBJ_FLAG_SCROLLABLE); lv_obj_remove_flag(grid_l, LV_OBJ_FLAG_CLICKABLE);
	for (int i = 1; i <= 2; i++) {
		lv_obj_t *a = lv_obj_create(grid_l); lv_obj_set_size(a, 3, PVH); lv_obj_set_pos(a, PVW * i / 3, 0);
		lv_obj_t *b = lv_obj_create(grid_l); lv_obj_set_size(b, PVW, 3); lv_obj_set_pos(b, 0, PVH * i / 3);
		lv_obj_t *ab[2] = { a, b };
		for (int k = 0; k < 2; k++) { lv_obj_set_style_bg_color(ab[k], lv_color_white(), 0); lv_obj_set_style_bg_opa(ab[k], LV_OPA_40, 0); lv_obj_set_style_border_width(ab[k], 0, 0); lv_obj_set_style_radius(ab[k], 0, 0); }
	}
	apply_grid();
	info_l = lv_label_create(box);
	lv_obj_set_style_text_font(info_l, &lv_font_montserrat_24, 0);
	lv_obj_set_style_text_color(info_l, lv_color_hex(0xdddddd), 0);
	lv_obj_set_style_bg_color(info_l, lv_color_black(), 0); lv_obj_set_style_bg_opa(info_l, LV_OPA_50, 0);
	lv_obj_align(info_l, LV_ALIGN_TOP_LEFT, 20, 20);
	lv_label_set_text(info_l, "Starting camera...");
	count_l = lv_label_create(box);
	lv_obj_set_style_text_font(count_l, &lv_font_montserrat_48, 0);
	lv_obj_set_style_transform_scale(count_l, 1024, 0);
	lv_obj_center(count_l); lv_obj_add_flag(count_l, LV_OBJ_FLAG_HIDDEN);
	msg_l = lv_label_create(c);
	lv_obj_set_width(msg_l, lv_pct(100));
	lv_obj_set_style_text_align(msg_l, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_text_font(msg_l, &lv_font_montserrat_32, 0);
	lv_obj_set_style_pad_ver(msg_l, 20, 0);
	lv_label_set_text(msg_l, "");
	lv_obj_t *bar = lv_obj_create(c);
	lv_obj_set_size(bar, lv_pct(100), 300);
	lv_obj_set_style_bg_opa(bar, 0, 0); lv_obj_set_style_border_width(bar, 0, 0);
	lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_t *sb = lv_button_create(bar); lv_obj_set_size(sb, 180, 180); lv_obj_set_style_radius(sb, 90, 0);
	lv_obj_set_style_bg_color(sb, lv_color_hex(0x34495e), 0);
	lv_obj_t *sl = lv_label_create(sb); lv_label_set_text(sl, LV_SYMBOL_SETTINGS); lv_obj_center(sl);
	lv_obj_add_event_cb(sb, sheet_cb, LV_EVENT_CLICKED, NULL);
	shutter = lv_button_create(bar); lv_obj_set_size(shutter, 240, 240); lv_obj_set_style_radius(shutter, 120, 0);
	lv_obj_set_style_bg_color(shutter, lv_color_white(), 0);
	lv_obj_set_style_border_color(shutter, lv_color_hex(0x888888), 0); lv_obj_set_style_border_width(shutter, 14, 0);
	lv_obj_add_event_cb(shutter, shutter_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *wb = lv_button_create(bar); lv_obj_set_size(wb, 180, 180); lv_obj_set_style_radius(wb, 90, 0);
	lv_obj_set_style_bg_color(wb, lv_color_hex(0x34495e), 0);
	lv_obj_t *wl = lv_label_create(wb); lv_label_set_text(wl, LV_SYMBOL_REFRESH); lv_obj_center(wl);
	lv_obj_add_event_cb(wb, switch_cb, LV_EVENT_CLICKED, NULL);
	/* settings sheet */
	sheet = lv_obj_create(lv_layer_top());
	lv_obj_set_size(sheet, lv_pct(100), 1250);
	lv_obj_align(sheet, LV_ALIGN_BOTTOM_MID, 0, 0);
	lv_obj_set_style_bg_color(sheet, lv_color_hex(0x062229), 0);
	lv_obj_set_style_radius(sheet, 40, 0); lv_obj_set_style_border_width(sheet, 0, 0);
	lv_obj_set_style_pad_all(sheet, 40, 0); lv_obj_set_style_pad_row(sheet, 10, 0);
	lv_obj_set_flex_flow(sheet, LV_FLEX_FLOW_COLUMN);
	lv_obj_t *h = lv_label_create(sheet); lv_label_set_text(h, LV_SYMBOL_SETTINGS "  Camera settings");
	lv_obj_set_style_text_color(h, lv_color_hex(AIOS_ICON), 0);
	row_dd(sheet, "Resolution", "Full (sharpest)\nStandard (cleaner)", cfg.full ? 0 : 1, 0);
	row_dd(sheet, "Timer", "Off\n3 seconds\n10 seconds", cfg.timer == 0 ? 0 : cfg.timer == 3 ? 1 : 2, 1);
	row_dd(sheet, "Night mode", "Off\nOn (8 frames)", cfg.night, 2);
	row_dd(sheet, "Grid", "Off\nOn", cfg.grid, 3);
	row_dd(sheet, "Light (torch)", "Off\nOn while taking", cfg.light, 4);
	row_dd(sheet, "Brightness", "-2\n-1\n0\n+1\n+2", cfg.ev + 2, 5);
	row_dd(sheet, "Photo upside down?", "Normal\nTurn 180 deg", cfg.flip[cfg.cam], 6);
	aios_button(sheet, LV_SYMBOL_OK "  Done", sheet_cb, AIOS_PRIMARY, NULL);
	lv_obj_add_flag(sheet, LV_OBJ_FLAG_HIDDEN);
	lv_timer_create(tick, 33, NULL);
	cam_start();
#ifdef AIOS_PREVIEW
	for (int i = 0; i < 20; i++) { aios_preview_step(40); usleep(30000); }
	aios_preview_save("pv-camera-0.ppm");
	shutter_cb(NULL);
	for (int i = 0; i < 400 && proc_state != 0; i++) { aios_preview_step(40); usleep(50000); }
	aios_preview_save("pv-camera-1.ppm");
	lv_obj_remove_flag(sheet, LV_OBJ_FLAG_HIDDEN);
	aios_preview_save("pv-camera-2.ppm");
	cam_stop();
	printf("%s\n", proc_msg);
	return 0;
#endif
	int rc = aios_app_run();
	cam_stop(); torch(0);
	return rc;
}
