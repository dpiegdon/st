/* See LICENSE file for copyright and license details. */
/*
 * Colors and character attributes (SGR), 24 bit color in particular.
 */

#define RGB(r, g, b) TRUECOLOR(r, g, b)

/* print one character with the given SGR arguments on a fresh screen */
static Glyph *
sgr(const char *args)
{
	char buf[256];

	reset(20, 3);
	snprintf(buf, sizeof(buf), "\033[%smX", args);
	feed(buf);
	return cell(0, 0);
}

TEST(color_basic_and_bright)
{
	Glyph *g;

	g = sgr("31;42");
	CHECK_INT(g->fg, 1);
	CHECK_INT(g->bg, 2);
	g = sgr("97;100");
	CHECK_INT(g->fg, 15);
	CHECK_INT(g->bg, 8);
	g = sgr("31;42;39;49");
	CHECK_INT(g->fg, defaultfg);
	CHECK_INT(g->bg, defaultbg);
	g = sgr("31;42;0");
	CHECK_INT(g->fg, defaultfg);
	CHECK_INT(g->bg, defaultbg);
	g = sgr("31;42;");
	CHECK_INT(g->fg, defaultfg);
}

TEST(color_256)
{
	Glyph *g;

	g = sgr("38;5;200;48;5;17");
	CHECK_INT(g->fg, 200);
	CHECK_INT(g->bg, 17);
	g = sgr("38;5;0");
	CHECK_INT(g->fg, 0);
	g = sgr("38;5;255");
	CHECK_INT(g->fg, 255);
	/* out of range: unchanged */
	g = sgr("38;5;256");
	CHECK_INT(g->fg, defaultfg);
}

TEST(color_24bit_semicolons)
{
	Glyph *g;

	g = sgr("38;2;255;128;1");
	CHECK_INT(g->fg, RGB(255, 128, 1));
	CHECK_INT(g->bg, defaultbg);
	CHECK(IS_TRUECOL(g->fg));
	CHECK_INT(g->mode, 0);
	g = sgr("48;2;10;20;30");
	CHECK_INT(g->bg, RGB(10, 20, 30));
	CHECK_INT(g->fg, defaultfg);
	g = sgr("38;2;0;0;0;48;2;255;255;255");
	CHECK_INT(g->fg, RGB(0, 0, 0));
	CHECK_INT(g->bg, RGB(255, 255, 255));
	/* black is a color of its own, not palette entry 0 */
	CHECK(g->fg != 0);
}

TEST(color_24bit_between_other_attributes)
{
	Glyph *g;

	g = sgr("1;38;2;1;2;3;48;2;4;5;6;4");
	CHECK_INT(g->fg, RGB(1, 2, 3));
	CHECK_INT(g->bg, RGB(4, 5, 6));
	CHECK_INT(g->mode, ATTR_BOLD | ATTR_UNDERLINE);
}

TEST(color_24bit_colons)
{
	Glyph *g;

	/* without color space, as most programs that use colons send it */
	g = sgr("38:2:255:128:1");
	CHECK_INT(g->fg, RGB(255, 128, 1));
	CHECK_INT(g->mode, 0);
	g = sgr("48:2:10:20:30");
	CHECK_INT(g->bg, RGB(10, 20, 30));
	CHECK_INT(g->mode, 0);
	g = sgr("38:5:200");
	CHECK_INT(g->fg, 200);
	g = sgr("48:5:17");
	CHECK_INT(g->bg, 17);
}

TEST(color_24bit_colons_with_color_space)
{
	Glyph *g;

	/* ITU T.416: 38:2:<color space>:r:g:b, the color space may be empty */
	g = sgr("38:2::255:128:1");
	CHECK_INT(g->fg, RGB(255, 128, 1));
	CHECK_INT(g->mode, 0);
	g = sgr("48:2::10:20:30");
	CHECK_INT(g->bg, RGB(10, 20, 30));
	CHECK_INT(g->mode, 0);
	g = sgr("38:2:0:9:8:7");
	CHECK_INT(g->fg, RGB(9, 8, 7));
	CHECK_INT(g->mode, 0);
	/* tolerance parameters behind the color are no attributes */
	g = sgr("38:2::9:8:7:0:1");
	CHECK_INT(g->fg, RGB(9, 8, 7));
	CHECK_INT(g->mode, 0);
	g = sgr("38:2::1:2:3;48:2::4:5:6");
	CHECK_INT(g->fg, RGB(1, 2, 3));
	CHECK_INT(g->bg, RGB(4, 5, 6));
	CHECK_INT(g->mode, 0);
}

TEST(color_colons_and_semicolons_mixed)
{
	Glyph *g;

	g = sgr("38:2:1:2:3;1");
	CHECK_INT(g->fg, RGB(1, 2, 3));
	CHECK_INT(g->mode, ATTR_BOLD);
	g = sgr("1;38:2::1:2:3;4");
	CHECK_INT(g->fg, RGB(1, 2, 3));
	CHECK_INT(g->mode, ATTR_BOLD | ATTR_UNDERLINE);
	g = sgr("3;48:5:99;38:2:7:8:9;9");
	CHECK_INT(g->bg, 99);
	CHECK_INT(g->fg, RGB(7, 8, 9));
	CHECK_INT(g->mode, ATTR_ITALIC | ATTR_STRUCK);
	g = sgr("0;38:5:1;1");
	CHECK_INT(g->fg, 1);
	CHECK_INT(g->mode, ATTR_BOLD);
	CHECK_STR(row(0), "X");
}

