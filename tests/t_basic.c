/* See LICENSE file for copyright and license details. */
/*
 * Basic coverage of the terminal: printing, cursor, scrolling, erasing,
 * modes, reports, string sequences, UTF-8, selection, resize.
 */

/* rows "a", "b", "c", ... on a fresh screen, cursor behind the last */
static void
letters(int col, int nrow)
{
	char buf[8];
	int i;

	reset(col, nrow);
	for (i = 0; i < nrow; i++) {
		snprintf(buf, sizeof(buf), "%s%c", i ? "\r\n" : "", 'a' + i);
		feed(buf);
	}
}

/* printing and the cursor */
TEST(basic_print_moves_cursor)
{
	reset(10, 3);
	feed("abc");
	CHECK_STR(row(0), "abc");
	CHECK_INT(term.c.x, 3);
	CHECK_INT(term.c.y, 0);
	CHECK_INT(cell(0, 0)->fg, defaultfg);
	CHECK_INT(cell(0, 0)->bg, defaultbg);
	CHECK_INT(cell(3, 0)->u, ' ');
}

TEST(basic_autowrap)
{
	reset(10, 3);
	feed("abcdefghij");
	/* the cursor waits in the last column */
	CHECK_INT(term.c.x, 9);
	CHECK_INT(term.c.y, 0);
	CHECK(term.c.state & CURSOR_WRAPNEXT);
	CHECK(!tlinewrapped(0));
	feed("k");
	CHECK_STR(row(0), "abcdefghij");
	CHECK_STR(row(1), "k");
	CHECK(tlinewrapped(0));
	CHECK_INT(term.c.x, 1);
	CHECK_INT(term.c.y, 1);
}

TEST(basic_autowrap_off)
{
	reset(10, 3);
	feed("\033[?7labcdefghijKLM");
	CHECK_STR(row(0), "abcdefghiM");
	CHECK_STR(row(1), "");
	CHECK_INT(term.c.y, 0);
	feed("\033[?7h\rabcdefghijKLM");
	CHECK_STR(row(1), "KLM");
}

TEST(basic_pending_wrap_is_dropped_by_cursor_movement)
{
	reset(10, 3);
	feed("abcdefghij\rX");
	CHECK_STR(row(0), "Xbcdefghij");
	CHECK_STR(row(1), "");

	reset(10, 3);
	feed("abcdefghij\033[DX");
	CHECK_STR(row(0), "abcdefghXj");

	reset(10, 3);
	feed("abcdefghij\033[1;10HX");
	CHECK_STR(row(0), "abcdefghiX");
	CHECK_STR(row(1), "");

	/* a line feed keeps the column */
	reset(10, 3);
	feed("abcdefghij\nX");
	CHECK_STR(row(1), "         X");
}

TEST(basic_control_characters)
{
	reset(20, 4);
	feed("ab\bX");
	CHECK_STR(row(0), "aX");
	feed("\r\b\bY");
	CHECK_STR(row(0), "YX");
	feed("\r\ncd\nef\vgh\fij");
	/* line feed, vertical tab and form feed keep the column; the last
	 * one scrolled */
	CHECK_STR(row(0), "cd");
	CHECK_STR(row(1), "  ef");
	CHECK_STR(row(2), "    gh");
	CHECK_STR(row(3), "      ij");
	reset(20, 4);
	feedn("a\0b\177c\005d\021e\023f", 11);
	CHECK_STR(row(0), "abcdef");
	CHECK_INT(rec.bell, 0);
	feed("\a\a");
	CHECK_INT(rec.bell, 2);
}

TEST(basic_tabs)
{
	reset(40, 3);
	feed("\tA\tB\t\tC");
	CHECK_INT(cell(8, 0)->u, 'A');
	CHECK_INT(cell(16, 0)->u, 'B');
	CHECK_INT(cell(32, 0)->u, 'C');
	/* the last column is the last stop */
	feed("\t\t\t");
	CHECK_INT(term.c.x, 39);

	/* forward and backward by count */
	feed("\r\033[2I");
	CHECK_INT(term.c.x, 16);
	feed("\033[Z");
	CHECK_INT(term.c.x, 8);
	feed("\033[5Z");
	CHECK_INT(term.c.x, 0);

	/* own stops */
	feed("\033[3g\033[1;5H\033H\033[1;12H\033H\r\t");
	CHECK_INT(term.c.x, 4);
	feed("\t");
	CHECK_INT(term.c.x, 11);
	feed("\033[g\r\t\t");
	CHECK_INT(term.c.x, 39);
	feed("\r\t");
	CHECK_INT(term.c.x, 4);
}

TEST(basic_cursor_movement)
{
	reset(20, 10);
	feed("\033[5;8H");
	CHECK_INT(term.c.x, 7);
	CHECK_INT(term.c.y, 4);
	feed("\033[A");
	CHECK_INT(term.c.y, 3);
	feed("\033[2B");
	CHECK_INT(term.c.y, 5);
	feed("\033[3C");
	CHECK_INT(term.c.x, 10);
	feed("\033[4D");
	CHECK_INT(term.c.x, 6);
	feed("\033[0C");                /* 0 is 1 */
	CHECK_INT(term.c.x, 7);
	feed("\033[2E");
	CHECK_INT(term.c.x, 0);
	CHECK_INT(term.c.y, 7);
	feed("\033[5C\033[3F");
	CHECK_INT(term.c.x, 0);
	CHECK_INT(term.c.y, 4);
	feed("\033[12G");
	CHECK_INT(term.c.x, 11);
	feed("\033[3d");
	CHECK_INT(term.c.y, 2);
	CHECK_INT(term.c.x, 11);
	feed("\033[4`");
	CHECK_INT(term.c.x, 3);
	feed("\033[9;2f");
	CHECK_INT(term.c.x, 1);
	CHECK_INT(term.c.y, 8);
	feed("\033[H");
	CHECK_INT(term.c.x, 0);
	CHECK_INT(term.c.y, 0);

	/* the screen is the limit */
	feed("\033[99A\033[99D");
	CHECK_INT(term.c.x, 0);
	CHECK_INT(term.c.y, 0);
	feed("\033[99B\033[99C");
	CHECK_INT(term.c.x, 19);
	CHECK_INT(term.c.y, 9);
	feed("\033[99;99H");
	CHECK_INT(term.c.x, 19);
	CHECK_INT(term.c.y, 9);
}

TEST(basic_save_and_restore_cursor)
{
	reset(20, 10);
	feed("\033[3;4H\033[1;31m\0337\033[H\033[0mA\0338B");
	CHECK_INT(cell(3, 2)->u, 'B');
	CHECK_INT(cell(3, 2)->fg, 1);
	CHECK_INT(cell(3, 2)->mode, ATTR_BOLD);
	feed("\033[5;6H\033[s\033[H\033[uC");
	CHECK_INT(cell(5, 4)->u, 'C');
}

