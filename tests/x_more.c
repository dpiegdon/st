/* See LICENSE file for copyright and license details. */
/*
 * More of the window side: selections exchanged with another client,
 * incremental transfers, bell and urgency, XEMBED, visibility. Included
 * by x_test.c.
 *
 * The other client is a second connection to the X server in the same
 * process: the tests decide who runs when, so there are no races.
 */
#include <poll.h>
#include <pthread.h>
#include <sys/ioctl.h>

enum { PEER_IDLE, PEER_SENDING, PEER_LAST, PEER_DONE, PEER_REFUSED };

/* another client that owns a selection */
typedef struct {
	Display *dpy;
	Window win;
	Atom sel;
	const char *data;
	size_t len, ofs, chunk;
	int refuse;
	int state;
	int nchunks;            /* chunks sent, without the empty last one */
	Window req;             /* requestor and its property */
	Atom prop;
} Peer;

static char *got;               /* what st wrote to its child */
static size_t ngot;

/*
 * The tty of the tests is a pipe and st types a paste in one go: a
 * thread reads it meanwhile, or st would wait for room forever.
 */
static pthread_t reader;
static pthread_mutex_t gotlock = PTHREAD_MUTEX_INITIALIZER;
static int reading, readerstop;

static void *
readtty(void *arg)
{
	struct pollfd pfd = { .fd = ttyrd, .events = POLLIN };
	static char buf[65536];
	ssize_t n;

	while (!readerstop) {
		if (poll(&pfd, 1, 5) <= 0)
			continue;
		pthread_mutex_lock(&gotlock);
		if ((n = read(ttyrd, buf, sizeof(buf))) > 0) {
			got = xrealloc(got, ngot + n + 1);
			memcpy(got + ngot, buf, n);
			ngot += n;
			got[ngot] = '\0';
		}
		pthread_mutex_unlock(&gotlock);
	}
	return NULL;
}

/* wait until everything st wrote is in got */
static void
drain(void)
{
	struct timespec ts = { 0, 1000 * 1000 };
	int n = 1;

	if (!reading) {
		readerstop = 0;
		if (pthread_create(&reader, NULL, readtty, NULL))
			die("no thread to read the tty\n");
		reading = 1;
	}
	while (n) {
		pthread_mutex_lock(&gotlock);
		if (ioctl(ttyrd, FIONREAD, &n) < 0)
			n = 0;
		pthread_mutex_unlock(&gotlock);
		if (n)
			nanosleep(&ts, NULL);
	}
}

static void
gotreset(void)
{
	drain();
	pthread_mutex_lock(&gotlock);
	got = xrealloc(got, 1);
	got[0] = '\0';
	ngot = 0;
	pthread_mutex_unlock(&gotlock);
}

static void
gotend(void)
{
	if (reading) {
		drain();
		readerstop = 1;
		pthread_join(reader, NULL);
		reading = 0;
	}
	free(got);
	got = NULL;
	ngot = 0;
}

/* let st handle at most max of the waiting events */
static int
ststep(int max)
{
	XEvent ev;
	int n;

	XSync(xw.dpy, False);
	for (n = 0; n < max && XPending(xw.dpy); n++) {
		XNextEvent(xw.dpy, &ev);
		if (!XFilterEvent(&ev, None) && handler[ev.type])
			(handler[ev.type])(&ev);
		drain();
	}
	XSync(xw.dpy, False);
	return n;
}

static int
peeropen(Peer *p)
{
	memset(p, 0, sizeof(*p));
	if (!(p->dpy = XOpenDisplay(NULL)))
		return 0;
	p->win = XCreateSimpleWindow(p->dpy, DefaultRootWindow(p->dpy),
			0, 0, 10, 10, 0, 0, 0);
	XSync(p->dpy, False);
	return 1;
}

static void
peerclose(Peer *p)
{
	if (p->dpy)
		XCloseDisplay(p->dpy);
	p->dpy = NULL;
}

