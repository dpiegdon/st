/* See LICENSE file for copyright and license details. */
/*
 * Regression tests for the changes this fork made to the terminal (st.c),
 * named after the commit that introduced the behaviour. The window side of
 * these commits is tested in x_test.c, the build and terminfo side in
 * misc_test.sh.
 */

/* collect what st prints through iofd (media copy, -o) */
static int iord = -1;

static void
ioopen(void)
{
	int p[2];

	if (pipe(p) < 0)
		die("pipe: %s\n", strerror(errno));
	iord = p[0];
	iofd = p[1];
	fcntl(iord, F_SETFL, O_NONBLOCK);
}

static const char *
ioread(void)
{
	static char buf[65536];
	ssize_t n, len = 0;

	while ((n = read(iord, buf + len, sizeof(buf) - 1 - len)) > 0)
		len += n;
	buf[len] = '\0';
	close(iord);
	close(iofd);
	iofd = -1;
	return buf;
}

/* e898d50 [PATCH] Add different cursor styles */
TEST(c_e898d50_decscusr_passes_styles_to_window)
{
	reset(20, 5);
	feed("\033[1 q\033[2 q\033[3 q\033[4 q\033[5 q\033[6 q\033[7 q\033[8 q");
	CHECK_INT(rec.ncursor, 8);
	CHECK_INT(rec.cursor[0], 1);
	CHECK_INT(rec.cursor[5], 6);
	CHECK_INT(rec.cursor[6], 7);
	CHECK_INT(rec.cursor[7], 8);
	/* a style the window refuses is no reason to print anything */
	feed("\033[9 qok");
	CHECK_STR(row(0), "ok");
}

/* d71e37d [PATCH] ISO 14755 */
TEST(c_d71e37d_iso14755_sends_codepoint)
{
	Arg a = { .i = 0 };

	reset(20, 5);
	iso14755_cmd = "echo 263a";
	iso14755(&a);
	CHECK_STR(ttyout(), "\342\230\272");
	iso14755_cmd = "printf 41";
	iso14755(&a);
	CHECK_STR(ttyout(), "A");
	iso14755_cmd = "echo 1F600";
	iso14755(&a);
	CHECK_STR(ttyout(), "\360\237\230\200");
}

TEST(c_d71e37d_iso14755_rejects_bad_input)
{
	static char *bad[] = { "true", "false", "echo", "echo xyz", "echo -41",
	                       "echo 41zz", "echo 12345678", "echo 41 42" };
	Arg a = { .i = 0 };
	size_t i;

	reset(20, 5);
	for (i = 0; i < LEN(bad); i++) {
		iso14755_cmd = bad[i];
		iso14755(&a);
		CHECK_STR(ttyout(), "");
	}
	CHECK_STR(row(0), "");
}

/* ce7cc5d drop the selection when the terminal shrinks */
TEST(c_ce7cc5d_shrinking_drops_selection)
{
	reset(80, 24);
	feed("\033[24;60Hbottom right");
	CHECK_STR(copy(59, 23, 70, 23, SEL_REGULAR), "bottom right");
	tresize(40, 10);
	CHECK_INT(sel.ob.x, -1);
	CHECK(getsel() == NULL);
	CHECK(!selected(5, 5));

	/* fewer columns only, fewer rows only */
	reset(80, 24);
	mark(70, 2, 75, 2, SEL_REGULAR);
	CHECK(sel.ob.x != -1);
	tresize(60, 24);
	CHECK_INT(sel.ob.x, -1);
	reset(80, 24);
	mark(0, 20, 5, 22, SEL_REGULAR);
	CHECK(sel.ob.x != -1);
	tresize(80, 10);
	CHECK_INT(sel.ob.x, -1);
}

TEST(c_ce7cc5d_growing_keeps_selection)
{
	reset(20, 5);
	feed("keep me");
	mark(0, 0, 3, 0, SEL_REGULAR);
	tresize(40, 10);
	CHECK(sel.ob.x != -1);
	CHECK(selected(2, 0));
}

