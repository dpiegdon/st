/* See LICENSE file for copyright and license details. */
/*
 * Basic coverage of the window side: colors down to the pixels, keys,
 * mouse, clipboard, zoom and resize. Included by x_test.c.
 */

/* color of a pixel of the cell, as 0xRRGGBB */
static ulong
pixel(int col, int row, int dx, int dy)
{
	XImage *img;
	ulong p;

	img = XGetImage(xw.dpy, xw.buf, borderpx + col * win.cw + dx,
			borderpx + row * win.ch + dy, 1, 1, AllPlanes, ZPixmap);
	if (!img)
		return ~0UL;
	p = XGetPixel(img, 0, 0) & 0xffffff;
	XDestroyImage(img);
	return p;
}

static ulong
colpixel(int idx)
{
	return dc.col[idx].pixel & 0xffffff;
}

/* let st handle the X events that are waiting, for a short while */
static void
pump(void)
{
	struct timespec ts = { 0, 5 * 1000 * 1000 };
	XEvent ev;
	int i;

	for (i = 0; i < 40; i++) {
		XSync(xw.dpy, False);
		while (XPending(xw.dpy)) {
			XNextEvent(xw.dpy, &ev);
			if (XFilterEvent(&ev, None))
				continue;
			if (handler[ev.type])
				(handler[ev.type])(&ev);
		}
		nanosleep(&ts, NULL);
	}
}

static void
press(KeySym sym, uint state)
{
	XEvent e = { 0 };

	e.xkey.type = KeyPress;
	e.xkey.display = xw.dpy;
	e.xkey.window = xw.win;
	e.xkey.root = XRootWindow(xw.dpy, xw.scr);
	e.xkey.same_screen = True;
	e.xkey.keycode = XKeysymToKeycode(xw.dpy, sym);
	e.xkey.state = state;
	kpress(&e);
}

static void
button(int type, int btn, int col, int row, uint state)
{
	XEvent e = { 0 };

	e.xbutton.type = type;
	e.xbutton.display = xw.dpy;
	e.xbutton.window = xw.win;
	e.xbutton.button = btn;
	e.xbutton.state = state;
	e.xbutton.x = borderpx + col * win.cw + 1;
	e.xbutton.y = borderpx + row * win.ch + 1;
	if (type == ButtonPress)
		bpress(&e);
	else if (type == ButtonRelease)
		brelease(&e);
	else
		bmotion(&e);
}

/* colors */
TEST(x_24bit_colors_reach_the_screen)
{
	if (DefaultDepth(xw.dpy, xw.scr) < 24)
		SKIP("the X server has less than 24 bit colors");
	clear();
	test_feed("\033[48;2;10;20;30m  \033[0m ");
	test_feed("\033[7;38;2;200;100;50m  \033[0m ");
	test_feed("\033[48:2::1:2:3m  \033[0m");
	test_draw();
	CHECK_INT(pixel(0, 0, 1, 1), 0x0a141e);
	CHECK_INT(pixel(1, 0, win.cw - 1, win.ch - 1), 0x0a141e);
	CHECK_INT(pixel(3, 0, 1, 1), 0xc86432);
	CHECK_INT(pixel(6, 0, 1, 1), 0x010203);
	CHECK_INT(pixel(2, 0, 1, 1), colpixel(defaultbg));
	CHECK_INT(nxerror, 0);
}

TEST(x_more_text_colors_than_are_remembered)
{
	char buf[64];
	int i, c, round;

	/* twice: the second time some are remembered, others replaced */
	for (round = 0; round < 2; round++) {
		for (i = 0; i < 3000; i++) {
			c = (i * 7919 + 77) & 0xffffff;
			snprintf(buf, sizeof(buf), "\033[H\033[38;2;%d;%d;%dm█",
					c >> 16, c >> 8 & 255, c & 255);
			test_feed(buf);
			test_draw();
			if (pixel(0, 0, win.cw / 2, win.ch / 2) != (unsigned)c)
				break;
		}
		CHECK_INT(i, 3000);
	}
	CHECK_INT(nxerror, 0);
}

/* a row of the window, text included */
static XImage *
rowimage(int row)
{
	return XGetImage(xw.dpy, xw.buf, borderpx, borderpx + row * win.ch,
			12 * win.cw, win.ch, AllPlanes, ZPixmap);
}

