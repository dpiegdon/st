/* See LICENSE file for copyright and license details. */
/*
 * Throughput of the terminal without a window: the files named are fed
 * to st.c as the output of a program would be. See bench.sh.
 */
#include <sys/stat.h>
#include <fcntl.h>
#include <locale.h>
#include <time.h>

#include "st.c"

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

/* win.h: no window */
void xbell(void) { }
void xclipcopy(void) { }
void xclusterchanged(unsigned int i) { }
void xdrawcursor(int cx, int cy, Glyph g, int ox, int oy, Glyph og) { }
void xdrawline(Line line, int x1, int y, int x2) { }
void xfinishdraw(void) { }
void xloadcols(void) { }
int xsetcolorname(int x, const char *name) { return 0; }
int xgetcolor(int x, unsigned char *r, unsigned char *g, unsigned char *b)
{ *r = *g = *b = 0; return 0; }
void xseticontitle(char *p) { }
void xsettitle(char *p) { }
int xsetcursor(int cursor) { return 0; }
void xsetmode(int set, unsigned int flags) { }
void xsetpointermotion(int set) { }
void xsetsel(char *str) { free(str); }
int xstartdraw(void) { return 1; }
void xximspot(int x, int y) { }

static double
now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* as ttyread does: pieces of BUFSIZ, what is incomplete comes again */
static void
feed(const char *data, size_t len)
{
	size_t ofs = 0, n;
	int w;

	while (ofs < len) {
		n = MIN(len - ofs, BUFSIZ);
		w = twrite(data + ofs, n, 0);
		ofs += w > 0 ? w : n;
	}
}

int
main(int argc, char *argv[])
{
	static char *data;
	struct stat st;
	double t, best;
	ssize_t r;
	size_t len;
	int i, fd, rep, round;

	setlocale(LC_CTYPE, "");
	/* answers to requests go nowhere */
	cmdfd = open("/dev/null", O_WRONLY);
	for (i = 1; i < argc; i++) {
		if ((fd = open(argv[i], O_RDONLY)) < 0 || fstat(fd, &st) < 0)
			die("%s: %s\n", argv[i], strerror(errno));
		data = xmalloc(st.st_size);
		for (len = 0; (r = read(fd, data + len, st.st_size - len)) > 0;)
			len += r;
		close(fd);
		for (best = 0, round = 0; round < 5; round++) {
			tnew(80, 24);
			feed(data, len);        /* warm up, fill the tables */
			t = now();
			for (rep = 0; now() - t < 0.3; rep++)
				feed(data, len);
			t = (now() - t) / rep;
			if (round == 0 || t < best)
				best = t;
		}
		printf("%-8s %7.1f MB/s\n",
		       strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i],
		       len / best / 1e6);
		free(data);
	}
	return 0;
}
