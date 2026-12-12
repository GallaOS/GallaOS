/* galla-display: boot logo + updater progress bar, drawn straight to /dev/fb0.
 *
 *   galla-display            paint the boot logo (started first thing by inittab)
 *   galla-display bar <n>    progress bar on top of it, n = 0-100 or "fail";
 *                            an "Updating..." label (or "Update failed") sits right above the bar
 *   galla-display custom     swap in the user's ROMS:/galla/bootlogo.ppm (once the card is mounted)
 *   galla-display theme      repaint the built-in logo in the saved color scheme (once the card is mounted)
 *
 * The first paint happens before the SD card exists, so it is always the original crimson; "theme" then recolors it
 * from ROMS:/galla/colorscheme, the same file and hue math the launcher uses.
 *
 * The logo is the launcher's look: a 240x240 logical canvas (red/black dithered
 * gradient, 5x7 pixel font) integer-scaled to the panel. To use your own art,
 * drop a binary PPM (P6, 255) at /usr/share/galla/bootlogo.ppm in the overlay;
 * it is shown centred, integer-scaled to fit, on black.
 */
#include <fcntl.h>
#include <linux/fb.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-const-variable"
#include "galla-pixel.h"
#pragma GCC diagnostic pop

#define LW 240
#define LH 240
#define LOGO_FILE "/usr/share/galla/bootlogo.ppm"
#define CUSTOM_LOGO "/mnt/ROMS/galla/bootlogo.ppm"   /* Settings > Customisation > Boot logo, once the card is mounted */
#define THEME_FILE  "/mnt/ROMS/galla/colorscheme"    /* Settings > Customisation > Color scheme */

typedef struct { unsigned char r, g, b; } Rgb;

/* The art is authored in reds; the launcher's color schemes turn the hue of those reds while keeping each color's
 * brightness. Same table and same math as galla-ui.c / galla-gamemenu.c. */
static const struct { const char *name; int hue; float sat; } THEMES[] = {
	{ "Crimson", 0, 1.f },   { "Orange", 28, 1.f },  { "Gold", 48, 1.f },
	{ "Green", 135, .85f },  { "Teal", 182, .9f },   { "Blue", 223, .9f },
	{ "Purple", 275, .85f }, { "Pink", 330, .85f },  { "Mono", 0, 0.f },
};
#define NTHEME ((int)(sizeof(THEMES) / sizeof(*THEMES)))
static int theme;                                  /* index into THEMES; 0 = original crimson */

static Rgb C_BLACK, C_WHITE, C_DIM, C_RED, C_REDL;
static Rgb ramp[6];                                /* background gradient, dark to bright */

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static Rgb tint(Rgb c)
{
	float r = c.r, g = c.g, b = c.b, v[3];
	float hi = fmaxf(r, fmaxf(g, b)), lo = fminf(r, fminf(g, b)), d = hi - lo;
	float h = d <= 0 ? 0 : hi == r ? 60 * (g - b) / d : hi == g ? 120 + 60 * (b - r) / d : 240 + 60 * (r - g) / d;
	float want = .299f * r + .587f * g + .114f * b, got;

	if (!theme) return c;
	h = fmodf(h + THEMES[theme].hue + 720, 360);
	d *= THEMES[theme].sat;
	for (int i = 0; i < 3; i++) {                  /* HSV -> RGB */
		float k = fmodf((i == 0 ? 5 : i == 1 ? 3 : 1) + h / 60, 6);
		v[i] = hi - d * clampf(fminf(k, 4 - k), 0, 1);
	}
	got = .299f * v[0] + .587f * v[1] + .114f * v[2];
	for (int i = 0; i < 3; i++) {                  /* match the original brightness */
		if (got > want) v[i] *= want / got;
		else if (got < 255) v[i] += (255 - v[i]) * (want - got) / (255 - got);
	}
	return (Rgb){ (unsigned char)(v[0] + .5f), (unsigned char)(v[1] + .5f), (unsigned char)(v[2] + .5f) };
}

