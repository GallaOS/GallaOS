/*
 * galla-gamemenu: the in-game side menu.
 *
 * While RetroArch (or Gallium, GallaOS' own loader) runs, a quick tap of the pad's Menu button (BTN_MODE) pauses the game and shows a menu on the
 * left edge of the screen: Resume / Restart / Shader / Quit. D-pad Up/Down moves, A (or Start) picks, B (or Menu again) resumes.
 * Holding Menu together with another button is untouched: those are RetroArch's hotkeys (Menu+Start exit, ...).
 *
 * How it works. RetroArch here is built without networking, so its only remote control is the command FIFO
 * /run/galla/ra.cmd that galla-session creates for every game (the same one galla-volkeys uses for the volume).
 *   - pause / resume   PAUSE_TOGGLE
 *   - restart          RESET
 *   - quit             QUIT (galla-session then goes back to the launcher)
 *   - the panel        a RetroArch image overlay (/run/galla/gamemenu/gamemenu.cfg). Screen 0 is nothing, 1..NITEMS are
 *                      the panel with that item highlighted. Moving the selection (or opening/closing) is an
 *                      OVERLAY_GOTO <screen> command, which our RetroArch patch adds: a jump to any screen in one frame.
 *   - animation        the same OVERLAY_GOTO is used to play short animations while the game is paused: the panel
 *                      slides in from the left edge (and back out) over SLIDE_FRAMES pre-rendered frames, and the
 *                      highlight bar glides between two rows through one in-between frame. The extra screens come after
 *                      the plain ones (see ov_slide / ov_move), and the daemon plays them only if the rendered cfg has
 *                      them, so ROMS:/galla/menu-anim containing 0 gives the old static menu (fewer images, quicker launch).
 *
 * The panel is real UI, not shipped artwork: `galla-gamemenu --render <dir> [title]` draws it with Xenon's own widgets
 * (gradient background and embers, header, list rows, button-cap footer, pixel font and the launcher's saved color scheme) from the item table below
 * and writes the screens and the overlay cfg. galla-session runs it before every game, so the menu follows the item table and shows the game's name.
 * Add an entry to ITEMS (and a case in menu_pick) and the panel, the screen count and the navigation follow.
 * Rendering is cached (same game, colour scheme and animation setting = nothing to do) and the PNGs are compressed in a few
 * forked workers, so the menu adds little to the time between picking a game and seeing it.
 * The pad is read from evdev without grabbing it, so the launcher, RetroArch and this all see the same events.
 *
 * Off-device test: tests/gamemenu-test.sh (builds this file with -DGAMEMENU_TEST and a fake RetroArch).
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

#include "xenon-pixel.h"   /* the launcher's font (copied next to this file by the package) */

#define FIFO      "/run/galla/ra.cmd"
#define RA_LOG    "/run/galla/retroarch.log"
#define GALLIUM_LOG "/run/galla/gallium.log"   /* Gallium reads the same commands on its stdin and draws the same overlay screens */
#define MAXPADS   4
#define CMD_MIN_US 20000  /* let RetroArch enter its stdin command reader before checking the FIFO */
#define CMD_DRAIN_MS 350  /* never let a slow/frozen core stall the input daemon for seconds */
#define OVERLAY_DIR "/run/galla/gamemenu"

enum { IT_RESUME, IT_RESTART, IT_SHADER, IT_QUIT, NITEMS };
/* Overlay screens (OVERLAY_GOTO jumps to any of them directly):
 *   0                          hidden
 *   1 .. NITEMS                the panel with item i highlighted
 *   then, only in the animated set:
 *   NITEMS*SLIDE_FRAMES        panel sliding in, per highlighted item: frame f = 0 (furthest off screen) .. SLIDE_FRAMES-1
 *   2*(NITEMS-1)               highlight half way between rows i and i+1 (moving down) or i+1 and i (moving up) */
#define SLIDE_FRAMES 3
#define OVERLAYS_STATIC (1 + NITEMS)
#define OVERLAYS_ANIM   (1 + NITEMS + NITEMS * SLIDE_FRAMES + 2 * (NITEMS - 1))
static int ov_sel(int i) { return 1 + i; }
static int ov_slide(int i, int f) { return 1 + NITEMS + i * SLIDE_FRAMES + f; }
static int ov_move(int i, int down) { return 1 + NITEMS + NITEMS * SLIDE_FRAMES + 2 * i + (down ? 0 : 1); }

static const struct { const char *file, *label; } ITEMS[NITEMS] = {
	[IT_RESUME]  = { "resume",  "Resume" },
	[IT_RESTART] = { "restart", "Restart" },
	[IT_SHADER]  = { "shader",  "Shader" },
	[IT_QUIT]    = { "quit",    "Quit" },
};

static struct {
	int pid;         /* the RetroArch this state belongs to (0 = no game) */
	int open;        /* menu showing */
	int sel;         /* highlighted item */
	int shown;       /* overlay screen RetroArch is on (0..OVERLAYS-1) */
	int paused;      /* RetroArch is paused (by us or by the Menu+A hotkey) */
	int menu_down;   /* Menu button currently held */
	int chord;       /* another button was pressed while Menu was held */
	int armed;       /* A/Start/B pressed while the menu was up: it acts on release (see on_key) */
	int dpad_held[2]; /* Up/Down physical state, including presses made before the menu opens */
	int dpad_blocked[2]; /* Ignore repeats from a direction already held when the menu opened */
} g;


