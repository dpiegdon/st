/* See LICENSE file for copyright and license details. */
/*
 * Minimal test framework: tests register themselves, failed checks are
 * reported with file and line and do not stop the test.
 *
 *	TEST(name) { CHECK(cond); CHECK_INT(got, want); CHECK_STR(got, want); }
 *
 * The binary runs every test, or those whose name contains argv[1].
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
	const char *name;
	void (*fn)(void);
} Test;

static Test t_tests[1024];
static int t_ntests, t_failed, t_skipped;

static void
t_register(const char *name, void (*fn)(void))
{
	if (t_ntests < (int)(sizeof(t_tests) / sizeof(t_tests[0]))) {
		t_tests[t_ntests].name = name;
		t_tests[t_ntests++].fn = fn;
	}
}

#define TEST(name) \
	static void name(void); \
	static void __attribute__((constructor)) t_reg_##name(void) \
	{ t_register(#name, name); } \
	static void name(void)

#define T_FAIL(...) do { \
		printf("# %s:%d: ", __FILE__, __LINE__); \
		printf(__VA_ARGS__); \
		printf("\n"); \
		t_failed++; \
	} while (0)

#define CHECK(cond) do { \
		if (!(cond)) \
			T_FAIL("CHECK(%s) failed", #cond); \
	} while (0)

#define CHECK_INT(got, want) do { \
		long long t_g = (long long)(got), t_w = (long long)(want); \
		if (t_g != t_w) \
			T_FAIL("%s: got %lld (0x%llx), want %lld (0x%llx)", \
			       #got, t_g, t_g, t_w, t_w); \
	} while (0)

#define CHECK_STR(got, want) do { \
		const char *t_g = (got), *t_w = (want); \
		if (!t_g || strcmp(t_g, t_w)) \
			T_FAIL("%s:\n#   got  \"%s\"\n#   want \"%s\"", \
			       #got, t_g ? t_g : "(null)", t_w); \
	} while (0)

#define CHECK_MEM(got, gotlen, want, wantlen) do { \
		size_t t_gl = (gotlen), t_wl = (wantlen); \
		if (t_gl != t_wl || memcmp((got), (want), t_wl)) \
			T_FAIL("%s: %zu bytes differ from the %zu wanted", \
			       #got, t_gl, t_wl); \
	} while (0)

/* leave the test: it cannot run here */
#define SKIP(reason) do { \
		printf("# skip: %s\n", reason); \
		t_skipped = 1; \
		return; \
	} while (0)

static int
t_main(int argc, char *argv[])
{
	int i, before, nrun = 0, nfail = 0, nskip = 0;

	setvbuf(stdout, NULL, _IOLBF, 0);
	for (i = 0; i < t_ntests; i++) {
		if (argc > 1 && !strstr(t_tests[i].name, argv[1]))
			continue;
		/* named first: a crash is attributed to the right test */
		printf("# %s\n", t_tests[i].name);
		before = t_failed;
		t_skipped = 0;
		t_tests[i].fn();
		nrun++;
		if (t_failed != before) {
			nfail++;
			printf("not ok %s\n", t_tests[i].name);
		} else if (t_skipped) {
			nskip++;
			printf("ok %s # SKIP\n", t_tests[i].name);
		} else {
			printf("ok %s\n", t_tests[i].name);
		}
	}
	printf("%s: %d tests, %d failed, %d skipped\n",
	       nfail ? "FAIL" : "PASS", nrun, nfail, nskip);
	return nfail || !nrun;
}