TEST(color_bad_values_change_nothing)
{
	Glyph *g;

	g = sgr("38;2;256;0;0");
	CHECK_INT(g->fg, defaultfg);
	CHECK_INT(g->mode, 0);
	g = sgr("38:2::0:256:0");
	CHECK_INT(g->fg, defaultfg);
	CHECK_INT(g->mode, 0);
	g = sgr("38:2:0:0:300");
	CHECK_INT(g->fg, defaultfg);
	CHECK_INT(g->mode, 0);
	g = sgr("38:5:256");
	CHECK_INT(g->fg, defaultfg);
	g = sgr("38;3;1;2;3");
	CHECK_INT(g->fg, defaultfg);
	/* what follows a bad color still counts */
	g = sgr("38;2;256;0;0;1");
	CHECK_INT(g->mode, ATTR_BOLD);
	g = sgr("38:2::256:0:0;1");
	CHECK_INT(g->mode, ATTR_BOLD);
}

TEST(color_incomplete_is_no_attribute)
{
	Glyph *g;

	/* r;g of a color cut short are not faint, bold, ... */
	g = sgr("38;2;1;2");
	CHECK_INT(g->fg, defaultfg);
	CHECK_INT(g->mode, 0);
	g = sgr("48;2;1");
	CHECK_INT(g->bg, defaultbg);
	CHECK_INT(g->mode, 0);
	g = sgr("38;5");
	CHECK_INT(g->fg, defaultfg);
	CHECK_INT(g->mode, 0);
	g = sgr("38;2");
	CHECK_INT(g->mode, 0);
	g = sgr("38:2:1:2");
	CHECK_INT(g->fg, defaultfg);
	CHECK_INT(g->mode, 0);
	g = sgr("38:2");
	CHECK_INT(g->mode, 0);
	g = sgr("38:5");
	CHECK_INT(g->mode, 0);
	/* the colon form ends at the semicolon */
	g = sgr("38:2:1:2;1");
	CHECK_INT(g->fg, defaultfg);
	CHECK_INT(g->mode, ATTR_BOLD);
}

TEST(color_underline_color_is_eaten)
{
	Glyph *g;

	/* not supported: must leave no trace */
	g = sgr("4;58;2;255;0;0");
	CHECK_INT(g->mode, ATTR_UNDERLINE);
	CHECK_INT(g->fg, defaultfg);
	g = sgr("4;58;5;9");
	CHECK_INT(g->mode, ATTR_UNDERLINE);
	g = sgr("4;58:2::255:0:0");
	CHECK_INT(g->mode, ATTR_UNDERLINE);
	CHECK_INT(g->fg, defaultfg);
	g = sgr("58:2::1:2:3;31");
	CHECK_INT(g->mode, 0);
	CHECK_INT(g->fg, 1);
	g = sgr("58:5:9;3");
	CHECK_INT(g->mode, ATTR_ITALIC);
	g = sgr("4;59");
	CHECK_INT(g->mode, ATTR_UNDERLINE);
}

TEST(color_underline_style_subparameter)
{
	Glyph *g;

	/* 4:3 is a curly underline, not underline and italic */
	g = sgr("4:3");
	CHECK_INT(g->mode, ATTR_UNDERLINE);
	g = sgr("4:1;1");
	CHECK_INT(g->mode, ATTR_UNDERLINE | ATTR_BOLD);
	g = sgr("4;4:0");
	CHECK_INT(g->mode, 0);
	g = sgr("4:0");
	CHECK_INT(g->mode, 0);
	/* sub-parameters of other attributes are not attributes either */
	g = sgr("1:2:3:4");
	CHECK_INT(g->mode, ATTR_BOLD);
}

TEST(color_survives_attribute_changes_and_erase)
{
	reset(20, 3);
	feed("\033[38;2;10;20;30;48;2;40;50;60mA\033[1mB\033[22mC\033[K");
	CHECK_INT(cell(0, 0)->fg, RGB(10, 20, 30));
	CHECK_INT(cell(1, 0)->fg, RGB(10, 20, 30));
	CHECK_INT(cell(1, 0)->mode, ATTR_BOLD);
	CHECK_INT(cell(2, 0)->bg, RGB(40, 50, 60));
	/* erased cells take the background (bce) */
	CHECK_INT(cell(10, 0)->bg, RGB(40, 50, 60));
	feed("\033[0mD");
	CHECK_INT(cell(3, 0)->fg, defaultfg);
	CHECK_INT(cell(3, 0)->bg, defaultbg);
}

TEST(color_saved_with_cursor)
{
	reset(20, 3);
	feed("\033[38;2;1;2;3m\0337\033[0;31mA\0338B");
	CHECK_INT(cell(0, 0)->u, 'B');
	CHECK_INT(cell(0, 0)->fg, RGB(1, 2, 3));
	feed("\033[31mC\0338D");
	CHECK_INT(cell(0, 0)->u, 'D');
	CHECK_INT(cell(0, 0)->fg, RGB(1, 2, 3));
}

TEST(color_colon_in_other_sequences)
{
	/* colons separate arguments of other sequences as before */
	reset(20, 5);
	feed("\033[3:5HX");
	CHECK_INT(cell(4, 2)->u, 'X');
	feed("\033[2;4HY");
	CHECK_INT(cell(3, 1)->u, 'Y');
}

TEST(color_24bit_is_announced_to_programs)
{
	reset(20, 3);
	/* what programs look at that do not know the terminal by name */
	CHECK_STR(shell("printf '%s' \"$COLORTERM\""), "truecolor");
}
