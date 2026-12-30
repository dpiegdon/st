# st test suite
# See README in this directory. Run with: make -C tests
.POSIX:

include ../config.mk

# sanitizers turn out-of-bounds reads and undefined behaviour into
# failures; "make SAN=" builds without them
SAN = -fsanitize=address,undefined -fno-sanitize-recover=undefined
TCFLAGS = -g -O1 -Wall -Wno-unused-function -Wno-maybe-uninitialized $(SAN) $(INCS) $(STCPPFLAGS) $(CPPFLAGS)
TENV = ASAN_OPTIONS=detect_leaks=0 LC_ALL=C.UTF-8

B = build
SRC = ../st.c ../st.h ../win.h ../x.c ../arg.h ../emoji.h ../config.def.h
TERMSRC = term_test.c t.h t_commits.c t_color.c t_basic.c t_tty.c
XSRC = x_test.c x_basic.c x_more.c t.h st_access.c

check: check-term check-x check-e2e check-misc

# The sources are copied so that the tests always build against
# config.def.h, whatever config.h the user has.
$(B)/.src: $(SRC)
	mkdir -p $(B)
	cp $(SRC) $(B)/
	cp ../config.def.h $(B)/config.h
	touch $@

$(B)/term_test: $(B)/.src $(TERMSRC)
	$(CC) $(TCFLAGS) -I$(B) -o $@ term_test.c

$(B)/x_test: $(B)/.src $(XSRC)
	cat $(B)/st.c st_access.c > $(B)/st_x.c
	$(CC) $(TCFLAGS) -pthread -I$(B) -I. -o $@ x_test.c $(B)/st_x.c $(LIBS)

# the program itself, and the test that runs it in a window of its own
$(B)/st: $(B)/.src
	$(CC) $(TCFLAGS) -I$(B) -o $@ $(B)/st.c $(B)/x.c $(STCOV) $(LIBS)

$(B)/e2e_test: e2e_test.c t.h
	mkdir -p $(B)
	$(CC) -g -O1 -Wall -Wno-unused-function -D_XOPEN_SOURCE=600 $(INCS) -o $@ e2e_test.c \
		-L$(X11LIB) -lX11

# T=substring runs only the tests whose name contains it
check-term: $(B)/term_test
	@$(TENV) $(B)/term_test "$(T)" $(B)/term_test.log || \
		{ echo "--- from $(B)/term_test.log"; \
		  grep -E 'ERROR: AddressSanitizer|runtime error' \
			$(B)/term_test.log | head -n 5; \
		  tail -n 15 $(B)/term_test.log; exit 1; }

# needs an X server: a private Xvfb, or the one named by ST_TEST_DISPLAY
check-x: $(B)/x_test
	@if [ -n "$$ST_TEST_DISPLAY" ]; then \
		DISPLAY="$$ST_TEST_DISPLAY" $(TENV) \
			$(B)/x_test "$(T)" $(B)/x_test.log; \
	elif command -v xvfb-run >/dev/null 2>&1; then \
		$(TENV) xvfb-run -a $(B)/x_test "$(T)" $(B)/x_test.log; \
	else \
		echo "SKIP x_test: no xvfb-run (or set ST_TEST_DISPLAY)"; \
	fi || { echo "--- from $(B)/x_test.log"; \
		grep -E 'ERROR: AddressSanitizer|runtime error' \
			$(B)/x_test.log | head -n 5; \
		tail -n 15 $(B)/x_test.log; exit 1; }

check-e2e: $(B)/st $(B)/e2e_test
	@if [ -n "$$ST_TEST_DISPLAY" ]; then \
		DISPLAY="$$ST_TEST_DISPLAY" $(TENV) \
			$(B)/e2e_test $(B)/st "$(T)" $(B)/e2e_test.log; \
	elif command -v xvfb-run >/dev/null 2>&1; then \
		$(TENV) xvfb-run -a \
			$(B)/e2e_test $(B)/st "$(T)" $(B)/e2e_test.log; \
	else \
		echo "SKIP e2e_test: no xvfb-run (or set ST_TEST_DISPLAY)"; \
	fi || { echo "--- from $(B)/e2e_test.log"; \
		grep -E 'ERROR: AddressSanitizer|runtime error' \
			$(B)/e2e_test.log | head -n 5; \
		tail -n 15 $(B)/e2e_test.log; exit 1; }

check-misc:
	sh misc_test.sh

# lines of st.c and x.c the suite runs; "sh coverage.sh list" also
# writes those it does not to build/uncovered.txt
coverage:
	sh coverage.sh

# speed of the working tree, next to that of the revisions in BASE
bench:
	sh bench.sh $(BASE)

clean:
	rm -rf $(B)

.PHONY: check check-term check-x check-e2e check-misc coverage bench clean
