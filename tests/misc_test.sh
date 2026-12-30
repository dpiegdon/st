#!/bin/sh
# See LICENSE file for copyright and license details.
#
# Tests of what is neither terminal nor window code: build flags, terminfo
# entry, ignored files. Run from the tests directory (make check-misc).

fail=0
n=0

ok() {
	n=$((n + 1))
	echo "ok $1"
}

notok() {
	n=$((n + 1))
	fail=$((fail + 1))
	echo "not ok $1"
}

skip() {
	n=$((n + 1))
	echo "ok $1 # SKIP $2"
}

# check NAME COMMAND...: the command has to succeed
check() {
	name=$1
	shift
	if "$@" >/dev/null 2>&1; then ok "$name"; else notok "$name"; fi
}

has() {
	printf '%s\n' "$1" | grep -q -e "$2"
}

top=..

# a33d15e build with optimisation and hardening flags
cc=$(make -C $top -n -B st.o 2>/dev/null)
ld=$(make -C $top -n -B st 2>/dev/null | grep -e '-o st')
for flag in '-O3' '-D_FORTIFY_SOURCE=3' '-fstack-protector-strong' '-fPIE' \
	'-fstack-clash-protection' '-fcf-protection' \
	'-ftrivial-auto-var-init=zero' '-Wall' '-Wextra' '-Wformat=2'; do
	check "c_a33d15e_compile_flag_$flag" has "$cc" " $flag\\( \\|\$\\)"
done
for flag in '-pie' '-z,relro' '-z,now' '-z,noexecstack'; do
	check "c_a33d15e_link_flag_$flag" has "$ld" "$flag"
done
# the last -O counts: make's own default CFLAGS (-O1) must not follow ours
check build_optimisation_is_in_effect test \
	"$(printf '%s\n' "$cc" | grep -o -e ' -O[0-9a-z]*' | tail -n 1)" = ' -O3'
# plain "make" leaves a stripped binary: no symbols, no debug information
check build_binary_is_stripped has "$ld" ' -s\( \|$\)'
# CFLAGS of the user replace the optimisation, not the hardening
cc=$(make -C $top -n -B st.o CFLAGS=-O0 2>/dev/null)
check c_a33d15e_user_cflags_take_precedence test \
	"$(printf '%s\n' "$cc" | grep -o -e ' -O[0-9a-z]*' | tail -n 1)" = ' -O0'
check c_a33d15e_user_cflags_keep_hardening \
	has "$cc" '-fstack-protector-strong.* -O0'

# the real build: no warnings, and the flags did what they are for
dir=$(mktemp -d)
(cd $top && cp st.c x.c st.h win.h arg.h emoji.h config.def.h config.mk \
	Makefile "$dir"/)
if (cd "$dir" && make CFLAGS='-O3 -Werror' >build.log 2>&1) &&
   ! grep -q -e 'warning:' "$dir"/build.log; then
	ok build_has_no_warnings
else
	notok build_has_no_warnings
	grep -e 'error:' -e 'warning:' "$dir"/build.log | head -n 10 |
		sed 's/^/# /'
fi
if [ -x "$dir"/st ] && command -v readelf >/dev/null 2>&1; then
	dyn=$(readelf -dW "$dir"/st 2>/dev/null)
	seg=$(readelf -lW "$dir"/st 2>/dev/null)
	sym=$(readelf -W --dyn-syms "$dir"/st 2>/dev/null)
	sec=$(readelf -SW "$dir"/st 2>/dev/null)
	check build_binary_is_pie has "$dyn" 'FLAGS_1.*PIE'
	check build_binary_binds_now has "$dyn" 'BIND_NOW\|FLAGS_1.*NOW'
	check build_binary_has_relro has "$seg" 'GNU_RELRO'
	check build_binary_stack_is_not_executable \
		has "$seg" 'GNU_STACK.* RW  *0x'
	check build_binary_has_stack_protector has "$sym" '__stack_chk_fail'
	check build_binary_is_fortified has \
		"$(printf '%s\n' "$sym" | grep -v stack_chk)" '_chk'
	check build_binary_has_no_symbol_table \
		sh -c "! printf '%s\n' \"\$1\" | grep -q -e '\.symtab\|\.debug_'" - "$sec"
	case $(uname -m) in
	x86_64|i?86)
		# the landing pads of indirect branches; whether they are
		# enforced is up to the libraries, the kernel and the CPU
		if command -v objdump >/dev/null 2>&1; then
			check build_binary_has_branch_landing_pads has \
				"$(objdump -d "$dir"/st 2>/dev/null)" 'endbr'
		else
			skip build_binary_has_branch_landing_pads "no objdump"
		fi ;;
	*)	skip build_binary_has_branch_landing_pads "not x86" ;;
	esac
else
	skip build_binary_properties "no build or no readelf"
fi
rm -rf "$dir"

# 9458070 ignore build artifacts
if git -C $top rev-parse --git-dir >/dev/null 2>&1; then
	for f in st st.o x.o config.h; do
		check "c_9458070_ignored_$f" git -C $top check-ignore -q "$f"
	done
	for f in st.c x.c config.def.h config.mk tests/Makefile; do
		check "c_9458070_not_ignored_$f" \
			sh -c "! git -C $top check-ignore -q $f"
	done
else
	skip c_9458070_ignored_files "not a git checkout"
fi

# 4511953 DECSCUSR 0 and RIS reset the cursor to the configured style
if command -v tic >/dev/null 2>&1 && command -v infocmp >/dev/null 2>&1; then
	dir=$(mktemp -d)
	if tic -sx -o "$dir" $top/st.info >/dev/null 2>&1; then
		ok terminfo_compiles
	else
		notok terminfo_compiles
	fi
	info=$(TERMINFO=$dir infocmp -x -1 st-256color 2>/dev/null)
	check c_4511953_terminfo_Se_resets_cursor_style has "$info" 'Se=\\E\[0 q,'
	check terminfo_Ss_sets_cursor_style has "$info" 'Ss=\\E\[%p1%d q,'
	check terminfo_256_colors has "$info" 'colors#\(256\|0x100\),'
	# 24 bit color: Tc for tmux, setrgbf and setrgbb for tmux and others
	check terminfo_Tc has "$info" '^	Tc,'
	check terminfo_setrgbf has "$info" 'setrgbf=\\E\[38;2;%p1%d;%p2%d;%p3%dm,'
	check terminfo_setrgbb has "$info" 'setrgbb=\\E\[48;2;%p1%d;%p2%d;%p3%dm,'
	for t in st st-256color st-meta st-meta-256color st-bs st-bs-256color; do
		check "terminfo_${t}_has_setrgbf" \
			sh -c "TERMINFO=$dir infocmp -x -1 $t | grep -q setrgbf="
	done
	rm -rf "$dir"
else
	skip terminfo "no tic or infocmp"
fi

if [ $fail -eq 0 ]; then
	echo "PASS: $n tests, 0 failed"
else
	echo "FAIL: $n tests, $fail failed"
	exit 1
fi
