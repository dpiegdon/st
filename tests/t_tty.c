/* See LICENSE file for copyright and license details. */
/*
 * The tty side: writing to a child that is slow or talks back, reading
 * from it, resize, hangup, the end of the child, -o and -l.
 */
#include <poll.h>
#include <sys/socket.h>

static int ttysaved;            /* cmdfd while a test uses another one */
static char ttytmp[64];         /* file the child leaves its result in */

/* is there something to read from the tty? waits up to ms */
static int
ttypoll(int ms)
{
	struct pollfd p = { .fd = cmdfd, .events = POLLIN };

	return poll(&p, 1, ms) > 0 ? p.revents : 0;
}

/* let the terminal read until its first row starts with s, up to 10 s */
static int
ttywait(const char *s)
{
	int tries = 0;

	while (strncmp(row(0), s, strlen(s)) && tries++ < 1000) {
		if (ttypoll(10) & POLLIN)
			ttyread();
	}
	return !strncmp(row(0), s, strlen(s));
}

/*
 * Start script on a fresh terminal and wait until it says "ready". $f is
 * the file for its result. Unlike in st nothing happens when it ends, and
 * a write that hangs ends the run.
 */
static int
ttystart(const char *script, const char *out)
{
	char cmd[4096], *args[] = { "/bin/sh", "-c", cmd, NULL };
	int fd;

	reset(80, 24);
	snprintf(ttytmp, sizeof(ttytmp), "/tmp/st_tty.XXXXXX");
	if ((fd = mkstemp(ttytmp)) < 0)
		die("mkstemp: %s\n", strerror(errno));
	close(fd);
	snprintf(cmd, sizeof(cmd), "f=%s\n%s", ttytmp, script);
	ttysaved = cmdfd;
	alarm(30);
	ttynew(NULL, "/bin/sh", out, args);
	signal(SIGCHLD, SIG_DFL);
	return ttywait("ready");
}

/* read until the child is gone, return its wait status, -1 if it stays */
static int
ttyfinish(void)
{
	int ev = 0, stat, tries = 0;

	while (tries < 1000) {
		if ((ev = ttypoll(10)) & POLLIN)
			ttyread();
		else if (ev & POLLHUP)
			break;
		else
			tries++;
	}
	if (!(ev & POLLHUP))
		kill(pid, SIGKILL);
	waitpid(pid, &stat, 0);
	alarm(0);
	close(cmdfd);
	cmdfd = ttysaved;
	return (ev & POLLHUP) ? stat : -1;
}

/* contents of a file, which is removed */
static char *
slurp(const char *name, size_t *len)
{
	static char buf[1 << 20];
	ssize_t n;
	int fd;

	*len = 0;
	if ((fd = open(name, O_RDONLY)) >= 0) {
		while ((n = read(fd, buf + *len, sizeof(buf) - 1 - *len)) > 0)
			*len += n;
		close(fd);
	}
	unlink(name);
	buf[*len] = '\0';
	return buf;
}

/* n numbered lines: lost, repeated or swapped parts show */
static char *
numbered(int n, const char *eol, size_t *len)
{
	char *buf = xmalloc(n * 10 + 1);
	int i;

	for (i = 0, *len = 0; i < n; i++)
		*len += sprintf(buf + *len, "%07d%s", i, eol);
	return buf;
}

/* run fn in a process of its own, return its wait status */
static int
statusof(void (*fn)(void))
{
	pid_t p;
	int stat;

	switch (p = fork()) {
	case -1:
		die("fork failed: %s\n", strerror(errno));
	case 0:
		alarm(20);
		fn();
		exit(42);
	}
	waitpid(p, &stat, 0);
	return stat;
}

#define CHECK_EXIT(stat, code) do { \
		int t_s = (stat); \
		CHECK(WIFEXITED(t_s)); \
		CHECK_INT(WEXITSTATUS(t_s), code); \
	} while (0)