/* pick the scheme by name (NULL or unknown = Crimson) and derive every color from the crimson originals */
static void set_theme(const char *name)
{
	static const Rgb base[6] = {
		{ 6, 0, 2 }, { 24, 2, 7 }, { 46, 4, 12 }, { 76, 8, 18 }, { 112, 12, 26 }, { 150, 18, 34 },
	};
	theme = 0;
	for (int i = 0; name && i < NTHEME; i++)
		if (!strcasecmp(name, THEMES[i].name)) theme = i;
	C_BLACK = tint((Rgb){ 8, 0, 3 });       C_WHITE = tint((Rgb){ 255, 244, 244 });
	C_DIM   = tint((Rgb){ 216, 168, 172 }); C_RED   = tint((Rgb){ 232, 40, 52 });
	C_REDL  = tint((Rgb){ 255, 112, 120 });
	for (int i = 0; i < 6; i++) ramp[i] = tint(base[i]);
}

/* the scheme saved by the launcher, readable once ROMS is mounted; before that it is Crimson */
static void load_theme(void)
{
	char v[32] = "";
	FILE *f = fopen(THEME_FILE, "r");
	if (f) {
		if (!fgets(v, sizeof(v), f)) v[0] = 0;
		fclose(f);
	}
	v[strcspn(v, "\r\n")] = 0;
	set_theme(v);
}

/* ------------------------------------------------------------ logo art */

static Rgb canvas[LW * LH];

static void put(int x, int y, Rgb c)
{
	if (x >= 0 && x < LW && y >= 0 && y < LH) canvas[y * LW + x] = c;
}

static void fill(int x, int y, int w, int h, Rgb c)
{
	for (int j = 0; j < h; j++)
		for (int i = 0; i < w; i++)
			put(x + i, y + j, c);
}

static int text_w(const char *s, int sc, int bold)
{
	int n = (int)strlen(s);
	return n ? n * (PXF_ADV + bold) * sc - sc : 0;
}

static void text(const char *s, int sc, int x, int y, Rgb c, int bold)
{
	for (; *s; s++, x += (PXF_ADV + bold) * sc) {
		int g = (unsigned char)*s - 32;
		if (g < 0 || g >= PXF_NGLYPH) g = '?' - 32;
		for (int gy = 0; gy < PXF_H; gy++)
			for (int gx = 0; gx < PXF_W; gx++)
				if (px_font[g][gy] & (0x10 >> gx)) {
					fill(x + gx * sc, y + gy * sc, sc, sc, c);
					if (bold) fill(x + (gx + 1) * sc, y + gy * sc, sc, sc, c);
				}
	}
}

/* same black-to-accent ordered-dithered diagonal gradient as the launcher */
static void draw_background(void)
{
	static const int bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
	for (int y = 0; y < LH; y++)
		for (int x = 0; x < LW; x++) {
			float f = 1.f - (x * 0.85f + y) / (LW * 0.85f + LH) * 1.55f;
			float v = (f < 0.f ? 0.f : f > 1.f ? 1.f : f) * 5.f;
			int lv = (int)v;
			if (lv < 5 && (v - lv) * 16.f > bayer[y & 3][x & 3] + 0.5f) lv++;
			canvas[y * LW + x] = ramp[lv];
		}
}

static void draw_logo(void)
{
	const char *name = "GALLA", *sub = "FOR ALL YOUR EMULATION NEEDS";
	int sc = 6, w = text_w(name, sc, 1), x = (LW - w) / 2, y = 80;

	draw_background();
	text(name, sc, x + 3, y + 3, C_BLACK, 1);                 /* hard drop shadow */
	text(name, sc, x, y, C_WHITE, 1);
	fill(x, y + 7 * sc + 8, w, 3, C_RED);
	fill(x, y + 7 * sc + 8, w, 1, C_REDL);
	text(sub, 1, (LW - text_w(sub, 1, 0)) / 2, y + 7 * sc + 18, C_DIM, 0);
}