/* ---- panel renderer ----
 * Xenon's own widgets, ported 1:1 from xenon-ui.c: the same 240x240 logical canvas, palette (tinted by the launcher's
 * saved color scheme), pixel-rounded boxes with hard drop shadows, 1px text shadow, bold title, header rule, list rows
 * (accent box + light border on the selection, striped rows otherwise) and the footer with white button caps. It is
 * written scaled up 3x (nearest) to the Rotate's 720x720 screen, so RetroArch shows it 1:1 with no smoothing. */
#define LOGICAL 240
#define SCALE   3
#define PANEL_W 132
#define MARGIN  8
#define ROW_H   24                      /* Xenon's "Large" list row */
#define LIST_Y  40
#define FOOT_Y  (LOGICAL - MARGIN - 11)
#ifndef ROMS_ROOT
#define ROMS_ROOT "/mnt/ROMS"
#endif
#define THEME_FILE ROMS_ROOT "/galla/colorscheme"

typedef struct { uint8_t r, g, b; } Rgb;

/* Xenon's color schemes: the art is red, the others turn its hue while keeping each color's brightness */
static const struct { const char *name; int hue; float sat; } THEMES[] = {
	{ "Crimson", 0, 1.f },   { "Orange", 28, 1.f },  { "Gold", 48, 1.f },
	{ "Green", 135, .85f },  { "Teal", 182, .9f },   { "Blue", 223, .9f },
	{ "Purple", 275, .85f }, { "Pink", 330, .85f },  { "Mono", 0, 0.f },
};
#define NTHEME ((int)(sizeof(THEMES) / sizeof(*THEMES)))
static int theme;
static Rgb K_BLACK, K_SHADE, K_WHITE, K_DIM, K_MUTE, K_RED, K_REDL, K_REDM, K_REDD;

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
	for (int i = 0; i < 3; i++) {
		float k = fmodf((i == 0 ? 5 : i == 1 ? 3 : 1) + h / 60, 6);
		v[i] = hi - d * clampf(fminf(k, 4 - k), 0, 1);
	}
	got = .299f * v[0] + .587f * v[1] + .114f * v[2];
	for (int i = 0; i < 3; i++) {
		if (got > want) v[i] *= want / got;
		else if (got < 255) v[i] += (255 - v[i]) * (want - got) / (255 - got);
	}
	return (Rgb){ (uint8_t)(v[0] + .5f), (uint8_t)(v[1] + .5f), (uint8_t)(v[2] + .5f) };
}

static void palette(void)
{
	char v[32] = "";
	FILE *f = fopen(THEME_FILE, "r");

	theme = 0;
	if (f) {
		if (fgets(v, sizeof(v), f)) {
			v[strcspn(v, "\r\n")] = 0;
			for (int i = 0; i < NTHEME; i++) if (!strcasecmp(v, THEMES[i].name)) theme = i;
		}
		fclose(f);
	}
	K_BLACK = tint((Rgb){ 8, 0, 3 });       K_SHADE = tint((Rgb){ 24, 0, 6 });
	K_WHITE = tint((Rgb){ 255, 244, 244 }); K_DIM   = tint((Rgb){ 216, 168, 172 });
	K_MUTE  = tint((Rgb){ 150, 84, 92 });   K_RED   = tint((Rgb){ 232, 40, 52 });
	K_REDL  = tint((Rgb){ 255, 112, 120 }); K_REDM  = tint((Rgb){ 150, 18, 32 });
	K_REDD  = tint((Rgb){ 74, 8, 18 });
}

static uint8_t canvas[LOGICAL * LOGICAL * 4];

/* source-over blend of colour c, alpha a, into one RGBA pixel (straight alpha) */
static void blend(uint8_t *p, Rgb c, int a)
{
	int da = p[3], oa = a + da * (255 - a) / 255;

	if (!oa) return;
	p[0] = (c.r * a + p[0] * da * (255 - a) / 255) / oa;
	p[1] = (c.g * a + p[1] * da * (255 - a) / 255) / oa;
	p[2] = (c.b * a + p[2] * da * (255 - a) / 255) / oa;
	p[3] = oa;
}

static void put(int x, int y, Rgb c, int a)
{
	if (x < 0 || y < 0 || x >= LOGICAL || y >= LOGICAL || a <= 0) return;
	blend(canvas + (y * LOGICAL + x) * 4, c, a);
}

static void rect_a(int x, int y, int w, int h, Rgb c, int a)
{
	for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) put(x + i, y + j, c, a);
}
static void rect(int x, int y, int w, int h, Rgb c) { rect_a(x, y, w, h, c, 255); }

static void pbox(int x, int y, int w, int h, Rgb fill, Rgb border)   /* bordered box with notched corners */
{
	rect(x + 1, y, w - 2, h, border);
	rect(x, y + 1, w, h - 2, border);
	rect(x + 1, y + 1, w - 2, h - 2, fill);
}
static void pshadow(int x, int y, int w, int h, int a) { rect_a(x + 2, y + 2, w, h, K_BLACK, a); }   /* hard drop shadow */

enum { T_L = 0, T_C = 1, T_R = 2, T_BOLD = 4, T_FLAT = 8 };

/* Titles are UTF-8 file names: decode them like the launcher does, folding accented Latin-1 letters to plain ones, so
 * "Pokémon" is not drawn as "Pok??mon". */
static int utf8_next(const char **pp)
{
	const unsigned char *p = (const unsigned char *)*pp;
	int c = *p, n, cp;

	if (c < 0x80) { *pp += 1; return c; }
	if ((c & 0xE0) == 0xC0) { n = 1; cp = c & 0x1F; }
	else if ((c & 0xF0) == 0xE0) { n = 2; cp = c & 0x0F; }
	else if ((c & 0xF8) == 0xF0) { n = 3; cp = c & 0x07; }
	else { *pp += 1; return '?'; }
	for (int i = 1; i <= n; i++) {
		if ((p[i] & 0xC0) != 0x80) { *pp += i; return '?'; }
		cp = (cp << 6) | (p[i] & 0x3F);
	}
	*pp += n + 1;
	return cp;
}

