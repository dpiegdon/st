/* See LICENSE file for copyright and license details. */
/*
 * Tests of the terminal itself (st.c): escape sequence parser, screen,
 * selection, tty output. st.c is included, so its static functions and
 * state are in reach; the window system side (win.h) is replaced by stubs
 * that record what the terminal asked for. No X server is needed.
 */
#include <fcntl.h>
#include <locale.h>
#include <time.h>
#include <unistd.h>

/* lets a test hold st up where it closes a file, see t_close() */
static int t_close(int);
#define close(fd) t_close(fd)
#include "st.c"
#undef close
#include "t.h"

static pid_t t_closeslow;       /* the process whose close() takes long */

static int
t_close(int fd)
{
	struct timespec ts = { 0, 300 * 1000 * 1000 };

	if (t_closeslow && t_closeslow == getpid())
		while (nanosleep(&ts, &ts) < 0 && errno == EINTR)
			;
	return close(fd);
}

/* what config.h provides for st.c */
char *utmp = NULL;
char *scroll = NULL;
char *stty_args = "stty raw pass8 nl -echo -iexten -cstopb 38400";
char *vtiden = "\033[?6c";
wchar_t *worddelimiters = L" ";
int allowaltscreen = 1;
int allowwindowops = 0;
char *termname = "st-256color";
unsigned int tabspaces = 8;
unsigned int defaultfg = 258;
unsigned int defaultbg = 259;
unsigned int defaultcs = 256;
char *iso14755_cmd = "true";

/* win.h stubs, recording */
static struct {
	int bell;
	int cursor[16], ncursor;        /* arguments of xsetcursor */
	char title[8192], icontitle[8192];
	int ntitle, nicontitle;
	char *sel;                      /* last xsetsel */
	int clipcopy;
	int clusterchanged;
	int modeset, modeclear;         /* win mode bits set and cleared */
	int drawn[512], ndrawn;         /* rows given to xdrawline */
	int cursorx, cursory, ncursordraw;
} rec;

void xbell(void) { rec.bell++; }
void xclipcopy(void) { rec.clipcopy++; }
void xclusterchanged(unsigned int i) { rec.clusterchanged++; }
void xfinishdraw(void) { }
void xloadcols(void) { }
int xstartdraw(void) { return 1; }
void xximspot(int x, int y) { }
void xsetpointermotion(int set) { }

void
xdrawcursor(int cx, int cy, Glyph g, int ox, int oy, Glyph og)
{
	rec.cursorx = cx;
	rec.cursory = cy;
	rec.ncursordraw++;
}

void
xdrawline(Line line, int x1, int y, int x2)
{
	if (rec.ndrawn < (int)LEN(rec.drawn))
		rec.drawn[rec.ndrawn++] = y;
}

int
xsetcolorname(int x, const char *name)
{
	return !BETWEEN(x, 0, 259);
}

int
xgetcolor(int x, unsigned char *r, unsigned char *g, unsigned char *b)
{
	if (!BETWEEN(x, 0, 259))
		return 1;
	*r = x & 0xff;
	*g = 0x80;
	*b = 0x40;
	return 0;
}

void
xseticontitle(char *p)
{
	rec.nicontitle++;
	snprintf(rec.icontitle, sizeof(rec.icontitle), "%s", p ? p : "(null)");
}

void
xsettitle(char *p)
{
	rec.ntitle++;
	snprintf(rec.title, sizeof(rec.title), "%s", p ? p : "(null)");
}

int
xsetcursor(int cursor)
{
	if (rec.ncursor < (int)LEN(rec.cursor))
		rec.cursor[rec.ncursor++] = cursor;
	return !BETWEEN(cursor, 0, 8);
}

void
xsetmode(int set, unsigned int flags)
{
	if (set)
		rec.modeset |= flags;
	else
		rec.modeclear |= flags;
}

void
xsetsel(char *str)
{
	free(rec.sel);
	rec.sel = str;
}

/* helpers */
static int ttyrd = -1;  /* read end of what the terminal writes to the tty */
static int iofd0;       /* where media copy prints when st starts */

/* everything the terminal wrote to the tty since the last call */
static const char *
ttyout(void)
{
	static char buf[65536];
	ssize_t n, len = 0;

	while ((n = read(ttyrd, buf + len, sizeof(buf) - 1 - len)) > 0)
		len += n;
	buf[len] = '\0';
	return buf;
}

/*
 * Start the shell script as the program of the terminal (ttynew), as st
 * does on startup, and return what it wrote to the tty up to the mark it
 * prints at its end.
 */
