/* See LICENSE file for copyright and license details. */
/*
 * Tests of the whole program: the st binary runs in a window of this
 * test, as it would in tabbed (-w), with a shell script as its program.
 * The script sees what a program in the terminal sees and leaves its
 * findings in files of $D; the test types, resizes, closes and looks at
 * the pixels. They need an X server, see Makefile.
 */
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#include "t.h"

#define BG      0x000000  /* defaultbg of config.def.h */
#define TIMEOUT 5000      /* ms to wait for anything */

static Display *dpy;
static Window parent, win;
static pid_t pid = -1;
static char *stbin;
static char dir[64];      /* $D of the running script */
static int cw, ch, border;

static void
msleep(int ms)
{
	struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };

	nanosleep(&ts, NULL);
}

/* content of a file of $D, "" if there is none */
static const char *
file(const char *name)
{
	static char buf[4][65536];
	static int n;
	char path[128], *b = buf[n++ % 4];
	ssize_t len = 0, r;
	int fd;

	snprintf(path, sizeof(path), "%s/%s", dir, name);
	if ((fd = open(path, O_RDONLY)) >= 0) {
		while ((r = read(fd, b + len, sizeof(buf[0]) - 1 - len)) > 0)
			len += r;
		close(fd);
	}
	b[len] = '\0';
	return b;
}

/* wait for the script to write the file; it writes them in one go */
static const char *
waitfile(const char *name)
{
	int t;

	for (t = 0; t < TIMEOUT && !file(name)[0]; t += 10)
		msleep(10);
	return file(name);
}

static Window
child(void)
{
	Window root, par, *kids = NULL, w = None;
	unsigned int n = 0;

	if (XQueryTree(dpy, parent, &root, &par, &kids, &n) && n > 0)
		w = kids[0];
	if (kids)
		XFree(kids);
	return w;
}

/*
 * Start st with the options (NULL terminated) and the script, wait for
 * its window. Returns 0 if there is none.
 */
static int
start(const char *script, char *const opts[])
{
	static int nth;
	char id[32], *argv[32];
	XWindowAttributes wa;
	XSizeHints *sh;
	long supplied;
	int i = 0, t, ok = 0;

	snprintf(dir, sizeof(dir), "/tmp/st-e2e-%d-%d", (int)getpid(), nth++);
	mkdir(dir, 0700);
	setenv("D", dir, 1);

	parent = XCreateSimpleWindow(dpy, DefaultRootWindow(dpy), 0, 0,
			1200, 900, 0, 0, 0);
	XMapWindow(dpy, parent);
	XSync(dpy, False);
	snprintf(id, sizeof(id), "%lu", parent);

	argv[i++] = stbin;
	argv[i++] = "-w";
	argv[i++] = id;
	for (; opts && *opts && i < 24; opts++)
		argv[i++] = *opts;
	argv[i++] = "-e";
	argv[i++] = "/bin/sh";
	argv[i++] = "-c";
	argv[i++] = (char *)script;
	argv[i] = NULL;

	switch (pid = fork()) {
	case -1:
		return 0;
	case 0:
		close(ConnectionNumber(dpy));
		execv(stbin, argv);
		_exit(127);
	}
	win = None;
	for (t = 0; t < TIMEOUT && !ok; t += 10) {
		msleep(10);
		if ((win = child()) != None &&
		    XGetWindowAttributes(dpy, win, &wa))
			ok = wa.map_state == IsViewable;
	}
	if (!ok)
		return 0;
	/* st tells the window manager the size of its cells */
	sh = XAllocSizeHints();
	if (XGetWMNormalHints(dpy, win, sh, &supplied)) {
		cw = sh->width_inc;
		ch = sh->height_inc;
		border = sh->base_width / 2;
	}
	XFree(sh);
	return cw > 0 && ch > 0;
}

/* exit status of st, -1 if it does not leave */
static int
waitexit(void)
{
	int status = 0, t;

	if (pid < 0)
		return -1;
	for (t = 0; t < TIMEOUT; t += 10) {
		if (waitpid(pid, &status, WNOHANG) == pid) {
			pid = -1;
			return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
		}
		msleep(10);
	}
	return -1;
}

/* the window manager closes the window */
static void
closewin(void)
{
	XEvent e = { 0 };

	e.xclient.type = ClientMessage;
	e.xclient.window = win;
	e.xclient.message_type = XInternAtom(dpy, "WM_PROTOCOLS", False);
	e.xclient.format = 32;
	e.xclient.data.l[0] = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
	XSendEvent(dpy, win, False, NoEventMask, &e);
	XFlush(dpy);
}