/* look at the glyphs anew, or have the font draw them */
static void
useblocks(int use)
{
	static Block seen[LEN(blocks)][LEN(blocks[0])];
	int i, k;

	if (use) {
		memcpy(blocks, seen, sizeof(blocks));
		return;
	}
	memcpy(seen, blocks, sizeof(blocks));
	for (i = 0; i < LEN(blocks); i++) {
		for (k = 0; k < LEN(blocks[0]); k++)
			blocks[i][k].n = -1;
	}
}

/*
 * Block elements are drawn as rectangles where the glyph of the font is
 * made of them: every pixel has to be what the font would have drawn, but
 * near the edges of the cell, where gaps are closed.
 */
TEST(x_block_elements_look_as_in_the_font)
{
	static const char *const styles[] = { "", "1;", "3;", "1;3;", "2;", "7;", "4;" };
	char buf[256], ch[8];
	XImage *img[2];
	int u, i, k, x, y, bad = 0, asrects = 0;

	for (u = 0x2580; u <= 0x259f; u++) {
		ch[utf8encode(u, ch)] = '\0';
		for (i = 0; i < 60; i++) {
			/* alone, next to another color, and a run of them */
			snprintf(buf, sizeof(buf), "\033[H\033[0m\033[%s38;2;%d;%d;%d;"
					"48;2;%d;%d;%dm%s\033[38;2;9;%d;7m%s%s%s%s",
					styles[i % LEN(styles)], i * 37 % 256,
					i * 91 % 256, i * 53 % 256, i * 11 % 256,
					i * 29 % 256, i * 71 % 256, ch, i * 4,
					ch, ch, ch, "x");
			for (k = 0; k < 2; k++) {
				useblocks(!k);
				test_feed("\033[H\033[0m            ");
				test_draw();
				test_feed(buf);
				test_draw();
				img[k] = rowimage(0);
			}
			for (y = 0; y < win.ch; y++) {
				if (!BETWEEN(y, win.ch / 4, win.ch - 1 - win.ch / 4))
					continue;
				for (x = 0; x < 12 * win.cw; x++)
					bad += BETWEEN(x % win.cw, win.cw / 4,
						win.cw - 1 - win.cw / 4) && ((XGetPixel(img[0], x, y) ^
						XGetPixel(img[1], x, y)) &
						0xffffff) != 0;
			}
			XDestroyImage(img[0]);
			XDestroyImage(img[1]);
		}
		useblocks(1);
		asrects += blocks[u - 0x2580][0].font && blocks[u - 0x2580][0].n > 0;
	}
	CHECK_INT(bad, 0);
	CHECK_INT(nxerror, 0);
	if (!asrects)
		SKIP("no block element of this font is made of rectangles");
}

/* pictures made of block elements have no lines between the cells */
TEST(x_block_elements_reach_the_edges)
{
	const ulong fg = 0xfab428, bg = 0x141478;
	int size, x, y, bad = 0;
	double fs = usedfontsize;

	for (size = 9; size <= 24; size++) {
		zoomabs(&((Arg){ .f = size }));
		clear();
		/* alone, and with others of the same color */
		test_feed("\033[H\033[38;2;250;180;40;48;2;20;20;120m"
				"▀▄█▌▐▀▀██▛▟\033[H\033[2B▀\033[0m");
		test_draw();
		for (x = 0; x < win.cw; x++) {
			bad += pixel(0, 0, x, 0) != fg;
			bad += pixel(0, 0, x, win.ch - 1) != bg;
			bad += pixel(0, 2, x, 0) != fg;
			bad += pixel(1, 0, x, 0) != bg;
			bad += pixel(1, 0, x, win.ch - 1) != fg;
			bad += pixel(5, 0, x, 0) != fg;
			bad += pixel(6, 0, x, 0) != fg;
			bad += pixel(9, 0, x, 0) != fg;
			bad += pixel(10, 0, x, win.ch - 1) != fg;
			for (y = 0; y < win.ch; y++) {
				bad += pixel(2, 0, x, y) != fg;
				bad += pixel(7, 0, x, y) != fg;
			}
		}
		for (y = 0; y < win.ch; y++) {
			bad += pixel(3, 0, 0, y) != fg;
			bad += pixel(3, 0, win.cw - 1, y) != bg;
			bad += pixel(4, 0, 0, y) != bg;
			bad += pixel(4, 0, win.cw - 1, y) != fg;
		}
		if (bad) {
			printf("# font size %d\n", size);
			break;
		}
	}
	zoomabs(&((Arg){ .f = fs }));
	CHECK_INT(bad, 0);
	CHECK_INT(nxerror, 0);
}