/* writing */
TEST(tty_write_to_slow_child)
{
	char script[256], *data, *got;
	size_t len, gotlen;

	/* more than the kernel buffers, so the write has to wait */
	data = numbered(40000, "\n", &len);
	snprintf(script, sizeof(script), "stty raw -echo; printf ready; "
	         "sleep 0.3; head -c %zu >$f", len);
	CHECK(ttystart(script, NULL));
	ttywrite(data, len, 1);
	CHECK_INT(ttyfinish(), 0);
	got = slurp(ttytmp, &gotlen);
	CHECK_MEM(got, gotlen, data, len);
	/* and none of it was echoed */
	CHECK_STR(row(0), "ready");
	free(data);
}

TEST(tty_write_crlf_to_slow_child)
{
	char script[256], *data, *want, *got;
	size_t len, wantlen, gotlen;

	data = numbered(12000, "\r", &len);
	want = numbered(12000, "\r\n", &wantlen);
	snprintf(script, sizeof(script), "stty raw -echo; "
	         "printf 'ready\\033[20h'; sleep 0.3; head -c %zu >$f", wantlen);
	CHECK(ttystart(script, NULL));
	while (!IS_SET(MODE_CRLF) && ttypoll(1000) & POLLIN)
		ttyread();
	CHECK(IS_SET(MODE_CRLF));
	ttywrite(data, len, 1);
	CHECK_INT(ttyfinish(), 0);
	got = slurp(ttytmp, &gotlen);
	CHECK_MEM(got, gotlen, want, wantlen);
	free(data);
	free(want);
}

/* a socket pair, sv[0] nonblocking and with a send buffer of that size */
static void
smallsocket(int sv[2], int size)
{
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
		die("socketpair: %s\n", strerror(errno));
	setsockopt(sv[0], SOL_SOCKET, SO_SNDBUF, &size, sizeof(size));
	fcntl(sv[0], F_SETFL, O_NONBLOCK);
}

/*
 * The buffer size with which a socket takes the first 256 of the len
 * bytes, is still writable and then takes only a part of the rest;
 * 0 if there is none.
 */
static int
partialsize(const char *data, size_t len)
{
	struct pollfd p = { .events = POLLOUT };
	ssize_t n;
	int sv[2], size, found = 0;

	for (size = 1024; !found && size <= 16384; size += 512) {
		smallsocket(sv, size);
		p.fd = sv[0];
		if (write(sv[0], data, 256) == 256 && poll(&p, 1, 0) == 1) {
			n = write(sv[0], data + 256, len - 256);
			if (n > 0 && n < len - 256)
				found = size;
		}
		close(sv[0]);
		close(sv[1]);
	}
	return found;
}

/*
 * A process at the other end of sv: writes nout bytes, all of them before
 * it reads, waits, and leaves what it reads in ttytmp.
 */
static pid_t
ttypeer(int sv[2], size_t nout)
{
	struct timespec ts = { 0, 100 * 1000 * 1000 };
	char buf[BUFSIZ];
	ssize_t n;
	pid_t p;
	int fd;

	snprintf(ttytmp, sizeof(ttytmp), "/tmp/st_tty.XXXXXX");
	if ((fd = mkstemp(ttytmp)) < 0)
		die("mkstemp: %s\n", strerror(errno));
	if ((p = fork()) == 0) {
		close(sv[0]);
		alarm(20);
		memset(buf, 'x', sizeof(buf));
		for (; nout > 0; nout -= n) {
			if ((n = write(sv[1], buf, MIN(nout, sizeof(buf)))) < 0)
				_exit(1);
		}
		nanosleep(&ts, NULL);
		while ((n = read(sv[1], buf, sizeof(buf))) > 0)
			xwrite(fd, buf, n);
		_exit(0);
	}
	close(sv[1]);
	close(fd);
	ttysaved = cmdfd;
	cmdfd = sv[0];
	return p;
}

/* close the tty, check that the peer got data */
static void
ttypeerend(pid_t p, const char *data, size_t len)
{
	char *got;
	size_t gotlen;
	int stat;

	close(cmdfd);
	cmdfd = ttysaved;
	waitpid(p, &stat, 0);
	CHECK_EXIT(stat, 0);
	got = slurp(ttytmp, &gotlen);
	CHECK_MEM(got, gotlen, data, len);
}