/* end st, whatever state the test left it in */
static void
stop(void)
{
	char cmd[128];

	if (pid >= 0) {
		closewin();
		if (waitexit() < 0 && pid >= 0) {
			kill(pid, SIGKILL);
			waitpid(pid, NULL, 0);
			pid = -1;
		}
	}
	XDestroyWindow(dpy, parent);
	XSync(dpy, False);
	snprintf(cmd, sizeof(cmd), "rm -rf %s", dir);
	if (system(cmd)) {}
}

/* color of a pixel of the cell, as 0xRRGGBB */
static unsigned long
pixel(int col, int row, int dx, int dy)
{
	XImage *img;
	unsigned long p;

	img = XGetImage(dpy, win, border + col * cw + dx,
			border + row * ch + dy, 1, 1, AllPlanes, ZPixmap);
	if (!img)
		return ~0UL;
	p = XGetPixel(img, 0, 0) & 0xffffff;
	XDestroyImage(img);
	return p;
}

/* wait for the cell to have the color */
static unsigned long
waitpixel(int col, int row, unsigned long want)
{
	unsigned long p = ~0UL;
	int t;

	for (t = 0; t < TIMEOUT && (p = pixel(col, row, 1, 1)) != want; t += 5)
		msleep(5);
	return p;
}

static void
type(KeySym sym, unsigned int state)
{
	XEvent e = { 0 };

	e.xkey.type = KeyPress;
	e.xkey.display = dpy;
	e.xkey.window = win;
	e.xkey.root = DefaultRootWindow(dpy);
	e.xkey.same_screen = True;
	e.xkey.keycode = XKeysymToKeycode(dpy, sym);
	e.xkey.state = state;
	XSendEvent(dpy, win, False, KeyPressMask, &e);
	XFlush(dpy);
}

/* what the script does to keep st alive until the window is closed */
#define WAIT "\nwhile :; do sleep 1; done"
/* the terminal as a program wants it that talks to it */
#define RAW "stty raw -echo\n"

TEST(e2e_program_runs_in_the_terminal)
{
	char want[32];

	if (!start("echo \"$TERM|$COLORTERM|$WINDOWID\" > $D/env.tmp\n"
	           "stty size > $D/size.tmp\n"
	           "mv $D/env.tmp $D/env; mv $D/size.tmp $D/size\n"
	           "printf '\\033[48;2;10;20;30m  \\033[0m \\033[41m \\033[0m'"
	           WAIT, NULL)) {
		T_FAIL("st did not start");
		stop();
		return;
	}
	snprintf(want, sizeof(want), "st-256color|truecolor|%lu\n", win);
	CHECK_STR(waitfile("env"), want);
	CHECK_STR(waitfile("size"), "24 80\n");
	/* what it prints is on the screen */
	CHECK_INT(waitpixel(0, 0, 0x0a141e), 0x0a141e);
	CHECK_INT(pixel(1, 0, cw - 1, ch - 1), 0x0a141e);
	CHECK_INT(pixel(2, 0, 1, 1), BG);
	CHECK_INT(pixel(3, 0, 1, 1), 0xcd0000);
	CHECK_INT(pixel(40, 12, 1, 1), BG);
	stop();
}

TEST(e2e_keys_reach_the_program_and_st_leaves_with_it)
{
	if (!XKeysymToKeycode(dpy, XK_h))
		SKIP("the keyboard has no key h");
	if (!start("echo ready > $D/ready\n"
	           "read line\n"
	           "echo \"$line\" > $D/line.tmp; mv $D/line.tmp $D/line\n"
	           "read x\n", NULL)) {
		T_FAIL("st did not start");
		stop();
		return;
	}
	waitfile("ready");
	type(XK_h, 0);
	type(XK_i, ShiftMask);
	type(XK_Return, 0);
	CHECK_STR(waitfile("line"), "hI\n");
	/* the program leaves: so does st, without complaint */
	type(XK_Return, 0);
	CHECK_INT(waitexit(), 0);
	stop();
}

TEST(e2e_failed_program_is_reported)
{
	if (!start("echo ready > $D/ready; read x; exit 3", NULL)) {
		T_FAIL("st did not start");
		stop();
		return;
	}
	waitfile("ready");
	type(XK_Return, 0);
	CHECK_INT(waitexit(), 1);
	stop();
}

TEST(e2e_closed_window_hangs_up_the_program)
{
	if (!start("trap 'echo hup > $D/hup; exit 0' HUP\n"
	           "echo ready > $D/ready" WAIT, NULL)) {
		T_FAIL("st did not start");
		stop();
		return;
	}
	waitfile("ready");
	closewin();
	CHECK_INT(waitexit(), 0);
	CHECK_STR(waitfile("hup"), "hup\n");
	stop();
}

/*
 * The program's output arrives in pieces of any size: a character or a
 * sequence cut by the end of a read is completed by the next one.
 */
