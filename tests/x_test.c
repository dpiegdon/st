/* See LICENSE file for copyright and license details. */
/*
 * Tests of the window side (x.c): they need an X server, see Makefile.
 * x.c is included, so its static functions and state are in reach; the
 * terminal is the real st.c with the accessors of st_access.c.
 */
#include <fcntl.h>

#define main st_main
#include "x.c"
#undef main

#include "t.h"

void test_setcmdfd(int);
void test_feed(const char *);
Line test_line(int);
void test_draw(void);
int test_cols(void);
int test_rows(void);
int test_cursorx(void);

static int ttyrd = -1;
static int nxerror;     /* X errors seen */

/* count the errors, then let st deal with them */
static int
t_xerror(Display *dpy, XErrorEvent *ev)
{
	nxerror++;
	return xerror(dpy, ev);
}

/* everything written to the tty since the last call */
static const char *
ttyout(size_t *len)
{
	static char buf[65536];
	ssize_t n;
	size_t l = 0;

	while ((n = read(ttyrd, buf + l, sizeof(buf) - 1 - l)) > 0)
		l += n;
	buf[l] = '\0';
	if (len)
		*len = l;
	return buf;
}

static void
setup(void)
{
	int p[2];

	if (pipe(p) < 0)
		die("pipe: %s\n", strerror(errno));
	ttyrd = p[0];
	fcntl(ttyrd, F_SETFL, O_NONBLOCK);
	test_setcmdfd(p[1]);

	/* as main() does */
	xw.l = xw.t = 0;
	xw.isfixed = False;
	xsetcursor(cursorstyle);
	opt_title = "st test";
	XSetLocaleModifiers("");
	tnew(cols, rows);
	xinit(cols, rows);
	selinit();
	cresize(0, 0);
	XSync(xw.dpy, False);
	/* st draws only once it was told that the window is visible */
	win.mode |= MODE_VISIBLE;
	XSetErrorHandler(t_xerror);
}

/* a clean screen */
static void
clear(void)
{
	test_feed("\033c");
	win.mode &= ~MODE_BRCKTPASTE;
	ttyout(NULL);
}

/* give st a selection as the X server would deliver it */
static void
paste(const char *data, size_t len)
{
	Atom prop = XInternAtom(xw.dpy, "ST_TEST_SELECTION", False);
	XEvent e = { 0 };

	XChangeProperty(xw.dpy, xw.win, prop, xsel.xtarget, 8,
			PropModeReplace, (const uchar *)data, len);
	e.type = SelectionNotify;
	e.xselection.property = prop;
	selnotify(&e);
}

static int
fontiscolor(XftFont *f)
{
	FcBool color = FcFalse;

	return FcPatternGetBool(f->pattern, FC_COLOR, 0, &color)
			== FcResultMatch && color;
}

/* is there a font, color or not, that has the rune? */
static int
havefont(Rune u, int color)
{
	FcPattern *pat = FcPatternCreate();
	FcObjectSet *os = FcObjectSetBuild(FC_FAMILY, NULL);
	FcCharSet *cs = FcCharSetCreate();
	FcFontSet *fs;
	int n;

	FcCharSetAddChar(cs, u);
	FcPatternAddCharSet(pat, FC_CHARSET, cs);
	FcPatternAddBool(pat, FC_COLOR, color ? FcTrue : FcFalse);
	FcPatternAddBool(pat, FC_SCALABLE, FcTrue);
	fs = FcFontList(NULL, pat, os);
	n = fs ? fs->nfont : 0;
	if (fs)
		FcFontSetDestroy(fs);
	FcCharSetDestroy(cs);
	FcObjectSetDestroy(os);
	FcPatternDestroy(pat);
	return n > 0;
}

/* e898d50 [PATCH] Add different cursor styles */
TEST(c_e898d50_cursor_styles)
{
	int i;

	for (i = 1; i <= 8; i++) {
		CHECK_INT(xsetcursor(i), 0);
		CHECK_INT(win.cursor, i);
		CHECK_INT(cursorblinks, i % 2);
	}
	CHECK_INT(xsetcursor(9), 1);
	CHECK_INT(xsetcursor(-1), 1);
	CHECK_INT(win.cursor, 8);
	xsetcursor(cursorstyle);
}