static int glyph_of(int cp)
{
	static const char fold[] =
		"AAAAAAACEEEEIIII" "DNOOOOOxOUUUUYTs"
		"aaaaaaaceeeeiiii" "dnooooo/ouuuuyty";

	if (cp >= 0xC0 && cp <= 0xFF) cp = fold[cp - 0xC0];
	if (cp >= 32 && cp < 127) return cp - 32;
	return '?' - 32;
}

static int text_len(const char *s)
{
	int n = 0;

	while (*s) { utf8_next(&s); n++; }
	return n;
}

static int text_w(const char *s, int sc, int fl)
{
	int n = text_len(s);

	return n ? n * (PXF_ADV + ((fl & T_BOLD) ? 1 : 0)) * sc - sc : 0;
}

static void glyph(int gi, int x, int y, int sc, Rgb c, int a)
{
	for (int row = 0; row < PXF_H; row++)
		for (int bit = 0; bit < PXF_W; bit++)
			if (px_font[gi][row] & (1 << (PXF_W - 1 - bit))) rect_a(x + bit * sc, y + row * sc, sc, sc, c, a);
}

static void run(const char *s, int sc, Rgb c, int x, int y, int bold, int a)
{
	while (*s) {
		int gi = glyph_of(utf8_next(&s));

		glyph(gi, x, y, sc, c, a);
		if (bold && !PXF_NOSMEAR(gi)) glyph(gi, x + sc, y, sc, c, a);   /* the smear would fill the gaps in m and w */
		x += (PXF_ADV + (bold ? 1 : 0)) * sc;
	}
}

/* y is the top of the capitals; drawn with Xenon's 1-logical-pixel shadow */
static void text(const char *s, int sc, Rgb c, int x, int y, int fl)
{
	int w;

	if (!s || !*s) return;
	w = text_w(s, sc, fl);
	if (fl & T_R) x -= w; else if (fl & T_C) x -= w / 2;
	if (!(fl & T_FLAT)) run(s, sc, K_SHADE, x + sc, y + sc, fl & T_BOLD, 255 * 7 / 10);
	run(s, sc, c, x, y, fl & T_BOLD, 255);
}

static void fit_text(const char *s, int sc, int maxw, char *out, size_t n)
{
	const char *p = s;
	int keep;

	snprintf(out, n, "%s", s);
	if (text_w(out, sc, 0) <= maxw) return;
	keep = (maxw + sc) / (PXF_ADV * sc) - 3;
	if (keep < 1) keep = 1;
	for (int i = 0; i < keep && *p; i++) utf8_next(&p);
	snprintf(out, n, "%.*s...", (int)(p - s), s);
}

/* "Super Mario Land (World) [!]" -> "Super Mario Land": the same name the launcher shows */
static void clean_title(const char *stem, char *out, size_t n)
{
	size_t j = 0;
	int depth = 0;

	/* tags can leave stray blanks ("[T+Eng] Game", "Super (U) Mario"): drop leading ones and squeeze runs to one */
	for (const char *p = stem; *p && j + 1 < n; p++) {
		if (*p == '(' || *p == '[') { depth++; continue; }
		if (*p == ')' || *p == ']') { if (depth) depth--; continue; }
		if (depth) continue;
		char c = (*p == '_' || *p == '\t') ? ' ' : *p;
		if (c == ' ' && (j == 0 || out[j - 1] == ' ')) continue;
		out[j++] = c;
	}
	out[j] = 0;
	while (j > 0 && out[j - 1] == ' ') out[--j] = 0;
	if (!j) snprintf(out, n, "%s", stem);
}

typedef struct { const char *glyph, *label; } Hint;

static void button_cap(int x, int y, const char *g)
{
	rect(x + 1, y, 9, 11, K_WHITE);
	rect(x, y + 1, 11, 9, K_WHITE);
	rect(x + 1, y + 9, 9, 2, K_DIM);   /* bottom lip */
	text(g, 1, K_REDM, x + 3, y + 2, T_FLAT);
}

static void draw_hints(const Hint *h, int n, int x, int y)
{
	for (int i = 0; i < n; i++) {
		button_cap(x, y, h[i].glyph);
		x += 15;
		text(h[i].label, 1, K_WHITE, x, y + 2, T_L);
		x += text_w(h[i].label, 1, 0) + 10;
	}
}

static void draw_header(const char *title)
{
	text("Paused", 2, K_WHITE, PANEL_W / 2, 3, T_C | T_BOLD);
	rect(0, 19, PANEL_W, 1, K_REDM);
	rect(0, 20, PANEL_W, 1, K_BLACK);
	if (title && *title) {
		char name[128], buf[64];
		clean_title(title, name, sizeof(name));
		fit_text(name, 1, PANEL_W - 2 * MARGIN, buf, sizeof(buf));
		text(buf, 1, K_DIM, PANEL_W / 2, 27, T_C);
	}
}

/* The list, as Xenon's draw_list: the selected row is an accent box with a light border and a shadow, the others are
 * striped. `selpos` is the highlighted row as a number, so an in-between value draws the bar part way between two rows
 * (the text colour follows the nearest row). */