TEST(x_palette_colors_reach_the_screen)
{
	clear();
	test_feed("\033[41m \033[48;5;196m \033[104m \033[7;32m \033[0m");
	test_draw();
	CHECK_INT(pixel(0, 0, 1, 1), colpixel(1));
	CHECK_INT(pixel(1, 0, 1, 1), colpixel(196));
	CHECK_INT(pixel(2, 0, 1, 1), colpixel(12));
	CHECK_INT(pixel(3, 0, 1, 1), colpixel(2));
	CHECK(colpixel(1) != colpixel(defaultbg));
}

TEST(x_reverse_video_and_selection)
{
	clear();
	test_feed("          x");
	test_draw();
	CHECK_INT(pixel(8, 3, 1, 1), colpixel(defaultbg));
	test_feed("\033[?5h");
	test_draw();
	CHECK_INT(pixel(8, 3, 1, 1), colpixel(defaultfg));
	test_feed("\033[?5l");
	test_draw();
	CHECK_INT(pixel(8, 3, 1, 1), colpixel(defaultbg));

	selstart(2, 0, 0);
	selextend(4, 0, SEL_REGULAR, 0);
	test_draw();
	CHECK_INT(pixel(3, 0, 1, 1), colpixel(defaultfg));
	CHECK_INT(pixel(6, 0, 1, 1), colpixel(defaultbg));
	selclear();
}

TEST(x_osc_changes_and_reports_colors)
{
	uchar r, g, b;

	clear();
	xgetcolor(1, &r, &g, &b);
	test_feed("\033]4;1;#112233\a\033]4;1;?\a");
	CHECK_STR(ttyout(NULL), "\033]4;1;rgb:1111/2222/3333\a");
	test_feed("\033]104;1\a");
	CHECK_INT(dc.col[1].color.red >> 8, r);
	CHECK_INT(dc.col[1].color.blue >> 8, b);

	/* the background, down to the pixels */
	test_feed("\033]11;#123456\a\033]11;?\a");
	CHECK_STR(ttyout(NULL), "\033]11;rgb:1212/3434/5656\a");
	test_draw();
	if (DefaultDepth(xw.dpy, xw.scr) >= 24)
		CHECK_INT(pixel(5, 5, 1, 1), 0x123456);
	test_feed("\033]111\a");
	test_draw();
	CHECK_INT(pixel(5, 5, 1, 1), colpixel(defaultbg));

	/* bad colors and indices change nothing */
	CHECK_INT(xsetcolorname(1, "no such color"), 1);
	CHECK_INT(xsetcolorname(-1, "red"), 1);
	CHECK_INT(xsetcolorname(dc.collen, "red"), 1);
	CHECK_INT(xgetcolor(dc.collen, &r, &g, &b), 1);
	test_feed("\033]4;99999;red\a\033]4;1;bogus\a\033]4;99999;?\a");
	CHECK_STR(ttyout(NULL), "");
	xloadcols();
	CHECK_INT(nxerror, 0);
}

/* drawing */
TEST(x_every_attribute_draws)
{
	static const char *attr[] = { "1", "2", "3", "4", "5", "7", "8", "9",
	                              "1;3", "1;2", "4;9", "5;7", "1;3;4;7;9" };
	static const char *color[] = { "", ";31;42", ";38;5;200;48;5;17",
	                               ";38;2;1;2;3;48;2;200;210;220" };
	char buf[256];
	size_t i, j;

	clear();
	for (i = 0; i < LEN(attr); i++) {
		for (j = 0; j < LEN(color); j++) {
			snprintf(buf, sizeof(buf), "\033[%s%sma\344\270\255e\314\201"
			         "\360\237\221\215\360\237\217\275\033[0m",
			         attr[i], color[j]);
			test_feed(buf);
		}
	}
	test_draw();
	MODBIT(win.mode, 1, MODE_BLINK);
	test_draw();
	MODBIT(win.mode, 0, MODE_BLINK);
	test_feed("\033[?5h");
	test_draw();
	test_feed("\033[?5l\033[?25l");
	test_draw();
	test_feed("\033[?25h");
	XSync(xw.dpy, False);
	CHECK_INT(nxerror, 0);
}