/* 6b30754 media copy only writes to a file given with -o */
TEST(c_6b30754_media_copy_writes_nowhere_by_default)
{
	char buf[256];
	int p[2], saved;
	ssize_t n;

	reset(20, 5);
	CHECK_INT(iofd, -1);

	/* watch stdout, where it went before */
	if (pipe(p) < 0)
		die("pipe: %s\n", strerror(errno));
	fcntl(p[0], F_SETFL, O_NONBLOCK);
	fflush(stdout);
	saved = dup(1);
	dup2(p[1], 1);
	feed("screen text\r\n");
	feed("\033[i");           /* print screen */
	feed("\033[1i");          /* print line */
	feed("\033[5isecret\033[4i"); /* printer on ... off */
	dup2(saved, 1);
	close(saved);
	close(p[1]);
	n = read(p[0], buf, sizeof(buf));
	close(p[0]);
	CHECK(n <= 0);
}

TEST(c_6b30754_media_copy_writes_to_iofd)
{
	const char *out;

	reset(20, 3);
	feed("screen text");
	ioopen();
	feed("\033[1i");
	CHECK_STR(ioread(), "screen text\n");

	ioopen();
	feed("\033[5isecret\033[4i");
	out = ioread();
	CHECK(strstr(out, "secret") != NULL);
	CHECK(!(term.mode & MODE_PRINT));
}

/* 986e5ab limit the length of string escape sequences to 1 MiB */
TEST(c_986e5ab_str_sequence_length_is_bounded)
{
	size_t len = 3 * 1024 * 1024;
	char *big = xmalloc(len);

	reset(20, 5);
	memset(big, 'a', len);
	feed("\033]0;");
	feedn(big, len);
	CHECK(strescseq.siz <= 1024 * 1024);
	CHECK(strescseq.len < strescseq.siz);
	feed("\a");
	free(big);

	/* the sequence still ended, with what fit, and the terminal works */
	CHECK_INT(rec.ntitle, 1);
	CHECK_INT(rec.title[0], 'a');
	feed("after");
	CHECK_STR(row(0), "after");
	feed("\033]0;short\a");
	CHECK_STR(rec.title, "short");
}

/* fba52e4 fix read before line start in getsel() */
TEST(c_fba52e4_getsel_of_blanks_from_column_0)
{
	/* the sanitizer catches the read of line[y][-1] */
	reset(20, 5);
	feed("          x");
	CHECK_STR(copy(0, 0, 4, 0, SEL_REGULAR), "");
	CHECK_STR(copy(0, 0, 4, 0, SEL_RECTANGULAR), "");

	/* blank columns of a rectangle, on rows with text further right */
	reset(20, 5);
	feed("          x\r\n          y");
	CHECK_STR(copy(0, 0, 4, 1, SEL_RECTANGULAR), "\n");

	/* blanks only, on a row that is wrapped */
	reset(10, 3);
	feed("          x");
	CHECK_STR(copy(0, 0, 4, 0, SEL_REGULAR), "     ");
	CHECK_STR(copy(0, 0, 4, 0, SEL_RECTANGULAR), "");

	/* empty rows */
	reset(10, 3);
	CHECK_STR(copy(0, 0, 4, 1, SEL_REGULAR), "\n\n");
}

/* 6bd4046 getsel: keep wrapped rows joined after a space or wide character */
TEST(c_6bd4046_copy_joins_row_wrapped_after_space)
{
	reset(10, 4);
	feed("abcdefghi jklm");
	CHECK_STR(row(0), "abcdefghi");
	CHECK_STR(row(1), "jklm");
	CHECK_STR(copy(0, 0, 3, 1, SEL_REGULAR), "abcdefghi jklm");
}

TEST(c_6bd4046_copy_joins_row_ending_in_wide_char)
{
	reset(10, 4);
	feed("abcdefgh\344\270\255xyz");
	CHECK(tlinewrapped(0));
	CHECK_STR(copy(0, 0, 2, 1, SEL_REGULAR), "abcdefgh\344\270\255xyz");
}