/*
 * A tty that takes only a part of the last write: st reads, then goes on
 * with the rest. A socket with a small buffer does so reliably, a pty
 * does not.
 */
TEST(tty_write_rest_after_partial_write)
{
	/*
	 * Read with the first write, which raises the limit per write above
	 * the rest, then twice with the partial one.
	 */
	char fill[2 * BUFSIZ + 100];
	char *data;
	size_t len;
	int sv[2], size;
	pid_t p;

	reset(80, 24);
	data = numbered(950, "\n", &len);
	if (!(size = partialsize(data, len)))
		SKIP("no socket buffer size gives a partial write");
	smallsocket(sv, size);
	memset(fill, 'x', sizeof(fill));
	CHECK_INT(write(sv[1], fill, sizeof(fill)), sizeof(fill));
	p = ttypeer(sv, 0);
	alarm(30);
	ttywrite(data, len, 1);
	alarm(0);
	/* all was read within the write */
	CHECK_INT(ttypoll(0) & POLLIN, 0);
	CHECK_INT(term.c.x, sizeof(fill) % 80);
	ttypeerend(p, data, len);
	free(data);
}

/*
 * The other side does not read before it got rid of its own output: st
 * has to read while it waits to write.
 */
TEST(tty_write_reads_while_it_waits)
{
	char *data;
	size_t len;
	int sv[2];
	pid_t p;

	reset(80, 24);
	data = numbered(80000, "\n", &len);
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0)
		SKIP("no socketpair");
	p = ttypeer(sv, 600000);
	alarm(30);
	ttywrite(data, len, 1);
	alarm(0);
	while (ttypoll(0) & POLLIN)
		ttyread();
	CHECK_INT(term.c.x, 80 - 1);
	CHECK(term.c.state & CURSOR_WRAPNEXT);
	ttypeerend(p, data, len);
	free(data);
}

/*
 * The same with a pty: a child prints more than the kernel buffers before
 * it reads, while there is little room left for its input. A write larger
 * than that room blocks, and then neither side reads.
 */
static void
writetobusychild(void)
{
	struct timespec ts = { 0, 600 * 1000 * 1000 };
	char script[256], *data, *got;
	size_t len, gotlen;

	data = numbered(3000, "\n", &len);
	snprintf(script, sizeof(script), "stty raw -echo; exec 3>$f; "
	         "printf ready; sleep 0.3; head -c 100000 /dev/zero | "
	         "tr '\\0' x; head -c %zu >&3", len);
	if (!ttystart(script, NULL))
		exit(1);
	/* in case this process is killed; the child has it open */
	snprintf(script, sizeof(script), "/dev/fd/%d", open(ttytmp, O_RDONLY));
	unlink(ttytmp);
	alarm(5);
	/* fits, then wait for the output to pile up */
	ttywrite(data, 10240, 1);
	nanosleep(&ts, NULL);
	ttywrite(data + 10240, len - 10240, 1);
	if (ttyfinish() != 0)
		exit(2);
	got = slurp(script, &gotlen);
	exit(gotlen == len && !memcmp(got, data, len) ? 42 : 3);
}

TEST(tty_write_to_child_that_prints_first)
{
	int stat = statusof(writetobusychild);

	/* SIGALRM: st hangs in write() */
	CHECK_INT(WIFSIGNALED(stat) ? WTERMSIG(stat) : 0, 0);
	if (WIFEXITED(stat))
		CHECK_INT(WEXITSTATUS(stat), 42);
}

TEST(tty_write_crlf)
{
	static const struct {
		const char *in;
		size_t n;
		const char *out;
		size_t outlen;
	} t[] = {
		{ "\r",         1, "\r\n",           2 },
		{ "\r\r",       2, "\r\n\r\n",       4 },
		{ "\rab\rc\r",  6, "\r\nab\r\nc\r\n", 9 },
		{ "\n",         1, "\n",             1 },
		{ "a\r\nb",     4, "a\r\n\nb",       5 },
		{ "a\0b\r\0",   5, "a\0b\r\n\0",     6 },
		{ "",           0, "",               0 },
		{ "a\rb",       1, "a",              1 }, /* not behind n */
	};
	char buf[64];
	ssize_t n;
	size_t i;

	reset(10, 3);
	feed("\033[20h");
	for (i = 0; i < LEN(t); i++) {
		ttywrite(t[i].in, t[i].n, 1);
		n = read(ttyrd, buf, sizeof(buf));
		CHECK_MEM(buf, MAX(n, 0), t[i].out, t[i].outlen);
	}
}