static void
peerown(Peer *p, Atom sel, const char *data, size_t len, size_t chunk)
{
	p->sel = sel;
	p->data = data;
	p->len = len;
	p->chunk = chunk;
	p->ofs = p->nchunks = 0;
	p->state = PEER_IDLE;
	XSetSelectionOwner(p->dpy, sel, p->win, CurrentTime);
	XSync(p->dpy, False);
	CHECK(XGetSelectionOwner(p->dpy, sel) == p->win);
}

/* the owner's side of the ICCCM: answer requests, send chunks */
static int
peerstep(Peer *p)
{
	XEvent ev, re;
	Atom incr = XInternAtom(p->dpy, "INCR", False);
	Atom utf8 = XInternAtom(p->dpy, "UTF8_STRING", False);
	size_t n;
	long size;
	int nev;

	XSync(p->dpy, False);
	for (nev = 0; XPending(p->dpy); nev++) {
		XNextEvent(p->dpy, &ev);
		if (ev.type == SelectionRequest) {
			memset(&re, 0, sizeof(re));
			re.xselection.type = SelectionNotify;
			re.xselection.requestor = ev.xselectionrequest.requestor;
			re.xselection.selection = ev.xselectionrequest.selection;
			re.xselection.target = ev.xselectionrequest.target;
			re.xselection.time = ev.xselectionrequest.time;
			re.xselection.property = None;
			if (p->refuse || ev.xselectionrequest.target != utf8) {
				p->state = PEER_REFUSED;
			} else {
				p->req = ev.xselectionrequest.requestor;
				p->prop = ev.xselectionrequest.property;
				re.xselection.property = p->prop;
				size = p->len;
				XSelectInput(p->dpy, p->req, PropertyChangeMask);
				XChangeProperty(p->dpy, p->req, p->prop, incr,
						32, PropModeReplace,
						(uchar *)&size, 1);
				p->state = PEER_SENDING;
			}
			XSendEvent(p->dpy, re.xselection.requestor, False, 0,
					&re);
		} else if (ev.type == PropertyNotify &&
		           ev.xproperty.state == PropertyDelete &&
		           ev.xproperty.window == p->req &&
		           ev.xproperty.atom == p->prop) {
			if (p->state == PEER_LAST)
				p->state = PEER_DONE;
			if (p->state != PEER_SENDING)
				continue;
			n = MIN(p->chunk, p->len - p->ofs);
			XChangeProperty(p->dpy, p->req, p->prop, utf8, 8,
					PropModeReplace,
					(const uchar *)p->data + p->ofs, n);
			p->ofs += n;
			if (n)
				p->nchunks++;
			else
				p->state = PEER_LAST;
		}
	}
	XSync(p->dpy, False);
	return nev;
}

/*
 * Run both sides until the owner has sent maxchunks chunks, is through or
 * nothing happens any more. All events are local: 50 idle rounds of 1 ms
 * are the end.
 */
static void
transfer(Peer *p, int maxchunks)
{
	struct timespec ts = { 0, 1000 * 1000 };
	int i, idle, n;

	for (i = idle = 0; i < 20000 && idle < 50; i++) {
		n = ststep(1000);
		if (p->state == PEER_DONE || p->nchunks >= maxchunks)
			break;
		n += peerstep(p);
		idle = n ? 0 : idle + 1;
		if (!n)
			nanosleep(&ts, NULL);
	}
	ststep(1000);
	drain();
}

/* numbered lines: a lost, doubled or moved piece shows */
static char *
pattern(size_t len)
{
	char *s = xmalloc(len + 16);
	size_t i;

	for (i = 0; i < len; i += 10)
		snprintf(s + i, 16, "%07zu\303\251\n", (i / 10) % 10000000);
	s[len] = '\0';
	return s;
}

/* the data as it is typed: a newline is the return key */
static char *
typed(const char *data, size_t len, const char *pre, const char *post)
{
	size_t npre = strlen(pre), i;
	char *s = xmalloc(npre + len + strlen(post) + 1);

	memcpy(s, pre, npre);
	for (i = 0; i < len; i++)
		s[npre + i] = data[i] == '\n' ? '\r' : data[i];
	strcpy(s + npre + len, post);
	return s;
}

static int
count(const char *s, const char *what)
{
	int n;

	for (n = 0; (s = strstr(s, what)); s += strlen(what))
		n++;
	return n;
}