TEST(c_e898d50_every_cursor_style_draws)
{
	int i, blink;

	clear();
	test_feed("cursor \344\270\255");
	for (blink = 0; blink < 2; blink++) {
		for (i = 1; i <= 8; i++) {
			xsetcursor(i);
			MODBIT(win.mode, blink, MODE_BLINK);
			test_draw();
			MODBIT(win.mode, 1, MODE_FOCUSED);
			test_draw();
			MODBIT(win.mode, 0, MODE_FOCUSED);
		}
	}
	MODBIT(win.mode, 0, MODE_BLINK);
	xsetcursor(cursorstyle);
	XSync(xw.dpy, False);
	CHECK(1);
}

/* 4511953 DECSCUSR 0 and RIS reset the cursor to the configured style */
TEST(c_4511953_cursor_0_is_configured_style)
{
	xsetcursor(4);
	CHECK_INT(win.cursor, 4);
	CHECK_INT(xsetcursor(0), 0);
	CHECK_INT(win.cursor, cursorstyle);

	/* through the terminal */
	test_feed("\033[6 q");
	CHECK_INT(win.cursor, 6);
	test_feed("\033[0 q");
	CHECK_INT(win.cursor, cursorstyle);
	test_feed("\033[3 q\033c");
	CHECK_INT(win.cursor, cursorstyle);
}

/* dee2850 strip control characters from pasted selections */
TEST(c_dee2850_paste_drops_control_characters)
{
	static const char in[] = "a\033[201~b\ac\td\ne\177f\0g\rh\033]0;x\a";
	/* TAB and line endings stay, a newline arrives as the return key */
	static const char want[] = "a[201~bc\td\refg\rh]0;x";
	size_t len;
	const char *out;

	clear();
	paste(in, sizeof(in) - 1);
	out = ttyout(&len);
	CHECK_MEM(out, len, want, sizeof(want) - 1);
}

TEST(c_dee2850_bracketed_paste_cannot_be_ended_early)
{
	static const char in[] = "safe\033[201~rm -rf\n";
	size_t len;
	const char *out;

	clear();
	win.mode |= MODE_BRCKTPASTE;
	paste(in, sizeof(in) - 1);
	out = ttyout(&len);
	CHECK_STR(out, "\033[200~safe[201~rm -rf\r\033[201~");
	win.mode &= ~MODE_BRCKTPASTE;
}

TEST(c_dee2850_paste_keeps_utf8)
{
	static const char in[] = "gr\303\274\303\237e \344\270\255 \360\237\221\215";
	const char *out;

	clear();
	paste(in, sizeof(in) - 1);
	out = ttyout(NULL);
	CHECK_STR(out, in);
}

/* 84e16b2 truncate window and icon titles to 4096 bytes */
TEST(c_84e16b2_title_is_truncated)
{
	char big[3 * TITLE_MAX], *t;

	memset(big, 'a', sizeof(big) - 1);
	big[sizeof(big) - 1] = '\0';
	t = xtitledup(big);
	CHECK_INT(strlen(t), TITLE_MAX);
	free(t);

	t = xtitledup("short");
	CHECK_STR(t, "short");
	free(t);

	/* a multibyte character is not cut in half */
	memcpy(big + TITLE_MAX - 1, "\342\202\254", 3);
	t = xtitledup(big);
	CHECK_INT(strlen(t), TITLE_MAX - 1);
	CHECK_INT(t[TITLE_MAX - 2], 'a');
	free(t);
}

TEST(c_84e16b2_huge_title_reaches_the_window_truncated)
{
	size_t len = 4 * 1024 * 1024;
	char *big = xmalloc(len);
	Atom type;
	int format;
	ulong nitems, rem;
	uchar *data = NULL;

	memset(big, 'b', len - 1);
	big[len - 1] = '\0';
	xsettitle(big);
	xseticontitle(big);
	free(big);
	XSync(xw.dpy, False);

	XGetWindowProperty(xw.dpy, xw.win, xw.netwmname, 0, 1 << 20, False,
			AnyPropertyType, &type, &format, &nitems, &rem, &data);
	CHECK_INT(nitems, TITLE_MAX);
	CHECK_INT(rem, 0);
	if (data)
		XFree(data);
	data = NULL;
	XGetWindowProperty(xw.dpy, xw.win, xw.netwmiconname, 0, 1 << 20, False,
			AnyPropertyType, &type, &format, &nitems, &rem, &data);
	CHECK_INT(nitems, TITLE_MAX);
	if (data)
		XFree(data);
	xsettitle("st test");
}