/* local echo shows control characters, the child gets them as they are */
TEST(tty_write_echo_shows_control_characters)
{
	reset(20, 3);
	feed("\033[12l");
	ttywrite("a\003\033[A\177", 6, 1);
	CHECK_STR(row(0), "a^C^[[A^?");
	CHECK_STR(ttyout(), "a\003\033[A\177");
	/* the echo is what was typed, without the LF of newline mode */
	feed("\033[20h");
	ttywrite("\rb", 2, 1);
	CHECK_STR(row(0), "b^C^[[A^?");
	CHECK_STR(row(1), "");
	CHECK_STR(ttyout(), "\r\nb");
}

/* reading */

/* the terminal reads from a pipe, return the end to write to */
static int
ttypipe(void)
{
	int p[2];

	if (pipe(p) < 0)
		die("pipe: %s\n", strerror(errno));
	ttysaved = cmdfd;
	cmdfd = p[0];
	return p[1];
}

static void
ttypipeend(int fd)
{
	close(fd);
	close(cmdfd);
	cmdfd = ttysaved;
}

TEST(tty_read_keeps_partial_character)
{
	static const struct {
		const char *in, *row;
	} t[] = {
		{ "a\xe2\x82",  "a" },
		{ "\xac!\xf0",  "a€!" },
		{ "\x9d",       "a€!" },
		{ "\x84",       "a€!" },
		{ "\x9e",       "a€!𝄞" },
		{ "z",          "a€!𝄞z" },
	};
	size_t i;
	int fd;

	reset(20, 3);
	fd = ttypipe();
	for (i = 0; i < LEN(t); i++) {
		CHECK_INT(write(fd, t[i].in, strlen(t[i].in)), strlen(t[i].in));
		CHECK_INT(ttyread(), strlen(t[i].in));
		CHECK_STR(row(0), t[i].row);
	}
	ttypipeend(fd);
}

/* more than one buffer, and the end of the buffer cuts a character */
TEST(tty_read_more_than_the_buffer)
{
	char data[BUFSIZ / 3 * 3 + 300];
	size_t i, sum = 0;
	int fd, x, bad = 0;

	for (i = 0; i < sizeof(data); i += 3)
		memcpy(data + i, "€", 3);
	reset(100, 50);
	fd = ttypipe();
	CHECK_INT(write(fd, data, sizeof(data)), sizeof(data));
	CHECK_INT(sum = ttyread(), BUFSIZ);
	while (sum < sizeof(data) && ttypoll(0) & POLLIN)
		sum += ttyread();
	CHECK_INT(sum, sizeof(data));
	ttypipeend(fd);
	for (i = 0; i < sizeof(data) / 3; i++) {
		x = i % 100;
		bad += cell(x, i / 100)->u != 0x20ac;
	}
	CHECK_INT(bad, 0);
	CHECK_INT(term.c.y * 100 + term.c.x, sizeof(data) / 3);
}

static void
readclosed(void)
{
	close(ttypipe());
	ttyread();
}

static void
readerror(void)
{
	cmdfd = -1;
	ttyread();
}

TEST(tty_read_end_of_file_ends_st)
{
	reset(10, 3);
	CHECK_EXIT(statusof(readclosed), 0);
	CHECK_EXIT(statusof(readerror), 1);
}

/* the end of the child */
static const char *lastwords;

static void
runchild(void)
{
	char *args[] = { "/bin/sh", "-c", (char *)lastwords, NULL };
	struct timespec ts = { 10, 0 };

	/* the child waits until ttynew has set the signal handler */
	ttynew(NULL, "/bin/sh", NULL, args);
	ttywrite("\r", 1, 0);
	/* only SIGCHLD can end this early, nobody reads */
	while (nanosleep(&ts, &ts) < 0 && errno == EINTR)
		;
}