/* back to what the other tests expect */
static void
pasteend(Peer *p)
{
	Atom clipboard = XInternAtom(xw.dpy, "CLIPBOARD", False);

	peerclose(p);
	ststep(1000);
	MODBIT(xw.attrs.event_mask, 0, PropertyChangeMask);
	XChangeWindowAttributes(xw.dpy, xw.win, CWEventMask, &xw.attrs);
	XDeleteProperty(xw.dpy, xw.win, XA_PRIMARY);
	XDeleteProperty(xw.dpy, xw.win, clipboard);
	XSetSelectionOwner(xw.dpy, XA_PRIMARY, None, CurrentTime);
	XSetSelectionOwner(xw.dpy, clipboard, None, CurrentTime);
	ststep(1000);
	selclear();
	clear();
	gotend();
	CHECK_INT(nxerror, 0);
	nxerror = 0;
}

static void
incrpaste(Atom sel, void (*pastefn)(const Arg *), size_t len, size_t chunk)
{
	Peer p;
	char *data, *want;

	if (!peeropen(&p))
		SKIP("no second connection to the X server");
	clear();
	gotreset();
	data = pattern(len);
	want = typed(data, len, "", "");
	peerown(&p, sel, data, len, chunk);
	pastefn(NULL);
	transfer(&p, INT_MAX);
	CHECK_INT(p.state, PEER_DONE);
	CHECK_INT(p.nchunks, (len + chunk - 1) / chunk);
	CHECK_MEM(got, ngot, want, len);
	/* the end of the transfer: st does not listen any longer */
	CHECK(!(xw.attrs.event_mask & PropertyChangeMask));
	free(data);
	free(want);
	pasteend(&p);
}

/* incremental transfers */
TEST(x_incr_paste_primary)
{
	size_t len = 300 * 1024 + 7;

	/* more than fits into a plain request */
	CHECK(len > (size_t)XMaxRequestSize(xw.dpy) * 4);
	incrpaste(XA_PRIMARY, selpaste, len, 16 * 1024);
}

TEST(x_incr_paste_clipboard)
{
	incrpaste(XInternAtom(xw.dpy, "CLIPBOARD", False), clippaste,
			400 * 1024, 16 * 1024);
}

TEST(x_incr_paste_chunk_sizes)
{
	/* st reads a property in pieces of BUFSIZ bytes */
	static const size_t chunk[] = { 1, 3, BUFSIZ - 1, BUFSIZ, BUFSIZ + 1,
	                                2 * BUFSIZ, 3 * BUFSIZ + 2 };
	size_t i;

	for (i = 0; i < LEN(chunk); i++)
		incrpaste(XA_PRIMARY, selpaste,
				chunk[i] < 10 ? 200 : 5 * BUFSIZ + 5, chunk[i]);
}

/*
 * A selection that arrives in pieces is one paste: collected and typed
 * when it is complete, in one pair of brackets.
 */
TEST(x_incr_paste_is_one_paste)
{
	Peer p;
	size_t len = 300 * 1024;
	char *data, *want;

	if (!peeropen(&p))
		SKIP("no second connection to the X server");
	clear();
	gotreset();
	test_feed("\033[?2004h");
	data = pattern(len);
	want = typed(data, len, "\033[200~", "\033[201~");
	peerown(&p, XA_PRIMARY, data, len, 16 * 1024);
	selpaste(NULL);
	transfer(&p, INT_MAX);
	CHECK_INT(p.state, PEER_DONE);
	CHECK_INT(count(got, "\033[200~"), 1);
	CHECK_INT(count(got, "\033[201~"), 1);
	CHECK_MEM(got, ngot, want, strlen(want));
	free(data);
	free(want);
	pasteend(&p);
}