/* scrolling */
TEST(basic_scroll_at_bottom)
{
	letters(10, 3);
	feed("\r\nd");
	CHECK_STR(row(0), "b");
	CHECK_STR(row(1), "c");
	CHECK_STR(row(2), "d");
	CHECK_INT(term.c.y, 2);
}

TEST(basic_scroll_region)
{
	letters(10, 5);
	feed("\033[2;4r");
	/* setting the region homes the cursor */
	CHECK_INT(term.c.x, 0);
	CHECK_INT(term.c.y, 0);
	feed("\033[4;1H\n");
	CHECK_STR(row(0), "a");
	CHECK_STR(row(1), "c");
	CHECK_STR(row(2), "d");
	CHECK_STR(row(3), "");
	CHECK_STR(row(4), "e");
	CHECK_INT(term.c.y, 3);

	/* reverse index at its top */
	feed("\033[2;1H\033M");
	CHECK_STR(row(1), "");
	CHECK_STR(row(2), "c");
	CHECK_STR(row(3), "d");
	CHECK_STR(row(4), "e");

	/* outside the region nothing scrolls */
	feed("\033[5;1H\n\n");
	CHECK_STR(row(4), "e");
	CHECK_INT(term.c.y, 4);
	feed("\033[1;1H\033M");
	CHECK_STR(row(0), "a");

	/* a bad region is ignored or put in order */
	feed("\033[r");
	CHECK_INT(term.top, 0);
	CHECK_INT(term.bot, 4);
	feed("\033[4;2r");
	CHECK_INT(term.top, 1);
	CHECK_INT(term.bot, 3);
}

TEST(basic_scroll_up_and_down)
{
	letters(10, 5);
	feed("\033[2S");
	CHECK_STR(row(0), "c");
	CHECK_STR(row(2), "e");
	CHECK_STR(row(3), "");
	feed("\033[T");
	CHECK_STR(row(0), "");
	CHECK_STR(row(1), "c");
	CHECK_STR(row(3), "e");
	/* more than there is */
	feed("\033[99S");
	CHECK_STR(row(0), "");
	CHECK_STR(row(4), "");
}

TEST(basic_origin_mode)
{
	reset(10, 6);
	feed("\033[2;4r\033[?6h\033[1;1HX");
	CHECK_INT(cell(0, 1)->u, 'X');
	feed("\033[99;1HY");
	CHECK_INT(cell(0, 3)->u, 'Y');
	feed("\033[99A");
	CHECK_INT(term.c.y, 1);
	feed("\033[?6l\033[1;1HZ");
	CHECK_INT(cell(0, 0)->u, 'Z');
}

TEST(basic_index_next_line_reverse_index)
{
	reset(10, 3);
	feed("ab\033Dcd\033Eef\033Mgh");
	CHECK_STR(row(0), "ab");
	CHECK_STR(row(1), "  gh");
	CHECK_STR(row(2), "ef");
	/* at the edges they scroll */
	letters(10, 3);
	feed("\033D");
	CHECK_STR(row(0), "b");
	CHECK_STR(row(2), "");
	feed("\033[H\033M");
	CHECK_STR(row(0), "");
	CHECK_STR(row(1), "b");
}

/* erasing, inserting, deleting */
TEST(basic_erase_in_display)
{
	reset(5, 3);
	feed("aaaaabbbbbccccc\033[2;3H\033[J");
	CHECK_STR(row(0), "aaaaa");
	CHECK_STR(row(1), "bb");
	CHECK_STR(row(2), "");
	CHECK_INT(term.c.x, 2);
	CHECK_INT(term.c.y, 1);

	reset(5, 3);
	feed("aaaaabbbbbccccc\033[2;3H\033[1J");
	CHECK_STR(row(0), "");
	CHECK_STR(row(1), "   bb");
	CHECK_STR(row(2), "ccccc");

	reset(5, 3);
	feed("aaaaabbbbbccccc\033[2;3H\033[2J");
	CHECK_STR(row(0), "");
	CHECK_STR(row(1), "");
	CHECK_STR(row(2), "");
	CHECK_INT(term.c.x, 2);
	CHECK_INT(term.c.y, 1);
}

TEST(basic_erase_in_line)
{
	reset(10, 3);
	feed("abcdefghij\033[1;4H\033[K");
	CHECK_STR(row(0), "abc");
	feed("\rabcdefghij\033[1;4H\033[1K");
	CHECK_STR(row(0), "    efghij");
	feed("\033[2K");
	CHECK_STR(row(0), "");
	CHECK_INT(term.c.x, 3);
}

TEST(basic_erase_takes_current_background)
{
	reset(10, 3);
	feed("abc\033[44m\033[K\033[2;1H\033[2X\033[3;1H\033[J");
	CHECK_INT(cell(2, 0)->bg, defaultbg);
	CHECK_INT(cell(3, 0)->bg, 4);
	CHECK_INT(cell(9, 0)->bg, 4);
	CHECK_INT(cell(1, 1)->bg, 4);
	CHECK_INT(cell(2, 1)->bg, defaultbg);
	CHECK_INT(cell(9, 2)->bg, 4);
	/* but no other attribute */
	feed("\033[0;1;4;7m\033[1;1H\033[K");
	CHECK_INT(cell(0, 0)->mode, 0);
}

TEST(basic_erase_delete_insert_characters)
{
	reset(10, 3);
	feed("abcdefgh\033[1;3H\033[2X");
	CHECK_STR(row(0), "ab  efgh");
	CHECK_INT(term.c.x, 2);
	feed("\033[3P");
	CHECK_STR(row(0), "abfgh");
	feed("\033[2@");
	CHECK_STR(row(0), "ab  fgh");
	feed("\033[99P");
	CHECK_STR(row(0), "ab");
	feed("XYZ\033[1;2H\033[99@");
	CHECK_STR(row(0), "a");
	feed("\rabcdefghij\033[1;9H\033[99X");
	CHECK_STR(row(0), "abcdefgh");
}