TEST(x_window_title)
{
	XTextProperty prop;

	test_feed("\033]0;hello w\303\266rld\a");
	XSync(xw.dpy, False);
	CHECK(XGetTextProperty(xw.dpy, xw.win, &prop, xw.netwmname));
	CHECK_STR((char *)prop.value, "hello w\303\266rld");
	XFree(prop.value);
	/* an empty title is the default one */
	test_feed("\033]0;\a");
	XSync(xw.dpy, False);
	CHECK(XGetTextProperty(xw.dpy, xw.win, &prop, xw.netwmname));
	CHECK_STR((char *)prop.value, opt_title);
	XFree(prop.value);
}

/* keyboard */
TEST(x_special_keys)
{
	clear();
	CHECK_STR(kmap(XK_Up, 0), "\033[A");
	CHECK_STR(kmap(XK_F1, 0), "\033OP");
	CHECK_STR(kmap(XK_Home, 0), "\033[H");
	CHECK_STR(kmap(XK_Delete, 0), "\033[P");
	CHECK_STR(kmap(XK_BackSpace, 0), "\177");
	CHECK_STR(kmap(XK_Up, ShiftMask), "\033[1;2A");
	CHECK_STR(kmap(XK_Up, ControlMask), "\033[1;5A");
	CHECK(kmap(XK_a, 0) == NULL);
	/* application cursor keys */
	test_feed("\033[?1h");
	CHECK_STR(kmap(XK_Up, 0), "\033OA");
	test_feed("\033[?1l");
	CHECK_STR(kmap(XK_Up, 0), "\033[A");
	/* application keypad */
	CHECK_STR(kmap(XK_KP_Up, 0), "\033[A");
	test_feed("\033=");
	CHECK_STR(kmap(XK_KP_Up, 0), "\033Ox");
	test_feed("\033>");
	CHECK_STR(kmap(XK_KP_Up, 0), "\033[A");
}

TEST(x_key_presses)
{
	if (!XKeysymToKeycode(xw.dpy, XK_a))
		SKIP("the keyboard has no key a");
	clear();
	press(XK_a, 0);
	CHECK_STR(ttyout(NULL), "a");
	press(XK_a, ShiftMask);
	CHECK_STR(ttyout(NULL), "A");
	press(XK_a, ControlMask);
	CHECK_STR(ttyout(NULL), "\001");
	press(XK_a, Mod1Mask);
	CHECK_STR(ttyout(NULL), "\033a");
	press(XK_Up, 0);
	CHECK_STR(ttyout(NULL), "\033[A");
	press(XK_Return, 0);
	CHECK_STR(ttyout(NULL), "\r");
	/* meta sets the eighth bit */
	test_feed("\033[?1034h");
	press(XK_a, Mod1Mask);
	CHECK_STR(ttyout(NULL), "\303\241");
	test_feed("\033[?1034l");
	/* locked keyboard */
	test_feed("\033[2h");
	press(XK_a, 0);
	CHECK_STR(ttyout(NULL), "");
	test_feed("\033[2l");
	/* nothing was echoed */
	CHECK_INT(test_cursorx(), 0);
}

TEST(x_zoom_shortcuts)
{
	double size = usedfontsize;
	int cw = win.cw;

	if (!XKeysymToKeycode(xw.dpy, XK_Prior))
		SKIP("the keyboard has no page up key");
	press(XK_Prior, ControlMask | ShiftMask);
	CHECK(usedfontsize > size);
	CHECK(win.cw >= cw);
	press(XK_Next, ControlMask | ShiftMask);
	CHECK(usedfontsize == size);
	press(XK_Prior, ControlMask | ShiftMask);
	press(XK_Home, ControlMask | ShiftMask);
	CHECK(usedfontsize == size);
	CHECK_INT(win.cw, cw);
	/* shortcuts send nothing */
	CHECK_STR(ttyout(NULL), "");
}