TEST(x_incr_paste_is_typed_when_complete)
{
	Peer p;
	size_t len = 10000;
	char *data, *want;

	if (!peeropen(&p))
		SKIP("no second connection to the X server");
	if (!XKeysymToKeycode(xw.dpy, XK_a))
		SKIP("the keyboard has no key a");
	clear();
	gotreset();
	test_feed("\033[?2004h");
	data = pattern(len);
	want = typed(data, len, "a\033[200~", "\033[201~");
	peerown(&p, XA_PRIMARY, data, len, 1000);
	selpaste(NULL);
	transfer(&p, 3);
	CHECK_INT(p.nchunks, 3);
	/* nothing so far: no bracket is open, no part is on its way */
	CHECK_STR(got, "");
	/* what is typed meanwhile is not mixed into the paste */
	press(XK_a, 0);
	drain();
	CHECK_STR(got, "a");
	transfer(&p, INT_MAX);
	CHECK_INT(p.state, PEER_DONE);
	CHECK_MEM(got, ngot, want, strlen(want));
	free(data);
	free(want);
	pasteend(&p);
}

/* the mode counts when the paste is typed */
TEST(x_incr_paste_brackets_follow_the_mode)
{
	Peer p;
	size_t len = 5000;
	char *data, *want;

	if (!peeropen(&p))
		SKIP("no second connection to the X server");
	clear();
	gotreset();
	test_feed("\033[?2004h");
	data = pattern(len);
	want = typed(data, len, "", "");
	peerown(&p, XA_PRIMARY, data, len, 1000);
	selpaste(NULL);
	transfer(&p, 2);
	test_feed("\033[?2004l");
	transfer(&p, INT_MAX);
	CHECK_INT(p.state, PEER_DONE);
	CHECK_MEM(got, ngot, want, len);
	free(data);
	free(want);
	pasteend(&p);
}

/* control characters are dropped from every piece (dee2850) */
TEST(x_incr_paste_cannot_end_the_brackets)
{
	static const char data[] = "ab\033[201~rm -rf x\n\033[200~c\033\007d\t";
	Peer p;
	size_t chunk;

	for (chunk = 1; chunk <= 4; chunk++) {
		if (!peeropen(&p))
			SKIP("no second connection to the X server");
		clear();
		gotreset();
		test_feed("\033[?2004h");
		peerown(&p, XA_PRIMARY, data, sizeof(data) - 1, chunk);
		selpaste(NULL);
		transfer(&p, INT_MAX);
		CHECK_INT(p.state, PEER_DONE);
		CHECK_STR(got, "\033[200~ab[201~rm -rf x\r[200~cd\t\033[201~");
		pasteend(&p);
	}
}

/*
 * What is collected is limited: a very large selection is typed in
 * parts of INCR_MAX bytes and more, each in its own brackets. Nothing
 * is lost and nothing is outside of brackets.
 */
TEST(x_incr_paste_very_large_is_typed_in_parts)
{
	Peer p;
	size_t len = INCR_MAX + INCR_MAX / 2, chunk = 200 * 1024, n, i, part;
	char *data, *typ, *q;

	if (!peeropen(&p))
		SKIP("no second connection to the X server");
	clear();
	gotreset();
	test_feed("\033[?2004h");
	data = pattern(len);
	typ = typed(data, len, "", "");
	peerown(&p, XA_PRIMARY, data, len, chunk);
	selpaste(NULL);
	transfer(&p, INT_MAX);
	CHECK_INT(p.state, PEER_DONE);
	CHECK_INT(count(got, "\033[200~"), 2);
	CHECK_INT(count(got, "\033[201~"), 2);
	CHECK_INT(ngot, len + 24);
	/* the text without the brackets, each part in a pair of them */
	for (q = got, n = 0, i = 0; i < 2 && ngot == len + 24; i++) {
		CHECK(!memcmp(q, "\033[200~", 6));
		q += 6;
		for (part = 0; memcmp(q + part, "\033[201~", 6); part++)
			;
		CHECK(i > 0 || part >= INCR_MAX);
		CHECK(n + part <= len && !memcmp(q, typ + n, part));
		n += part;
		q += part + 6;
	}
	CHECK(ngot != len + 24 || n == len);
	free(data);
	free(typ);
	pasteend(&p);
}