TEST(basic_insert_and_delete_lines)
{
	letters(10, 5);
	feed("\033[2;3H\033[2L");
	CHECK_STR(row(0), "a");
	CHECK_STR(row(1), "");
	CHECK_STR(row(2), "");
	CHECK_STR(row(3), "b");
	CHECK_STR(row(4), "c");
	feed("\033[M");
	CHECK_STR(row(1), "");
	CHECK_STR(row(2), "b");
	CHECK_STR(row(3), "c");
	CHECK_STR(row(4), "");

	/* only inside the scroll region */
	letters(10, 5);
	feed("\033[2;3r\033[2;1H\033[L");
	CHECK_STR(row(1), "");
	CHECK_STR(row(2), "b");
	CHECK_STR(row(3), "d");
	feed("\033[5;1H\033[L\033[M");
	CHECK_STR(row(4), "e");
	feed("\033[2;1H\033[99M");
	CHECK_STR(row(1), "");
	CHECK_STR(row(2), "");
	CHECK_STR(row(3), "d");
}

TEST(basic_insert_mode)
{
	reset(10, 3);
	feed("abc\033[1;1H\033[4hXY\033[4lZ");
	CHECK_STR(row(0), "XYZbc");
	/* what is pushed over the edge is gone */
	feed("\r\033[4h1234567\033[4l");
	CHECK_STR(row(0), "1234567XYZ");
	CHECK_STR(row(1), "");
}

/* wide characters */
TEST(basic_wide_character)
{
	reset(10, 3);
	feed("\344\270\255a");
	CHECK_INT(cell(0, 0)->u, 0x4e2d);
	CHECK(cell(0, 0)->mode & ATTR_WIDE);
	CHECK_INT(cell(1, 0)->mode, ATTR_WDUMMY);
	CHECK_INT(cell(2, 0)->u, 'a');
	CHECK_INT(term.c.x, 3);
}

TEST(basic_overwriting_half_a_wide_character)
{
	reset(10, 3);
	feed("\344\270\255a\rx");
	CHECK_STR(row(0), "x a");
	CHECK(widecellsok());

	reset(10, 3);
	feed("\344\270\255a\033[1;2Hy");
	CHECK_STR(row(0), " ya");
	CHECK(widecellsok());

	/* a wide one over the second half of another */
	reset(10, 3);
	feed("\344\270\255\344\270\255\033[1;2H\346\226\207");
	CHECK_STR(row(0), " \346\226\207");
	CHECK(widecellsok());
}

TEST(basic_editing_keeps_wide_cells_paired)
{
	/* 0123456789: wide characters at 0-1, 2-3, ..., 8-9 */
	static const char *wide = "\344\270\255\344\270\255\344\270\255"
	                          "\344\270\255\344\270\255";
	static const char *ops[] = {
		"\033[1;2H\033[K",      /* erase from a second half */
		"\033[1;4H\033[1K",     /* erase up to a first half */
		"\033[1;4H\033[X",      /* erase a second half */
		"\033[1;3H\033[X",      /* erase a first half */
		"\033[1;4H\033[P",      /* delete a second half */
		"\033[1;3H\033[P",      /* delete a first half */
		"\033[1;4H\033[@",      /* insert in the middle of one */
		"\033[1;3H\033[3@",     /* push one half over the edge */
		"\033[1;4H\033[4hx\033[4l",
		"\033[1;3H\033[4hx\033[4l",
		"\033[1;4H\033[J",
		"\033[1;4H\033[1J",
		"\033[1;10Hx",
		"\033[1;9Hx",
		"\033[1;4H\033[2b",
	};
	char buf[128];
	size_t i;

	for (i = 0; i < LEN(ops); i++) {
		reset(10, 3);
		feed(wide);
		feed(ops[i]);
		if (!widecellsok()) {
			snprintf(buf, sizeof(buf), "%s", row(0));
			T_FAIL("op %zu leaves half a wide character: \"%s\"",
			       i, buf);
		}
	}
}

/* modes */
TEST(basic_alternate_screen)
{
	reset(10, 3);
	feed("main\033[?1049halt");
	/* empty, the cursor stays where it is */
	CHECK_STR(row(0), "    alt");
	CHECK(term.mode & MODE_ALTSCREEN);
	feed("\033[?1049l");
	CHECK_STR(row(0), "main");
	CHECK(!(term.mode & MODE_ALTSCREEN));
	/* the cursor is back where it was */
	CHECK_INT(term.c.x, 4);

	/* entered again it is empty */
	feed("\033[?1049h");
	CHECK_STR(row(0), "");
	feed("\033[?1049l");

	feed("\033[?47hx\033[?47l");
	CHECK_STR(row(0), "main");
	feed("\033[?1047h\033[?1047l");
	CHECK_STR(row(0), "main");

	/* forbidden with -a */
	allowaltscreen = 0;
	feed("\033[?1049h");
	CHECK(!(term.mode & MODE_ALTSCREEN));
	CHECK_STR(row(0), "main");
	allowaltscreen = 1;
}

TEST(basic_modes_reach_the_window)
{
	static const struct {
		const char *set, *clear;
		int flag;
	} m[] = {
		{ "\033[?25l", "\033[?25h", MODE_HIDE },
		{ "\033[?1h", "\033[?1l", MODE_APPCURSOR },
		{ "\033=", "\033>", MODE_APPKEYPAD },
		{ "\033[?5h", "\033[?5l", MODE_REVERSE },
		{ "\033[?9h", "\033[?9l", MODE_MOUSEX10 },
		{ "\033[?1000h", "\033[?1000l", MODE_MOUSEBTN },
		{ "\033[?1002h", "\033[?1002l", MODE_MOUSEMOTION },
		{ "\033[?1003h", "\033[?1003l", MODE_MOUSEMANY },
		{ "\033[?1004h", "\033[?1004l", MODE_FOCUS },
		{ "\033[?1006h", "\033[?1006l", MODE_MOUSESGR },
		{ "\033[?1034h", "\033[?1034l", MODE_8BIT },
		{ "\033[?2004h", "\033[?2004l", MODE_BRCKTPASTE },
		{ "\033[2h", "\033[2l", MODE_KBDLOCK },
	};
	size_t i;

	for (i = 0; i < LEN(m); i++) {
		reset(10, 3);
		feed(m[i].set);
		CHECK(rec.modeset & m[i].flag);
		rec.modeclear = 0;
		feed(m[i].clear);
		CHECK(rec.modeclear & m[i].flag);
	}
	/* several in one sequence */
	reset(10, 3);
	feed("\033[?1000;1006;2004h");
	CHECK(rec.modeset & MODE_MOUSEBTN);
	CHECK(rec.modeset & MODE_MOUSESGR);
	CHECK(rec.modeset & MODE_BRCKTPASTE);
}

TEST(basic_newline_mode)
{
	reset(10, 3);
	feed("\033[20hab\ncd");
	CHECK_STR(row(1), "cd");
	/* and the return key sends both */
	ttywrite("x\ry", 3, 1);
	CHECK_STR(ttyout(), "x\r\ny");
	feed("\033[20l");
	ttywrite("x\ry", 3, 1);
	CHECK_STR(ttyout(), "x\ry");
}