/* mouse */
TEST(x_mouse_reports)
{
	clear();
	/* not asked for: the mouse selects */
	button(ButtonPress, Button1, 2, 1, 0);
	button(ButtonRelease, Button1, 2, 1, Button1Mask);
	CHECK_STR(ttyout(NULL), "");

	test_feed("\033[?1000h");
	button(ButtonPress, Button1, 2, 1, 0);
	CHECK_STR(ttyout(NULL), "\033[M #\"");
	button(ButtonRelease, Button1, 2, 1, Button1Mask);
	CHECK_STR(ttyout(NULL), "\033[M##\"");
	button(MotionNotify, 0, 3, 1, 0);
	CHECK_STR(ttyout(NULL), "");

	test_feed("\033[?1006h");
	button(ButtonPress, Button1, 2, 1, 0);
	CHECK_STR(ttyout(NULL), "\033[<0;3;2M");
	button(ButtonRelease, Button1, 2, 1, Button1Mask);
	CHECK_STR(ttyout(NULL), "\033[<0;3;2m");
	button(ButtonPress, Button3, 0, 0, ControlMask);
	CHECK_STR(ttyout(NULL), "\033[<18;1;1M");
	button(ButtonRelease, Button3, 0, 0, ControlMask);
	ttyout(NULL);
	/* the wheel has no release */
	button(ButtonPress, Button4, 5, 5, 0);
	CHECK_STR(ttyout(NULL), "\033[<64;6;6M");
	button(ButtonRelease, Button4, 5, 5, 0);
	CHECK_STR(ttyout(NULL), "");

	/* motion with a button down, then any motion */
	test_feed("\033[?1002h");
	button(ButtonPress, Button1, 2, 1, 0);
	button(MotionNotify, 0, 4, 1, Button1Mask);
	button(MotionNotify, 0, 4, 1, Button1Mask);
	CHECK_STR(ttyout(NULL), "\033[<0;3;2M\033[<32;5;2M");
	button(ButtonRelease, Button1, 4, 1, Button1Mask);
	ttyout(NULL);
	button(MotionNotify, 0, 6, 1, 0);
	CHECK_STR(ttyout(NULL), "");
	test_feed("\033[?1003h");
	button(MotionNotify, 0, 7, 2, 0);
	CHECK_STR(ttyout(NULL), "\033[<35;8;3M");

	/* shift takes the mouse back for selecting */
	button(ButtonPress, Button1, 2, 1, ShiftMask);
	button(ButtonRelease, Button1, 2, 1, ShiftMask | Button1Mask);
	CHECK_STR(ttyout(NULL), "");
	test_feed("\033[?1000l\033[?1002l\033[?1003l\033[?1006l");
	selclear();
}

TEST(x_mouse_selects_and_wheel_scrolls)
{
	char *s;

	clear();
	test_feed("hello world");
	/* no double click with the clicks of other tests */
	memset(&xsel.tclick1, 0, sizeof(xsel.tclick1));
	memset(&xsel.tclick2, 0, sizeof(xsel.tclick2));
	button(ButtonPress, Button1, 0, 0, 0);
	button(MotionNotify, 0, 4, 0, Button1Mask);
	button(ButtonRelease, Button1, 4, 0, Button1Mask);
	s = getsel();
	CHECK_STR(s, "hello");
	free(s);
	CHECK_STR(xsel.primary, "hello");
	selclear();
	ttyout(NULL);

	/* a second click soon after takes the word, a third the line */
	memset(&xsel.tclick1, 0, sizeof(xsel.tclick1));
	memset(&xsel.tclick2, 0, sizeof(xsel.tclick2));
	button(ButtonPress, Button1, 7, 0, 0);
	button(ButtonRelease, Button1, 7, 0, Button1Mask);
	button(ButtonPress, Button1, 7, 0, 0);
	button(ButtonRelease, Button1, 7, 0, Button1Mask);
	CHECK_STR(xsel.primary, "world");
	button(ButtonPress, Button1, 7, 0, 0);
	button(ButtonRelease, Button1, 7, 0, Button1Mask);
	CHECK_STR(xsel.primary, "hello world\n");
	selclear();
	ttyout(NULL);

	/* wheel: what config.def.h binds to it */
	button(ButtonPress, Button4, 0, 0, 0);
	CHECK_STR(ttyout(NULL), "\031");
	button(ButtonPress, Button5, 0, 0, 0);
	CHECK_STR(ttyout(NULL), "\005");
}