TEST(tty_child_exit_ends_st)
{
	reset(10, 3);
	lastwords = "read x; exit 0";
	CHECK_EXIT(statusof(runchild), 0);
	lastwords = "read x; exit 3";
	CHECK_EXIT(statusof(runchild), 1);
	lastwords = "read x; kill -9 $$";
	CHECK_EXIT(statusof(runchild), 1);
}

/*
 * The child can be gone before ttynew is done: st is slow here between
 * the fork and the place where it used to start listening for SIGCHLD.
 */
static void
runquickchild(void)
{
	char *args[] = { "/bin/sh", "-c", (char *)lastwords, NULL };
	struct timespec ts = { 2, 0 };

	t_closeslow = getpid();
	ttynew(NULL, "/bin/sh", NULL, args);
	t_closeslow = 0;
	while (nanosleep(&ts, &ts) < 0 && errno == EINTR)
		;
}

TEST(tty_child_that_ends_at_once_ends_st)
{
	reset(10, 3);
	lastwords = "exit 0";
	CHECK_EXIT(statusof(runquickchild), 0);
	lastwords = "exit 3";
	CHECK_EXIT(statusof(runquickchild), 1);
}

/*
 * What st does with signals around the fork is not left to the child.
 * Not a shell as the child: it may clear the mask itself.
 */
TEST(tty_child_has_no_blocked_signals)
{
	char *args[] = { "grep", "SigBlk:", "/proc/self/status", NULL };
	const char *r;
	sigset_t set;
	int found;

	sigprocmask(SIG_BLOCK, NULL, &set);
	if (sigismember(&set, SIGCHLD))
		SKIP("SIGCHLD is blocked for the tests themselves");
	reset(80, 24);
	ttysaved = cmdfd;
	alarm(30);
	ttynew(NULL, "/bin/sh", NULL, args);
	signal(SIGCHLD, SIG_DFL);
	found = ttywait("SigBlk:");
	ttyfinish();
	if (!found)
		SKIP("no /proc/self/status");
	/* the mask in hex, SIGCHLD is bit SIGCHLD - 1 */
	r = row(0) + 7;
	CHECK_INT(strtoull(r, NULL, 16) & (1ULL << (SIGCHLD - 1)), 0);
	sigprocmask(SIG_BLOCK, NULL, &set);
	CHECK(!sigismember(&set, SIGCHLD));
}

/* SIGCHLD of another process, e.g. of iso14755_cmd */
TEST(tty_exit_of_another_child_is_ignored)
{
	pid_t p;

	CHECK(ttystart("printf ready; read x", NULL));
	if ((p = fork()) == 0)
		_exit(1);
	waitpid(p, NULL, 0);
	errno = ERANGE;
	sigchld(SIGCHLD);
	CHECK_INT(errno, ERANGE);
	CHECK_INT(kill(pid, 0), 0);
	ttywrite("\r", 1, 0);
	CHECK_INT(ttyfinish(), 0);
	unlink(ttytmp);
}

TEST(tty_hangup)
{
	int stat;

	CHECK(ttystart("printf ready; read x", NULL));
	ttyhangup();
	stat = ttyfinish();
	CHECK(stat != -1 && WIFSIGNALED(stat));
	CHECK_INT(WTERMSIG(stat), SIGHUP);
	unlink(ttytmp);
}

/* the running child is told about a new size */
TEST(tty_resize_signals_child)
{
	struct winsize w = { 0 };
	size_t len;

	CHECK(ttystart("trap 'stty size >$f; exit 0' WINCH; printf ready; "
	               "i=0; while [ $i -lt 500 ]; do sleep 0.02; "
	               "i=$((i+1)); done; exit 1", NULL));
	tresize(91, 17);
	ttyresize(910, 340);
	CHECK_INT(ioctl(cmdfd, TIOCGWINSZ, &w), 0);
	CHECK_INT(w.ws_col, 91);
	CHECK_INT(w.ws_row, 17);
	CHECK_INT(w.ws_xpixel, 910);
	CHECK_INT(w.ws_ypixel, 340);
	CHECK_INT(ttyfinish(), 0);
	CHECK_STR(slurp(ttytmp, &len), "17 91\n");
}