TEST(c_6bd4046_copy_skips_pad_of_early_wrap)
{
	reset(10, 4);
	feed("abcdefghi\344\270\255xyz");
	CHECK_STR(row(0), "abcdefghi");
	CHECK(cell(9, 0)->mode & ATTR_WRAPPAD);
	CHECK(tlinewrapped(0));
	CHECK_INT(tlinelen(0), 9);
	CHECK_STR(copy(0, 0, 4, 1, SEL_REGULAR), "abcdefghi\344\270\255xyz");
}

TEST(c_6bd4046_copy_keeps_newline_of_unwrapped_rows)
{
	reset(10, 4);
	feed("abc\r\ndef  \r\nghi");
	CHECK(!tlinewrapped(0));
	CHECK_STR(copy(0, 0, 9, 2, SEL_REGULAR), "abc\ndef\nghi\n");
	/* a rectangle is never joined */
	reset(10, 4);
	feed("abcdefghijklmno");
	CHECK_STR(copy(1, 0, 2, 1, SEL_RECTANGULAR), "bc\nlm");
}

TEST(c_6bd4046_word_snap_crosses_wrap)
{
	char *s;

	/* double click on the second row of a word wrapped behind a wide char */
	reset(10, 4);
	feed("x abcd\344\270\255\344\270\255fgh z");
	CHECK_STR(row(0), "x abcd\344\270\255\344\270\255");
	CHECK_STR(row(1), "fgh z");
	selstart(1, 1, SNAP_WORD);
	selextend(1, 1, SEL_REGULAR, 1);
	s = getsel();
	CHECK_STR(s, "abcd\344\270\255\344\270\255fgh");
	free(s);

	/* and on its first row */
	selstart(3, 0, SNAP_WORD);
	selextend(3, 0, SEL_REGULAR, 1);
	s = getsel();
	CHECK_STR(s, "abcd\344\270\255\344\270\255fgh");
	free(s);
}

/* 06b6c5c handle grapheme clusters: one cell, one glyph */
TEST(c_06b6c5c_combining_mark_joins_cell)
{
	const Rune *cp;

	reset(20, 3);
	feed("e\314\201x");
	CHECK_INT(term.c.x, 2);
	if (clusterget(cell(0, 0)->u, &cp) == 2) {
		CHECK_INT(cp[0], 'e');
		CHECK_INT(cp[1], 0x301);
	} else {
		T_FAIL("cell 0 holds no cluster of two code points");
	}
	CHECK_INT(clusterbase(cell(0, 0)->u), 'e');
	CHECK_INT(cell(1, 0)->u, 'x');
	CHECK(!(cell(0, 0)->mode & ATTR_WIDE));
	CHECK_STR(row(0), "e\314\201x");
}

TEST(c_06b6c5c_vs16_widens_emoji_base)
{
	reset(20, 3);
	feed("\342\232\240\357\270\217x");  /* U+26A0 U+FE0F */
	CHECK(cell(0, 0)->mode & ATTR_WIDE);
	CHECK_INT(cell(1, 0)->mode, ATTR_WDUMMY);
	CHECK_INT(cell(2, 0)->u, 'x');
	CHECK_INT(term.c.x, 3);

	/* without the selector it is a one cell symbol */
	reset(20, 3);
	feed("\342\232\240x");
	CHECK(!(cell(0, 0)->mode & ATTR_WIDE));
	CHECK_INT(cell(1, 0)->u, 'x');

	/* the selector does not widen what is no emoji */
	reset(20, 3);
	feed("a\357\270\217x");
	CHECK(!(cell(0, 0)->mode & ATTR_WIDE));
	CHECK_INT(cell(1, 0)->u, 'x');
	CHECK_INT(term.c.x, 2);
}