static const char *
shell(const char *script)
{
	static char buf[65536];
	char cmd[4096], *args[] = { "/bin/sh", "-c", cmd, NULL };
	size_t len = 0;
	ssize_t n;
	int saved = cmdfd, tries = 0;
	struct timespec ts = { 0, 10 * 1000 * 1000 };
	char *end;

	/* the script waits: st leaves when its child does */
	snprintf(cmd, sizeof(cmd), "%s\nprintf '<END>'; read x", script);
	ttynew(NULL, "/bin/sh", NULL, args);
	fcntl(cmdfd, F_SETFL, O_NONBLOCK);
	buf[0] = '\0';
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
	if ((end = strstr(buf, "<END>")))
		*end = '\0';
	else
		snprintf(buf, sizeof(buf), "(the script did not finish)");
	return buf;
}

/* a fresh terminal of the given size, all recorded state forgotten */
static void
reset(int col, int row)
{
	int p[2];

	if (ttyrd == -1) {
		if (pipe(p) < 0)
			die("pipe: %s\n", strerror(errno));
		ttyrd = p[0];
		cmdfd = p[1];
		fcntl(ttyrd, F_SETFL, O_NONBLOCK);
	}
	ttyout();
	free(rec.sel);
	memset(&rec, 0, sizeof(rec));
	if (iofd != iofd0 && iofd > 2)
		close(iofd);
	iofd = iofd0;
	gc.x = -1;
	memset(&csiescseq, 0, sizeof(csiescseq));
	tnew(col, row);
	selinit();
}

static void
feedn(const char *s, size_t n)
{
	twrite(s, n, 0);
}

static void
feed(const char *s)
{
	feedn(s, strlen(s));
}

/* text of cells x1..x2 of row y: clusters expanded, wide dummies skipped */
static const char *
cells(int y, int x1, int x2)
{
	static char buf[4][16384];
	static int cur;
	char *p = buf[cur = (cur + 1) % 4];
	const Rune *cp;
	const Glyph *g;
	int x, i, n;

	for (x = x1; x <= x2 && x < term.col; x++) {
		g = &term.line[y][x];
		if (g->mode & ATTR_WDUMMY)
			continue;
		if ((n = clusterget(g->u, &cp))) {
			for (i = 0; i < n; i++)
				p += utf8encode(cp[i], p);
		} else {
			p += utf8encode(g->u, p);
		}
	}
	*p = '\0';
	return buf[cur];
}

/* text of row y without trailing blanks */
static const char *
row(int y)
{
	char *s = (char *)cells(y, 0, term.col - 1);
	size_t n = strlen(s);

	while (n > 0 && s[n-1] == ' ')
		s[--n] = '\0';
	return s;
}

static Glyph *
cell(int x, int y)
{
	return &term.line[y][x];
}

/* select from one cell to another like the mouse does */
static void
mark(int x1, int y1, int x2, int y2, int type)
{
	selstart(x1, y1, 0);
	selextend(x2, y2, type, 0);
	selextend(x2, y2, type, 1);
}

/* ... and copy */
static const char *
copy(int x1, int y1, int x2, int y2, int type)
{
	static char buf[16384];
	char *s;

	mark(x1, y1, x2, y2, type);
	s = getsel();
	snprintf(buf, sizeof(buf), "%s", s ? s : "(null)");
	free(s);
	return buf;
}

/* every wide cell has its dummy, every dummy its wide cell */
static int
widecellsok(void)
{
	int x, y;

	for (y = 0; y < term.row; y++) {
		for (x = 0; x < term.col; x++) {
			if ((cell(x, y)->mode & ATTR_WIDE) && (x + 1 >= term.col ||
			    cell(x + 1, y)->mode != ATTR_WDUMMY))
				return 0;
			if ((cell(x, y)->mode & ATTR_WDUMMY) && (x == 0 ||
			    !(cell(x - 1, y)->mode & ATTR_WIDE)))
				return 0;
		}
	}
	return 1;
}

#include "t_commits.c"
#include "t_color.c"
#include "t_basic.c"
#include "t_tty.c"

int
main(int argc, char *argv[])
{
	int fd;

	/* the terminal reports bad sequences on stderr: keep them in a log */
	if (argc > 2 && (fd = open(argv[2], O_WRONLY|O_CREAT|O_TRUNC, 0666)) >= 0)
		dup2(fd, 2);
	if (!setlocale(LC_CTYPE, "C.UTF-8") && !setlocale(LC_CTYPE, "en_US.UTF-8")
	    && !setlocale(LC_CTYPE, ""))
		die("no UTF-8 locale\n");
	iofd0 = iofd;
	return t_main(argc, argv);
}