TEST(basic_local_echo)
{
	reset(10, 3);
	ttywrite("no", 2, 1);
	CHECK_STR(row(0), "");
	feed("\033[12l");
	ttywrite("hi", 2, 1);
	CHECK_STR(row(0), "hi");
	CHECK_STR(ttyout(), "nohi");
	/* not what st itself answers */
	ttywrite("x", 1, 0);
	CHECK_STR(row(0), "hi");
	feed("\033[12h");
}

TEST(basic_line_drawing_charset)
{
	reset(10, 3);
	feed("\033(0lqk\033(Bx");
	CHECK_STR(row(0), "\342\224\214\342\224\200\342\224\220x");
	/* G1, shifted in and out */
	feed("\r\n\033)0q\016q\017q");
	CHECK_STR(row(1), "q\342\224\200q");
}

/* reports */
TEST(basic_device_reports)
{
	reset(20, 10);
	feed("\033[c");
	CHECK_STR(ttyout(), vtiden);
	feed("\033Z");
	CHECK_STR(ttyout(), vtiden);
	feed("\033[5n");
	CHECK_STR(ttyout(), "\033[0n");
	feed("\033[3;5H\033[6n");
	CHECK_STR(ttyout(), "\033[3;5R");
	/* pending wrap: still the last column */
	feed("\033[1;1H12345678901234567890\033[6n");
	CHECK_STR(ttyout(), "\033[1;20R");
	CHECK_STR(row(0), "12345678901234567890");
}

/* string sequences */
TEST(basic_osc_titles)
{
	reset(20, 3);
	feed("\033]0;both\a");
	CHECK_STR(rec.title, "both");
	CHECK_STR(rec.icontitle, "both");
	feed("\033]2;window\033\\");
	CHECK_STR(rec.title, "window");
	CHECK_STR(rec.icontitle, "both");
	feed("\033]1;icon\a");
	CHECK_STR(rec.icontitle, "icon");
	feed("\033kold style\033\\");
	CHECK_STR(rec.title, "old style");
	feed("\033]2;gr\303\274n; a;b\a");
	CHECK_STR(rec.title, "gr\303\274n");
	/* nothing of it is printed */
	CHECK_STR(row(0), "");
	feed("after");
	CHECK_STR(row(0), "after");
}

TEST(basic_osc_color_queries)
{
	reset(20, 3);
	/* the stub answers r = index, g = 0x80, b = 0x40 */
	feed("\033]4;17;?\a");
	CHECK_STR(ttyout(), "\033]4;17;rgb:1111/8080/4040\a");
	feed("\033]10;?\a\033]11;?\033\\");
	CHECK_STR(ttyout(), "\033]10;rgb:0202/8080/4040\a"
	                    "\033]11;rgb:0303/8080/4040\a");
	feed("\033]4;999;?\a\033]4;-1;?\a\033]4;1\a\033]4\a");
	CHECK_STR(ttyout(), "");
	feed("\033]4;1;red\a\033]104;1\a\033]104\a\033]110\a\033]112\a");
	feed("\033]4;999;red\a\033]10;nosuchcolor\a");
	CHECK_STR(row(0), "");
}

TEST(basic_osc52_needs_permission)
{
	reset(20, 3);
	feed("\033]52;c;aGVsbG8=\a");
	CHECK(rec.sel == NULL);
	CHECK_INT(rec.clipcopy, 0);

	allowwindowops = 1;
	feed("\033]52;c;aGVsbG8=\a");
	CHECK_STR(rec.sel, "hello");
	CHECK_INT(rec.clipcopy, 1);
	feed("\033]52;c\a\033]52\a");
	CHECK_INT(rec.clipcopy, 1);
	allowwindowops = 0;
}

TEST(basic_base64)
{
	char *s;

	s = base64dec("aGVsbG8gd29ybGQ=");
	CHECK_STR(s, "hello world");
	free(s);
	s = base64dec("YQ==");
	CHECK_STR(s, "a");
	free(s);
	s = base64dec("YWI=");
	CHECK_STR(s, "ab");
	free(s);
	s = base64dec("");
	CHECK_STR(s, "");
	free(s);
	/* without padding, and with junk in it */
	s = base64dec("aGVsbG8");
	CHECK_STR(s, "hello");
	free(s);
	s = base64dec("aGV\nsbG8=");
	CHECK_STR(s, "hello");
	free(s);
	s = base64dec("=");
	free(s);
	s = base64dec("a");
	free(s);
	s = base64dec("\377\377\377\377");
	free(s);
}

TEST(basic_string_sequences_are_swallowed)
{
	reset(20, 3);
	feed("\033Pq#0;2;0;0;0#0~~\033\\a");
	feed("\033_application\033\\b");
	feed("\033^privacy\ac");
	feed("\033]9999;unknown\ad");
	CHECK_STR(row(0), "abcd");
	CHECK_INT(rec.bell, 0);

	/* cancelled */
	reset(20, 3);
	feed("\033]0;never\030x");
	CHECK_STR(row(0), "x");
	CHECK_INT(rec.ntitle, 0);
	feed("\033]0;never\032y");
	CHECK_INT(rec.ntitle, 0);

	/* a new escape sequence ends it as well */
	reset(20, 3);
	feed("\033]0;title\033[1mB");
	CHECK_INT(cell(0, 0)->u, 'B');
	CHECK_INT(cell(0, 0)->mode, ATTR_BOLD);
}

TEST(basic_osc_arguments_overflow)
{
	char buf[1024], *p = buf;
	int i;

	reset(20, 3);
	p += sprintf(p, "\033]0");
	for (i = 0; i < 100; i++)
		p += sprintf(p, ";%d", i);
	sprintf(p, "\ax");
	feed(buf);
	CHECK_STR(row(0), "x");
}

/* the parser */
TEST(basic_csi_is_interrupted_and_restarted)
{
	reset(20, 3);
	feed("\033[1;3\030mA");
	CHECK_STR(row(0), "mA");
	CHECK_INT(cell(1, 0)->mode, 0);
	/* SUB shows a question mark where the cursor is and stays there */
	feed("\r\033[2K\033[1\032");
	CHECK_STR(row(0), "?");
	feed("B");
	CHECK_STR(row(0), "B");
	feed("\r\033[2K\033[1\033[4mC");
	CHECK_INT(cell(0, 0)->mode, ATTR_UNDERLINE);
	/* control characters inside a sequence are carried out */
	feed("\033[0m\r\033[2Kab\033[\b1CD");
	CHECK_STR(row(0), "abD");
	feed("\r\033[2K\033[\n3CE");
	CHECK_STR(row(1), "   E");
}

