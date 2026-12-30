#!/bin/sh
# Line coverage of st.c and x.c by the whole suite: make -C tests coverage
# Needs gcc and gcov. The lines a test binary ran are added up over all
# of them (term_test, x_test and the st binary of e2e_test).
set -e
cd "$(dirname "$0")"

make clean >/dev/null
make check SAN=--coverage \
	STCOV="cov_exit.c -Wl,--wrap=_exit -Wl,--wrap=exit" >build.cov.log 2>&1 || {
	tail -n 20 build.cov.log
	echo "coverage: the suite failed, see tests/build.cov.log"
	exit 1
}
mv build.cov.log build/coverage.log

for f in build/*.gcda; do
	gcov -t -o build "$f" 2>/dev/null ||
		echo "coverage: no counts from $f" >&2
done | awk -F: -v list="${1:-}" -v nst="$(wc -l < build/st.c)" '
# "   count:  lineno:text", in front of each file "-: 0:Source:path"
$2 + 0 == 0 && $3 == "Source" {
	src = $4
	sub(/.*\//, "", src)
	isx = (src == "st_x.c") # st.c with the accessors of the tests behind
	if (isx)
		src = "st.c"
	want = (src == "st.c" || src == "x.c")
	next
}
!want { next }
{
	n = $2 + 0
	c = $1
	gsub(/[ *]/, "", c)
	if (c == "-" || n == 0 || (isx && n > nst))
		next
	key = src ":" n
	if (!(key in seen)) {
		seen[key] = 1
		total[src]++
		line[src, n] = 1
		if (n > max[src])
			max[src] = n
	}
	if (c != "#####" && c != "=====" && c + 0 > 0 && !(key in hit)) {
		hit[key] = 1
		done[src]++
	}
}
END {
	for (src in total) {
		printf "%-5s %5.1f%% of %d lines\n", src,
		       100 * done[src] / total[src], total[src]
		if (list != "")
			for (n = 1; n <= max[src]; n++)
				if ((src, n) in line && !((src ":" n) in hit))
					printf "%s:%d\n", src, n > "build/uncovered.txt"
	}
}' | sort