/* binary PPM (P6, maxval 255) -> malloc'd pixels, or NULL */
static Rgb *load_ppm(const char *path, int *w, int *h)
{
	FILE *f = fopen(path, "rb");
	Rgb *px = NULL;
	int v[3], n = 0, c;
	if (!f) return NULL;
	if (fgetc(f) != 'P' || fgetc(f) != '6') goto out;
	while (n < 3 && (c = fgetc(f)) != EOF) {
		if (c == '#') { while ((c = fgetc(f)) != EOF && c != '\n') ; continue; }
		if (c >= '0' && c <= '9') { ungetc(c, f); if (fscanf(f, "%d", &v[n++]) != 1) goto out; }
	}
	if (n < 3 || v[0] < 1 || v[1] < 1 || v[0] > 4096 || v[1] > 4096 || v[2] != 255) goto out;
	fgetc(f);                                                  /* the single whitespace after maxval */
	px = malloc((size_t)v[0] * v[1] * sizeof(Rgb));
	if (px && fread(px, sizeof(Rgb), (size_t)v[0] * v[1], f) != (size_t)v[0] * v[1]) { free(px); px = NULL; }
	*w = v[0]; *h = v[1];
out:
	fclose(f);
	return px;
}

/* ------------------------------------------------------------ console */

static void quiet_console(void)
{
	int fd;

	fd = open("/proc/sys/kernel/printk", O_WRONLY);
	if (fd >= 0) { (void)!write(fd, "0 0 0 0\n", 8); close(fd); }

	/* unbind fbcon so its cursor/redraws can't scribble over the logo */
	for (int i = 0; i < 4; i++) {
		char p[64];
		snprintf(p, sizeof(p), "/sys/class/vtconsole/vtcon%d/bind", i);
		fd = open(p, O_WRONLY);
		if (fd >= 0) { (void)!write(fd, "0\n", 2); close(fd); }
	}
}

/* ------------------------------------------------------------ framebuffer */

struct fbi {
	int fd;
	unsigned char *map;
	struct fb_fix_screeninfo fix;
	struct fb_var_screeninfo var;
};

/* poll every 20ms so the logo goes up the moment the display driver registers */
static int fb_open(struct fbi *f, int tries)
{
	f->fd = -1;
	for (int i = 0; i < tries && f->fd < 0; i++) {
		f->fd = open("/dev/fb0", O_RDWR);
		if (f->fd < 0) usleep(20000);
	}
	if (f->fd < 0) { perror("galla-display: /dev/fb0"); return -1; }
	if (ioctl(f->fd, FBIOGET_FSCREENINFO, &f->fix) || ioctl(f->fd, FBIOGET_VSCREENINFO, &f->var)) {
		perror("galla-display: FBIOGET");
		close(f->fd);
		return -1;
	}
	f->map = mmap(NULL, f->fix.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, f->fd, 0);
	if (f->map == MAP_FAILED) { perror("galla-display: mmap"); close(f->fd); return -1; }
	return 0;
}

static void fb_close(struct fbi *f)
{
	f->var.yoffset = 0;
	ioctl(f->fd, FBIOPAN_DISPLAY, &f->var);
	munmap(f->map, f->fix.smem_len);
	close(f->fd);
}

static unsigned pack(const struct fb_var_screeninfo *v, unsigned r, unsigned g, unsigned b)
{
	return ((r >> (8 - v->red.length)) << v->red.offset) |
	       ((g >> (8 - v->green.length)) << v->green.offset) |
	       ((b >> (8 - v->blue.length)) << v->blue.offset);
}