TEST(c_06b6c5c_emoji_sequences_take_one_wide_cell)
{
	static const char *seq[] = {
		"1\357\270\217\342\203\243",                 /* keycap 1 */
		"\360\237\221\215\360\237\217\275",          /* thumbs up, skin tone */
		"\360\237\221\250\342\200\215\360\237\221\251\342\200\215"
		"\360\237\221\247",                          /* family, ZWJ */
		"\360\237\207\251\360\237\207\252",          /* flag DE */
		"\342\235\244\357\270\217\342\200\215\360\237\224\245", /* heart on fire */
	};
	char buf[128];
	size_t i;

	for (i = 0; i < LEN(seq); i++) {
		reset(20, 3);
		snprintf(buf, sizeof(buf), "%sx", seq[i]);
		feed(buf);
		CHECK(cell(0, 0)->mode & ATTR_WIDE);
		CHECK_INT(cell(1, 0)->mode, ATTR_WDUMMY);
		CHECK_INT(cell(2, 0)->u, 'x');
		CHECK_INT(term.c.x, 3);
		CHECK_STR(cells(0, 0, 1), seq[i]);
		CHECK(widecellsok());
	}
}

TEST(c_06b6c5c_regional_indicators_pair_up)
{
	/* a lone flag letter is wide, three letters are a flag and a letter */
	reset(20, 3);
	feed("\360\237\207\251x");
	CHECK(cell(0, 0)->mode & ATTR_WIDE);
	CHECK_INT(term.c.x, 3);

	reset(20, 3);
	feed("\360\237\207\251\360\237\207\252\360\237\207\253x");
	CHECK_STR(cells(0, 0, 1), "\360\237\207\251\360\237\207\252");
	CHECK_STR(cells(0, 2, 3), "\360\237\207\253");
	CHECK_INT(term.c.x, 5);
}

TEST(c_06b6c5c_skin_tone_needs_emoji_base)
{
	reset(20, 3);
	feed("a\360\237\217\275x");
	CHECK_INT(cell(0, 0)->u, 'a');
	CHECK(cell(1, 0)->mode & ATTR_WIDE);
	CHECK_INT(term.c.x, 4);
}

TEST(c_06b6c5c_widening_in_last_column_wraps)
{
	reset(10, 3);
	feed("123456789\342\232\240\357\270\217Q");
	CHECK_STR(row(0), "123456789");
	CHECK_INT(cell(9, 0)->mode, ATTR_WRAP | ATTR_WRAPPAD);
	CHECK_STR(row(1), "\342\232\240\357\270\217Q");
	CHECK(cell(0, 1)->mode & ATTR_WIDE);
	CHECK_INT(term.c.x, 3);
	CHECK_INT(term.c.y, 1);
	CHECK(widecellsok());

	/* on the last row the screen scrolls */
	reset(10, 2);
	feed("\r\n123456789\342\232\240\357\270\217Q");
	CHECK_STR(row(0), "123456789");
	CHECK_STR(row(1), "\342\232\240\357\270\217Q");
	CHECK(widecellsok());
}

TEST(c_06b6c5c_widening_fills_last_two_columns)
{
	reset(10, 3);
	feed("12345678\342\232\240\357\270\217Q");
	CHECK_STR(row(0), "12345678\342\232\240\357\270\217");
	CHECK(tlinewrapped(0));
	CHECK_STR(row(1), "Q");
	CHECK(widecellsok());
}

TEST(c_06b6c5c_widening_without_autowrap_stays_on_row)
{
	reset(10, 3);
	feed("\033[?7l123456789\342\232\240\357\270\217");
	CHECK_STR(row(0), "12345678\342\232\240\357\270\217");
	CHECK_STR(row(1), "");
	CHECK_INT(term.c.y, 0);
	CHECK(widecellsok());
}

TEST(c_06b6c5c_zero_width_without_cell_is_dropped)
{
	reset(20, 3);
	feed("\314\201a");
	CHECK_STR(row(0), "a");
	CHECK_INT(term.c.x, 1);

	/* the cursor moved away from the cell printed last */
	reset(20, 3);
	feed("e\033[5G\314\201");
	CHECK_INT(cell(0, 0)->u, 'e');
	CHECK_INT(cell(4, 0)->u, ' ');
	CHECK_INT(term.c.x, 4);

	/* the cell was overwritten since */
	reset(20, 3);
	feed("e\033[2J\033[1;2H\314\201");
	CHECK_STR(row(0), "");
}