TEST(x_focus_reports)
{
	XEvent e = { 0 };

	clear();
	e.xfocus.type = FocusIn;
	e.xfocus.mode = NotifyNormal;
	focus(&e);
	CHECK(win.mode & MODE_FOCUSED);
	CHECK_STR(ttyout(NULL), "");
	test_feed("\033[?1004h");
	e.xfocus.type = FocusOut;
	focus(&e);
	CHECK(!(win.mode & MODE_FOCUSED));
	CHECK_STR(ttyout(NULL), "\033[O");
	e.xfocus.type = FocusIn;
	focus(&e);
	CHECK_STR(ttyout(NULL), "\033[I");
	test_feed("\033[?1004l");
	e.xfocus.type = FocusOut;
	focus(&e);
}

/* clipboard */
TEST(x_copy_and_paste_through_the_x_server)
{
	clear();
	xsetsel(xstrdup("from st \342\202\254\nline two"));
	pump();
	CHECK(XGetSelectionOwner(xw.dpy, XA_PRIMARY) == xw.win);

	/* st asks the owner, itself, and types what it gets */
	selpaste(NULL);
	pump();
	CHECK_STR(ttyout(NULL), "from st \342\202\254\rline two");

	clipcopy(NULL);
	pump();
	CHECK(XGetSelectionOwner(xw.dpy, xsel.clipboard ?
			XInternAtom(xw.dpy, "CLIPBOARD", 0) : XA_PRIMARY) == xw.win);
	clippaste(NULL);
	pump();
	CHECK_STR(ttyout(NULL), "from st \342\202\254\rline two");
	CHECK_INT(nxerror, 0);
}

/* zoom and resize */
static void
fillscreen(void)
{
	int i;

	test_feed("\033[H\033[2J");
	for (i = 0; i < test_rows() * test_cols() / 8 + 1; i++)
		test_feed("ab \344\270\255 e\314\201\360\237\221\215\360\237\217\275"
		          "\033[1;7mX\033[0m");
}

TEST(x_zoom_in_and_out)
{
	Arg up = { .f = +2 }, down = { .f = -2 }, none = { .f = 0 };
	double size = usedfontsize;
	int cw = win.cw, ch = win.ch, cols = test_cols(), rows = test_rows();
	int i;

	for (i = 0; i < 10; i++) {
		zoom(&up);
		CHECK(usedfontsize == size + 2 * (i + 1));
		/* the terminal is what fits into the window, at least a cell */
		CHECK_INT(test_cols(), MAX(1, (win.w - 2 * borderpx) / win.cw));
		CHECK_INT(test_rows(), MAX(1, (win.h - 2 * borderpx) / win.ch));
		CHECK_INT(win.tw, test_cols() * win.cw);
		CHECK_INT(win.th, test_rows() * win.ch);
		fillscreen();
		test_draw();
	}
	CHECK(win.cw > cw);
	CHECK(win.ch > ch);
	CHECK(test_cols() < cols);
	for (i = 0; i < 14; i++) {
		zoom(&down);
		fillscreen();
		test_draw();
	}
	CHECK(win.cw < cw);
	zoomreset(&none);
	CHECK(usedfontsize == size);
	CHECK_INT(win.cw, cw);
	CHECK_INT(win.ch, ch);
	CHECK_INT(test_cols(), cols);
	CHECK_INT(test_rows(), rows);
	XSync(xw.dpy, False);
	CHECK_INT(nxerror, 0);
}

TEST(x_window_resize)
{
	static const int size[][2] = { { 1, 1 }, { 3, 500 }, { 900, 2 },
	                               { 1200, 900 }, { 37, 41 }, { 640, 480 } };
	int w = win.w, h = win.h;
	size_t i;

	for (i = 0; i < LEN(size); i++) {
		cresize(size[i][0], size[i][1]);
		CHECK(test_cols() >= 1);
		CHECK(test_rows() >= 1);
		CHECK_INT(test_cols(), MAX(1, (size[i][0] - 2 * borderpx) / win.cw));
		CHECK_INT(test_rows(), MAX(1, (size[i][1] - 2 * borderpx) / win.ch));
		fillscreen();
		test_draw();
	}
	cresize(w, h);
	test_draw();
	XSync(xw.dpy, False);
	CHECK_INT(nxerror, 0);
}