static void put_rect(struct fbi *f, int x, int y, int w, int h, unsigned r, unsigned g, unsigned b)
{
	unsigned px = pack(&f->var, r, g, b);
	int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
	int x1 = x + w < (int)f->var.xres ? x + w : (int)f->var.xres;
	int y1 = y + h < (int)f->var.yres ? y + h : (int)f->var.yres;

	/* clip on all four edges: a negative x/y would otherwise write before the mapping */
	for (int j = y0; j < y1; j++) {
		unsigned *row = (unsigned *)(f->map + (size_t)j * f->fix.line_length);
		for (int i = x0; i < x1; i++)
			row[i] = px;
	}
}

/* black borders, then src (sw x sh) nearest-neighbour scaled by the largest whole number that fits */
static void blit(struct fbi *f, const Rgb *src, int sw, int sh)
{
	int xres = (int)f->var.xres, yres = (int)f->var.yres;
	int S = xres / sw < yres / sh ? xres / sw : yres / sh;
	if (S < 1) S = 1;
	int xoff = (xres - sw * S) / 2, yoff = (yres - sh * S) / 2, cols = sw * S;
	unsigned *row = malloc((size_t)cols * 4);
	if (xoff < 0) xoff = 0;
	if (yoff < 0) yoff = 0;
	if (xoff + cols > xres) cols = xres - xoff;
	if (!row) return;

	memset(f->map, 0, f->fix.smem_len);
	for (int y = 0; y < sh; y++) {
		unsigned *d = row;
		for (int x = 0; x < sw; x++) {
			unsigned px = pack(&f->var, src[y * sw + x].r, src[y * sw + x].g, src[y * sw + x].b);
			for (int k = 0; k < S; k++) *d++ = px;
		}
		for (int k = 0; k < S; k++) {
			int dy = yoff + y * S + k;
			if (dy >= yres) break;
			memcpy(f->map + (size_t)dy * f->fix.line_length + (size_t)xoff * 4, row, (size_t)cols * 4);
		}
	}
	free(row);
}

static int logo(int mode)       /* 0 built-in, 1 custom picture, 2 built-in recolored to the saved scheme */
{
	int custom = mode == 1;
	struct fbi f;
	Rgb *img = NULL;
	int w = LW, h = LH;

	/* custom: swap in the user's picture; if it is missing or not a valid PPM keep whatever is on screen */
	if (custom && !(img = load_ppm(CUSTOM_LOGO, &w, &h))) return 0;
	if (mode == 2) {
		load_theme();
		if (!theme) return 0;                                 /* Crimson is already on screen */
	}
	if (fb_open(&f, 1000) < 0) { free(img); return -1; }      /* up to ~20s for the display driver */
	if (f.var.bits_per_pixel != 32) {
		free(img);
		memset(f.map, 0, f.fix.smem_len);
		fprintf(stderr, "galla-display: %u bpp not supported, blank screen\n", f.var.bits_per_pixel);
		fb_close(&f);
		return 0;
	}
	quiet_console();
	if (!custom) img = load_ppm(LOGO_FILE, &w, &h);
	if (mode == 2 && img) { free(img); fb_close(&f); return 0; }   /* a shipped picture is fixed art: leave it as it is */
	if (!img) { draw_logo(); img = canvas; w = LW; h = LH; }
	blit(&f, img, w, h);
	if (img != canvas) free(img);
	fprintf(stderr, "galla-display: %ux%u logo up\n", f.var.xres, f.var.yres);
	fb_close(&f);
	return 0;
}

/* label text straight to the framebuffer, same 5x9 pixel font as the logo; sc = px per font pixel */
static void fb_text(struct fbi *f, const char *s, int sc, int x, int y, Rgb c)
{
	for (; *s; s++, x += PXF_ADV * sc) {
		int g = (unsigned char)*s - 32;
		if (g < 0 || g >= PXF_NGLYPH) g = '?' - 32;
		for (int gy = 0; gy < PXF_H; gy++)
			for (int gx = 0; gx < PXF_W; gx++)
				if (px_font[g][gy] & (0x10 >> gx))
					put_rect(f, x + gx * sc, y + gy * sc, sc, sc, c.r, c.g, c.b);
	}
}

