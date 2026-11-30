# libtam sandbox: small play programs built from this checkout's libtam.
#
#   make          build bin/keys, bin/pick, bin/lock and bin/check
#   make clean    remove bin/
#
# Nothing is installed. The programs link the archives in ../build, so
# they always show the libtam source in this tree. See README-sandbox.

CC ?= cc
CFLAGS ?= -O1 -g
override CFLAGS += -std=c17 -D_GNU_SOURCE -Wall -Wextra -Wpedantic -I../include
DBUS_CFLAGS := $(shell pkg-config --cflags dbus-1)
DBUS_LIBS := $(shell pkg-config --libs dbus-1)

CORE = ../build/libtam.a
PORTAL = ../build/libtam-portal.a
PROGRAMS = bin/keys bin/pick bin/lock bin/check

all: $(PROGRAMS)

# Let libtam's own Makefile decide whether its archives are current.
$(CORE): FORCE
	$(MAKE) -C .. core
$(PORTAL): FORCE
	$(MAKE) -C .. portal

bin:
	mkdir -p $@

bin/keys: src/keys.c $(CORE) | bin
	$(CC) $(CFLAGS) $< $(CORE) -o $@

bin/lock: src/lock.c $(CORE) | bin
	$(CC) $(CFLAGS) $< $(CORE) -o $@

bin/check: src/check.c $(CORE) | bin
	$(CC) $(CFLAGS) $< $(CORE) -o $@

bin/pick: src/pick.c $(PORTAL) $(CORE) | bin
	$(CC) $(CFLAGS) $(DBUS_CFLAGS) $< $(PORTAL) $(CORE) -o $@ $(DBUS_LIBS)

clean:
	rm -rf bin

.PHONY: all clean FORCE
FORCE:
