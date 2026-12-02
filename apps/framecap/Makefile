# slynxcap: slynx's frame rate limit, an Xorg module. An extra: slynx itself doesn't build it, as it
# only loads into the Xorg it was built for (Xorg 21.1: extension ABI 10, Xorg 26: ABI 11).
#
#   make                      for the Xorg pkg-config finds (the one your system runs)
#   make install              as root: into that Xorg's module folder
#   make uninstall            as root: away again
#
# Another Xorg (a test one in /opt, say): point pkg-config at it, and build in a clean folder:
#   make clean && PKG_CONFIG_PATH=/opt/xorg-26/lib64/pkgconfig make && PKG_CONFIG_PATH=… make install
#
# Then switched on with 50-slynxcap.conf (README.md in this folder).

PKG_CONFIG ?= pkg-config
CC ?= cc
CFLAGS ?= -O2 -g
DESTDIR ?=

XORG_CFLAGS := $(shell $(PKG_CONFIG) --cflags xorg-server 2>/dev/null)
MODULEDIR := $(shell $(PKG_CONFIG) --variable=moduledir xorg-server 2>/dev/null)

all: libslynxcap.so

check-sdk:
	@if [ -z "$(MODULEDIR)" ]; then \
	  echo "slynxcap: Xorg's SDK not found (pkg-config xorg-server). Install xorg-server's headers"; \
	  echo "          (Slackware: xorg-server is complete; Debian: xserver-xorg-dev; Arch: xorg-server-devel)."; \
	  exit 1; fi

libslynxcap.so: slynxcap.c | check-sdk
	$(CC) $(CFLAGS) -fPIC -shared -fvisibility=hidden -Wall -Wextra -Wno-unused-parameter \
	  -Wno-sign-compare -Wno-missing-field-initializers $(XORG_CFLAGS) -o $@ slynxcap.c $(LDFLAGS)
	@echo "slynxcap: built for Xorg $$($(PKG_CONFIG) --modversion xorg-server) ($(MODULEDIR))"

install: libslynxcap.so
	install -Dm755 libslynxcap.so $(DESTDIR)$(MODULEDIR)/extensions/libslynxcap.so

uninstall: check-sdk
	rm -f $(DESTDIR)$(MODULEDIR)/extensions/libslynxcap.so

clean:
	rm -f libslynxcap.so

.PHONY: all check-sdk install uninstall clean