/* centred label on a dark plate just above the bar (bar_top = top edge of the bar's backing).
 * The plate always has the width of the longest label so a redraw fully covers the previous text. */
static void bar_label(struct fbi *f, const char *msg, int bar_top, Rgb plate)
{
	static const char *const longest = "Update failed";
	int xres = (int)f->var.xres, yres = (int)f->var.yres;
	int sc = xres / LW < yres / LH ? xres / LW : yres / LH;
	if (sc < 1) sc = 1;

	int pad = 2 * sc, gap = 2 * sc;
	int pw = text_w(longest, sc, 0) + 2 * pad, ph = PXF_H * sc + 2 * pad;
	int px = (xres - pw) / 2, py = bar_top - gap - ph;
	if (py < 0) return;

	put_rect(f, px, py, pw, ph, plate.r, plate.g, plate.b);
	fb_text(f, msg, sc, (xres - text_w(msg, sc, 0)) / 2, py + pad, C_WHITE);
}

/* progress bar in the lower part of the screen, used by the updater */
static int bar(const char *arg)
{
	struct fbi f;
	int pct, fail = !strcmp(arg, "fail");

	pct = fail ? 100 : atoi(arg);
	if (pct < 0) pct = 0;
	if (pct > 100) pct = 100;
	if (fb_open(&f, 250) < 0) return 1;
	if (f.var.bits_per_pixel != 32) { fb_close(&f); return 1; }

	int w = (int)f.var.xres / 2, h = (int)f.var.yres / 40, bw = 2;
	if (h < 8) h = 8;
	int x = ((int)f.var.xres - w) / 2, y = (int)f.var.yres * 5 / 6 - h / 2;
	load_theme();
	Rgb plate = tint((Rgb){ 0x20, 0x00, 0x06 }), track = tint((Rgb){ 0x4a, 0x08, 0x12 });
	put_rect(&f, x - bw - 2, y - bw - 2, w + 2 * (bw + 2), h + 2 * (bw + 2), plate.r, plate.g, plate.b);
	bar_label(&f, fail ? "Update failed" : "Updating...", y - bw - 2, plate);
	put_rect(&f, x, y, w, h, track.r, track.g, track.b);
	if (fail) put_rect(&f, x, y, w, h, C_REDL.r, C_REDL.g, C_REDL.b);
	else put_rect(&f, x, y, w * pct / 100, h, C_RED.r, C_RED.g, C_RED.b);
	fb_close(&f);
	return 0;
}

#ifdef GALLA_LOGO_PREVIEW
/* host-side: write the procedural logo, scaled 3x, as a PPM (tests/preview.sh) */
int main(int argc, char **argv)
{
	FILE *o = fopen(argc > 1 ? argv[1] : "logo.ppm", "wb");
	if (!o) return 1;
	set_theme(argc > 2 ? argv[2] : NULL);                      /* optional scheme name, e.g. Blue */
	draw_logo();
	fprintf(o, "P6\n%d %d\n255\n", LW * 3, LH * 3);
	for (int y = 0; y < LH * 3; y++)
		for (int x = 0; x < LW * 3; x++)
			fwrite(&canvas[(y / 3) * LW + x / 3], 1, 3, o);
	fclose(o);
	return 0;
}
#else
int main(int argc, char **argv)
{
	set_theme(NULL);                                           /* Crimson until the card is mounted */
	if (argc >= 3 && !strcmp(argv[1], "bar"))
		return bar(argv[2]);
	return logo(argc >= 2 && !strcmp(argv[1], "custom") ? 1 : argc >= 2 && !strcmp(argv[1], "theme") ? 2 : 0) < 0;
}
#endif