TEST(basic_csi_overlong)
{
	char buf[4096];
	int i;

	reset(20, 3);
	/* longer than the buffer: given up at some point, then text again */
	buf[0] = '\033';
	buf[1] = '[';
	memset(buf + 2, '1', sizeof(buf) - 3);
	buf[sizeof(buf) - 1] = '\0';
	feed(buf);
	CHECK(csiescseq.len < sizeof(csiescseq.buf));
	feed("\030\033[H\033[2Jok");
	CHECK_STR(row(0), "ok");

	/* an attribute with two colors and an underline color: 19 arguments */
	reset(20, 3);
	feed("\033[0;1;3;4;38;2;1;2;3;48;2;4;5;6;58;2;7;8;9mX");
	CHECK_INT(cell(0, 0)->mode, ATTR_BOLD | ATTR_ITALIC | ATTR_UNDERLINE);
	CHECK_INT(cell(0, 0)->fg, TRUECOLOR(1, 2, 3));
	CHECK_INT(cell(0, 0)->bg, TRUECOLOR(4, 5, 6));

	/*
	 * more arguments than there is room for: those that fit count,
	 * nothing of the sequence is printed
	 */
	reset(20, 3);
	strcpy(buf, "\033[4;");
	for (i = 0; i < 100; i++)
		strcat(buf, "1;");
	strcat(buf, "3mX");
	feed(buf);
	CHECK_INT(csiescseq.narg, ESC_ARG_SIZ);
	CHECK_STR(row(0), "X");
	CHECK_INT(cell(0, 0)->mode, ATTR_BOLD | ATTR_UNDERLINE);
	reset(20, 5);
	strcpy(buf, "\033[3;");
	for (i = 0; i < 100; i++)
		strcat(buf, "7;");
	strcat(buf, "9HX");
	feed(buf);
	CHECK_INT(cell(6, 2)->u, 'X');
}

TEST(basic_unknown_sequences_print_nothing)
{
	static const char *seq[] = {
		"\033[999z", "\033[?999h", "\033[>0c", "\033[=1c", "\033[!p",
		"\033[1;2;3$y", "\033[?u", "\033[<u", "\033[>4;1m", "\033[?2026h",
		"\033#3", "\033%G", "\033(B", "\033N", "\033O",
		"\033[18t", "\033[14t", "\033[22;0t", "\033[?1$p", "\033[0'z",
	};
	size_t i;

	for (i = 0; i < LEN(seq); i++) {
		reset(20, 3);
		feed(seq[i]);
		feed("x");
		if (strcmp(row(0), "x"))
			T_FAIL("sequence %zu leaves \"%s\"", i, row(0));
		CHECK_STR(ttyout(), "");
	}
}

TEST(basic_screen_alignment_test)
{
	reset(5, 3);
	feed("\033#8");
	CHECK_STR(row(0), "EEEEE");
	CHECK_STR(row(2), "EEEEE");
}

TEST(basic_repeat)
{
	reset(20, 3);
	feed("a\033[3b");
	CHECK_STR(row(0), "aaaa");
	feed("\033[b");
	CHECK_STR(row(0), "aaaaa");
	/* nothing to repeat after a control character or sequence */
	feed("\r\033[2Kb\r\033[3b");
	CHECK_STR(row(0), "b");
	feed("\r\033[2K\344\270\255\033[2b");
	CHECK_STR(row(0), "\344\270\255\344\270\255\344\270\255");
	CHECK(widecellsok());
}

TEST(basic_full_reset)
{
	reset(20, 5);
	feed("text\033[1;31;44m\033[2;4r\033[?6h\033[?7l\033[4h\033[20h"
	     "\033(0\033[3g\033[?25l\033[?2004h\033[?1049h\033[5;5H");
	rec.modeclear = 0;
	feed("\033c");
	CHECK_STR(row(0), "");
	CHECK_INT(term.c.x, 0);
	CHECK_INT(term.c.y, 0);
	CHECK_INT(term.top, 0);
	CHECK_INT(term.bot, 4);
	CHECK_INT(term.mode, MODE_WRAP | MODE_UTF8);
	CHECK(rec.modeclear & MODE_HIDE);
	CHECK(rec.modeclear & MODE_BRCKTPASTE);
	feed("\tq");
	CHECK_INT(cell(8, 0)->u, 'q');
	CHECK_INT(cell(8, 0)->mode, 0);
	CHECK_INT(cell(8, 0)->fg, defaultfg);
	CHECK_INT(cell(8, 0)->bg, defaultbg);
	/* the main screen was reset too */
	CHECK_STR(row(1), "");
}

/* UTF-8 */
TEST(basic_utf8_roundtrip)
{
	static const Rune r[] = { 0x24, 0x7f, 0x80, 0x7ff, 0x800, 0x20ac,
	                          0xfffd, 0x10000, 0x1f600, 0x10ffff };
	char buf[UTF_SIZ];
	Rune u;
	size_t i, len;

	for (i = 0; i < LEN(r); i++) {
		len = utf8encode(r[i], buf);
		CHECK(len >= 1 && len <= UTF_SIZ);
		CHECK_INT(utf8decode(buf, &u, len), len);
		CHECK_INT(u, r[i]);
		/* cut short: nothing is decoded */
		if (len > 1)
			CHECK_INT(utf8decode(buf, &u, len - 1), 0);
	}
	/* what is no code point becomes the replacement character */
	len = utf8encode(0x110000, buf);
	utf8decode(buf, &u, len);
	CHECK_INT(u, UTF_INVALID);
	len = utf8encode(0xd800, buf);
	utf8decode(buf, &u, len);
	CHECK_INT(u, UTF_INVALID);
}

TEST(basic_utf8_invalid_input)
{
	/* each is shown as U+FFFD, the text behind it survives */
	static const char *bad[] = {
		"\377", "\300\200", "\340\200\200", "\355\240\200",
		"\364\220\200\200", "\200", "\302", "\342\202",
	};
	char buf[16];
	size_t i;
	int x;

	for (i = 0; i < LEN(bad); i++) {
		reset(20, 3);
		snprintf(buf, sizeof(buf), "%sZ", bad[i]);
		feed(buf);
		CHECK_INT(cell(0, 0)->u, UTF_INVALID);
		for (x = 0; x < term.col && cell(x, 0)->u != 'Z'; x++)
			;
		if (x == term.col)
			T_FAIL("input %zu swallows the text behind it", i);
	}
}

TEST(basic_utf8_split_across_reads)
{
	reset(20, 3);
	/* an incomplete character is left for the next read */
	CHECK_INT(twrite("a\344\270", 3, 0), 1);
	CHECK_INT(twrite("\344\270\255b", 4, 0), 4);
	CHECK_STR(row(0), "a\344\270\255b");
}