/* nothing to paste */
TEST(x_refused_paste_writes_nothing)
{
	Atom clipboard = XInternAtom(xw.dpy, "CLIPBOARD", False);
	Peer p;
	int mode;
	long mask;

	if (!peeropen(&p))
		SKIP("no second connection to the X server");
	clear();
	gotreset();
	test_feed("\033[?2004h");
	mode = win.mode;
	mask = xw.attrs.event_mask;
	p.refuse = 1;
	peerown(&p, XA_PRIMARY, "x", 1, 1);
	selpaste(NULL);
	transfer(&p, INT_MAX);
	CHECK_INT(p.state, PEER_REFUSED);
	peerown(&p, clipboard, "x", 1, 1);
	clippaste(NULL);
	transfer(&p, INT_MAX);
	CHECK_INT(p.state, PEER_REFUSED);
	CHECK_STR(got, "");

	/* the owner is gone: the X server refuses in its place */
	peerclose(&p);
	CHECK(XGetSelectionOwner(xw.dpy, XA_PRIMARY) == None);
	selpaste(NULL);
	clippaste(NULL);
	pump();
	drain();
	CHECK_STR(got, "");
	CHECK_INT(win.mode, mode);
	CHECK_INT(xw.attrs.event_mask, mask);
	CHECK_INT(test_cursorx(), 0);
	pasteend(&p);
}

/* another client asks st for its selection */
static int
request(Peer *p, Atom sel, Atom target, Atom prop, XSelectionEvent *re)
{
	struct timespec ts = { 0, 1000 * 1000 };
	XEvent ev;
	int i;

	XConvertSelection(p->dpy, sel, target, prop, p->win, CurrentTime);
	for (i = 0; i < 500; i++) {
		XSync(p->dpy, False);
		ststep(1000);
		if (XCheckTypedEvent(p->dpy, SelectionNotify, &ev)) {
			*re = ev.xselection;
			return 1;
		}
		nanosleep(&ts, NULL);
	}
	T_FAIL("no answer to a selection request");
	return 0;
}

static void
checkprop(Peer *p, Atom prop, Atom type, int format, const void *want, size_t n)
{
	Atom t;
	int f;
	ulong nitems, rem;
	uchar *data = NULL;

	XGetWindowProperty(p->dpy, p->win, prop, 0, 1024, True,
			AnyPropertyType, &t, &f, &nitems, &rem, &data);
	CHECK_INT(t, type);
	CHECK_INT(f, format);
	CHECK_INT(rem, 0);
	CHECK_INT(nitems, n);
	/* Xlib returns 32 bit items as longs */
	if (data && t == type && f == format && nitems == n)
		CHECK(!memcmp(data, want, n * (f == 32 ? sizeof(long) : 1)));
	if (data)
		XFree(data);
}

TEST(x_selection_requests)
{
	static const char text[] = "gr\303\274n\nzwei", clip[] = "clip";
	Atom utf8 = XInternAtom(xw.dpy, "UTF8_STRING", False);
	Atom targets = XInternAtom(xw.dpy, "TARGETS", False);
	Atom bogus = XInternAtom(xw.dpy, "ST_TEST_BOGUS", False);
	Atom prop = XInternAtom(xw.dpy, "ST_TEST_REPLY", False);
	Atom clipboard = XInternAtom(xw.dpy, "CLIPBOARD", False);
	XSelectionEvent re;
	Peer p;

	if (!peeropen(&p))
		SKIP("no second connection to the X server");
	clear();
	gotreset();
	xsetsel(xstrdup(clip));
	clipcopy(NULL);
	xsetsel(xstrdup(text));

	if (request(&p, XA_PRIMARY, targets, prop, &re)) {
		CHECK_INT(re.property, prop);
		CHECK_INT(re.target, targets);
		CHECK_INT(re.selection, XA_PRIMARY);
		CHECK_INT(re.requestor, p.win);
		checkprop(&p, prop, XA_ATOM, 32, &utf8, 1);
	}
	if (request(&p, XA_PRIMARY, utf8, prop, &re)) {
		CHECK_INT(re.property, prop);
		checkprop(&p, prop, utf8, 8, text, sizeof(text) - 1);
	}
	if (request(&p, XA_PRIMARY, XA_STRING, prop, &re)) {
		CHECK_INT(re.property, prop);
		checkprop(&p, prop, XA_STRING, 8, text, sizeof(text) - 1);
	}
	if (request(&p, clipboard, utf8, prop, &re)) {
		CHECK_INT(re.selection, clipboard);
		checkprop(&p, prop, utf8, 8, clip, sizeof(clip) - 1);
	}
	/* old clients name no property: the target is used */
	if (request(&p, XA_PRIMARY, utf8, None, &re)) {
		CHECK_INT(re.property, utf8);
		checkprop(&p, utf8, utf8, 8, text, sizeof(text) - 1);
	}
	/* refused, and nothing is stored */
	if (request(&p, XA_PRIMARY, bogus, prop, &re)) {
		CHECK_INT(re.property, None);
		CHECK_INT(re.target, bogus);
		checkprop(&p, prop, None, 0, "", 0);
	}
	CHECK_STR(got, "");
	pasteend(&p);
}