TEST(c_06b6c5c_rep_repeats_whole_cluster)
{
	reset(20, 3);
	feed("e\314\201\033[2b");
	CHECK_STR(row(0), "e\314\201e\314\201e\314\201");
	CHECK_INT(term.c.x, 3);

	reset(20, 3);
	feed("\360\237\221\215\360\237\217\275\033[1b");
	CHECK_STR(row(0), "\360\237\221\215\360\237\217\275"
	                  "\360\237\221\215\360\237\217\275");
	CHECK_INT(term.c.x, 4);
	CHECK(widecellsok());
}

TEST(c_06b6c5c_copy_and_dump_keep_sequence)
{
	reset(20, 3);
	feed("\360\237\221\215\360\237\217\275 e\314\201");
	CHECK_STR(copy(0, 0, 19, 0, SEL_REGULAR),
	          "\360\237\221\215\360\237\217\275 e\314\201\n");

	reset(20, 3);
	feed("1\357\270\216 e\314\201\314\202");
	ioopen();
	feed("\033[1i");
	CHECK_STR(ioread(), "1\357\270\216 e\314\201\314\202\n");
}

TEST(c_06b6c5c_cluster_length_is_bounded)
{
	const Rune *cp;
	int i;

	reset(20, 3);
	feed("e");
	for (i = 0; i < 3 * CLUSTER_LEN; i++)
		feed("\314\201");
	feed("x");
	CHECK_INT(clusterget(cell(0, 0)->u, &cp), CLUSTER_LEN);
	CHECK_INT(cell(1, 0)->u, 'x');
}

TEST(c_06b6c5c_full_cluster_table_is_swept)
{
	char buf[32], *p;
	const Rune *cp;
	int a, b, c, n = 0;

	reset(20, 3);
	/* stays on screen: must survive the sweeps unchanged */
	feed("\033[2;1Hk\314\202\314\203\033[1;1H");
	for (a = 0; a < 5; a++) {
		for (b = 0x300; b < 0x370; b++) {
			for (c = 0x300; c < 0x370; c++, n++) {
				p = buf;
				*p++ = '\r';
				*p++ = 'a' + a;
				p += utf8encode(b, p);
				p += utf8encode(c, p);
				feedn(buf, p - buf);
			}
		}
	}
	CHECK(n > CLUSTER_MAX);
	CHECK(nclusters <= CLUSTER_MAX);
	/* the cluster printed last is complete: the table had room for it */
	if (clusterget(cell(0, 0)->u, &cp) == 3) {
		CHECK_INT(cp[0], 'e');
		CHECK_INT(cp[2], 0x36f);
	} else {
		T_FAIL("the cluster printed last is cut short");
	}
	CHECK_STR(row(1), "k\314\202\314\203");
}

/* e873ece repaint blinking text when activity shows it */
TEST(c_e873ece_blink_in_last_row_and_column_is_seen)
{
	reset(10, 3);
	CHECK(!tattrset(ATTR_BLINK));
	feed("\033[3;10H\033[5mX");
	CHECK(cell(9, 2)->mode & ATTR_BLINK);
	CHECK(tattrset(ATTR_BLINK));
	memset(term.dirty, 0, term.row * sizeof(*term.dirty));
	tsetdirtattr(ATTR_BLINK);
	CHECK(term.dirty[2]);
	CHECK(!term.dirty[0]);

	/* last column of another row, last row in another column */
	reset(10, 3);
	feed("\033[1;10H\033[5mX");
	CHECK(tattrset(ATTR_BLINK));
	reset(10, 3);
	feed("\033[3;1H\033[5mX");
	CHECK(tattrset(ATTR_BLINK));
	memset(term.dirty, 0, term.row * sizeof(*term.dirty));
	tsetdirtattr(ATTR_BLINK);
	CHECK(term.dirty[2]);
}

/* f56b50b clamp CSI arguments to -65535..65535 */
TEST(c_f56b50b_csi_arguments_are_clamped)
{
	reset(20, 5);
	feed("\033[99999999999999999999;2147483648H");
	CHECK_INT(csiescseq.arg[0], 65535);
	CHECK_INT(csiescseq.arg[1], 65535);
	CHECK_INT(term.c.x, 19);
	CHECK_INT(term.c.y, 4);
	feed("\033[-99999999999999999999d");
	CHECK_INT(csiescseq.arg[0], -65535);
}

