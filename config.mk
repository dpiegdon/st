# st version
VERSION = 0.9.3

# Customize below to fit your system

# paths
PREFIX = /usr/local
MANPREFIX = $(PREFIX)/share/man

X11INC = /usr/X11R6/include
X11LIB = /usr/X11R6/lib

PKG_CONFIG = pkg-config

# includes and libs
INCS = -I$(X11INC) \
       `$(PKG_CONFIG) --cflags fontconfig` \
       `$(PKG_CONFIG) --cflags freetype2` \
       `$(PKG_CONFIG) --cflags harfbuzz`
LIBS = -L$(X11LIB) -lm -lrt -lX11 -lutil -lXft -lXrender \
       `$(PKG_CONFIG) --libs fontconfig` \
       `$(PKG_CONFIG) --libs freetype2` \
       `$(PKG_CONFIG) --libs harfbuzz`

# flags
STCPPFLAGS = -DVERSION=\"$(VERSION)\" -D_XOPEN_SOURCE=600
# optimisation: -O3 scrolls text a fifth faster than -O2, link time
# optimisation and -march=native add nothing (make -C tests bench).
# It has to be CFLAGS: make's own default for it is -O1, and as the last
# flag that would win over any -O in front of it.
CFLAGS = -O3
# warnings: the build is free of them, tests/misc_test.sh builds with
# -Werror. Not on: what the code and config.h do on purpose all over
# (handlers that ignore their argument, tables without every field).
WARNCFLAGS = -Wall -Wextra -Wformat=2 -Wvla -Wstrict-prototypes \
	-Wmissing-prototypes -Wold-style-definition -Wpointer-arith \
	-Wcast-qual -Wcast-align -Wundef -Wnull-dereference -Wlogical-op \
	-Wduplicated-cond -Wduplicated-branches -Walloca -Wtrampolines \
	-Wno-unused-parameter -Wno-unused-function -Wno-sign-compare \
	-Wno-type-limits -Wno-missing-field-initializers
# hardening: a terminal parses untrusted input all day
# (-fcf-protection is for x86 only: remove it elsewhere)
HARDENCPPFLAGS = -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=3
HARDENCFLAGS = -fstack-protector-strong -fstack-clash-protection \
	-fcf-protection -ftrivial-auto-var-init=zero -fPIE
HARDENLDFLAGS = -pie -Wl,-z,relro,-z,now,-z,noexecstack
STCFLAGS = $(INCS) $(STCPPFLAGS) $(HARDENCPPFLAGS) $(CPPFLAGS) $(WARNCFLAGS) $(HARDENCFLAGS) $(CFLAGS)
# -s: strip the binary
STLDFLAGS = $(LIBS) $(HARDENLDFLAGS) -s $(LDFLAGS)

# OpenBSD:
#CPPFLAGS = -DVERSION=\"$(VERSION)\" -D_XOPEN_SOURCE=600 -D_BSD_SOURCE
#LIBS = -L$(X11LIB) -lm -lX11 -lutil -lXft -lXrender \
#       `$(PKG_CONFIG) --libs fontconfig` \
#       `$(PKG_CONFIG) --libs freetype2` \
       `$(PKG_CONFIG) --libs harfbuzz`
#MANPREFIX = ${PREFIX}/man

# compiler and linker
# CC = c99