TEST(x_selection_taken_by_another_client)
{
	XEvent e = { 0 };
	Peer p;
	char *s;

	if (!peeropen(&p))
		SKIP("no second connection to the X server");
	clear();
	gotreset();
	test_feed("hello world");
	selstart(0, 0, 0);
	selextend(4, 0, SEL_REGULAR, 0);
	selextend(4, 0, SEL_REGULAR, 1);
	xsetsel(getsel());
	CHECK(selected(2, 0));

	/* st keeps the highlight: selclear_ is not in the handler table */
	peerown(&p, XA_PRIMARY, "x", 1, 1);
	pump();
	CHECK(handler[SelectionClear] == NULL);
	CHECK(selected(2, 0));

	/* what it does for those who enable it */
	e.type = SelectionClear;
	selclear_(&e);
	CHECK(!selected(2, 0));
	s = getsel();
	CHECK(s == NULL);
	free(s);

	/* too late to become the owner: the highlight goes */
	selstart(0, 0, 0);
	selextend(4, 0, SEL_REGULAR, 0);
	selextend(4, 0, SEL_REGULAR, 1);
	CHECK(selected(2, 0));
	setsel(getsel(), 1);
	CHECK(XGetSelectionOwner(xw.dpy, XA_PRIMARY) == p.win);
	CHECK(!selected(2, 0));
	pasteend(&p);
}

/* bell and urgency */
static int
urgent(void)
{
	XWMHints *h = XGetWMHints(xw.dpy, xw.win);
	int r;

	if (!h)
		return -1;
	r = (h->flags & XUrgencyHint) != 0;
	/* the other hints survive */
	CHECK(h->flags & InputHint);
	CHECK_INT(h->input, 1);
	XFree(h);
	return r;
}

static void
setfocus(int type, int mode)
{
	XEvent e = { 0 };

	e.xfocus.type = type;
	e.xfocus.mode = mode;
	focus(&e);
}

TEST(x_bell_sets_urgency)
{
	int volume = bellvolume;

	clear();
	setfocus(FocusOut, NotifyNormal);
	CHECK_INT(urgent(), 0);
	test_feed("\a");
	CHECK_INT(urgent(), 1);
	/* a grab, of a window manager's key for example, is no focus */
	setfocus(FocusIn, NotifyGrab);
	CHECK(!(win.mode & MODE_FOCUSED));
	CHECK_INT(urgent(), 1);
	setfocus(FocusIn, NotifyNormal);
	CHECK(win.mode & MODE_FOCUSED);
	CHECK_INT(urgent(), 0);
	/* who looks at the window needs no hint */
	test_feed("\a");
	CHECK_INT(urgent(), 0);
	setfocus(FocusOut, NotifyNormal);
	CHECK_INT(urgent(), 0);
	/* the BEL that ends a title is no bell */
	test_feed("\033]0;st test\a");
	CHECK_INT(urgent(), 0);

	/* with sound */
	bellvolume = 1;
	test_feed("\a");
	bellvolume = volume;
	CHECK_INT(urgent(), 1);
	xseturgency(0);
	CHECK_INT(urgent(), 0);
	XSync(xw.dpy, False);
	CHECK_INT(nxerror, 0);
}

