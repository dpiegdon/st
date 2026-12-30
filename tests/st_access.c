
/*
 * Appended to a copy of st.c for x_test: lets the tests reach the state
 * of the terminal that st.c keeps static.
 */
void
test_setcmdfd(int fd)
{
	cmdfd = fd;
}

void
test_feed(const char *s)
{
	twrite(s, strlen(s), 0);
}

Line
test_line(int y)
{
	return term.line[y];
}

void
test_draw(void)
{
	redraw();
}

int
test_cols(void)
{
	return term.col;
}

int
test_rows(void)
{
	return term.row;
}

int
test_cursorx(void)
{
	return term.c.x;
}