TEST(c_f56b50b_huge_arguments_do_not_overflow)
{
	/* signed overflow in cursor arithmetic is caught by the sanitizer */
	static const char *seq[] = {
		"\033[2147483647A", "\033[2147483647B", "\033[2147483647C",
		"\033[2147483647D", "\033[2147483647E", "\033[2147483647F",
		"\033[2147483647G", "\033[2147483647d", "\033[2147483647e",
		"\033[2147483647a", "\033[2147483647`", "\033[2147483647I",
		"\033[2147483647Z", "\033[2147483647@", "\033[2147483647P",
		"\033[2147483647L", "\033[2147483647M", "\033[2147483647X",
		"\033[2147483647S", "\033[2147483647T",
		"\033[2147483647;2147483647r", "\033[2147483647;2147483647H",
		"\033[2147483647;2147483647f", "\033[2147483647J",
		"\033[2147483647K", "\033[2147483647m", "\033[2147483647n",
		"\033[2147483647 q", "\033[2147483647g", "\033[?2147483647h",
		"\033[2147483647h", "\033[2147483647c", "\033[2147483647i",
	};
	size_t i;

	for (i = 0; i < LEN(seq); i++) {
		reset(20, 5);
		feed("\033[3;10Habc");
		feed(seq[i]);
		CHECK(BETWEEN(term.c.x, 0, term.col - 1));
		CHECK(BETWEEN(term.c.y, 0, term.row - 1));
		CHECK(BETWEEN(term.top, 0, term.row - 1));
		CHECK(BETWEEN(term.bot, term.top, term.row - 1));
		feed("\033[H\033[2Jok");
		CHECK_STR(row(0), "ok");
	}
	/* REP is bounded by the argument limit */
	reset(20, 5);
	feed("x\033[2147483647b");
	CHECK_STR(row(3), "xxxxxxxxxxxxxxxxxxxx");
	CHECK_STR(row(4), "xxxxxxxxxxxxxxxx"); /* 65536 cells in all */
}

/* b478d93 tdefcolor: check the argument count before reading the color type */
TEST(c_b478d93_sgr_38_without_arguments)
{
	int i;

	/* arguments of an earlier sequence are still in the buffer */
	reset(20, 5);
	feed("\033[1;5;196m\033[0m");
	feed("\033[38mA");
	CHECK_INT(cell(0, 0)->fg, defaultfg);
	feed("\033[1;5;196m\033[0m");
	feed("\033[48mB");
	CHECK_INT(cell(1, 0)->bg, defaultbg);
	feed("\033[1;2;10;20;30m\033[0m");
	feed("\033[38mC");
	CHECK_INT(cell(2, 0)->fg, defaultfg);
	feed("\033[1;5;196m\033[0m");
	feed("\033[58mD");
	CHECK_INT(cell(3, 0)->fg, defaultfg);
	CHECK_INT(cell(3, 0)->mode, 0);
	CHECK_STR(row(0), "ABCD");

	/* as the last argument the buffer has room for */
	feed("\033[");
	for (i = 1; i < ESC_ARG_SIZ; i++)
		feed("0;");
	feed("38mE");
	CHECK_INT(csiescseq.narg, ESC_ARG_SIZ);
	CHECK_INT(cell(4, 0)->fg, defaultfg);
	CHECK_INT(cell(4, 0)->mode, 0);
}

/* 4511953 DECSCUSR 0 and RIS reset the cursor to the configured style */
TEST(c_4511953_decscusr_0_and_ris_reset_cursor_style)
{
	reset(20, 5);
	feed("\033[4 q");
	feed("\033[0 q");
	CHECK_INT(rec.ncursor, 2);
	CHECK_INT(rec.cursor[1], 0);
	feed("\033[ q");
	CHECK_INT(rec.ncursor, 3);
	CHECK_INT(rec.cursor[2], 0);

	reset(20, 5);
	feed("\033[6 q");
	feed("\033c");
	CHECK_INT(rec.ncursor, 2);
	CHECK_INT(rec.cursor[1], 0);
}