TEST(basic_utf8_mode_off)
{
	reset(20, 3);
	feed("\033%@\344\270\255\033%G\344\270\255");
	CHECK_INT(cell(0, 0)->u, 0xe4);
	CHECK_INT(cell(1, 0)->u, 0xb8);
	CHECK_INT(cell(2, 0)->u, 0xad);
	CHECK_INT(cell(3, 0)->u, 0x4e2d);
}

/* selection */
TEST(basic_selection_regular)
{
	reset(10, 4);
	feed("abcdef\r\nghijkl\r\nmnopqr");
	CHECK_STR(copy(2, 0, 3, 0, SEL_REGULAR), "cd");
	CHECK_STR(copy(2, 0, 3, 1, SEL_REGULAR), "cdef\nghij");
	/* dragged backwards */
	CHECK_STR(copy(3, 1, 2, 0, SEL_REGULAR), "cdef\nghij");
	CHECK(selected(5, 0));
	CHECK(selected(0, 1));
	CHECK(!selected(1, 0));
	CHECK(!selected(4, 1));
	/* behind the end of a line: the newline */
	CHECK_STR(copy(4, 0, 9, 0, SEL_REGULAR), "ef\n");
	selclear();
	CHECK(!selected(5, 0));
	CHECK(getsel() == NULL);
}

TEST(basic_selection_rectangular)
{
	reset(10, 4);
	feed("abcdef\r\nghijkl\r\nmnopqr");
	CHECK_STR(copy(1, 0, 3, 2, SEL_RECTANGULAR), "bcd\nhij\nnop");
	CHECK(selected(2, 1));
	CHECK(!selected(4, 1));
	CHECK(!selected(0, 1));
}

TEST(basic_selection_snap)
{
	char *s;

	reset(20, 4);
	feed("one two  three\r\nfour");
	selstart(5, 0, SNAP_WORD);
	selextend(5, 0, SEL_REGULAR, 1);
	s = getsel();
	CHECK_STR(s, "two");
	free(s);
	selstart(5, 0, SNAP_LINE);
	selextend(5, 0, SEL_REGULAR, 1);
	s = getsel();
	CHECK_STR(s, "one two  three\n");
	free(s);
	/* a line wrapped over rows is one line */
	reset(10, 4);
	feed("0123456789abcdef\r\nnext");
	selstart(2, 1, SNAP_LINE);
	selextend(2, 1, SEL_REGULAR, 1);
	s = getsel();
	CHECK_STR(s, "0123456789abcdef\n");
	free(s);
}

TEST(basic_selection_follows_scrolling)
{
	letters(10, 4);
	mark(0, 2, 0, 2, SEL_REGULAR);
	feed("\r\n");
	CHECK(selected(0, 1));
	CHECK(!selected(0, 2));
	feed("\r\n");
	CHECK(selected(0, 0));
	/* scrolled out */
	feed("\r\n");
	CHECK_INT(sel.ob.x, -1);
}

TEST(basic_selection_is_dropped_when_overwritten)
{
	reset(10, 4);
	feed("abcdef");
	mark(1, 0, 3, 0, SEL_REGULAR);
	feed("\033[1;6Hx");
	CHECK(sel.ob.x != -1);
	feed("\033[1;3Hx");
	CHECK_INT(sel.ob.x, -1);

	feed("\rabcdef");
	mark(1, 0, 3, 0, SEL_REGULAR);
	feed("\033[2J");
	CHECK_INT(sel.ob.x, -1);
}

TEST(basic_selection_belongs_to_its_screen)
{
	reset(10, 4);
	feed("abcdef");
	mark(1, 0, 3, 0, SEL_REGULAR);
	feed("\033[?1049h");
	CHECK(!selected(2, 0));
}

/* resize */
TEST(basic_resize_keeps_content)
{
	letters(10, 5);
	tresize(20, 8);
	CHECK_INT(term.col, 20);
	CHECK_INT(term.row, 8);
	CHECK_STR(row(0), "a");
	CHECK_STR(row(4), "e");
	CHECK_STR(row(7), "");
	CHECK_INT(term.c.y, 4);
	feed("\033[8;20Hx");
	CHECK_INT(cell(19, 7)->u, 'x');

	/* fewer rows: the rows up to the cursor stay */
	letters(10, 5);
	tresize(10, 3);
	CHECK_STR(row(0), "c");
	CHECK_STR(row(2), "e");
	CHECK_INT(term.c.y, 2);

	/* fewer columns cut the rows */
	reset(10, 3);
	feed("abcdefghij");
	tresize(4, 3);
	CHECK_STR(row(0), "abcd");
	CHECK(BETWEEN(term.c.x, 0, 3));
	tresize(10, 3);
	CHECK_STR(row(0), "abcd");

	/* nonsense is refused */
	tresize(0, 0);
	CHECK_INT(term.col, 10);
	tresize(-1, 5);
	CHECK_INT(term.col, 10);
}

TEST(basic_resize_resets_region_and_extends_tabs)
{
	reset(10, 5);
	feed("\033[2;4r");
	tresize(40, 10);
	CHECK_INT(term.top, 0);
	CHECK_INT(term.bot, 9);
	feed("\033[1;30H\t");
	CHECK_INT(term.c.x, 32);
}

TEST(basic_resize_both_screens)
{
	reset(10, 5);
	feed("main\033[?1049halt");
	tresize(20, 8);
	feed("\033[8;20Hx");
	CHECK_INT(cell(19, 7)->u, 'x');
	feed("\033[?1049l");
	CHECK_STR(row(0), "main");
	feed("\033[8;20Hy");
	CHECK_INT(cell(19, 7)->u, 'y');
	tresize(3, 2);
	feed("\033[?1049h\033[2;3Hz\033[?1049l\033[2;3Hz");
	CHECK_INT(cell(2, 1)->u, 'z');
}

TEST(basic_resize_cuts_wide_characters_cleanly)
{
	int col;

	for (col = 9; col >= 1; col--) {
		reset(10, 3);
		feed("\344\270\255\344\270\255\344\270\255\344\270\255\344\270\255");
		feed("\r\na\344\270\255\344\270\255\344\270\255\344\270\255b");
		tresize(col, 3);
		if (!widecellsok())
			T_FAIL("%d columns: half a wide character is left", col);
		tresize(10, 3);
		CHECK(widecellsok());
	}
}