/* 966bc90 remember runes that no font provides in a bitmap */
TEST(c_966bc90_unknown_runes_do_not_grow_font_cache)
{
	Glyph g[64] = { 0 };
	XftGlyphFontSpec specs[64];
	int i, n, round, before;

	/* a warm cache: fonts for the first lookup of this kind */
	g[0].u = 0x40000;
	g[0].fg = defaultfg;
	g[0].bg = defaultbg;
	xmakeglyphfontspecs(specs, g, 1, 0, 0);
	before = frclen;

	/* unassigned code points: no font has them */
	for (round = 0; round < 8; round++) {
		for (i = 0; i < 64; i++) {
			g[i] = g[0];
			g[i].u = 0x40001 + round * 64 + i;
		}
		n = xmakeglyphfontspecs(specs, g, 64, 0, 0);
		CHECK_INT(n, 64);
	}
	CHECK_INT(frclen, before);
	CHECK(FRC_ISMISSING(MISSING_ANY, 0x40001));
	CHECK(FRC_ISMISSING(MISSING_ANY, 0x40000 + 8 * 64));
	CHECK(!FRC_ISMISSING(MISSING_ANY, 'a'));
	/* drawn as the missing glyph of the main font */
	CHECK_INT(specs[0].glyph, 0);
	CHECK(specs[0].font == dc.font.match);

	/* loading other fonts forgets what was missing */
	xunloadfonts();
	xloadfonts(usedfont, 0);
	CHECK(!FRC_ISMISSING(MISSING_ANY, 0x40001));
}

/* 1151f51 do not die on X errors or unopenable fallback fonts */
TEST(c_1151f51_x_error_is_survived)
{
	/* no such window: BadWindow, fatal with the default handler */
	XMapWindow(xw.dpy, 0x1fffffff);
	XSync(xw.dpy, False);
	XSetInputFocus(xw.dpy, 0x1fffffff, RevertToNone, CurrentTime);
	XSync(xw.dpy, False);
	CHECK_INT(nxerror, 2);
	nxerror = 0;

	/* st's own handler is the one that keeps it alive */
	XSetErrorHandler(xerror);
	XMapWindow(xw.dpy, 0x1fffffff);
	XSync(xw.dpy, False);
	XSetErrorHandler(t_xerror);
}

/* 06b6c5c handle grapheme clusters: one cell, one glyph */
TEST(c_06b6c5c_cluster_is_drawn_as_one_composed_glyph)
{
	XftGlyphFontSpec specs[4];
	FT_UInt composed, base;
	Glyph *g;
	int n;

	composed = XftCharIndex(xw.dpy, dc.font.match, 0xe9);
	base = XftCharIndex(xw.dpy, dc.font.match, 'e');
	if (!composed || !base)
		SKIP("the main font has no e with acute");

	clear();
	test_feed("e\314\201x");
	g = test_line(0);
	CHECK(ISCLUSTER(g[0].u));
	n = xmakeglyphfontspecs(specs, g, 2, 0, 0);
	CHECK_INT(n, 2);
	CHECK_INT(specs[0].glyph, composed);
	CHECK(specs[0].font == dc.font.match);
	CHECK_INT(specs[1].x - specs[0].x, win.cw);

	/* cached, and the cache follows the cluster table */
	CHECK(CLUSTER_IDX(g[0].u) < ccachelen);
	CHECK(ccache[CLUSTER_IDX(g[0].u)].font == dc.font.match);
	xclusterchanged(CLUSTER_IDX(g[0].u));
	CHECK(ccache[CLUSTER_IDX(g[0].u)].font == NULL);
}