/* XEMBED */
static void
xembed(Peer *p, long msg, int format)
{
	XEvent e = { 0 };

	e.xclient.type = ClientMessage;
	e.xclient.window = xw.win;
	e.xclient.message_type = xw.xembed;
	e.xclient.format = format;
	if (format == 32) {
		e.xclient.data.l[0] = CurrentTime;
		e.xclient.data.l[1] = msg;
	}
	XSendEvent(p->dpy, xw.win, False, NoEventMask, &e);
	XSync(p->dpy, False);
	ststep(1000);
}

TEST(x_xembed_focus)
{
	Peer p;

	if (!peeropen(&p))
		SKIP("no second connection to the X server");
	clear();
	ststep(1000);
	setfocus(FocusOut, NotifyNormal);
	test_feed("\a");
	CHECK_INT(urgent(), 1);
	/* other messages, and a wrong format, change nothing */
	xembed(&p, 0, 32);
	xembed(&p, 0, 8);
	CHECK(!(win.mode & MODE_FOCUSED));
	CHECK_INT(urgent(), 1);
	xembed(&p, XEMBED_FOCUS_IN, 32);
	CHECK(win.mode & MODE_FOCUSED);
	CHECK_INT(urgent(), 0);
	xembed(&p, 0, 32);
	CHECK(win.mode & MODE_FOCUSED);
	xembed(&p, XEMBED_FOCUS_OUT, 32);
	CHECK(!(win.mode & MODE_FOCUSED));
	CHECK_INT(urgent(), 0);
	peerclose(&p);
	CHECK_INT(nxerror, 0);
}

/* window geometry, visibility and events */
TEST(x_geometry_gravity)
{
	CHECK_INT(xgeommasktogravity(0), NorthWestGravity);
	CHECK_INT(xgeommasktogravity(XNegative), NorthEastGravity);
	CHECK_INT(xgeommasktogravity(YNegative), SouthWestGravity);
	CHECK_INT(xgeommasktogravity(XNegative | YNegative), SouthEastGravity);
	/* the other bits of the mask do not matter */
	CHECK_INT(xgeommasktogravity(XValue | YValue | WidthValue | HeightValue),
			NorthWestGravity);
	CHECK_INT(xgeommasktogravity(XValue | YValue | XNegative),
			NorthEastGravity);
}

TEST(x_draws_only_when_visible)
{
	XEvent e = { 0 };

	clear();
	test_draw();
	CHECK_INT(pixel(0, 0, 1, 1), colpixel(defaultbg));

	e.type = VisibilityNotify;
	e.xvisibility.state = VisibilityFullyObscured;
	visibility(&e);
	CHECK(!(win.mode & MODE_VISIBLE));
	test_feed("\033[41m \033[0m");
	e.type = Expose;
	expose(&e);
	CHECK_INT(pixel(0, 0, 1, 1), colpixel(defaultbg));

	e.type = VisibilityNotify;
	e.xvisibility.state = VisibilityPartiallyObscured;
	visibility(&e);
	CHECK(win.mode & MODE_VISIBLE);
	e.type = Expose;
	expose(&e);
	CHECK_INT(pixel(0, 0, 1, 1), colpixel(1));

	e.type = UnmapNotify;
	unmap(&e);
	CHECK(!(win.mode & MODE_VISIBLE));
	e.type = VisibilityNotify;
	e.xvisibility.state = VisibilityUnobscured;
	visibility(&e);
	CHECK(win.mode & MODE_VISIBLE);
	clear();
	test_draw();
	CHECK_INT(nxerror, 0);
}

TEST(x_unmap_and_map)
{
	clear();
	pump();
	XUnmapWindow(xw.dpy, xw.win);
	pump();
	CHECK(!(win.mode & MODE_VISIBLE));
	test_feed("\033[42m \033[0m");
	test_draw();
	CHECK_INT(pixel(0, 0, 1, 1), colpixel(defaultbg));
	/* the events of the X server make st draw again */
	XMapWindow(xw.dpy, xw.win);
	pump();
	CHECK(win.mode & MODE_VISIBLE);
	CHECK_INT(pixel(0, 0, 1, 1), colpixel(2));
	win.mode |= MODE_VISIBLE;
	clear();
	test_draw();
	CHECK_INT(nxerror, 0);
}