/* drawing */
TEST(basic_draw_draws_dirty_rows_once)
{
	int i, seen = 0;

	reset(10, 4);
	draw();
	CHECK_INT(rec.ndrawn, 4);
	rec.ndrawn = 0;
	draw();
	CHECK_INT(rec.ndrawn, 0);
	feed("\033[3;1Hx");
	draw();
	for (i = 0; i < rec.ndrawn; i++)
		seen |= 1 << rec.drawn[i];
	CHECK_INT(seen, 1 << 2);
	CHECK_INT(rec.cursorx, 1);
	CHECK_INT(rec.cursory, 2);
	rec.ndrawn = 0;
	redraw();
	CHECK_INT(rec.ndrawn, 4);
}

TEST(basic_cursor_is_drawn_on_the_first_half_of_a_wide_character)
{
	reset(10, 4);
	feed("\344\270\255\033[1;2H");
	CHECK_INT(term.c.x, 1);
	draw();
	CHECK_INT(rec.cursorx, 0);
}

/* the program of the terminal */
TEST(basic_child_environment)
{
	const char *out;

	reset(20, 3);
	setenv("COLUMNS", "1", 1);
	setenv("LINES", "1", 1);
	setenv("TERMCAP", "x", 1);
	out = shell("printf '%s|%s|%s|%s' \"$TERM\" \"$COLUMNS\" \"$LINES\" "
	            "\"$TERMCAP\"");
	CHECK_STR(out, "st-256color|||");
}

TEST(basic_child_gets_the_window_size)
{
	const char *out;
	char cmd[4096], *args[] = { "/bin/sh", "-c", cmd, NULL };
	char buf[256] = "";
	size_t len = 0;
	ssize_t n;
	int saved = cmdfd, tries = 0;
	struct timespec ts = { 0, 10 * 1000 * 1000 };

	reset(20, 3);
	(void)out;
	snprintf(cmd, sizeof(cmd), "read x; stty size; printf '<END>'; read x");
	ttynew(NULL, "/bin/sh", NULL, args);
	tresize(33, 7);
	ttyresize(330, 140);
	ttywrite("\r", 1, 0);
	fcntl(cmdfd, F_SETFL, O_NONBLOCK);
	while (!strstr(buf, "<END>") && tries++ < 1000) {
		if ((n = read(cmdfd, buf + len, sizeof(buf) - 1 - len)) > 0) {
			len += n;
			buf[len] = '\0';
		} else {
			nanosleep(&ts, NULL);
		}
	}
	signal(SIGCHLD, SIG_DFL);
	kill(pid, SIGKILL);
	waitpid(pid, NULL, 0);
	close(cmdfd);
	cmdfd = saved;
	CHECK(strstr(buf, "7 33") != NULL);
}

/* robustness */
static uint t_seed;

static uint
t_rand(void)
{
	t_seed = t_seed * 1103515245u + 12345u;
	return t_seed >> 8;
}

/* random bytes that look like what programs send, and worse */
static size_t
randominput(char *buf, size_t siz)
{
	static const char *text[] = {
		"a", "Z", " ", "\344\270\255", "\314\201", "\357\270\217",
		"\342\232\240", "\360\237\221\215", "\360\237\217\275",
		"\342\200\215", "\360\237\207\251", "\342\203\243", "1",
		"\r", "\n", "\b", "\t", "\033", "\030", "\a", "\016", "\017",
		"\377", "\302", "\033[", "\033]", "\033P", "\033\\", "\033(0",
		"\033c", "\0337", "\0338", "\033M", "\033D", "\033E", "\033H",
		"\033#8", "\033[?", ";", ":", "?",
	};
	static const char final[] = "@ABCDEFGHIJKLMPSTXZ`abcdefghilmnrsu q";
	size_t len = 0;
	int n;

	while (len + 64 < siz) {
		switch (t_rand() % 8) {
		case 0: case 1: case 2:
			len += sprintf(buf + len, "%s", text[t_rand() % LEN(text)]);
			break;
		case 3: case 4: case 5:
			len += sprintf(buf + len, "\033[%s",
			               (t_rand() % 4) ? "" : "?");
			for (n = t_rand() % 4; n > 0; n--)
				len += sprintf(buf + len, "%d%c",
				               (t_rand() % 3) ? t_rand() % 50
				                              : t_rand() % 100000,
				               (t_rand() % 5) ? ';' : ':');
			if (t_rand() % 6)
				len += sprintf(buf + len, "%d", t_rand() % 2100);
			buf[len++] = final[t_rand() % (sizeof(final) - 1)];
			break;
		case 6:
			buf[len++] = t_rand() % 256;
			break;
		case 7:
			len += sprintf(buf + len, "\033]%d;%d;x\a",
			               t_rand() % 120, t_rand() % 300);
			break;
		}
	}
	return len;
}

TEST(basic_random_input_is_survived)
{
	char buf[512], *s;
	int round, rounds, i;
	size_t len;

	/* ST_TEST_SEED and ST_TEST_ROUNDS try other and more input */
	t_seed = getenv("ST_TEST_SEED") ? atoi(getenv("ST_TEST_SEED")) : 1;
	rounds = getenv("ST_TEST_ROUNDS") ? atoi(getenv("ST_TEST_ROUNDS")) : 300;
	for (round = 0; round < rounds; round++) {
		reset(1 + t_rand() % 40, 1 + t_rand() % 12);
		for (i = 0; i < 40; i++) {
			len = randominput(buf, sizeof(buf));
			twrite(buf, len, t_rand() % 2 && !(t_rand() % 8));
			switch (t_rand() % 12) {
			case 0:
				tresize(1 + t_rand() % 40, 1 + t_rand() % 12);
				break;
			case 1:
				selstart(t_rand() % term.col, t_rand() % term.row,
				         t_rand() % 3);
				selextend(t_rand() % term.col, t_rand() % term.row,
				          1 + t_rand() % 2, t_rand() % 2);
				s = getsel();
				free(s);
				break;
			case 2:
				draw();
				break;
			case 3:
				tdump();
				break;
			}
			if (!BETWEEN(term.c.x, 0, term.col - 1) ||
			    !BETWEEN(term.c.y, 0, term.row - 1) ||
			    !BETWEEN(term.top, 0, term.bot) ||
			    term.bot >= term.row) {
				T_FAIL("round %d step %d: cursor %d,%d region %d-%d "
				       "on %dx%d", round, i, term.c.x, term.c.y,
				       term.top, term.bot, term.col, term.row);
				return;
			}
			if (!widecellsok()) {
				T_FAIL("round %d step %d: half a wide character "
				       "on %dx%d", round, i, term.col, term.row);
				return;
			}
		}
		ttyout();
	}
}