static void draw_rows(float selpos)
{
	const int rw = PANEL_W - 2 * MARGIN, pad = 5, on = (int)(selpos + .5f);
	const int by = LIST_Y + (int)(selpos * ROW_H + .5f);

	for (int i = 0; i < NITEMS; i++)
		if (i != on && (i & 1)) rect_a(MARGIN, LIST_Y + i * ROW_H, rw, ROW_H - 1, K_REDD, 120);
	pshadow(MARGIN, by, rw, ROW_H - 1, 110);
	pbox(MARGIN, by, rw, ROW_H - 1, K_RED, K_REDL);
	for (int i = 0; i < NITEMS; i++) {
		char lab[64];

		fit_text(ITEMS[i].label, 2, rw - 2 * pad, lab, sizeof(lab));
		text(lab, 2, i == on ? K_WHITE : K_DIM, MARGIN + pad, LIST_Y + i * ROW_H + (ROW_H - PXF_CAP * 2) / 2, T_L);
	}
}

static void draw_footer(const Hint *h, int n)
{
	rect_a(0, FOOT_Y - 6, PANEL_W, LOGICAL - FOOT_Y + 6, K_BLACK, 90);
	rect(0, FOOT_Y - 6, PANEL_W, 1, K_REDM);
	draw_hints(h, n, MARGIN, FOOT_Y);
}

/* Xenon's background: a black-to-accent diagonal gradient (bright top-left), ordered-dithered into a 6-color ramp,
 * with its drifting embers frozen in place (a still frame: an overlay cannot animate). The gradient is sampled over
 * the full 240-wide screen, so the panel shows the same left slice the launcher does. */
static void backdrop(void)
{
	static const Rgb ramp[6] = {
		{ 6, 0, 2 }, { 24, 2, 7 }, { 46, 4, 12 }, { 76, 8, 18 }, { 112, 12, 26 }, { 150, 18, 34 },
	};
	static const int bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
	uint32_t seed = 0x2545F491u;

	for (int y = 0; y < LOGICAL; y++)
		for (int x = 0; x < PANEL_W; x++) {
			float f = 1.f - (x * 0.85f + y) / (LOGICAL * 0.85f + LOGICAL) * 1.55f;
			float v = clampf(f, 0.f, 1.f) * 5.f;
			int lv = (int)v;

			if (lv < 5 && (v - lv) * 16.f > bayer[y & 3][x & 3] + 0.5f) lv++;
			put(x, y, tint(ramp[lv]), 246);
		}
	for (int i = 0; i < 22; i++) {   /* embers: fixed positions from a fixed seed, so every render is identical */
		int x, y, sz;

		seed = seed * 1664525u + 1013904223u; x = (seed >> 8) % PANEL_W;
		seed = seed * 1664525u + 1013904223u; y = (seed >> 8) % LOGICAL;
		seed = seed * 1664525u + 1013904223u; sz = 1 + ((seed >> 8) % 5 == 0);
		if (x < PANEL_W - 4) rect_a(x, y, sz, sz, i & 1 ? K_REDL : K_RED, sz > 1 ? 110 : 80);
	}
}

/* Everything on the panel except the list: backdrop, edges, header, footer. It depends only on the game's title and the
 * colour scheme, so it is drawn once per run and copied for each screen. */
static uint8_t base[LOGICAL * LOGICAL * 4];
#define PANEL_FULL_W (PANEL_W + 3)             /* the panel plus its drop shadow onto the game */

static void paint_base(const char *title)
{
	static const Hint hints[] = { { "A", "Select" }, { "B", "Resume" } };

	memset(canvas, 0, sizeof(canvas));
	rect_a(PANEL_W, 0, 3, LOGICAL, K_BLACK, 120);          /* panel's drop shadow onto the game */
	backdrop();                                            /* panel: Xenon's dithered gradient + embers */
	rect(PANEL_W - 2, 0, 1, LOGICAL, K_REDM);              /* accent edge, as the header rule */
	rect(PANEL_W - 1, 0, 1, LOGICAL, K_BLACK);
	draw_header(title);
	draw_footer(hints, 2);
	memcpy(base, canvas, sizeof(base));
}

/* The panel (no dimming of the game) with the highlight at row `selpos`, into `canvas`. */
static void paint_panel(float selpos)
{
	memcpy(canvas, base, sizeof(canvas));
	draw_rows(selpos);
}

/* The finished screen in `outc`: the paused game dimmed by `dim` (0..255), then the panel from `canvas` moved `dx` pixels
 * (<= 0 slides it off the left edge). Same blending as drawing it all on one canvas. */
static uint8_t outc[LOGICAL * LOGICAL * 4];

static void compose(int dx, int dim)
{
	for (int i = 0; i < LOGICAL * LOGICAL; i++) {
		uint8_t *p = outc + i * 4;
		p[0] = K_BLACK.r; p[1] = K_BLACK.g; p[2] = K_BLACK.b; p[3] = dim;
	}
	for (int y = 0; y < LOGICAL; y++)
		for (int sx = 0; sx < PANEL_FULL_W; sx++) {
			const uint8_t *src = canvas + (y * LOGICAL + sx) * 4;
			int x = sx + dx;

			if (x < 0 || x >= LOGICAL || !src[3]) continue;
			blend(outc + (y * LOGICAL + x) * 4, (Rgb){ src[0], src[1], src[2] }, src[3]);
		}
}

/* ---- PNG output (RGBA8, zlib) ---- */
static void be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

static int png_chunk(FILE *f, const char *type, const uint8_t *data, uint32_t len)
{
	uint8_t hdr[8], crc[4];
	uLong c;

	be32(hdr, len); memcpy(hdr + 4, type, 4);
	c = crc32(0, (const Bytef *)type, 4);
	if (len) c = crc32(c, data, len);
	be32(crc, (uint32_t)c);
	return fwrite(hdr, 1, 8, f) == 8 && (!len || fwrite(data, 1, len, f) == len) && fwrite(crc, 1, 4, f) == 4;
}

static int write_png(const char *path, const uint8_t *rgba, int w, int h)
{
	static const uint8_t sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
	size_t stride = (size_t)w * 4, raw_len = (size_t)h * (stride + 1);
	uLongf zlen = compressBound(raw_len);
	uint8_t *raw = malloc(raw_len), *z = malloc(zlen), ihdr[13] = { 0 };
	FILE *f = NULL;
	int ok = 0;

	if (!raw || !z) goto out;
	for (int y = 0; y < h; y++) { raw[y * (stride + 1)] = 0; memcpy(raw + y * (stride + 1) + 1, rgba + y * stride, stride); }
	if (compress2(z, &zlen, raw, raw_len, Z_BEST_SPEED) != Z_OK) goto out;
	be32(ihdr, w); be32(ihdr + 4, h); ihdr[8] = 8; ihdr[9] = 6;
	if (!(f = fopen(path, "wb"))) goto out;
	ok = fwrite(sig, 1, 8, f) == 8 && png_chunk(f, "IHDR", ihdr, 13) && png_chunk(f, "IDAT", z, (uint32_t)zlen) &&
	     png_chunk(f, "IEND", NULL, 0);
	if (fclose(f)) ok = 0;
	if (!ok) remove(path);   /* never leave a truncated PNG behind (SD card full) */
out:
	free(raw); free(z);
	return ok;
}

/* PNG compression is most of the render time, so it runs in up to MAXJOBS forked workers while the parent paints the next
 * screen (the child gets its own copy of the pixels, so the parent can overwrite its buffers at once). */
#define MAXJOBS 3
static int jobs_running, jobs_failed;

static void job_wait_one(void)
{
	int st;

	if (waitpid(-1, &st, 0) > 0) {
		jobs_running--;
		if (!WIFEXITED(st) || WEXITSTATUS(st)) jobs_failed++;
	} else jobs_running = 0;
}

static void job_png(const char *path, const uint8_t *rgba, int w, int h)
{
	pid_t pid;

	while (jobs_running >= MAXJOBS) job_wait_one();
	pid = fork();
	if (pid < 0) { if (!write_png(path, rgba, w, h)) jobs_failed++; return; }   /* cannot fork: do it here */
	if (pid == 0) _exit(write_png(path, rgba, w, h) ? 0 : 1);
	jobs_running++;
}

static int jobs_finish(void)
{
	while (jobs_running > 0) job_wait_one();
	return jobs_failed ? -1 : 0;
}

/* `outc` scaled up SCALE x (nearest) to <dir>/<name>.png */
static void write_out(const char *dir, const char *name)
{
	static uint8_t big[LOGICAL * SCALE * LOGICAL * SCALE * 4];
	static char path[300];
	const int bw = LOGICAL * SCALE;

	for (int y = 0; y < LOGICAL; y++) {
		uint32_t *row = (uint32_t *)(big + (size_t)y * SCALE * bw * 4);

		for (int x = 0; x < LOGICAL; x++) {
			uint32_t px;

			memcpy(&px, outc + (y * LOGICAL + x) * 4, 4);
			for (int k = 0; k < SCALE; k++) row[x * SCALE + k] = px;
		}
		for (int k = 1; k < SCALE; k++) memcpy(big + ((size_t)y * SCALE + k) * bw * 4, row, (size_t)bw * 4);
	}
	snprintf(path, sizeof(path), "%s/%s.png", dir, name);
	job_png(path, big, bw, bw);
}

static float ease_out(float t) { return 1.f - (1.f - t) * (1.f - t) * (1.f - t); }

/* File name (no extension) of overlay screen idx. The layout is the one documented at SLIDE_FRAMES. */
static void screen_name(int idx, char *name, size_t n)
{
	int k;

	if (idx == 0) snprintf(name, n, "hidden");
	else if (idx <= NITEMS) snprintf(name, n, "%s", ITEMS[idx - 1].file);
	else if ((k = idx - 1 - NITEMS) < NITEMS * SLIDE_FRAMES)
		snprintf(name, n, "%s_in%d", ITEMS[k / SLIDE_FRAMES].file, k % SLIDE_FRAMES);
	else {
		k -= NITEMS * SLIDE_FRAMES;
		snprintf(name, n, "move%d%c", k / 2, (k & 1) ? 'u' : 'd');
	}
}

/* Draw overlay screen idx (1 and up) into `outc`. */
static void screen_draw(int idx)
{
	int k;

	if (idx <= NITEMS) {
		paint_panel((float)(idx - 1));
		compose(0, 110);
	} else if ((k = idx - 1 - NITEMS) < NITEMS * SLIDE_FRAMES) {
		float prog = ease_out((float)(k % SLIDE_FRAMES + 1) / (SLIDE_FRAMES + 1));

		paint_panel((float)(k / SLIDE_FRAMES));
		compose(-(int)((1.f - prog) * PANEL_FULL_W + .5f), (int)(110 * prog + .5f));
	} else {
		paint_panel((k - NITEMS * SLIDE_FRAMES) / 2 + .5f);
		compose(0, 110);
	}
}

static int anim_wanted(void)
{
	char v[8] = "";
	FILE *f = fopen(ROMS_ROOT "/galla/menu-anim", "r");

	if (f) {
		if (!fgets(v, sizeof(v), f)) v[0] = 0;
		fclose(f);
	}
	return v[0] != '0';
}

/* Draws every screen into dir and writes gamemenu.cfg last, so its presence means the set is complete. If the screens in dir
 * were drawn for this same title, colour scheme and animation setting, there is nothing to do. */
static int render_overlay_as(const char *dir, const char *title, int anim)
{
	static const uint8_t blank[16 * 16 * 4];
	char path[300], tmp[320], keyp[300], key[400], old[400] = "";
	int count = anim ? OVERLAYS_ANIM : OVERLAYS_STATIC;
	FILE *f;

	palette();
	mkdir(dir, 0755);
	snprintf(path, sizeof(path), "%s/gamemenu.cfg", dir);
	snprintf(keyp, sizeof(keyp), "%s/.key", dir);
	snprintf(key, sizeof(key), "v2 %d %d %.200s", anim, theme, title ? title : "");
	if ((f = fopen(keyp, "r"))) {
		if (!fgets(old, sizeof(old), f)) old[0] = 0;
		fclose(f);
	}
	if (!strcmp(old, key) && access(path, R_OK) == 0) return 0;
	unlink(path);
	unlink(keyp);

	snprintf(tmp, sizeof(tmp), "%s/hidden.png", dir);
	if (!write_png(tmp, blank, 16, 16)) return -1;
	jobs_failed = 0;
	paint_base(title);
	for (int i = 1; i < count; i++) {
		char name[48];

		screen_name(i, name, sizeof(name));
		screen_draw(i);
		write_out(dir, name);
	}
	if (jobs_finish()) return -1;

	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	if (!(f = fopen(tmp, "w"))) return -1;
	fprintf(f, "overlays = %d\n\n", count);
	for (int i = 0; i < count; i++) {
		char n[48];

		screen_name(i, n, sizeof(n));
		fprintf(f, "overlay%d_overlay = \"%s.png\"\noverlay%d_name = \"%s\"\noverlay%d_full_screen = true\noverlay%d_descs = 0\n\n",
			i, n, i, n, i, i);
	}
	if (fclose(f)) return -1;
	if (rename(tmp, path)) return -1;
	if ((f = fopen(keyp, "w"))) { fputs(key, f); fclose(f); }
	return 0;
}

static int render_overlay(const char *dir, const char *title) { return render_overlay_as(dir, title, anim_wanted()); }

/* ---- I/O with RetroArch (replaced in the off-device test) ---- */
#ifndef GAMEMENU_TEST
static long now_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}

static int proc_is(int pid, const char *name)
{
	char path[64], comm[32] = "";
	FILE *f;

	snprintf(path, sizeof(path), "/proc/%d/comm", pid);
	if (!(f = fopen(path, "r"))) return 0;
	if (!fgets(comm, sizeof(comm), f)) comm[0] = 0;
	fclose(f);
	return !strncmp(comm, name, strlen(name));
}

/* the game process we drive: RetroArch or Gallium (both take the same stdin commands and overlay cfg) */
static int is_retroarch(int pid) { return proc_is(pid, "retroarch") || proc_is(pid, "gallium"); }

/* The running RetroArch, 0 if none. Called on every key press, so: a found pid is only re-checked with one small read, and
 * a full scan of /proc happens at most once a second while there is no game. */
static int ra_pid(void)
{
	static int cached;
	static long last_scan = -100000;
	DIR *d;
	struct dirent *e;
	long now;

	if (cached) {
		if (is_retroarch(cached)) return cached;
		cached = 0;
	}
	now = now_ms();
	if (now - last_scan < 1000) return 0;
	last_scan = now;
	if (!(d = opendir("/proc"))) return 0;
	while ((e = readdir(d))) {
		if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
		if (is_retroarch(atoi(e->d_name))) { cached = atoi(e->d_name); break; }
	}
	closedir(d);
	return cached;
}

/* Video (and with it the overlay) is up once the log shows the renderer: galla-session uses the same marker. Gallium prints its
 * start-up line (which names the video path) once its window and audio are up. */
static int ra_ready(int pid)
{
	static int ready_pid;
	char line[512];
	FILE *f;
	int ok = 0;

	int gal = proc_is(pid, "gallium");

	if (ready_pid == pid) return 1;
	if (!(f = fopen(gal ? GALLIUM_LOG : RA_LOG, "r"))) return 0;
	while (!ok && fgets(line, sizeof(line), f)) ok = strstr(line, gal ? "video: " : "Renderer:") != NULL;
	fclose(f);
	if (ok) ready_pid = pid;
	return ok;
}

/* The panel exists only if galla-session managed to render it for this game; without it, opening the menu would just
 * freeze the game behind nothing. */
static int overlay_ready(void) { return access(OVERLAY_DIR "/gamemenu.cfg", R_OK) == 0; }

/* Did galla-session render the animated set? (cfg line 1 is "overlays = <count>") */
static int overlay_anim(void)
{
	FILE *f = fopen(OVERLAY_DIR "/gamemenu.cfg", "r");
	int n = 0;

	if (f) {
		if (fscanf(f, "overlays = %d", &n) != 1) n = 0;
		fclose(f);
	}
	return n >= OVERLAYS_ANIM;
}

/* RetroArch reads this FIFO once per main-loop iteration and merges everything that arrived since the last read into one
 * command, so a second command written before the first was read is lost. A fixed delay is not safe: a slow core (Saturn,
 * PS1, Dreamcast) or a core that is busy resetting takes longer than any delay we could pick, and the dropped
 * OVERLAY_NEXTs left the panel stuck half way off the screen and out of step with g.shown. Instead, wait until the pipe
 * is empty, i.e. RetroArch has really read the command, and only then return. */
static int fifo_wait_empty(int fd, int timeout_ms, int grace_us)
{
	int waited = 0, empty = 0;

	if (grace_us > 0) { usleep(grace_us); waited += grace_us; }
	while (waited < timeout_ms * 1000 && empty < 3) {
		int pending = -1;
		if (ioctl(fd, FIONREAD, &pending) < 0) {
			/* Linux pipe FIONREAD should be available. If not, avoid issuing
			 * back-to-back commands and give the reader time to catch up. */
			usleep(50000);
			return 0;
		}
		if (pending == 0) empty++; else empty = 0;
		usleep(5000);
		waited += 5000;
	}
	return empty >= 3;
}

static int ra_send(const char *cmd)
{
	int fd = open(FIFO, O_WRONLY | O_NONBLOCK);
	ssize_t n;

	if (fd < 0) return -1;
	/* Never append to an unread command: RetroArch can coalesce stdin input,
	 * which loses overlay steps and leaves the menu out of sync. */
	if (!fifo_wait_empty(fd, CMD_DRAIN_MS, 0)) { close(fd); return -1; }
	n = write(fd, cmd, strlen(cmd));
	if (n != (ssize_t)strlen(cmd)) { close(fd); return -1; }
	/* Wait for this exact command to leave the pipe before allowing another. */
	int drained = fifo_wait_empty(fd, CMD_DRAIN_MS, CMD_MIN_US);
	close(fd);
	return drained ? 0 : -1;
}
#else
/* the test supplies these after including this file */
static int ra_pid(void);
static int ra_ready(int pid);
static int ra_send(const char *cmd);
static int overlay_ready(void);
static int overlay_anim(void);
#endif

/* ---- state ---- */

/* A new RetroArch process starts unpaused with the overlay on screen 0, whatever we thought before. */
static int game_sync(void)
{
	int pid = ra_pid();

	if (pid != g.pid) {
		g.pid = pid;
		g.open = g.sel = g.shown = g.paused = 0;
	}
	return pid && ra_ready(pid);
}

/* Show overlay screen `screen`. galla-retroarch carries a patch adding OVERLAY_GOTO <index>, which jumps straight there
 * in one frame, in either direction. (Stock OVERLAY_NEXT only steps forward, so going Up used to run round the whole
 * ring and flash every other screen, including the hidden one, on the way.) g.shown tracks RetroArch's position. */
static int overlay_to(int screen)
{
	char cmd[32];

	if (screen == g.shown) return 0;
	snprintf(cmd, sizeof(cmd), "OVERLAY_GOTO %d\n", screen);
	if (ra_send(cmd)) return -1;
	g.shown = screen;
	return 0;
}

static int set_paused(int want)
{
	if (g.paused == want) return 0;
	if (ra_send("PAUSE_TOGGLE\n")) return -1;
	g.paused = want;
	return 0;
}

static int overlay_for_selection(int selected)
{
	return ov_sel(selected);
}

static void menu_open(void)
{
	if (!overlay_ready() || set_paused(1)) return;
	g.sel = IT_RESUME;
	g.open = 1;
	g.armed = 0;
	/* A direction held during gameplay must not start scrolling just because the menu
	 * appeared while its kernel key-repeat events were still arriving. Require release
	 * and a fresh press before that direction can navigate the new menu. */
	for (int i = 0; i < 2; i++) g.dpad_blocked[i] = g.dpad_held[i];
	/* Slide the panel in. A frame that fails to send is just skipped: only the last screen has to arrive. */
	if (overlay_anim())
		for (int f = 0; f < SLIDE_FRAMES; f++) overlay_to(ov_slide(g.sel, f));
	if (overlay_to(overlay_for_selection(g.sel))) {
		/* Do not leave the game paused behind a menu that never appeared. */
		g.open = 0;
		g.armed = 0;
		set_paused(0);
	}
}

static void menu_close(void)
{
	/* Slide the panel back out (the in-frames, last to first), then hide it and unpause. */
	if (overlay_anim())
		for (int f = SLIDE_FRAMES - 1; f >= 0; f--) overlay_to(ov_slide(g.sel, f));
	if (overlay_to(0)) return;
	set_paused(0);
	g.open = 0;
	g.armed = 0;
}

static void menu_move(int dir)
{
	int sel = g.sel + dir;

	if (sel < 0 || sel >= NITEMS) return;   /* no wrap at the ends */
	if (overlay_anim()) overlay_to(ov_move(dir > 0 ? g.sel : sel, dir > 0));   /* bar half way between the two rows */
	if (overlay_to(overlay_for_selection(sel)) == 0) g.sel = sel;
}

static void menu_pick(void)
{
	switch (g.sel) {
	case IT_RESTART:
		/* RESET can briefly tear down/reinitialize the core.  Sending PAUSE_TOGGLE
		 * immediately can land while RetroArch is processing the reset and be lost,
		 * leaving the newly-reset game paused.  Let the reset complete, then close
		 * the overlay and explicitly restore the unpaused state. */
		if (ra_send("RESET\n")) break;
		usleep(250000);
		menu_close();
		break;
	case IT_SHADER:
		/* Toggle the game's shader to the next one. The menu stays up so the change is visible behind it.
		 * galla-session gathers the built-in and SD card shaders into one folder and RetroArch cycles its presets. */
		ra_send("SHADER_NEXT\n");
		break;
	case IT_QUIT:
		g.open = 0;
		g.armed = 0;
		ra_send("QUIT\n");
		break;
	default:
		menu_close();
	}
}

/* A key event from the pad. value: 1 press, 0 release, 2 auto-repeat.
 *
 * The pad is not grabbed, so RetroArch sees every button too. Picking on the press would unpause the game while the
 * button is still down, and the game would take that A/B/Start as its own input (Mario jumps when you hit Resume).
 * So A, Start and B only arm on press and act on release; the D-pad acts at once, since the game is paused. */
static int is_dpad_code(int code)
{
	return code == BTN_DPAD_UP || code == BTN_DPAD_DOWN ||
	       code == BTN_DPAD_LEFT || code == BTN_DPAD_RIGHT;
}