TEST(c_06b6c5c_wide_cluster_advances_two_cells)
{
	XftGlyphFontSpec specs[8];
	Glyph *g;
	int n;

	clear();
	test_feed("\360\237\221\215\360\237\217\275x\342\232\240\357\270\217y");
	g = test_line(0);
	n = xmakeglyphfontspecs(specs, g, 6, 0, 0);
	CHECK_INT(n, 4);
	CHECK_INT(specs[1].x - specs[0].x, 2 * win.cw);
	CHECK_INT(specs[2].x - specs[1].x, win.cw);
	CHECK_INT(specs[3].x - specs[2].x, 2 * win.cw);
}

/* c71ca56 one-cell symbols prefer a non-color font, wide emoji a color font */
TEST(c_c71ca56_wide_emoji_prefers_color_font)
{
	XftGlyphFontSpec specs[4];
	Glyph *g;

	if (!havefont(0x1f600, 1))
		SKIP("no color font with U+1F600 installed");
	clear();
	test_feed("\360\237\230\200");
	g = test_line(0);
	CHECK(g[0].mode & ATTR_WIDE);
	CHECK_INT(xmakeglyphfontspecs(specs, g, 2, 0, 0), 1);
	CHECK(specs[0].glyph != 0);
	CHECK(fontiscolor(specs[0].font));
}

TEST(c_c71ca56_one_cell_symbol_prefers_text_font)
{
	XftGlyphFontSpec specs[4];
	Glyph *g;

	/* U+2714 heavy check mark: text and emoji presentation */
	if (!havefont(0x2714, 0) || !havefont(0x2714, 1))
		SKIP("need a color and a non-color font with U+2714");
	if (XftCharIndex(xw.dpy, dc.font.match, 0x2714))
		SKIP("the main font has U+2714 itself");
	clear();
	test_feed("\342\234\224 \342\234\224\357\270\217");
	g = test_line(0);
	CHECK(!(g[0].mode & ATTR_WIDE));
	CHECK(g[2].mode & ATTR_WIDE);
	CHECK_INT(xmakeglyphfontspecs(specs, g, 4, 0, 0), 3);
	CHECK(specs[0].glyph != 0);
	CHECK(!fontiscolor(specs[0].font));
	/* with the emoji selector it is an emoji */
	CHECK(specs[2].glyph != 0);
	CHECK(fontiscolor(specs[2].font));
}

/* 3cd584a private: disable unneeded keyboard shortcuts + adapt docs */
TEST(c_3cd584a_only_wanted_keyboard_shortcuts)
{
	size_t i;
	int zoomin = 0, zoomout = 0, reset = 0, iso = 0;

	for (i = 0; i < LEN(shortcuts); i++) {
		CHECK(shortcuts[i].func != clipcopy);
		CHECK(shortcuts[i].func != clippaste);
		CHECK(shortcuts[i].func != selpaste);
		CHECK(shortcuts[i].func != numlock);
		CHECK(shortcuts[i].func != sendbreak);
		CHECK(shortcuts[i].func != toggleprinter);
		CHECK(shortcuts[i].func != printscreen);
		CHECK(shortcuts[i].func != printsel);
		if (shortcuts[i].func == zoom && shortcuts[i].arg.f > 0)
			zoomin++;
		if (shortcuts[i].func == zoom && shortcuts[i].arg.f < 0)
			zoomout++;
		if (shortcuts[i].func == zoomreset)
			reset++;
		if (shortcuts[i].func == iso14755)
			iso++;
	}
	CHECK_INT(zoomin, 1);
	CHECK_INT(zoomout, 1);
	CHECK_INT(reset, 1);
	CHECK_INT(iso, 1);
	CHECK_INT(LEN(shortcuts), 4);
}

#include "x_basic.c"
#include "x_more.c"

int
main(int argc, char *argv[])
{
	int fd;

	/* st reports ignored X errors and the like on stderr: keep a log */
	if (argc > 2 && (fd = open(argv[2], O_WRONLY|O_CREAT|O_TRUNC, 0666)) >= 0)
		dup2(fd, 2);
	if (!setlocale(LC_CTYPE, "C.UTF-8") && !setlocale(LC_CTYPE, "en_US.UTF-8")
	    && !setlocale(LC_CTYPE, ""))
		die("no UTF-8 locale\n");
	setup();
	return t_main(argc, argv);
}