/* found by these tests */
TEST(basic_word_snap_crosses_wrap_pad)
{
	char *s;

	/* the word continues behind the blank left by an early wrap */
	reset(10, 4);
	feed("x abcdefg\344\270\255hi z");
	CHECK(cell(9, 0)->mode & ATTR_WRAPPAD);
	CHECK_STR(row(1), "\344\270\255hi z");
	selstart(3, 1, SNAP_WORD);
	selextend(3, 1, SEL_REGULAR, 1);
	s = getsel();
	CHECK_STR(s, "abcdefg\344\270\255hi");
	free(s);
	selstart(4, 0, SNAP_WORD);
	selextend(4, 0, SEL_REGULAR, 1);
	s = getsel();
	CHECK_STR(s, "abcdefg\344\270\255hi");
	free(s);

	/* the pad itself belongs to the word around it */
	selstart(9, 0, SNAP_WORD);
	selextend(9, 0, SEL_REGULAR, 1);
	s = getsel();
	CHECK_STR(s, "abcdefg\344\270\255hi");
	free(s);
}

TEST(basic_dump_has_no_nul_for_wide_characters)
{
	static const char want[] = "a\344\270\255b\360\237\221\215c\n";
	const char *out;
	size_t len = 0;
	char buf[256];
	ssize_t n;

	reset(20, 3);
	feed("a\344\270\255b\360\237\221\215c");
	ioopen();
	feed("\033[1i");
	while ((n = read(iord, buf + len, sizeof(buf) - len)) > 0)
		len += n;
	out = ioread();
	(void)out;
	CHECK_MEM(buf, len, want, sizeof(want) - 1);
}

TEST(basic_wide_character_in_one_column)
{
	/* no room for two cells: it must not claim them */
	reset(1, 4);
	feed("\344\270\255");
	CHECK(widecellsok());
	CHECK_INT(cell(0, term.c.y)->u, 0x4e2d);
	CHECK(!(cell(0, term.c.y)->mode & ATTR_WIDE));
	feed("\033[?7l\344\270\255\360\237\221\215\360\237\217\275");
	CHECK(widecellsok());
}

TEST(basic_wide_over_first_half_of_attributed_wide)
{
	/* the wide character at 1-2 is bold: its second half must go too */
	reset(10, 3);
	feed("a\033[1m\344\270\255\033[0m\r\346\226\207");
	CHECK_STR(row(0), "\346\226\207");
	CHECK(widecellsok());
}

TEST(basic_wrap_flag_of_wide_character_at_the_edge)
{
	/*
	 * the tab leaves the cursor on the second half, still waiting to
	 * wrap: the flag belongs on the first half, the second stays a
	 * plain dummy cell (it is not drawn only as such)
	 */
	reset(10, 3);
	feed("12345678\344\270\255\tX");
	CHECK_INT(cell(9, 0)->mode, ATTR_WDUMMY);
	CHECK(cell(8, 0)->mode & ATTR_WRAP);
	CHECK(tlinewrapped(0));
	CHECK_STR(row(0), "12345678\344\270\255");
	CHECK_STR(row(1), "X");
	CHECK(widecellsok());
}

TEST(basic_cursor_behind_wide_character_at_the_edge)
{
	/*
	 * a wide character in the last two columns leaves the cursor in the
	 * last column, waiting to wrap, as a narrow one does (and as xterm
	 * does): what moves relative to the cursor depends on it
	 */
	reset(10, 3);
	feed("12345678\344\270\255");
	CHECK_INT(term.c.x, 9);
	CHECK(term.c.state & CURSOR_WRAPNEXT);
	feed("\033[6n");
	CHECK_STR(ttyout(), "\033[1;10R");
	draw();
	CHECK_INT(rec.cursorx, 8);
	feed("\bX");
	CHECK_STR(row(0), "12345678X");
	CHECK_INT(term.c.x, 9);
	CHECK(widecellsok());

	reset(10, 3);
	feed("12345678\344\270\255\033[2DX");
	CHECK_STR(row(0), "1234567X\344\270\255");

	reset(10, 3);
	feed("\r\n12345678\344\270\255\033[AX");
	CHECK_INT(cell(9, 0)->u, 'X');

	/* it still wraps, and the row is marked on the first cell */
	reset(10, 3);
	feed("12345678\344\270\255Q");
	CHECK_STR(row(0), "12345678\344\270\255");
	CHECK_STR(row(1), "Q");
	CHECK(tlinewrapped(0));
	CHECK_INT(cell(9, 0)->mode, ATTR_WDUMMY);

	/* a cell that becomes wide there */
	reset(10, 3);
	feed("12345678\342\232\240\357\270\217");
	CHECK_INT(term.c.x, 9);
	CHECK(term.c.state & CURSOR_WRAPNEXT);
	feed("\bX");
	CHECK_STR(row(0), "12345678X");

	/* and what joins the character is still added to it */
	reset(10, 3);
	feed("12345678\360\237\221\215\360\237\217\275Q");
	CHECK_STR(row(0), "12345678\360\237\221\215\360\237\217\275");
	CHECK_STR(row(1), "Q");
	reset(10, 3);
	feed("12345678\344\270\255\314\201Q");
	CHECK_STR(row(0), "12345678\344\270\255\314\201");
	CHECK_STR(row(1), "Q");
	CHECK(widecellsok());

	/* without autowrap the next one replaces it */
	reset(10, 3);
	feed("\033[?7l12345678\344\270\255\346\226\207");
	CHECK_STR(row(0), "12345678\346\226\207");
	CHECK(widecellsok());
}

TEST(basic_escape_sequences_with_intermediate_bytes)
{
	/* nothing of a sequence st does not know is printed */
	static const char *seq[] = {
		"\033 F", "\033 G",       /* 7 and 8 bit controls */
		"\033 L", "\033-A", "\033.A", "\033/A", "\033$B",
		"\033$(D", "\033!@", "\033\"C", "\033&4", "\033 !F",
	};
	size_t i;

	for (i = 0; i < LEN(seq); i++) {
		reset(20, 3);
		feed(seq[i]);
		CHECK_INT(term.esc, 0);
		feed("x");
		if (strcmp(row(0), "x"))
			T_FAIL("sequence %zu leaves \"%s\"", i, row(0));
	}
	/* control characters in it are carried out, CAN ends it */
	reset(20, 3);
	feed("ab\033 \bFc");
	CHECK_STR(row(0), "ac");
	feed("\r\033[2K\033 \030Fd");
	CHECK_STR(row(0), "Fd");
	/* a new sequence takes its place */
	feed("\r\033[2K\033 \033[1me");
	CHECK_INT(cell(0, 0)->mode, ATTR_BOLD);
	CHECK_STR(row(0), "e");
	/* the known ones are what they were */
	reset(5, 2);
	feed("\033#8\033(0q\033(Bq");
	CHECK_STR(row(1), "EEEEE");
	CHECK_STR(row(0), "\342\224\200qEEE");
}