TEST(e2e_output_in_pieces)
{
	if (!start(RAW
	           "printf '\\342'; sleep 0.1; printf '\\202'; sleep 0.1\n"
	           "printf '\\254\\033[48;2;1;2'; sleep 0.1\n"
	           "printf ';3m \\033'; sleep 0.1; printf '[0m\\033[6n'\n"
	           "dd bs=1 count=6 2>/dev/null > $D/pos.tmp\n"
	           "mv $D/pos.tmp $D/pos" WAIT, NULL)) {
		T_FAIL("st did not start");
		stop();
		return;
	}
	/* one character, one cell with a color, nothing else */
	CHECK_STR(waitfile("pos"), "\033[1;3R");
	CHECK_INT(waitpixel(1, 0, 0x010203), 0x010203);
	CHECK_INT(pixel(2, 0, 1, 1), BG);
	CHECK_INT(pixel(0, 1, 1, 1), BG);
	stop();
}

TEST(e2e_much_output_at_once)
{
	/*
	 * 900 kB of characters of 1 to 3 bytes and 1 or 2 columns in one
	 * stream, 16 groups of them to the row: the reads end at every
	 * offset of them. One that is lost, broken or taken for another
	 * moves the end of the text.
	 */
	if (!start(RAW
	           "c='\\344\\270\\255'; g=\"$c\"'\\342\\202\\254a\\303\\251'\n"
	           "l=$g$g$g$g$g$g$g$g$g$g\n"
	           "l=$l$l$l$l$l$l$l$l$l$l\n"
	           "i=0; while [ $i -lt 1000 ]; do printf \"$l\"; i=$((i+1)); done"
	           " > $D/flood\n"
	           "cat $D/flood; printf \"$c$c$c\\033[6n\"\n"
	           "dd bs=1 count=7 2>/dev/null > $D/pos.tmp\n"
	           "printf '\\033[44m \\033[0m'\n"
	           "mv $D/pos.tmp $D/pos" WAIT, NULL)) {
		T_FAIL("st did not start");
		stop();
		return;
	}
	CHECK_STR(waitfile("pos"), "\033[24;7R");
	CHECK_INT(waitpixel(6, 23, 0x0000ee), 0x0000ee);
	CHECK_INT(pixel(7, 23, 1, 1), BG);
	stop();
}

TEST(e2e_screen_follows_steady_output)
{
	unsigned long p, last = ~0UL;
	int t, changes = 0, red = 0, green = 0;

	/* output without a pause: st still draws now and then */
	if (!start("i=0; while :; do i=$((i+1))\n"
	           "printf '\\r\\033[4%dm \\033[0m%d' $((i / 300 % 2 + 1)) $i\n"
	           "done", NULL)) {
		T_FAIL("st did not start");
		stop();
		return;
	}
	waitpixel(0, 0, 0xcd0000);
	for (t = 0; t < 3000 && changes < 6; t += 5) {
		p = pixel(0, 0, 1, 1);
		red += p == 0xcd0000;
		green += p == 0x00cd00;
		if (p != last)
			changes++;
		last = p;
		msleep(5);
	}
	CHECK(red > 0);
	CHECK(green > 0);
	CHECK(changes >= 6);
	stop();
}

/* e873ece repaint blinking text when activity shows it */
TEST(c_e873ece_activity_shows_hidden_blinking_text)
{
	unsigned long p = 0;
	int t, shown = 0;

	if (!XKeysymToKeycode(dpy, XK_Shift_L))
		SKIP("the keyboard has no shift key");
	/* a blinking block: the color of its cell tells its phase */
	if (!start(RAW "printf '\\033[?25l\\033[5;38;2;200;100;50m"
	           "\\342\\226\\210\\033[0m'" WAIT, NULL)) {
		T_FAIL("st did not start");
		stop();
		return;
	}
	CHECK_INT(waitpixel(0, 0, 0xc86432), 0xc86432);
	/* it blinks */
	CHECK_INT(waitpixel(0, 0, BG), BG);
	CHECK_INT(waitpixel(0, 0, 0xc86432), 0xc86432);
	CHECK_INT(waitpixel(0, 0, BG), BG);
	/* a key that sends nothing is activity: the text is back at once */
	type(XK_Shift_L, 0);
	for (t = 0; t < 200; t += 5) {
		msleep(5);
		if ((p = pixel(0, 0, cw / 2, ch / 2)) == 0xc86432 && !shown)
			shown = t + 5;
	}
	CHECK(shown > 0);
	/* and stays for the usual time */
	CHECK_INT(p, 0xc86432);
	stop();
}