/* -o */
TEST(tty_out_file_gets_the_output)
{
	char out[] = "/tmp/st_out.XXXXXX", *data, *got;
	size_t len, gotlen;
	int fd;

	if ((fd = mkstemp(out)) < 0)
		SKIP("no temporary file");
	close(fd);
	/* the child sends back what it gets */
	data = numbered(500, "\n", &len);
	CHECK_INT(len, 4000);
	CHECK(ttystart("stty raw -echo; printf ready; head -c 4000", out));
	CHECK(IS_SET(MODE_PRINT));
	ttywrite(data, len, 1);
	CHECK_INT(ttyfinish(), 0);
	got = slurp(out, &gotlen);
	CHECK(!strncmp(got, "ready", 5));
	CHECK_MEM(got + 5, gotlen - MIN(gotlen, 5), data, len);
	free(data);
	unlink(ttytmp);
	reset(80, 24);
}

TEST(tty_out_file_that_cannot_be_opened)
{
	/* the terminal works all the same */
	CHECK(ttystart("printf ready; read x", "/nonexistent/st.out"));
	CHECK_INT(iofd, -1);
	ttywrite("\r", 1, 0);
	CHECK_INT(ttyfinish(), 0);
	unlink(ttytmp);
}

TEST(tty_out_dash_is_stdout)
{
	char *args[] = { "/bin/sh", "-c", "read x", NULL };

	reset(10, 3);
	ttysaved = cmdfd;
	ttynew(NULL, "/bin/sh", "-", args);
	signal(SIGCHLD, SIG_DFL);
	CHECK_INT(iofd, 1);
	CHECK(IS_SET(MODE_PRINT));
	kill(pid, SIGKILL);
	CHECK(ttyfinish() != -1);
	reset(10, 3);
}

/* -l: the other end of a pty is the serial line */
static const char *linename;

static void
useline(void)
{
	char *args[] = { "19200", "-parenb", NULL };

	/* the line becomes stdin too: stty works on that */
	if (ttynew(linename, NULL, NULL, args) != cmdfd || !isatty(0))
		exit(1);
	ttywrite("AT\r", 3, 1);
	if (!ttywait("OK"))
		exit(2);
}

TEST(tty_line)
{
	struct termios tio;
	struct pollfd p;
	char buf[16] = "";
	int m, s;

	reset(10, 3);
	if ((m = posix_openpt(O_RDWR | O_NOCTTY)) < 0 || grantpt(m) < 0 ||
	    unlockpt(m) < 0 || !(linename = ptsname(m)) ||
	    (s = open(linename, O_RDWR | O_NOCTTY)) < 0)
		SKIP("no pty");
	/* the answer waits already, it shall not be echoed to us */
	CHECK_INT(tcgetattr(s, &tio), 0);
	tio.c_lflag &= ~ECHO;
	CHECK_INT(tcsetattr(s, TCSANOW, &tio), 0);
	CHECK(tio.c_lflag & ICANON && tio.c_oflag & OPOST);
	CHECK_INT(write(m, "OK\n", 3), 3);
	/* in another process, it replaces stdin */
	CHECK_EXIT(statusof(useline), 42);
	/* stty_args and the arguments of the command line were applied */
	CHECK_INT(tcgetattr(s, &tio), 0);
	CHECK_INT(tio.c_lflag & ICANON, 0);
	CHECK_INT(tio.c_oflag & OPOST, 0);
	CHECK_INT(cfgetospeed(&tio), B19200);
	p = (struct pollfd){ .fd = m, .events = POLLIN };
	CHECK_INT(poll(&p, 1, 1000), 1);
	if (p.revents & POLLIN)
		CHECK_INT(read(m, buf, sizeof(buf) - 1), 3);
	CHECK_STR(buf, "AT\r");
	close(s);
	close(m);
}

TEST(tty_line_that_cannot_be_opened)
{
	reset(10, 3);
	linename = "/nonexistent/tty";
	CHECK_EXIT(statusof(useline), 1);
}