static void on_key(int code, int value)
{
	if (!game_sync()) {
		if (!g.pid) g.menu_down = g.chord = g.armed = 0;
		return;
	}

	/* D-pad events are navigation only. Handle every direction here, including
	 * releases, so they can never fall through to the armed-button action below
	 * (which is reserved for A/Start/B) and accidentally dismiss the menu. */
	if (is_dpad_code(code)) {
		int axis = (code == BTN_DPAD_UP || code == BTN_DPAD_DOWN) ?
		           (code == BTN_DPAD_UP ? 0 : 1) : -1;
		if (axis >= 0) {
			if (value == 0) {
				g.dpad_held[axis] = 0;
				g.dpad_blocked[axis] = 0;
			} else {
				if (value == 1) g.dpad_held[axis] = 1;
				if (g.open && !g.menu_down && !g.dpad_blocked[axis]) {
					if (code == BTN_DPAD_UP) menu_move(-1);
					else menu_move(1);
				}
			}
		}
		return;
	}

	if (value == 2) return;                 /* no non-D-pad button repeats */

	if (code == BTN_MODE) {
		if (value) { g.menu_down = 1; g.chord = 0; }
		else if (g.menu_down) {
			g.menu_down = 0;
			if (!g.chord) { if (g.open) menu_close(); else menu_open(); }
		}
		return;
	}

	if (!value) {
		if (g.open && g.armed == code) {
			g.armed = 0;
			if (code == BTN_SOUTH) menu_close();
			else menu_pick();
		}
		return;
	}

	if (g.menu_down) {                       /* RetroArch hotkey: Menu + button */
		g.chord = 1;
		if (code == BTN_EAST) {              /* Menu+A is RetroArch's own pause toggle: keep our idea of it right */
			g.paused = !g.paused;
			if (g.open) set_paused(1);       /* the menu is up, so the game stays paused behind it */
		}
		return;
	}

	if (!g.open) return;
	switch (code) {
	case BTN_DPAD_UP:   menu_move(-1); break;
	case BTN_DPAD_DOWN: menu_move(1); break;
	case BTN_EAST:
	case BTN_START:
	case BTN_SOUTH:     g.armed = code; break;
	}
}

#ifndef GAMEMENU_TEST
/* ---- pad discovery ---- */

static int is_pad(int fd)
{
	unsigned char keys[KEY_MAX / 8 + 1] = { 0 };

	if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys) < 0) return 0;
#define HAS(k) (keys[(k) / 8] & (1 << ((k) % 8)))
	return HAS(BTN_MODE) && HAS(BTN_EAST) && HAS(BTN_SOUTH) && HAS(BTN_DPAD_UP) && HAS(BTN_DPAD_DOWN);
#undef HAS
}

static char pad_path[MAXPADS][32];

static int known_pad(int count, const char *path)
{
	for (int i = 0; i < count; i++)
		if (!strcmp(pad_path[i], path)) return 1;
	return 0;
}

static int scan_pads(struct pollfd *p, int count)
{
	for (int n = 0; n < 32 && count < MAXPADS; n++) {
		char path[32], name[64] = "";
		int fd;

		snprintf(path, sizeof(path), "/dev/input/event%d", n);
		if (known_pad(count, path)) continue;
		if ((fd = open(path, O_RDONLY | O_NONBLOCK)) < 0) continue;
		if (!is_pad(fd)) { close(fd); continue; }
		ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);   /* -1: the kernel does not NUL-terminate a truncated name */
		fprintf(stderr, "pad on %s (%s)\n", path, name);
		snprintf(pad_path[count], sizeof(pad_path[count]), "%s", path);
		p[count].fd = fd;
		p[count].events = POLLIN;
		count++;
	}
	return count;
}

static long now_s(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec;
}

int main(int argc, char **argv)
{
	struct pollfd p[MAXPADS];
	int count = 0;
	long last_scan = 0;

	if (argc >= 3 && !strcmp(argv[1], "--render")) {
		if (render_overlay(argv[2], argc > 3 ? argv[3] : NULL)) { perror("render"); return 1; }
		return 0;
	}

	signal(SIGPIPE, SIG_IGN);
	setvbuf(stderr, NULL, _IOLBF, 0);

	for (;;) {
		/* Look for pads while none is open, and every few seconds after that: a USB pad that was already plugged
		 * in must not keep the built-in pad (which only appears once its UART delivers a valid frame) from being
		 * picked up later. */
		if (count == 0 || (count < MAXPADS && now_s() - last_scan >= 3)) {
			int before = count;

			count = scan_pads(p, count);
			last_scan = now_s();
			if (!count) { sleep(1); continue; }
			if (!before) g.menu_down = g.chord = g.armed = 0;
		}

		if (poll(p, count, g.pid ? 500 : 2000) < 0) continue;
		if (g.pid || g.open) game_sync();   /* notices a game ending while the menu is up; key presses sync for themselves */

		for (int i = 0; i < count; i++) {
			struct input_event ev[16];
			ssize_t n;

			if (p[i].revents & (POLLERR | POLLHUP | POLLNVAL)) {
				close(p[i].fd);
				count--;
				p[i] = p[count];
				memcpy(pad_path[i], pad_path[count], sizeof(pad_path[i]));
				pad_path[count][0] = 0;
				i--;
				continue;
			}
			if (!(p[i].revents & POLLIN)) continue;
			n = read(p[i].fd, ev, sizeof(ev));
			if (n < 0) continue;
			for (int k = 0; k < (int)(n / sizeof(ev[0])); k++)
				if (ev[k].type == EV_KEY) on_key(ev[k].code, ev[k].value);
		}
	}
}
#endif