static long
eventmask(void)
{
	XWindowAttributes a;

	if (!XGetWindowAttributes(xw.dpy, xw.win, &a))
		return -1;
	return a.your_event_mask;
}

TEST(x_pointer_motion_only_on_request)
{
	long mask;

	clear();
	mask = eventmask();
	CHECK(!(mask & PointerMotionMask));
	test_feed("\033[?1003h");
	CHECK_INT(eventmask(), mask | PointerMotionMask);
	test_feed("\033[?1003l");
	CHECK_INT(eventmask(), mask);
	/* the other mouse modes do without */
	test_feed("\033[?1002h");
	CHECK_INT(eventmask(), mask);
	test_feed("\033[?1002l");
}

TEST(x_input_method_follows_cursor)
{
	if (!xw.ime.xic)
		SKIP("no input method");
	clear();
	test_feed("\033[4;6H");
	test_draw();
	CHECK_INT(xw.ime.spot.x, borderpx + 5 * win.cw);
	CHECK_INT(xw.ime.spot.y, borderpx + 4 * win.ch);
	clear();
	test_draw();
	CHECK_INT(xw.ime.spot.x, borderpx);
	CHECK_INT(xw.ime.spot.y, borderpx + win.ch);
	CHECK_INT(nxerror, 0);
}
/*
 * Broken transfers: st goes on listening for the next piece of one that
 * never ends, and so sees the property of the next paste twice.
 */

/* the owner dies after three chunks, a new one takes over */
static int
brokenpaste(Peer *p, const char *data, size_t len, size_t chunk)
{
	if (!peeropen(p))
		return 0;
	clear();
	gotreset();
	peerown(p, XA_PRIMARY, data, len, chunk);
	selpaste(NULL);
	transfer(p, 3);
	CHECK_INT(p->nchunks, 3);
	peerclose(p);
	ststep(1000);
	return 1;
}

TEST(x_incr_paste_owner_disappears)
{
	Peer p;
	size_t chunk = 1000;
	char *data = pattern(10 * chunk);
	char *want = typed(data, 3 * chunk, "", "");

	if (!brokenpaste(&p, data, 10 * chunk, chunk))
		SKIP("no second connection to the X server");
	/* half a paste is none: "rm -rf /tmp/x" is not cut to "rm -rf /" */
	CHECK_STR(got, "");
	CHECK(want != NULL);

	/* the next paste works */
	gotreset();
	xsetsel(xstrdup("next\n"));
	selpaste(NULL);
	pump();
	drain();
	CHECK_STR(got, "next\r");
	free(data);
	free(want);
	pasteend(&p);
}

TEST(x_bracketed_paste_after_broken_transfer)
{
	Peer p;
	char *data = pattern(10000);

	if (!brokenpaste(&p, data, 10000, 1000))
		SKIP("no second connection to the X server");
	gotreset();
	test_feed("\033[?2004h");
	xsetsel(xstrdup("next"));
	selpaste(NULL);
	pump();
	drain();
	CHECK_STR(got, "\033[200~next\033[201~");
	free(data);
	pasteend(&p);
}

TEST(x_incr_paste_after_broken_transfer)
{
	Peer p;
	size_t len = 10000, chunk = 1000;
	char *data = pattern(len);
	char *want = typed(data, len, "", "");
	int i;

	if (!brokenpaste(&p, data, len, chunk))
		SKIP("no second connection to the X server");
	gotreset();
	if (!peeropen(&p))
		SKIP("no second connection to the X server");
	peerown(&p, XA_PRIMARY, data, len, chunk);
	selpaste(NULL);
	/*
	 * An owner that is quick to answer the first event st handles, as
	 * one in another process can be.
	 */
	for (i = 0; i < 100 && p.state == PEER_IDLE; i++) {
		XSync(xw.dpy, False);
		peerstep(&p);
	}
	ststep(1);
	peerstep(&p);
	transfer(&p, INT_MAX);
	CHECK_INT(p.state, PEER_DONE);
	CHECK_MEM(got, ngot, want, len);
	free(data);
	free(want);
	pasteend(&p);
}
