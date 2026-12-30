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
/* scrolling */
/* erasing, inserting, deleting */
/* wide characters */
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
/* reports */
/* string sequences */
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

/* UTF-8 */
/* selection */
/* resize */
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
/* the program of the terminal */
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
