#!/bin/sh
# How fast is st? sh tests/bench.sh [revision...]
#
# Measures the working tree and, to compare, the git revisions named
# (make -C tests bench BASE=fdaadd5), each built with its own
# config.def.h and the flags of its config.mk:
#  - the terminal alone: MB/s of program output parsed, no window
#  - the st binary in an X server (xvfb-run or ST_TEST_DISPLAY): seconds
#    from start to the answer to a request behind 30 and 40 MB of
#    scrolling output, drawing included; "empty" is what starting and
#    leaving costs
# The best of five runs counts. Numbers of different machines, or of
# a machine that is busy, do not compare.
set -e
cd "$(dirname "$0")"
B=build/bench
mkdir -p $B/data

# workloads, a few MB each
gen() {
	awk -v kind="$1" -v n="$2" '
	function rnd(k) { seed = (seed * 1103515245 + 12345) % 2147483648
		return int(seed / 65536) % k }
	function word() { return w[rnd(nw)] }
	BEGIN {
		seed = 42; E = sprintf("%c", 27)
		nw = split("the of and to in is you that it he was for on are " \
			"as with his they at be this have from or one had by word " \
			"but not what all were we when your can said there use an " \
			"each which she do how their if will up other about out", w, " ") 
		for (i = 1; i <= nw; i++) w[i - 1] = w[i]
		nc = split("中 文 字 符 終 端 表 示 速 度 日 本 語 한 글 测 试", c, " ")
		ne = split("é ñ ü 👍🏽 👨‍👩‍👧 ⚠️ 🇩🇪 ✔️ ❤️ 😀 ā́ 🏳️‍🌈 ☎️ →", em, " ")
		for (l = 0; l < n; l++) {
			s = ""
			if (kind == "ascii") {
				for (k = 8 + rnd(8); k > 0; k--) s = s word() " "
			} else if (kind == "cjk") {
				for (k = 20 + rnd(25); k > 0; k--) s = s c[1 + rnd(nc)]
			} else if (kind == "emoji") {
				for (k = 6 + rnd(8); k > 0; k--)
					s = s word() " " em[1 + rnd(ne)] " "
			} else if (kind == "color") {
				for (k = 6 + rnd(6); k > 0; k--) {
					m = rnd(4)
					if (m == 0) a = sprintf("%d;%d", rnd(2), 30 + rnd(8))
					else if (m == 1) a = "38;5;" rnd(256)
					else if (m == 2) a = sprintf("1;38;2;%d;%d;%d;48;2;%d;%d;%d", \
						rnd(256), rnd(256), rnd(256), rnd(256), rnd(256), rnd(256))
					else a = sprintf("4;%d", 90 + rnd(8))
					s = s E "[" a "m" word() E "[0m "
				}
			} else if (kind == "tui") {
				# what full screen programs send: addressing,
				# erasing, inserting, deleting, scrolling
				printf "%s[%d;%dH", E, 1 + rnd(24), 1 + rnd(70)
				m = rnd(8)
				if (m == 0) s = E "[K" word()
				else if (m == 1) s = E "[" (1 + rnd(9)) "X" word()
				else if (m == 2) s = E "[" (1 + rnd(5)) "@" word()
				else if (m == 3) s = E "[" (1 + rnd(5)) "P"
				else if (m == 4) s = E "[2;23r" E "[" (1 + rnd(3)) "S" E "[r"
				else if (m == 5) s = E "[" (1 + rnd(3)) "L" word() " " word()
				else if (m == 6) s = E "[7m" word() " " c[1 + rnd(nc)] E "[0m" E "[J"
				else s = word() " " word() " " word()
				printf "%s", s
				continue
			}
			printf "%s\r\n", s
		}
	}'
}
[ -s $B/data/ascii ] || gen ascii 60000 > $B/data/ascii
[ -s $B/data/cjk ]   || gen cjk 30000 > $B/data/cjk
[ -s $B/data/emoji ] || gen emoji 30000 > $B/data/emoji
[ -s $B/data/color ] || gen color 20000 > $B/data/color
[ -s $B/data/tui ]   || gen tui 150000 > $B/data/tui
# scrolling in the window: enough of it to tell differences
for k in ascii color; do
	[ -s $B/data/big$k ] || for i in 1 2 3 4 5 6 7 8 9 10; do
		cat $B/data/$k
	done > $B/data/big$k
done
: > $B/data/empty
KINDS="ascii cjk emoji color tui"

# the binaries of a revision, or of the working tree
build() {
	d=$B/$1
	rm -rf $d
	mkdir -p $d
	if [ "$1" = tree ]; then
		(cd .. && cp st.c st.h win.h x.c arg.h config.def.h config.mk \
			Makefile tests/$d/ && { cp emoji.h tests/$d/ 2>/dev/null || :; })
	else
		git -C .. archive "$1" | tar -x -C $d
	fi
	cp bench.c $d/
	(cd $d && cp config.def.h config.h &&
	 make -s st >/dev/null 2>&1 &&
	 ${CC:-cc} -O2 -w -D_XOPEN_SOURCE=600 -DVERSION='"bench"' -I. \
		-o bench bench.c -lutil) || { echo "bench: $1 does not build"; exit 1; }
}

# seconds st needs for the file, the best of three
timest() {
	best=
	for i in 1 2 3 4 5; do
		s=$(date +%s%N)
		F="$2" "$1"/st -e /bin/sh -c 'stty raw -echo; cat "$F"
			printf "\033[6n"; head -c 1 >/dev/null' 2>/dev/null
		t=$(( ($(date +%s%N) - s) / 1000000 ))
		[ -n "$best" ] && [ "$best" -le "$t" ] || best=$t
	done
	echo "$best"
}

if [ "$1" = __x ]; then         # in the X server
	shift
	for rev; do
		printf '%s:' "$rev"
		for k in empty bigascii bigcolor; do
			ms=$(timest $B/$rev $B/data/$k)
			printf '  %s %d.%03ds' $k $((ms / 1000)) $((ms % 1000))
		done
		echo
	done
	exit 0
fi

REVS="tree $*"
for rev in $REVS; do build $rev; done
ls -l $B/data | awk 'NR > 1 && $5 > 0 { printf "%s %.0f MB  ", $NF, $5 / 1e6 } END { print "" }'
echo "terminal alone:"
for rev in $REVS; do
	echo "$rev:"
	args=
	for k in $KINDS; do args="$args $B/data/$k"; done
	LC_ALL=C.UTF-8 $B/$rev/bench $args | sed 's/^/  /'
done
echo "st in an X server:"
if [ -n "$ST_TEST_DISPLAY" ]; then
	DISPLAY="$ST_TEST_DISPLAY" LC_ALL=C.UTF-8 sh "$0" __x $REVS
elif command -v xvfb-run >/dev/null 2>&1; then
	LC_ALL=C.UTF-8 xvfb-run -a sh "$0" __x $REVS
else
	echo "  skipped: no xvfb-run (or set ST_TEST_DISPLAY)"
fi