TEST(e2e_window_resize_reaches_the_program)
{
	if (!start("trap 'stty size > $D/size.tmp; mv $D/size.tmp $D/size' WINCH\n"
	           "echo ready > $D/ready" WAIT, NULL)) {
		T_FAIL("st did not start");
		stop();
		return;
	}
	waitfile("ready");
	XResizeWindow(dpy, win, 2 * border + 33 * cw + cw / 2,
			2 * border + 7 * ch + ch / 2);
	XFlush(dpy);
	CHECK_STR(waitfile("size"), "7 33\n");
	stop();
}

TEST(e2e_options)
{
	char out[128], *opts[] = { "-g", "20x5", "-t", "a title", "-n", "aname",
	                           "-c", "Aclass", "-o", out, "-a", "-i", NULL };
	XTextProperty prop;
	XClassHint cls;
	XSizeHints *sh;
	long supplied;
	FILE *f;
	char buf[64] = "";

	snprintf(out, sizeof(out), "/tmp/st-e2e-%d-out", (int)getpid());
	if (!start("stty size > $D/size.tmp; mv $D/size.tmp $D/size\n"
	           RAW "printf 'main\\033[?1049halt\\033[?1049l'\n"
	           "printf '\\033[1;1H\\033[6n'\n"
	           "dd bs=1 count=6 2>/dev/null > $D/pos.tmp\n"
	           "mv $D/pos.tmp $D/pos" WAIT, opts)) {
		T_FAIL("st did not start");
		stop();
		return;
	}
	/* -g */
	CHECK_STR(waitfile("size"), "5 20\n");
	waitfile("pos");
	/* -t, -n, -c */
	CHECK(XGetWMName(dpy, win, &prop));
	CHECK_STR((char *)prop.value, "a title");
	XFree(prop.value);
	CHECK(XGetClassHint(dpy, win, &cls));
	CHECK_STR(cls.res_name, "aname");
	CHECK_STR(cls.res_class, "Aclass");
	XFree(cls.res_name);
	XFree(cls.res_class);
	/* -i: the window has one size */
	sh = XAllocSizeHints();
	CHECK(XGetWMNormalHints(dpy, win, sh, &supplied));
	CHECK(sh->flags & PMaxSize);
	CHECK_INT(sh->max_width, 2 * border + 20 * cw);
	CHECK_INT(sh->min_height, 2 * border + 5 * ch);
	XFree(sh);
	stop();
	/* -o: what the program wrote; -a: no alternate screen for it */
	if ((f = fopen(out, "r"))) {
		if (fread(buf, 1, sizeof(buf) - 1, f)) {}
		fclose(f);
	}
	CHECK_STR(buf, "main\033[?1049halt\033[?1049l\033[1;1H\033[6n");
	unlink(out);
}

TEST(e2e_alternate_screen_can_be_denied)
{
	char *opts[] = { "-a", NULL };

	if (!start("printf '\\033[41m \\033[0m\\033[?1049h\\033[2J'" WAIT, opts)) {
		T_FAIL("st did not start");
		stop();
		return;
	}
	/* the clear hit the screen that was to be saved */
	waitpixel(0, 0, 0xcd0000);
	CHECK_INT(waitpixel(0, 0, BG), BG);
	stop();
}

/* run st without a window, return its exit status and what it said */
static int
sayonly(const char *opt, char *said, size_t len)
{
	char cmd[512];
	FILE *p;
	size_t n;

	snprintf(cmd, sizeof(cmd), "%s %s 2>&1", stbin, opt);
	if (!(p = popen(cmd, "r")))
		return -1;
	n = fread(said, 1, len - 1, p);
	said[n] = '\0';
	return WEXITSTATUS(pclose(p));
}

TEST(e2e_version_and_usage)
{
	char said[1024];

	CHECK_INT(sayonly("-v", said, sizeof(said)), 1);
	CHECK(strstr(said, "st ") != NULL || strstr(said, "/st ") != NULL);
	CHECK_INT(sayonly("-X", said, sizeof(said)), 1);
	CHECK(strstr(said, "usage: ") == said);
	CHECK_INT(sayonly("-g", said, sizeof(said)), 1);
	CHECK(strstr(said, "usage: ") == said);
}

int
main(int argc, char *argv[])
{
	int fd;

	if (argc < 2) {
		fprintf(stderr, "usage: e2e_test st [filter [log]]\n");
		return 2;
	}
	stbin = argv[1];
	/* st reports on stderr: keep a log */
	if (argc > 3 && (fd = open(argv[3], O_WRONLY|O_CREAT|O_TRUNC, 0666)) >= 0)
		dup2(fd, 2);
	if (!(dpy = XOpenDisplay(NULL))) {
		printf("no X server\n");
		return 2;
	}
	return t_main(argc - 1, argv + 1);
}
