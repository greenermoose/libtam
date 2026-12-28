# Default libtam build is five static libraries (display/session are optional):
#   libtam.a         the core; needs only libc
#   libtam-dbus.a    asynchronous D-Bus on tam_loop (pkg-config dbus-1)
#   libtam-portal.a  desktop portals; needs D-Bus (pkg-config dbus-1)
#   libtam-render.a  document source, layout and Markdown/HTML/Mermaid
#                    rendering; needs only libtam.a
#   libtam-tui.a     terminal widgets and input
# Programs link them statically, so each carries only the objects it uses and
# only users of the D-Bus archives load D-Bus.

DBUS_CFLAGS ?= $(shell pkg-config --cflags dbus-1)

CFLAGS ?= -O2 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=3 -Wall -Wextra -Wpedantic
# Keep stack frames under 4 KiB for musl's 128 KiB default thread stack
# (applied to libtam.a, libtam-portal.a, and libtam-render.a).
FRAME_FLAGS = -Wframe-larger-than=4096
# Debug information names source files relative to the source tree, not
# the directory it was built in, so builds in different places are identical.
override CFLAGS += -g -fPIC -Iinclude -ffile-prefix-map=$(CURDIR)=.
# libtam is C17 with Linux and GNU interfaces. The public headers set no
# feature macros: programs choose theirs (tests/check-source.lua).
override CFLAGS += -std=c17 -D_GNU_SOURCE
# Development installs default to $(HOME)/.local so they need no root;
# /usr/local is retired on Tamlinux. An explicit PREFIX still wins.
PREFIX ?= $(HOME)/.local
PKGCONFIGDIR ?= $(PREFIX)/lib/pkgconfig
LUADIR ?= $(PREFIX)/share/tamlinux/lua
LUA_MODULES = lua/tam/json.lua lua/tam/posix.lua lua/tam/proc.lua \
              lua/tam/cli.lua lua/tam/sha256.lua lua/tam/toml.lua lua/tam/re.lua
VERSION := $(shell tr -d '[:space:]' < VERSION)
TAM_VERSION_MAJOR := $(shell echo $(VERSION) | cut -d. -f1)
TAM_VERSION_MINOR := $(shell echo $(VERSION) | cut -d. -f2)
TAM_VERSION_PATCH := $(shell echo $(VERSION) | cut -d. -f3)
MAN3DIR ?= $(PREFIX)/share/man/man3
MAN3_PAGES = $(wildcard man/man3/*.3)
EXAMPLE_CFLAGS = $(CFLAGS) -D_FILE_OFFSET_BITS=64
EXAMPLE_DIR = build/examples
LUA ?= lua
TIMING ?= 1
export TIMING

# The timer needs Lua 5.5 with the bit and ffi modules that tam-moon installs.
# Without them, or with "make MAKE_TIMER=", the same stages run without
# progress lines, times, stall checks or the block on sudo and pkexec in tests.
ifneq ($(origin MAKE_TIMER),command line)
MAKE_TIMER  := $(LUA) $(CURDIR)/tools/make-timer.lua
ifneq ($(shell TAM_MAKE_STAGE_WAIT_FILE= $(MAKE_TIMER) wait true >/dev/null 2>&1 && echo yes),yes)
MAKE_TIMER  :=
ifeq ($(MAKELEVEL),0)
$(warning no timing, stall checks or root block: $(LUA) cannot load bit and ffi; install tam-moon)
endif
endif
endif
RUN_SESSION  = $(if $(MAKE_TIMER),$(MAKE_TIMER) session,sh -c 'shift; exec "$$@"' _)
RUN_STAGE    = $(if $(MAKE_TIMER),$(MAKE_TIMER) run,sh -c 'shift; exec "$$@"' _)
RUN_EACH     = $(if $(MAKE_TIMER),$(MAKE_TIMER) each,sh -c 'shift; for c; do sh -c "$$c" || exit 1; done' _)
# Build stages use every CPU, or share the jobs of an outer "make -j".
JOBS        ?= $(shell nproc)
PAR          = $(if $(findstring jobserver,$(MAKEFLAGS)),,-j$(JOBS))

# "make" alone builds the libraries; the version rule below is not the goal.
.DEFAULT_GOAL := all

include/tam.h: VERSION
	@sed -i \
	  -e 's/^#define TAM_VERSION_MAJOR .*/#define TAM_VERSION_MAJOR $(TAM_VERSION_MAJOR)/' \
	  -e 's/^#define TAM_VERSION_MINOR .*/#define TAM_VERSION_MINOR $(TAM_VERSION_MINOR)/' \
	  -e 's/^#define TAM_VERSION_PATCH .*/#define TAM_VERSION_PATCH $(TAM_VERSION_PATCH)/' \
	  -e 's/^#define TAM_VERSION_STRING .*/#define TAM_VERSION_STRING "$(VERSION)"/' $@

SRCS = src/tam_version.c \
       src/tam_term.c \
       src/tam_str.c \
       src/tam_exec.c \
       src/tam_fs.c \
       src/tam_path.c \
       src/tam_ini.c \
       src/tam_sha256.c \
       src/tam_walk.c \
       src/tam_rec.c \
       src/tam_fs_tree.c \
       src/tam_cultivar.c \
       src/tam_uni.c \
       src/tam_key.c \
       src/tam_tty.c \
       src/tam_pager.c \
       src/tam_io.c \
       src/tam_proc.c \
       src/tam_sock.c \
       src/tam_b64.c \
       src/tam_chk.c \
       src/tam_arena.c \
       src/tam_sv.c \
       src/tam_vec.c \
       src/tam_map.c \
       src/tam_json.c \
       src/tam_time.c \
       src/tam_parse.c \
       src/tam_loop.c \
       src/tam_watch.c \
       src/tam_link.c \
       src/tam_jtree.c \
       src/tam_exec_async.c

OBJS = $(patsubst src/%.c,build/%.o,$(SRCS))
SAN_OBJS = $(patsubst src/%.c,build/san/%.o,$(SRCS))
CORE_LIB = build/libtam.a
SAN_LIB = build/libtam-san.a
DBUS_LIB = build/libtam-dbus.a
PORTAL_LIB = build/libtam-portal.a
TEST_BIN = build/test_tam
FILES_TEST_BIN = build/test_tam_files
DBUS_TEST_BIN = build/test_tam_dbus
PORTAL_TEST_BIN = build/test_tam_portal
CULTIVAR_TEST_BIN = build/test_tam_cultivar
TERMINAL_TEST_BIN = build/test_tam_terminal
PRIMITIVES_TEST_BIN = build/test_tam_primitives
CHK_TEST_BIN = build/test_chk
PARSE_TEST_BIN = build/test_parse
UNI_TEST_BIN = build/test_uni
LOOP_TEST_BIN = build/test_loop
WATCH_TEST_BIN = build/test_watch
ARENA_TEST_BIN = build/test_arena
SV_TEST_BIN = build/test_sv
VEC_TEST_BIN = build/test_vec
MAP_TEST_BIN = build/test_map
JSON_TEST_BIN = build/test_json
TIME_TEST_BIN = build/test_time
JTREE_TEST_BIN = build/test_jtree
LINK_TEST_BIN = build/test_link
OOM_TEST_BIN = build/test_oom
FUZZ_TEST_BIN = build/test_fuzz
OOM_WRAPS = malloc calloc realloc strdup strndup
# libtam-render.a: tam-view's document source, layout and renderers. It
# needs only libtam.a, so it is built and installed by default.
RENDER_SRCS = src/render/source.c src/render/layout.c src/render/render.c \
              src/render/render_md.c src/render/render_html.c src/render/render_mermaid.c \
              src/render/html_document.c
RENDER_OBJS = $(patsubst src/render/%.c,build/render/%.o,$(RENDER_SRCS))
RENDER_SAN_OBJS = $(patsubst src/render/%.c,build/render-san/%.o,$(RENDER_SRCS))
RENDER_LIB = build/libtam-render.a
RENDER_SAN_LIB = build/libtam-render-san.a
RENDER_CFLAGS = -D_FILE_OFFSET_BITS=64 -Isrc/render
RENDER_TEST_BIN = build/test_tam_render
RENDER_LAYOUT_TEST_BIN = build/test_tam_render_layout
DISPLAY_SRCS = src/tam_display_discovery.c src/tam_display_kms.c src/tam_display_plan.c src/tam_display_fbcon.c src/tam_vt.c src/tam_display_access.c src/tam_display_restore.c src/tam_display_atomic.c
DISPLAY_OBJS = $(patsubst src/%.c,build/display/%.o,$(DISPLAY_SRCS))
KMS_SRCS = src/tam_kms_read.c src/tam_kms_solve.c src/tam_kms_req.c \
           src/tam_kms_apply.c src/tam_kms_dumb.c src/tam_kms_event.c src/tam_kms_uevent.c
KMS_OBJS = $(patsubst src/%.c,build/kms/%.o,$(KMS_SRCS))
KMS_SAN_OBJS = $(patsubst src/%.c,build/kms-asan/%.o,$(KMS_SRCS))
KMS_LIB = build/libtam-kms.a
KEYMAP_LAYOUTS = layouts/us.layout layouts/uk.layout layouts/de.layout \
                 layouts/fr.layout layouts/us-intl.layout \
                 layouts/dvorak.layout layouts/colemak.layout
KEYMAP_SRCS = src/tam_keymap_syms.c src/tam_keymap_map.c \
              src/tam_keymap_state.c src/tam_keymap_xkb.c \
              src/tam_keymap_compose.c src/tam_kbd.c src/tam_kbd_compose.c
COMPOSE_GEN = build/compose_rules_gen.h
KEYMAP_GEN = build/keymap_tables_gen.c
KEYMAP_OBJS = $(patsubst src/%.c,build/keymap/%.o,$(KEYMAP_SRCS)) build/keymap/keymap_tables_gen.o
KEYMAP_SAN_OBJS = $(patsubst src/%.c,build/keymap-asan/%.o,$(KEYMAP_SRCS)) build/keymap-asan/keymap_tables_gen.o
KEYMAP_LIB = build/libtam-keymap.a
ACTIONS_SRCS = src/tam_actions_key.c src/tam_actions_parse.c \
               src/tam_actions_check.c src/tam_actions_write.c \
               src/tam_actions_compose.c src/tam_actions_expand.c \
               src/tam_actions_keys.c
ACTIONS_OBJS = $(patsubst src/%.c,build/actions/%.o,$(ACTIONS_SRCS))
ACTIONS_SAN_OBJS = $(patsubst src/%.c,build/actions-asan/%.o,$(ACTIONS_SRCS))
ACTIONS_LIB = build/libtam-actions.a
TAM_SESSION_SRCS = src/tam_session_dbus.c src/tam_session_logind.c \
                   src/tam_session_gpu.c
TAM_SESSION_OBJS = $(patsubst src/%.c,build/tam-session/%.o,$(TAM_SESSION_SRCS))
TAM_SESSION_SAN_OBJS = $(patsubst src/%.c,build/tam-session-asan/%.o,$(TAM_SESSION_SRCS))
TAM_SESSION_LIB = build/libtam-session.a
# libtam-font.a: TrueType parsing, kerning and antialiased filling, shared by
# tam-atom and the terminal core. Needs libc and libm.
FONT_SRCS = src/font/ttf.c src/font/kern.c src/font/raster.c
FONT_OBJS = $(patsubst src/font/%.c,build/font/%.o,$(FONT_SRCS))
FONT_SAN_OBJS = $(patsubst src/font/%.c,build/font-asan/%.o,$(FONT_SRCS))
FONT_LIB = build/libtam-font.a
# libtam-vte.a: the terminal itself (parser, grid, fonts, key encoding, pty
# and software drawing) shared by tam-last and tam-balm. Needs libc, libm,
# libtam.a and libtam-keymap.a. It carries the libtam-font.a objects, so its
# programs need not link that archive too.
VTE_SRCS = src/vte/vt.c src/vte/osc.c src/vte/term.c src/vte/select.c \
           src/vte/search.c src/vte/url.c src/vte/render.c src/vte/pty.c \
           src/vte/keys_encode.c \
           src/vte/keys_trace.c src/vte/font.c \
           src/vte/box.c src/vte/symbols.c
# us first, so that 'include us' resolves.
VTE_HEADERS = $(wildcard include/tam_vte_*.h)
VTE_OBJS = $(patsubst src/vte/%.c,build/vte/%.o,$(VTE_SRCS))
VTE_SAN_OBJS = $(patsubst src/vte/%.c,build/vte-asan/%.o,$(VTE_SRCS))
VTE_LIB = build/libtam-vte.a
VTE_TEST_BINS = build/test_vte_term build/test_vte_font build/test_vte_keys build/test_vte_render
# libtam-tui.a: the shared terminal interface (plans/P12): screen, color
# roles, splits, tabs, lists, views and the status line, menus, prompts and
# the mouse. Needs libc, libtam.a, libtam-actions.a and libtam-keymap.a.
TUI_SRCS = src/tui/screen.c src/tui/text.c src/tui/layout.c src/tui/list.c \
           src/tui/view.c src/tui/status.c src/tui/actions.c src/tui/reload.c \
           src/tui/input.c src/tui/field.c src/tui/modal.c
TUI_OBJS = $(patsubst src/tui/%.c,build/tui/%.o,$(TUI_SRCS))
TUI_SAN_OBJS = $(patsubst src/tui/%.c,build/tui-asan/%.o,$(TUI_SRCS))
TUI_LIB = build/libtam-tui.a
TUI_TEST_BIN = build/test_tui
TUI_INPUT_TEST_BIN = build/test_tui_input
TUI_TEST_BINS = $(TUI_TEST_BIN) $(TUI_INPUT_TEST_BIN) build/test_keys
# Extension protocols, as <name in our files>:<file in protocols/>.
WIRE_EXT = xdg:xdg-shell viewporter:viewporter fractional:fractional-scale-v1 \
           cursor_shape:cursor-shape-v1 tablet:tablet-v2 \
           panel_hover:tam-panel-hover-v1 \
           primary_selection:primary-selection-unstable-v1 \
           text_input:text-input-unstable-v3 \
           layer_shell:wlr-layer-shell-unstable-v1 \
           shortcuts_inhibit:keyboard-shortcuts-inhibit-unstable-v1
WIRE_SRCS = src/tam_wire_msg.c src/tam_wire_map.c \
            src/tam_wire_conn.c src/tam_wire_sock.c \
            src/tam_wire_protocol_gen.c \
            $(foreach p,$(WIRE_EXT),src/tam_wire_$(word 1,$(subst :, ,$(p)))_protocol_gen.c)
WIRE_HEADERS = include/tam_wire.h include/tam_wire_protocol.h \
               $(foreach p,$(WIRE_EXT),include/tam_wire_$(word 1,$(subst :, ,$(p)))_protocol.h)
# Two tables name an interface from another extension.
WIRE_IMPORTS = -include include/tam_wire_tablet_protocol.h \
               -include include/tam_wire_xdg_protocol.h
WIRE_OBJS = $(patsubst src/%.c,build/wire/%.o,$(WIRE_SRCS))
WIRE_SAN_OBJS = $(patsubst src/%.c,build/wire-asan/%.o,$(WIRE_SRCS))
WIRE_LIB = build/libtam-wire.a
WIRE_WRAPS = malloc calloc realloc
WIRE_XML = protocols/wayland.xml
WIRE_GEN_C = src/tam_wire_protocol_gen.c
WIRE_GEN_H = include/tam_wire_protocol.h
WAYLAND_INTEROP_CFLAGS ?= $(shell pkg-config --cflags wayland-client wayland-server 2>/dev/null)
WAYLAND_INTEROP_LIBS ?= $(shell pkg-config --libs wayland-client wayland-server 2>/dev/null)
SESSION_PC := $(if $(shell pkg-config --exists libsystemd 2>/dev/null && echo yes),libsystemd,libelogind)
SESSION_CFLAGS ?= $(shell pkg-config --cflags $(SESSION_PC) 2>/dev/null)
SESSION_LIBS ?= $(shell pkg-config --libs $(SESSION_PC) 2>/dev/null)
SESSION_LIB = build/libtam-display-session.a
DISPLAY_VERSION := $(shell sed -n 's/^\#define TAM_DISPLAY_API_VERSION "\(.*\)"$$/\1/p' include/tam_display.h)
DISPLAY_LIB = build/libtam-display.a
DISPLAY_SAN_OBJS = $(patsubst src/%.c,build/display-asan/%.o,$(DISPLAY_SRCS))
SAN_FLAGS ?= -fsanitize=address,undefined -fno-omit-frame-pointer

.PHONY: dbus _dbus install-dbus uninstall-dbus
.PHONY: vte _vte test-vte install-vte uninstall-vte
.PHONY: tui _tui test-tui install-tui uninstall-tui
.PHONY: font _font test-font install-font uninstall-font
.PHONY: all _all core _core portal _portal render _render display _display kms _kms keymap _keymap actions _actions tam-session _tam-session wire _wire test _test test-c _test-c test-lua _test-lua test-musl test-void-glibc test-void-musl test-distros coverage test-display test-kms test-keymap test-actions test-tam-session test-wire test-wire-interop test-wire-protocol check-wire-protocol wire-tables test-terminal check-man examples run-examples check-examples clean _clean install _install install-core install-portal install-render install-display install-kms install-keymap install-actions install-tam-session install-wire install-man install-lua uninstall _uninstall uninstall-core uninstall-portal uninstall-render uninstall-display uninstall-kms uninstall-keymap uninstall-actions uninstall-tam-session uninstall-wire uninstall-man uninstall-lua FORCE

# These goals each start a sub-make, which cannot see what the others are
# building. Named together under -j, they would write the same archives at
# once, so run them one after another. Each still builds in parallel.
SUBMAKE_GOALS = all core portal dbus render display kms keymap actions tam-session wire font vte tui test test-%
ifneq ($(word 2,$(MAKECMDGOALS)),)
ifneq ($(filter $(SUBMAKE_GOALS),$(MAKECMDGOALS)),)
.NOTPARALLEL:
endif
endif

all:
	+@$(RUN_SESSION) "libtam: all" $(MAKE) --no-print-directory _all

_all:
	+@$(RUN_STAGE) "Build default archives" $(MAKE) $(PAR) --no-print-directory \
		$(CORE_LIB) $(PORTAL_LIB) $(DBUS_LIB) $(RENDER_LIB) $(TUI_LIB)

dbus:
	+@$(RUN_SESSION) "libtam: dbus" $(MAKE) --no-print-directory _dbus

_dbus:
	@$(RUN_STAGE) "Build libtam-dbus.a" $(MAKE) $(PAR) --no-print-directory $(DBUS_LIB)

core:
	+@$(RUN_SESSION) "libtam: core" $(MAKE) --no-print-directory _core

_core:
	@$(RUN_STAGE) "Build libtam.a (core)" $(MAKE) $(PAR) --no-print-directory $(CORE_LIB)

portal:
	+@$(RUN_SESSION) "libtam: portal" $(MAKE) --no-print-directory _portal

_portal:
	@$(RUN_STAGE) "Build libtam-portal.a" $(MAKE) $(PAR) --no-print-directory $(PORTAL_LIB)

render:
	+@$(RUN_SESSION) "libtam: render" $(MAKE) --no-print-directory _render

_render:
	@$(RUN_STAGE) "Build libtam-render.a" $(MAKE) $(PAR) --no-print-directory $(RENDER_LIB)

display:
	+@$(RUN_SESSION) "libtam: display" $(MAKE) --no-print-directory _display

_display:
	@$(RUN_STAGE) "Build libtam-display.a" $(MAKE) $(PAR) --no-print-directory $(DISPLAY_LIB)

kms:
	+@$(RUN_SESSION) "libtam: kms" $(MAKE) --no-print-directory _kms

_kms:
	@$(RUN_STAGE) "Build libtam-kms.a" $(MAKE) $(PAR) --no-print-directory $(KMS_LIB)

keymap:
	+@$(RUN_SESSION) "libtam: keymap" $(MAKE) --no-print-directory _keymap

_keymap:
	@$(RUN_STAGE) "Build libtam-keymap.a" $(MAKE) $(PAR) --no-print-directory $(KEYMAP_LIB)

font:
	+@$(RUN_SESSION) "libtam: font" $(MAKE) --no-print-directory _font

_font:
	@$(RUN_STAGE) "Build libtam-font.a" $(MAKE) $(PAR) --no-print-directory $(FONT_LIB)

vte:
	+@$(RUN_SESSION) "libtam: vte" $(MAKE) --no-print-directory _vte

_vte:
	@$(RUN_STAGE) "Build libtam-vte.a" $(MAKE) $(PAR) --no-print-directory $(VTE_LIB)

tui:
	+@$(RUN_SESSION) "libtam: tui" $(MAKE) --no-print-directory _tui

_tui:
	@$(RUN_STAGE) "Build libtam-tui.a" $(MAKE) $(PAR) --no-print-directory $(TUI_LIB)

actions:
	+@$(RUN_SESSION) "libtam: actions" $(MAKE) --no-print-directory _actions

_actions:
	@$(RUN_STAGE) "Build libtam-actions.a" $(MAKE) $(PAR) --no-print-directory $(ACTIONS_LIB)

tam-session:
	+@$(RUN_SESSION) "libtam: tam-session" $(MAKE) --no-print-directory _tam-session

_tam-session:
	@$(RUN_STAGE) "Build libtam-session.a" $(MAKE) $(PAR) --no-print-directory $(TAM_SESSION_LIB)

wire:
	+@$(RUN_SESSION) "libtam: wire" $(MAKE) --no-print-directory _wire

_wire:
	@$(RUN_STAGE) "Build libtam-wire.a" $(MAKE) $(PAR) --no-print-directory $(WIRE_LIB)

session:
	+@$(RUN_SESSION) "libtam: session" $(MAKE) --no-print-directory _session

_session:
	@$(RUN_STAGE) "Build libtam-display-session.a" $(MAKE) $(PAR) --no-print-directory $(SESSION_LIB)

build/display/tam_display_session.o: src/tam_display_session.c build/.session-flags | build/display
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SESSION_CFLAGS) -MMD -MP -c $< -o $@

build/.session-flags: FORCE | build
	@tmp="$@.tmp.$$$$"; printf '%s\n' '$(CC) $(CPPFLAGS) $(CFLAGS) $(SESSION_CFLAGS) $(SESSION_LIBS)' > "$$tmp" && { cmp -s "$$tmp" $@ && rm -f "$$tmp" || mv -f "$$tmp" $@; }

$(SESSION_LIB): build/display/tam_display_session.o
	$(AR) rcs $@ $^

-include build/display/tam_display_session.d

build/display build/display-asan build/kms build/kms-asan:
	mkdir -p $@

# Track compiler/flags as well as source/header dependencies, without forcing
# unchanged objects to rebuild. Shell variables here contain build flags only.
build/.flags: FORCE | build
	@tmp="$@.tmp.$$$$"; printf '%s\n' '$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) $(RENDER_CFLAGS)' > "$$tmp" && { cmp -s "$$tmp" $@ && rm -f "$$tmp" || mv -f "$$tmp" $@; }

build/.display-flags: FORCE | build
	@tmp="$@.tmp.$$$$"; printf '%s\n' '$(CC) $(CPPFLAGS) $(CFLAGS)' > "$$tmp" && { cmp -s "$$tmp" $@ && rm -f "$$tmp" || mv -f "$$tmp" $@; }

build/display/%.o: src/%.c build/.display-flags | build/display
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

build/display-asan/%.o: src/%.c build/.display-flags | build/display-asan
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) -MMD -MP -c $< -o $@

$(DISPLAY_LIB): $(DISPLAY_OBJS)
	$(AR) rcs $@ $^

build/test_display: tests/test_display.c $(DISPLAY_SAN_OBJS) build/display-asan/tam_parse.o build/.display-flags
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) -Isrc $< $(DISPLAY_SAN_OBJS) build/display-asan/tam_parse.o -o $@

test-display: build/test_display build/test_display_owned build/test_vt
	$(LUA) tests/run-native.lua bins $^

build/kms/%.o: src/%.c include/tam_kms.h build/.display-flags | build/kms
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) -MMD -MP -c $< -o $@

build/kms-asan/%.o: src/%.c include/tam_kms.h build/.display-flags | build/kms-asan
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) $(SAN_FLAGS) -MMD -MP -c $< -o $@

$(KMS_LIB): $(KMS_OBJS) build/display/tam_display_discovery.o
	rm -f $@
	$(AR) rcs $@ $^

build/test_kms: tests/test_kms.c $(KMS_SAN_OBJS) build/display-asan/tam_display_discovery.o include/tam_kms.h build/.display-flags
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) $< $(KMS_SAN_OBJS) build/display-asan/tam_display_discovery.o -o $@

test-kms: build/test_kms
	$(LUA) tests/run-native.lua bins $^

build/keymap build/keymap-asan:
	mkdir -p $@

build/gen-keymap: tools/gen-keymap.c include/tam_keymap.h include/tam_kbd.h src/tam_keymap_internal.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isrc $< -o $@

$(KEYMAP_GEN): build/gen-keymap $(KEYMAP_LAYOUTS)
	./build/gen-keymap -o $@ $(KEYMAP_LAYOUTS)

$(COMPOSE_GEN): tools/gen-compose.lua layouts/compose | build
	$(LUA) tools/gen-compose.lua layouts/compose $@

build/keymap/tam_keymap_compose.o build/keymap-asan/tam_keymap_compose.o: $(COMPOSE_GEN)
build/keymap/tam_keymap_compose.o build/keymap-asan/tam_keymap_compose.o: CPPFLAGS += -Ibuild

build/keymap/%.o: src/%.c include/tam_keymap.h include/tam_kbd.h src/tam_keymap_internal.h | build/keymap
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) -Isrc -MMD -MP -c $< -o $@

build/keymap/keymap_tables_gen.o: $(KEYMAP_GEN) include/tam_keymap.h include/tam_kbd.h src/tam_keymap_internal.h | build/keymap
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) -Isrc -MMD -MP -c $< -o $@

build/keymap-asan/%.o: src/%.c include/tam_keymap.h include/tam_kbd.h src/tam_keymap_internal.h | build/keymap-asan
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) $(SAN_FLAGS) -Isrc -MMD -MP -c $< -o $@

build/keymap-asan/keymap_tables_gen.o: $(KEYMAP_GEN) include/tam_keymap.h include/tam_kbd.h src/tam_keymap_internal.h | build/keymap-asan
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) $(SAN_FLAGS) -Isrc -MMD -MP -c $< -o $@

$(KEYMAP_LIB): $(KEYMAP_OBJS)
	rm -f $@
	$(AR) rcs $@ $^

build/test_keymap: tests/test_keymap.c $(KEYMAP_SAN_OBJS) include/tam_keymap.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) $< $(KEYMAP_SAN_OBJS) -o $@

build/test_kbd: tests/test_kbd.c tests/check.h $(KEYMAP_SAN_OBJS) include/tam_kbd.h include/tam_keymap.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) -Itests $< $(KEYMAP_SAN_OBJS) -o $@

test-keymap: build/test_keymap build/test_kbd
	$(LUA) tests/run-native.lua bins $^
	$(LUA) tests/tam_test/run.lua tests/test_gen_compose.lua

build/actions build/actions-asan:
	mkdir -p $@

build/actions/%.o: src/%.c include/tam_actions.h include/tam_keymap.h include/tam.h src/tam_actions_internal.h build/.flags | build/actions
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) -Isrc -MMD -MP -c $< -o $@

build/actions-asan/%.o: src/%.c include/tam_actions.h include/tam_keymap.h include/tam.h src/tam_actions_internal.h build/.san-flags | build/actions-asan
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) $(SAN_FLAGS) -Isrc -MMD -MP -c $< -o $@

$(ACTIONS_LIB): $(ACTIONS_OBJS)
	rm -f $@
	$(AR) rcs $@ $^

build/test_actions: tests/test_actions.c $(ACTIONS_SAN_OBJS) $(KEYMAP_SAN_OBJS) $(SAN_LIB) include/tam_actions.h include/tam_keymap.h include/tam.h build/.san-flags | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) $< $(ACTIONS_SAN_OBJS) $(KEYMAP_SAN_OBJS) $(SAN_LIB) -o $@

test-actions: build/test_actions
	$(LUA) tests/run-native.lua bins build/test_actions
	$(LUA) tests/check-source.lua deps build/test_actions

build/font build/font-asan:
	mkdir -p $@

build/font/%.o: src/font/%.c include/tam_font.h build/.flags | build/font
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) -MMD -MP -c $< -o $@

build/font-asan/%.o: src/font/%.c include/tam_font.h build/.san-flags | build/font-asan
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) $(SAN_FLAGS) -MMD -MP -c $< -o $@

$(FONT_LIB): $(FONT_OBJS)
	rm -f $@
	$(AR) rcs $@ $^

build/test_font: tests/test_font.c tests/check.h tests/ttf_fixture.h $(FONT_SAN_OBJS) build/.san-flags | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) -Itests $< $(FONT_SAN_OBJS) -lm -o $@

test-font: build/test_font
	$(LUA) tests/run-native.lua bins $^

build/vte build/vte-asan:
	mkdir -p $@

build/vte/%.o: src/vte/%.c $(VTE_HEADERS) include/tam_keymap.h include/tam_kbd.h build/.flags | build/vte
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) -Isrc/vte -MMD -MP -c $< -o $@

build/vte-asan/%.o: src/vte/%.c $(VTE_HEADERS) include/tam_keymap.h include/tam_kbd.h build/.san-flags | build/vte-asan
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) -Isrc/vte -MMD -MP -c $< -o $@

$(VTE_LIB): $(VTE_OBJS) $(FONT_OBJS)
	rm -f $@
	$(AR) rcs $@ $^

build/test_vte_%: tests/test_vte_%.c tests/check.h tests/ttf_fixture.h $(VTE_SAN_OBJS) $(FONT_SAN_OBJS) $(KEYMAP_SAN_OBJS) $(SAN_LIB) build/.san-flags | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) -Itests -Isrc/vte $< $(VTE_SAN_OBJS) $(FONT_SAN_OBJS) $(KEYMAP_SAN_OBJS) $(SAN_LIB) -lm -o $@

test-vte: $(VTE_TEST_BINS)
	$(LUA) tests/run-native.lua bins $^

build/tam-session build/tam-session-asan:
	mkdir -p $@

build/tam-session/%.o: src/%.c include/tam_session.h src/tam_session_internal.h | build/tam-session
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) -Isrc -MMD -MP -c $< -o $@

build/tam-session-asan/%.o: src/%.c include/tam_session.h src/tam_session_internal.h | build/tam-session-asan
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) $(SAN_FLAGS) -Isrc -MMD -MP -c $< -o $@

$(TAM_SESSION_LIB): $(TAM_SESSION_OBJS)
	rm -f $@
	$(AR) rcs $@ $^

build/test_session: tests/test_session.c $(TAM_SESSION_SAN_OBJS) include/tam_session.h src/tam_session_internal.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) -Isrc $< $(TAM_SESSION_SAN_OBJS) -o $@

test-tam-session: build/test_session
	$(LUA) tests/run-native.lua bins $^

build/tui build/tui-asan:
	mkdir -p $@

build/tui/%.o: src/tui/%.c include/tam.h build/.flags | build/tui
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) -MMD -MP -c $< -o $@

build/tui-asan/%.o: src/tui/%.c include/tam.h build/.san-flags | build/tui-asan
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) $(SAN_FLAGS) -MMD -MP -c $< -o $@

$(TUI_LIB): $(TUI_OBJS)
	rm -f $@
	$(AR) rcs $@ $^

# The terminal core reads back what a frame writes.
$(TUI_TEST_BIN): tests/test_tui.c tests/check.h $(TUI_SAN_OBJS) $(VTE_SAN_OBJS) $(FONT_SAN_OBJS) $(ACTIONS_SAN_OBJS) $(KEYMAP_SAN_OBJS) $(SAN_LIB) build/.san-flags | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) -Itests $< $(TUI_SAN_OBJS) $(VTE_SAN_OBJS) $(FONT_SAN_OBJS) $(ACTIONS_SAN_OBJS) $(KEYMAP_SAN_OBJS) $(SAN_LIB) -lm -Wl,--wrap=malloc -o $@

$(TUI_INPUT_TEST_BIN): tests/test_tui_input.c tests/check.h $(TUI_SAN_OBJS) $(ACTIONS_SAN_OBJS) $(KEYMAP_SAN_OBJS) $(SAN_LIB) build/.san-flags | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) -Itests $< $(TUI_SAN_OBJS) $(ACTIONS_SAN_OBJS) $(KEYMAP_SAN_OBJS) $(SAN_LIB) -o $@

build/test_keys: tests/test_keys.c $(TUI_SAN_OBJS) $(ACTIONS_SAN_OBJS) $(KEYMAP_SAN_OBJS) $(SAN_LIB) build/.san-flags | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) $< $(TUI_SAN_OBJS) $(ACTIONS_SAN_OBJS) $(KEYMAP_SAN_OBJS) $(SAN_LIB) -o $@

test-tui: $(TUI_TEST_BINS)
	$(LUA) tests/run-native.lua bins $^

build/wire build/wire-asan:
	mkdir -p $@

build/wire/%.o: src/%.c build/.flags include/tam_wire.h include/tam_wire_protocol.h src/tam_wire_internal.h | build/wire
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) -Isrc $(WIRE_IMPORTS) -MMD -MP -c $< -o $@

build/wire-asan/%.o: src/%.c build/.san-flags include/tam_wire.h include/tam_wire_protocol.h src/tam_wire_internal.h | build/wire-asan
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) $(SAN_FLAGS) -Isrc $(WIRE_IMPORTS) -MMD -MP -c $< -o $@

$(WIRE_LIB): $(WIRE_OBJS)
	rm -f $@
	$(AR) rcs $@ $^

# $(1) is --check to compare the checked-in tables, or empty to write them.
define wire_tables
	sh ./tools/gen-wire-protocol $(1) -o $(WIRE_GEN_C) --header $(WIRE_GEN_H) $(WIRE_XML)
	for p in $(WIRE_EXT); do n=$${p%%:*}; \
		sh ./tools/gen-wire-protocol $(1) \
			--guard TAM_WIRE_$$(echo $$n | tr a-z A-Z)_PROTOCOL_H \
			-o src/tam_wire_$${n}_protocol_gen.c \
			--header include/tam_wire_$${n}_protocol.h \
			protocols/$${p#*:}.xml || exit 1; done
endef

check-wire-protocol:
	$(call wire_tables,--check)

wire-tables:
	$(call wire_tables,)

build/test_wire: tests/test_wire.c $(WIRE_SAN_OBJS) include/tam_wire.h src/tam_wire_internal.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) -Isrc $< $(WIRE_SAN_OBJS) $(foreach s,$(WIRE_WRAPS),-Wl,--wrap=$(s)) -o $@

# The smaller limit changes only the map and its test. Use the same
# instrumented protocol and transport objects as the ordinary wire tests.
WIRE_CAP_OBJS = $(filter-out build/wire-asan/tam_wire_map.o,$(WIRE_SAN_OBJS)) build/wire-asan/map-cap.o

build/wire-asan/map-cap.o: src/tam_wire_map.c build/.san-flags | build/wire-asan
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) $(SAN_FLAGS) -Isrc $(WIRE_IMPORTS) -DTAM_WIRE_MAP_MAX_TEST=64 -MMD -MP -c $< -o $@

build/test_wire_cap: tests/test_wire.c $(WIRE_CAP_OBJS) include/tam_wire.h src/tam_wire_internal.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) $(SAN_FLAGS) -DTAM_WIRE_MAP_MAX_TEST=64 -Isrc $(WIRE_IMPORTS) $< $(WIRE_CAP_OBJS) $(foreach s,$(WIRE_WRAPS),-Wl,--wrap=$(s)) -o $@

build/test_wire_protocol: tests/test_wire_protocol.c $(WIRE_SAN_OBJS) include/tam_wire.h include/tam_wire_protocol.h src/tam_wire_internal.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) -Isrc $< $(WIRE_SAN_OBJS) -o $@

test-wire-protocol: build/test_wire_protocol check-wire-protocol
	$(LUA) tests/run-native.lua bins build/test_wire_protocol

build/test_wire_client: tests/test_wire_client.c tests/check.h $(WIRE_SAN_OBJS) $(WIRE_HEADERS)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) -Itests $< $(WIRE_SAN_OBJS) -o $@

test-wire: build/test_wire build/test_wire_cap build/test_wire_protocol build/test_wire_client check-wire-protocol
	$(LUA) tests/run-native.lua bins build/test_wire build/test_wire_cap build/test_wire_protocol build/test_wire_client

build/test_wire_interop: tests/test_wire_interop.c $(WIRE_SAN_OBJS) include/tam_wire.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) $(WAYLAND_INTEROP_CFLAGS) $< $(WIRE_SAN_OBJS) $(WAYLAND_INTEROP_LIBS) -o $@

test-wire-interop:
	@if pkg-config --exists wayland-client wayland-server 2>/dev/null; then \
		$(MAKE) build/test_wire_interop && $(LUA) tests/run-native.lua bins build/test_wire_interop; \
	else \
		echo "test-wire-interop: skipped (wayland-client/wayland-server not found via pkg-config)"; \
	fi

# Include only dependencies for objects we actually build. Keep generated
# inputs explicit as well so a first parallel build has everything it needs.
DEP_OBJS = $(OBJS) $(SAN_OBJS) $(RENDER_OBJS) $(RENDER_SAN_OBJS) \
	$(DISPLAY_OBJS) $(DISPLAY_SAN_OBJS) $(KMS_OBJS) $(KMS_SAN_OBJS) \
	$(KEYMAP_OBJS) $(KEYMAP_SAN_OBJS) $(ACTIONS_OBJS) $(ACTIONS_SAN_OBJS) \
	$(TAM_SESSION_OBJS) $(TAM_SESSION_SAN_OBJS) $(WIRE_OBJS) $(WIRE_SAN_OBJS) \
	$(FONT_OBJS) $(FONT_SAN_OBJS) $(VTE_OBJS) $(VTE_SAN_OBJS) \
	$(TUI_OBJS) $(TUI_SAN_OBJS) build/wire-asan/map-cap.o \
	build/tam_dbus.o build/tam_portal.o build/display-asan/tam_parse.o
-include $(DEP_OBJS:.o=.d)

build:
	mkdir -p build

build/%.o: src/%.c include/tam.h build/.flags | build
	$(CC) $(CFLAGS) $(FRAME_FLAGS) -MMD -MP -c $< -o $@

build/tam_uni.o: src/tam_uni_tables.h

build/tam_dbus.o: src/tam_dbus.c include/tam_dbus.h include/tam_loop.h build/.flags | build
	$(CC) $(CFLAGS) $(FRAME_FLAGS) $(DBUS_CFLAGS) -MMD -MP -c $< -o $@

$(DBUS_LIB): build/tam_dbus.o
	$(AR) rcs $@ $^

build/tam_portal.o: src/tam_portal.c include/tam.h include/tam_portal.h build/.flags | build
	$(CC) $(CFLAGS) $(FRAME_FLAGS) $(DBUS_CFLAGS) -MMD -MP -c $< -o $@

$(CORE_LIB): $(OBJS)
	rm -f $@
	$(AR) rcs $@ $^

$(PORTAL_LIB): build/tam_portal.o
	rm -f $@
	$(AR) rcs $@ $^

build/render:
	mkdir -p $@

build/render/render_html.o build/render-san/render_html.o build/cov-render/render_html.o: src/render/html_entities.inc

build/render/%.o: src/render/%.c include/tam.h build/.flags | build/render
	$(CC) $(CFLAGS) $(FRAME_FLAGS) $(RENDER_CFLAGS) -MMD -MP -c $< -o $@

$(RENDER_LIB): $(RENDER_OBJS)
	rm -f $@
	$(AR) rcs $@ $^

build/san build/render-san:
	mkdir -p $@

build/.san-flags: FORCE | build
	@tmp="$@.tmp.$$$$"; printf '%s\n' '$(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS) $(RENDER_CFLAGS) $(SAN_FLAGS)' > "$$tmp" && { cmp -s "$$tmp" $@ && rm -f "$$tmp" || mv -f "$$tmp" $@; }

build/san/%.o: src/%.c include/tam.h build/.san-flags | build/san
	$(CC) $(CFLAGS) $(FRAME_FLAGS) $(SAN_FLAGS) -MMD -MP -c $< -o $@

build/san/tam_uni.o: src/tam_uni_tables.h

$(SAN_LIB): $(SAN_OBJS)
	rm -f $@
	$(AR) rcs $@ $^

build/render-san/%.o: src/render/%.c include/tam.h build/.san-flags | build/render-san
	$(CC) $(CFLAGS) $(FRAME_FLAGS) $(RENDER_CFLAGS) $(SAN_FLAGS) -MMD -MP -c $< -o $@

$(RENDER_SAN_LIB): $(RENDER_SAN_OBJS)
	rm -f $@
	$(AR) rcs $@ $^

# The renderer and the whole core, built once with sanitizers.
$(RENDER_TEST_BIN): tests/test_render.c $(RENDER_SAN_LIB) $(SAN_LIB) $(wildcard include/*.h) src/render/render_internal.h build/.san-flags | build
	$(CC) $(CFLAGS) $(RENDER_CFLAGS) $(SAN_FLAGS) tests/test_render.c $(RENDER_SAN_LIB) $(SAN_LIB) -o $@

$(RENDER_LAYOUT_TEST_BIN): tests/test_render_layout.c $(RENDER_SAN_LIB) $(SAN_LIB) $(wildcard include/*.h) src/render/render_internal.h build/.san-flags | build
	$(CC) $(CFLAGS) $(RENDER_CFLAGS) $(SAN_FLAGS) tests/test_render_layout.c $(RENDER_SAN_LIB) $(SAN_LIB) -o $@

$(TEST_BIN): tests/test_tam.c include/tam.h $(CORE_LIB)
	$(CC) $(CFLAGS) $(SAN_FLAGS) tests/test_tam.c $(CORE_LIB) -o $@

$(FILES_TEST_BIN): tests/test_tam_files.c include/tam.h $(CORE_LIB)
	$(CC) $(CFLAGS) $(SAN_FLAGS) tests/test_tam_files.c $(CORE_LIB) -o $@

$(DBUS_TEST_BIN): tests/test_tam_dbus.c src/tam_dbus.c include/tam_dbus.h $(CORE_LIB)
	$(CC) $(CFLAGS) $(DBUS_CFLAGS) $(SAN_FLAGS) tests/test_tam_dbus.c src/tam_dbus.c \
		$(CORE_LIB) -o $@ $(shell pkg-config --libs dbus-1)

$(PORTAL_TEST_BIN): tests/test_tam_portal.c include/tam_portal.h $(PORTAL_LIB) $(CORE_LIB)
	$(CC) $(CFLAGS) $(DBUS_CFLAGS) $(SAN_FLAGS) tests/test_tam_portal.c \
		$(PORTAL_LIB) $(CORE_LIB) -o $@ $(shell pkg-config --libs dbus-1)

$(CULTIVAR_TEST_BIN): tests/test_cultivar.c $(SAN_LIB) include/tam.h build/.san-flags | build
	$(CC) $(CFLAGS) $(SAN_FLAGS) tests/test_cultivar.c $(SAN_LIB) -o $@

$(TERMINAL_TEST_BIN): tests/test_terminal.c $(wildcard include/*.h) $(SAN_LIB) build/.san-flags | build
	$(CC) $(CFLAGS) $(SAN_FLAGS) tests/test_terminal.c $(SAN_LIB) -o $@

test-terminal: $(TERMINAL_TEST_BIN)
	$(LUA) tests/run-native.lua bins $^

# The whole core, built with sanitizers, behind the 0.11.0 primitives' tests.
$(PRIMITIVES_TEST_BIN): tests/test_primitives.c $(SAN_LIB) $(wildcard include/*.h) src/tam_internal.h build/.san-flags | build
	$(CC) $(CFLAGS) $(SAN_FLAGS) tests/test_primitives.c $(SAN_LIB) -o $@

# Checked arithmetic, memory hygiene, and OS randomness tests.
$(CHK_TEST_BIN): tests/test_chk.c $(SAN_LIB) include/tam_chk.h build/.san-flags | build
	$(CC) $(CFLAGS) $(SAN_FLAGS) tests/test_chk.c $(SAN_LIB) -o $@

# Strict, locale-independent parsing tests.
$(PARSE_TEST_BIN): tests/test_parse.c $(SAN_LIB) include/tam_parse.h include/tam_chk.h build/.san-flags | build
	$(CC) $(CFLAGS) $(SAN_FLAGS) tests/test_parse.c $(SAN_LIB) -o $@

# Locale- and libc-independent Unicode width and grapheme tests.
$(UNI_TEST_BIN): tests/test_uni.c $(SAN_LIB) include/tam_uni.h build/.san-flags | build
	$(CC) $(CFLAGS) $(SAN_FLAGS) tests/test_uni.c $(SAN_LIB) -o $@

# Core poll() event loop tests.
$(LOOP_TEST_BIN): tests/test_loop.c $(SAN_LIB) include/tam_loop.h build/.san-flags | build
	$(CC) $(CFLAGS) $(SAN_FLAGS) tests/test_loop.c $(SAN_LIB) -o $@

# Bounded inotify filesystem watcher tests.
$(WATCH_TEST_BIN): tests/test_watch.c $(SAN_LIB) include/tam_watch.h include/tam_loop.h build/.san-flags | build
	$(CC) $(CFLAGS) $(SAN_FLAGS) tests/test_watch.c $(SAN_LIB) -o $@

# Region bump allocator tests.
$(ARENA_TEST_BIN): tests/test_arena.c $(SAN_LIB) include/tam_arena.h build/.san-flags | build
	$(CC) $(CFLAGS) $(SAN_FLAGS) tests/test_arena.c $(SAN_LIB) -o $@

# Zero-copy string slice and tam_parse_sv_* tests.
$(SV_TEST_BIN): tests/test_sv.c $(SAN_LIB) include/tam_sv.h include/tam_parse.h build/.san-flags | build
	$(CC) $(CFLAGS) $(SAN_FLAGS) tests/test_sv.c $(SAN_LIB) -o $@

# Overflow-checked dynamic array tests.
$(VEC_TEST_BIN): tests/test_vec.c $(SAN_LIB) include/tam_vec.h build/.san-flags | build
	$(CC) $(CFLAGS) $(SAN_FLAGS) tests/test_vec.c $(SAN_LIB) -o $@

# SipHash-1-3 open-addressing hash map tests.
$(MAP_TEST_BIN): tests/test_map.c $(SAN_LIB) include/tam_map.h include/tam_sv.h build/.san-flags | build
	$(CC) $(CFLAGS) $(SAN_FLAGS) tests/test_map.c $(SAN_LIB) -o $@

# Bounded JSON pull reader and JSONTestSuite acceptance tests.
$(JSON_TEST_BIN): tests/test_json.c $(SAN_LIB) include/tam_json.h include/tam_arena.h include/tam_sv.h build/.san-flags | build
	$(CC) $(CFLAGS) $(SAN_FLAGS) tests/test_json.c $(SAN_LIB) -o $@

# Time and calendar helpers (civil dates, strict RFC 3339, local time) tests.
$(TIME_TEST_BIN): tests/test_time.c $(SAN_LIB) include/tam_time.h include/tam_sv.h build/.san-flags | build
	$(CC) $(CFLAGS) $(SAN_FLAGS) tests/test_time.c $(SAN_LIB) -o $@

# JSON tree, and messages between two programs.
$(JTREE_TEST_BIN) $(LINK_TEST_BIN): build/%: tests/%.c $(SAN_LIB) include/tam_jtree.h include/tam_link.h build/.san-flags | build
	$(CC) $(CFLAGS) $(SAN_FLAGS) $< $(SAN_LIB) -o $@

# OOM fault-injection harness wrapping heap allocators via -Wl,--wrap.
$(OOM_TEST_BIN): tests/oom.c $(SAN_LIB) $(wildcard include/*.h) src/tam_internal.h build/.san-flags | build
	$(CC) $(CFLAGS) $(SAN_FLAGS) tests/oom.c $(SAN_LIB) $(foreach s,$(OOM_WRAPS),-Wl,--wrap=$(s)) -o $@

# Seeded mutation fuzz driver for the core parsers and the renderers (also
# runnable under AFL++).
$(FUZZ_TEST_BIN): tests/fuzz.c $(RENDER_SAN_LIB) $(SAN_LIB) $(wildcard include/*.h) src/tam_internal.h build/.san-flags | build
	$(CC) $(CFLAGS) $(RENDER_CFLAGS) $(SAN_FLAGS) tests/fuzz.c $(RENDER_SAN_LIB) $(SAN_LIB) -o $@

CORE_TEST_BINS = $(TEST_BIN) $(FILES_TEST_BIN) $(CULTIVAR_TEST_BIN) $(TERMINAL_TEST_BIN) \
                 $(PRIMITIVES_TEST_BIN) $(CHK_TEST_BIN) $(PARSE_TEST_BIN) $(UNI_TEST_BIN) \
                 $(LOOP_TEST_BIN) $(WATCH_TEST_BIN) $(ARENA_TEST_BIN) $(SV_TEST_BIN) \
                 $(VEC_TEST_BIN) $(MAP_TEST_BIN) $(JSON_TEST_BIN) $(TIME_TEST_BIN) $(JTREE_TEST_BIN) $(LINK_TEST_BIN) \
                 $(RENDER_TEST_BIN) $(RENDER_LAYOUT_TEST_BIN) $(OOM_TEST_BIN) $(FUZZ_TEST_BIN)

test-lua:
	+@$(RUN_SESSION) "libtam: test-lua" $(MAKE) --no-print-directory _test-lua

_test-lua:
	@$(RUN_STAGE) "Lua library tests" $(LUA) tests/tam_test/run.lua tests/test_lua_lib.lua

UNIT_TEST_BINS = $(TEST_BIN) $(FILES_TEST_BIN) $(PORTAL_TEST_BIN) $(CULTIVAR_TEST_BIN) $(TERMINAL_TEST_BIN) $(PRIMITIVES_TEST_BIN) $(CHK_TEST_BIN) $(PARSE_TEST_BIN) $(UNI_TEST_BIN) $(LOOP_TEST_BIN) $(WATCH_TEST_BIN) $(ARENA_TEST_BIN) $(SV_TEST_BIN) $(VEC_TEST_BIN) $(MAP_TEST_BIN) $(JSON_TEST_BIN) $(TIME_TEST_BIN) $(JTREE_TEST_BIN) $(LINK_TEST_BIN) $(RENDER_LAYOUT_TEST_BIN) $(RENDER_TEST_BIN) $(OOM_TEST_BIN) $(FUZZ_TEST_BIN)

test-c:
	+@$(RUN_SESSION) "libtam: test-c" $(MAKE) --no-print-directory _test-c

_test-c:
	@$(RUN_STAGE) "Build C test binaries" $(MAKE) $(PAR) --no-print-directory $(CORE_TEST_BINS) $(PORTAL_TEST_BIN) $(DBUS_TEST_BIN) build/test_font $(VTE_TEST_BINS) $(TUI_TEST_BINS) $(EXAMPLE_DIR)/tui
	@$(RUN_EACH) "C, source and D-Bus tests" $(foreach b,$(UNIT_TEST_BINS) build/test_font $(VTE_TEST_BINS) $(TUI_TEST_BINS),./$(b)) \
		"$(MAKE) --no-print-directory check-man" "$(LUA) tests/tam_test/run.lua tests/test_framework.lua" \
		"$(LUA) tests/run-native.lua bus ./$(PORTAL_TEST_BIN) ./$(DBUS_TEST_BIN)" \
		$(foreach c,c17 c23,"env CC='$(CC)' $(LUA) tests/check-source.lua headers $(c) $(DBUS_CFLAGS) $(SESSION_CFLAGS)") \
		"$(LUA) tests/check-source.lua deps $(CORE_TEST_BINS) $(EXAMPLE_DIR)/tui"

test:
	+@$(RUN_SESSION) "libtam: test" $(MAKE) --no-print-directory _test

_test: _test-c _test-lua

check-man:
	$(LUA) tests/check-source.lua man $(VERSION) $(MAN3_PAGES)

$(EXAMPLE_DIR):
	mkdir -p $@

$(EXAMPLE_DIR)/data: examples/data.c $(CORE_LIB) | $(EXAMPLE_DIR)
	$(CC) $(EXAMPLE_CFLAGS) $< $(CORE_LIB) -o $@

$(EXAMPLE_DIR)/containers: examples/containers.c $(CORE_LIB) | $(EXAMPLE_DIR)
	$(CC) $(EXAMPLE_CFLAGS) $< $(CORE_LIB) -o $@

$(EXAMPLE_DIR)/files: examples/files.c $(CORE_LIB) | $(EXAMPLE_DIR)
	$(CC) $(EXAMPLE_CFLAGS) $< $(CORE_LIB) -o $@

$(EXAMPLE_DIR)/system: examples/system.c $(CORE_LIB) | $(EXAMPLE_DIR)
	$(CC) $(EXAMPLE_CFLAGS) $< $(CORE_LIB) -o $@

$(EXAMPLE_DIR)/terminal: examples/terminal.c $(CORE_LIB) | $(EXAMPLE_DIR)
	$(CC) $(EXAMPLE_CFLAGS) $< $(CORE_LIB) -o $@

$(EXAMPLE_DIR)/tui: examples/tui.c $(TUI_LIB) $(ACTIONS_LIB) $(KEYMAP_LIB) $(CORE_LIB) | $(EXAMPLE_DIR)
	$(CC) $(EXAMPLE_CFLAGS) $< $(TUI_LIB) $(ACTIONS_LIB) $(KEYMAP_LIB) $(CORE_LIB) -o $@

$(EXAMPLE_DIR)/render: examples/render.c $(RENDER_LIB) $(CORE_LIB) | $(EXAMPLE_DIR)
	$(CC) $(EXAMPLE_CFLAGS) $(RENDER_CFLAGS) $< $(RENDER_LIB) $(CORE_LIB) -o $@

$(EXAMPLE_DIR)/portal: examples/portal.c $(PORTAL_LIB) $(CORE_LIB) | $(EXAMPLE_DIR)
	$(CC) $(EXAMPLE_CFLAGS) $(DBUS_CFLAGS) $< $(PORTAL_LIB) $(CORE_LIB) \
		-o $@ $(shell pkg-config --libs dbus-1)

$(EXAMPLE_DIR)/display: examples/display.c $(DISPLAY_LIB) $(CORE_LIB) | $(EXAMPLE_DIR)
	$(CC) $(EXAMPLE_CFLAGS) $< $(DISPLAY_LIB) $(CORE_LIB) \
		-o $@ 

$(EXAMPLE_DIR)/session: examples/session.c $(SESSION_LIB) $(DISPLAY_LIB) $(CORE_LIB) | $(EXAMPLE_DIR)
	$(CC) $(EXAMPLE_CFLAGS) $(SESSION_CFLAGS) $< \
		$(SESSION_LIB) $(DISPLAY_LIB) $(CORE_LIB) -o $@ $(SESSION_LIBS) \

CORE_EXAMPLE_BINS = $(EXAMPLE_DIR)/data $(EXAMPLE_DIR)/containers \
                    $(EXAMPLE_DIR)/files $(EXAMPLE_DIR)/system \
                    $(EXAMPLE_DIR)/terminal $(EXAMPLE_DIR)/tui
OPTIONAL_EXAMPLE_BINS = $(EXAMPLE_DIR)/render $(EXAMPLE_DIR)/portal \
                        $(EXAMPLE_DIR)/display $(EXAMPLE_DIR)/session
EXAMPLE_BINS = $(CORE_EXAMPLE_BINS) $(OPTIONAL_EXAMPLE_BINS)

examples: $(EXAMPLE_BINS)

run-examples: examples
	$(LUA) tests/run-native.lua bins $(EXAMPLE_BINS)

check-examples: run-examples

PODMAN ?= podman
TAM_MOON_DIR ?= $(CURDIR)/../tam-moon
MUSL_IMAGE ?= libtam-musl:alpine-3.23
VOID_GLIBC_IMAGE ?= libtam-void:glibc
VOID_MUSL_IMAGE ?= libtam-void:musl

test-musl:
	@command -v $(PODMAN) >/dev/null 2>&1 || { \
		echo "test-musl: $(PODMAN) not found; install extra/podman for rootless Alpine musl builds" >&2; \
		exit 1; \
	}
	@if ! $(PODMAN) image exists $(MUSL_IMAGE) || [ ! -f build/.musl-image ] || \
	    [ tests/musl/Containerfile -nt build/.musl-image ]; then \
		mkdir -p build && $(PODMAN) build --build-context tam-moon="$(TAM_MOON_DIR)" -t $(MUSL_IMAGE) tests/musl && touch build/.musl-image; \
	fi
	$(PODMAN) run --rm -v "$(CURDIR):/src:ro" $(MUSL_IMAGE)

test-void-glibc:
	@command -v $(PODMAN) >/dev/null 2>&1 || { \
		echo "test-void-glibc: $(PODMAN) not found; install extra/podman for rootless Void builds" >&2; \
		exit 1; \
	}
	@if ! $(PODMAN) image exists $(VOID_GLIBC_IMAGE) || [ ! -f build/.void-glibc-image ] || \
	    [ tests/void-glibc/Containerfile -nt build/.void-glibc-image ]; then \
		mkdir -p build && $(PODMAN) build --build-context tam-moon="$(TAM_MOON_DIR)" -t $(VOID_GLIBC_IMAGE) tests/void-glibc && touch build/.void-glibc-image; \
	fi
	$(PODMAN) run --rm -v "$(CURDIR):/src:ro" $(VOID_GLIBC_IMAGE)

test-void-musl:
	@command -v $(PODMAN) >/dev/null 2>&1 || { \
		echo "test-void-musl: $(PODMAN) not found; install extra/podman for rootless Void builds" >&2; \
		exit 1; \
	}
	@if ! $(PODMAN) image exists $(VOID_MUSL_IMAGE) || [ ! -f build/.void-musl-image ] || \
	    [ tests/void-musl/Containerfile -nt build/.void-musl-image ]; then \
		mkdir -p build && $(PODMAN) build --build-context tam-moon="$(TAM_MOON_DIR)" -t $(VOID_MUSL_IMAGE) tests/void-musl && touch build/.void-musl-image; \
	fi
	$(PODMAN) run --rm -v "$(CURDIR):/src:ro" $(VOID_MUSL_IMAGE)

test-distros: test test-musl test-void-glibc test-void-musl

COV_CFLAGS = -O0 -g -U_FORTIFY_SOURCE -fPIC -Iinclude -std=c17 -D_GNU_SOURCE -Wall -Wextra -Wpedantic --coverage
COV_OBJS = $(patsubst src/%.c,build/cov/%.o,$(SRCS))
COV_RENDER_OBJS = $(patsubst src/render/%.c,build/cov-render/%.o,$(RENDER_SRCS))
-include $(COV_OBJS:.o=.d) $(COV_RENDER_OBJS:.o=.d)
COV_LIB = build/cov/libtam.a
COV_RENDER_LIB = build/cov/libtam-render.a

build/cov build/cov-render:
	mkdir -p $@

build/cov/%.o: src/%.c include/tam.h | build/cov
	$(CC) $(COV_CFLAGS) -MMD -MP -c $< -o $@

build/cov/tam_uni.o: src/tam_uni_tables.h

build/cov-render/%.o: src/render/%.c include/tam.h | build/cov-render
	$(CC) $(COV_CFLAGS) $(RENDER_CFLAGS) -MMD -MP -c $< -o $@

$(COV_LIB): $(COV_OBJS)
	rm -f $@
	$(AR) rcs $@ $^

$(COV_RENDER_LIB): $(COV_RENDER_OBJS)
	rm -f $@
	$(AR) rcs $@ $^

COV_TEST_SRCS = tests/test_tam.c tests/test_tam_files.c tests/test_cultivar.c \
                tests/test_terminal.c tests/test_primitives.c tests/test_chk.c \
                tests/test_parse.c tests/test_uni.c tests/test_loop.c \
                tests/test_watch.c tests/test_arena.c tests/test_sv.c \
                tests/test_vec.c tests/test_map.c tests/test_json.c \
                tests/test_time.c tests/test_jtree.c tests/test_link.c tests/fuzz.c
COV_RENDER_TEST_SRCS = tests/test_render_layout.c tests/test_render.c
COV_BINS = $(patsubst tests/%.c,build/cov/%,$(COV_TEST_SRCS)) \
           $(patsubst tests/%.c,build/cov/%,$(COV_RENDER_TEST_SRCS)) \
           build/cov/oom

build/cov/test_%: tests/test_%.c $(COV_LIB) | build/cov
	$(CC) $(COV_CFLAGS) $< $(COV_LIB) -o $@

build/cov/fuzz: tests/fuzz.c $(COV_RENDER_LIB) $(COV_LIB) | build/cov
	$(CC) $(COV_CFLAGS) $(RENDER_CFLAGS) $< $(COV_RENDER_LIB) $(COV_LIB) -o $@

build/cov/oom: tests/oom.c $(COV_LIB) | build/cov
	$(CC) $(COV_CFLAGS) $< $(COV_LIB) $(foreach s,$(OOM_WRAPS),-Wl,--wrap=$(s)) -o $@

build/cov/test_render_layout: tests/test_render_layout.c $(COV_RENDER_LIB) $(COV_LIB) | build/cov
	$(CC) $(COV_CFLAGS) $(RENDER_CFLAGS) $< $(COV_RENDER_LIB) $(COV_LIB) -o $@

build/cov/test_render: tests/test_render.c $(COV_RENDER_LIB) $(COV_LIB) | build/cov
	$(CC) $(COV_CFLAGS) $(RENDER_CFLAGS) $< $(COV_RENDER_LIB) $(COV_LIB) -o $@

coverage:
	rm -rf build/cov build/cov-render
	$(MAKE) $(COV_BINS)
	$(LUA) tests/run-native.lua bins $(COV_BINS)
	$(LUA) tools/coverage-report.lua $(SRCS) $(RENDER_SRCS)

clean:
	+@$(RUN_SESSION) "libtam: clean" $(MAKE) --no-print-directory _clean

_clean:
	@$(RUN_STAGE) "Remove build output" rm -rf build

# libtam 0.3.0 and earlier installed a shared libtam.so; install removes it so
# nothing links it by accident.
# A sub-make cannot see what this make is already building, so under -j two
# of them rebuild the same archives at once. Use one only when "install" is
# the sole goal; otherwise keep every goal in this make.
INSTALL_GOALS = install-core install-portal install-dbus install-render install-keymap install-actions install-font install-wire install-vte install-tui install-man install-lua

ifeq ($(MAKECMDGOALS),install)
install:
	+@$(RUN_SESSION) "libtam: install" $(MAKE) --no-print-directory _install
else
install: $(INSTALL_GOALS)
endif

_install:
	+@$(RUN_STAGE) "Install libtam core, portal, dbus, render, keymap, actions, font, wire, vte, tui, man, lua" $(MAKE) $(PAR) --no-print-directory $(INSTALL_GOALS)

install-lua:
	install -d $(DESTDIR)$(LUADIR)/tam
	install -m 644 $(LUA_MODULES) $(DESTDIR)$(LUADIR)/tam/

uninstall-lua:
	rm -f $(addprefix $(DESTDIR)$(LUADIR)/tam/,$(notdir $(LUA_MODULES)))

install-core: $(CORE_LIB)
	install -d $(DESTDIR)$(PREFIX)/include
	install -m 644 include/tam.h include/tam_chk.h include/tam_arena.h include/tam_sv.h \
		include/tam_vec.h include/tam_map.h include/tam_json.h include/tam_time.h include/tam_parse.h include/tam_uni.h \
		include/tam_key.h include/tam_tty.h include/tam_pager.h include/tam_io.h \
		include/tam_loop.h include/tam_watch.h include/tam_proc.h include/tam_sock.h include/tam_b64.h \
		include/tam_link.h include/tam_jtree.h \
		$(DESTDIR)$(PREFIX)/include/
	install -d $(DESTDIR)$(PREFIX)/lib
	install -m 644 $(CORE_LIB) $(DESTDIR)$(PREFIX)/lib/
	rm -f $(DESTDIR)$(PREFIX)/lib/libtam.so
	install -d $(DESTDIR)$(PKGCONFIGDIR)
	printf '%s\n' 'prefix=$(PREFIX)' 'includedir=$${prefix}/include' \
		'libdir=$${prefix}/lib' \
		'archives=$${libdir}/libtam.a' '' 'Name: libtam' \
		'Description: Tamlinux C foundation library' 'Version: $(VERSION)' \
		'Cflags: -I$${includedir}' \
		'Libs: -L$${libdir} -ltam' > $(DESTDIR)$(PKGCONFIGDIR)/libtam.pc
	chmod 644 $(DESTDIR)$(PKGCONFIGDIR)/libtam.pc

install-portal: install-core $(PORTAL_LIB)
	install -m 644 include/tam_portal.h $(DESTDIR)$(PREFIX)/include/
	install -m 644 $(PORTAL_LIB) $(DESTDIR)$(PREFIX)/lib/
	printf '%s\n' 'prefix=$(PREFIX)' 'includedir=$${prefix}/include' \
		'libdir=$${prefix}/lib' \
		'archives=$${libdir}/libtam-portal.a $${libdir}/libtam.a' '' 'Name: libtam-portal' \
		'Description: Tamlinux desktop portal library' 'Version: $(VERSION)' \
		'Requires: libtam = $(VERSION), dbus-1' 'Cflags: -I$${includedir}' \
		'Libs: -L$${libdir} -ltam-portal' > $(DESTDIR)$(PKGCONFIGDIR)/libtam-portal.pc
	chmod 644 $(DESTDIR)$(PKGCONFIGDIR)/libtam.pc $(DESTDIR)$(PKGCONFIGDIR)/libtam-portal.pc

install-dbus: install-core $(DBUS_LIB)
	install -m 644 include/tam_dbus.h $(DESTDIR)$(PREFIX)/include/
	install -m 644 $(DBUS_LIB) $(DESTDIR)$(PREFIX)/lib/
	printf '%s\n' 'prefix=$(PREFIX)' 'includedir=$${prefix}/include' \
		'libdir=$${prefix}/lib' \
		'archives=$${libdir}/libtam-dbus.a $${libdir}/libtam.a' '' 'Name: libtam-dbus' \
		'Description: D-Bus integration for tam_loop' 'Version: $(VERSION)' \
		'Requires: libtam = $(VERSION), dbus-1' 'Cflags: -I$${includedir}' \
		'Libs: -L$${libdir} -ltam-dbus' > $(DESTDIR)$(PKGCONFIGDIR)/libtam-dbus.pc
	chmod 644 $(DESTDIR)$(PKGCONFIGDIR)/libtam-dbus.pc

install-render: install-core $(RENDER_LIB)
	install -m 644 include/tam_render.h $(DESTDIR)$(PREFIX)/include/
	install -m 644 $(RENDER_LIB) $(DESTDIR)$(PREFIX)/lib/
	printf '%s\n' 'prefix=$(PREFIX)' 'includedir=$${prefix}/include' \
		'libdir=$${prefix}/lib' \
		'archives=$${libdir}/libtam-render.a $${libdir}/libtam.a' '' 'Name: libtam-render' \
		'Description: Tamlinux document source, layout and Markdown/HTML/Mermaid rendering' \
		'Version: $(VERSION)' 'Requires: libtam = $(VERSION)' \
		'Cflags: -I$${includedir} -D_FILE_OFFSET_BITS=64' \
		'Libs: -L$${libdir} -ltam-render' > $(DESTDIR)$(PKGCONFIGDIR)/libtam-render.pc
	chmod 644 $(DESTDIR)$(PKGCONFIGDIR)/libtam-render.pc

install-man: $(MAN3_PAGES)
	install -d $(DESTDIR)$(MAN3DIR)
	install -m 644 $(MAN3_PAGES) $(DESTDIR)$(MAN3DIR)/

install-display: install-core $(DISPLAY_LIB)
	install -d $(DESTDIR)$(PREFIX)/include $(DESTDIR)$(PREFIX)/lib $(DESTDIR)$(PKGCONFIGDIR)
	install -m 644 include/tam_display.h include/tam_vt.h $(DESTDIR)$(PREFIX)/include/
	install -m 644 $(DISPLAY_LIB) $(DESTDIR)$(PREFIX)/lib/
	printf '%s\n' 'prefix=$(PREFIX)' 'includedir=$${prefix}/include' \
		'libdir=$${prefix}/lib' \
		'archives=$${libdir}/libtam-display.a $${libdir}/libtam.a' '' 'Name: libtam-display' \
		'Description: Tamlinux experimental owned DRM display operations' 'Version: $(DISPLAY_VERSION)' \
		'Requires: libtam = $(VERSION)' 'Cflags: -I$${includedir}' \
		'Libs: -L$${libdir} -ltam-display' > $(DESTDIR)$(PKGCONFIGDIR)/libtam-display.pc
	chmod 644 $(DESTDIR)$(PKGCONFIGDIR)/libtam-display.pc

install-kms: install-core $(KMS_LIB)
	install -d $(DESTDIR)$(PREFIX)/include $(DESTDIR)$(PREFIX)/lib $(DESTDIR)$(PKGCONFIGDIR)
	install -m 644 include/tam_kms.h $(DESTDIR)$(PREFIX)/include/
	install -m 644 $(KMS_LIB) $(DESTDIR)$(PREFIX)/lib/
	printf '%s\n' 'prefix=$(PREFIX)' 'includedir=$${prefix}/include' \
		'libdir=$${prefix}/lib' \
		'archives=$${libdir}/libtam-kms.a $${libdir}/libtam.a' '' 'Name: libtam-kms' \
		'Description: Tamlinux compositor-mode atomic KMS library' 'Version: $(VERSION)' \
		'Requires: libtam = $(VERSION)' 'Cflags: -I$${includedir}' \
		'Libs: -L$${libdir} -ltam-kms' > $(DESTDIR)$(PKGCONFIGDIR)/libtam-kms.pc
	chmod 644 $(DESTDIR)$(PKGCONFIGDIR)/libtam-kms.pc

install-keymap: install-core $(KEYMAP_LIB)
	install -d $(DESTDIR)$(PREFIX)/include $(DESTDIR)$(PREFIX)/lib $(DESTDIR)$(PKGCONFIGDIR)
	install -m 644 include/tam_keymap.h include/tam_kbd.h $(DESTDIR)$(PREFIX)/include/
	install -m 644 $(KEYMAP_LIB) $(DESTDIR)$(PREFIX)/lib/
	printf '%s\n' 'prefix=$(PREFIX)' 'includedir=$${prefix}/include' \
		'libdir=$${prefix}/lib' \
		'archives=$${libdir}/libtam-keymap.a $${libdir}/libtam.a' '' 'Name: libtam-keymap' \
		'Description: Tamlinux compiled keymaps, XKB_V1 export and Compose sequences' 'Version: $(VERSION)' \
		'Requires: libtam = $(VERSION)' 'Cflags: -I$${includedir}' \
		'Libs: -L$${libdir} -ltam-keymap' > $(DESTDIR)$(PKGCONFIGDIR)/libtam-keymap.pc
	chmod 644 $(DESTDIR)$(PKGCONFIGDIR)/libtam-keymap.pc

install-font: install-core $(FONT_LIB)
	install -d $(DESTDIR)$(PREFIX)/include $(DESTDIR)$(PREFIX)/lib $(DESTDIR)$(PKGCONFIGDIR)
	install -m 644 include/tam_font.h $(DESTDIR)$(PREFIX)/include/
	install -m 644 $(FONT_LIB) $(DESTDIR)$(PREFIX)/lib/
	printf '%s\n' 'prefix=$(PREFIX)' 'includedir=$${prefix}/include' \
		'libdir=$${prefix}/lib' \
		'archives=$${libdir}/libtam-font.a' '' 'Name: libtam-font' \
		'Description: Tamlinux TrueType parsing, kerning and antialiased filling' 'Version: $(VERSION)' \
		'Cflags: -I$${includedir}' \
		'Libs: -L$${libdir} -ltam-font -lm' > $(DESTDIR)$(PKGCONFIGDIR)/libtam-font.pc
	chmod 644 $(DESTDIR)$(PKGCONFIGDIR)/libtam-font.pc

install-vte: install-core install-font install-keymap $(VTE_LIB)
	install -d $(DESTDIR)$(PREFIX)/include $(DESTDIR)$(PREFIX)/lib $(DESTDIR)$(PKGCONFIGDIR)
	install -m 644 $(VTE_HEADERS) $(DESTDIR)$(PREFIX)/include/
	rm -f $(DESTDIR)$(PREFIX)/include/tam_vte_ttf.h
	install -m 644 $(VTE_LIB) $(DESTDIR)$(PREFIX)/lib/
	printf '%s\n' 'prefix=$(PREFIX)' 'includedir=$${prefix}/include' \
		'libdir=$${prefix}/lib' \
		'archives=$${libdir}/libtam-vte.a $${libdir}/libtam-keymap.a $${libdir}/libtam.a' '' 'Name: libtam-vte' \
		'Description: Tamlinux terminal core: parser, grid, fonts, keys and drawing' 'Version: $(VERSION)' \
		'Requires: libtam-keymap = $(VERSION), libtam = $(VERSION)' 'Cflags: -I$${includedir}' \
		'Libs: -L$${libdir} -ltam-vte -lm' > $(DESTDIR)$(PKGCONFIGDIR)/libtam-vte.pc
	chmod 644 $(DESTDIR)$(PKGCONFIGDIR)/libtam-vte.pc

install-tui: install-core install-actions install-keymap $(TUI_LIB)
	install -d $(DESTDIR)$(PREFIX)/include $(DESTDIR)$(PREFIX)/lib $(DESTDIR)$(PKGCONFIGDIR)
	install -m 644 include/tam_tui.h $(DESTDIR)$(PREFIX)/include/
	install -d $(DESTDIR)$(PREFIX)/share/tamlinux/keys
	install -m 644 src/tui/standard.keys $(DESTDIR)$(PREFIX)/share/tamlinux/keys/
	install -m 644 $(TUI_LIB) $(DESTDIR)$(PREFIX)/lib/
	printf '%s\n' 'prefix=$(PREFIX)' 'includedir=$${prefix}/include' \
		'libdir=$${prefix}/lib' \
		'archives=$${libdir}/libtam-tui.a $${libdir}/libtam-actions.a $${libdir}/libtam-keymap.a $${libdir}/libtam.a' \
		'' 'Name: libtam-tui' \
		'Description: Tamlinux shared terminal interface' 'Version: $(VERSION)' \
		'Requires: libtam-actions = $(VERSION), libtam-keymap = $(VERSION), libtam = $(VERSION)' 'Cflags: -I$${includedir}' \
		'Libs: -L$${libdir} -ltam-tui' > $(DESTDIR)$(PKGCONFIGDIR)/libtam-tui.pc
	chmod 644 $(DESTDIR)$(PKGCONFIGDIR)/libtam-tui.pc

install-actions: install-core install-keymap $(ACTIONS_LIB)
	install -d $(DESTDIR)$(PREFIX)/include $(DESTDIR)$(PREFIX)/lib $(DESTDIR)$(PKGCONFIGDIR)
	install -m 644 include/tam_actions.h $(DESTDIR)$(PREFIX)/include/
	install -m 644 $(ACTIONS_LIB) $(DESTDIR)$(PREFIX)/lib/
	printf '%s\n' 'prefix=$(PREFIX)' 'includedir=$${prefix}/include' \
		'libdir=$${prefix}/lib' \
		'archives=$${libdir}/libtam-actions.a $${libdir}/libtam.a $${libdir}/libtam-keymap.a' '' 'Name: libtam-actions' \
		'Description: Tamlinux keyboard action file parser, validator, lookup and writer' 'Version: $(VERSION)' \
		'Requires: libtam = $(VERSION), libtam-keymap = $(VERSION)' 'Cflags: -I$${includedir}' \
		'Libs: -L$${libdir} -ltam-actions' > $(DESTDIR)$(PKGCONFIGDIR)/libtam-actions.pc
	chmod 644 $(DESTDIR)$(PKGCONFIGDIR)/libtam-actions.pc

install-tam-session: install-core $(TAM_SESSION_LIB)
	install -d $(DESTDIR)$(PREFIX)/include $(DESTDIR)$(PREFIX)/lib $(DESTDIR)$(PKGCONFIGDIR)
	install -m 644 include/tam_session.h $(DESTDIR)$(PREFIX)/include/
	install -m 644 $(TAM_SESSION_LIB) $(DESTDIR)$(PREFIX)/lib/
	printf '%s\n' 'prefix=$(PREFIX)' 'includedir=$${prefix}/include' \
		'libdir=$${prefix}/lib' \
		'archives=$${libdir}/libtam-session.a $${libdir}/libtam.a' '' 'Name: libtam-session' \
		'Description: Tamlinux libc-only logind device session library' 'Version: $(VERSION)' \
		'Requires: libtam = $(VERSION)' 'Cflags: -I$${includedir}' \
		'Libs: -L$${libdir} -ltam-session' > $(DESTDIR)$(PKGCONFIGDIR)/libtam-session.pc
	chmod 644 $(DESTDIR)$(PKGCONFIGDIR)/libtam-session.pc

install-wire: install-core $(WIRE_LIB)
	install -d $(DESTDIR)$(PREFIX)/include $(DESTDIR)$(PREFIX)/lib $(DESTDIR)$(PKGCONFIGDIR)
	install -m 644 $(WIRE_HEADERS) $(DESTDIR)$(PREFIX)/include/
	install -m 644 $(WIRE_LIB) $(DESTDIR)$(PREFIX)/lib/
	printf '%s\n' 'prefix=$(PREFIX)' 'includedir=$${prefix}/include' \
		'libdir=$${prefix}/lib' \
		'archives=$${libdir}/libtam-wire.a $${libdir}/libtam.a' '' 'Name: libtam-wire' \
		'Description: Tamlinux experimental Wayland wire protocol library' 'Version: $(VERSION)' \
		'Requires: libtam = $(VERSION)' 'Cflags: -I$${includedir}' \
		'Libs: -L$${libdir} -ltam-wire' > $(DESTDIR)$(PKGCONFIGDIR)/libtam-wire.pc
	chmod 644 $(DESTDIR)$(PKGCONFIGDIR)/libtam-wire.pc

uninstall:
	+@$(RUN_SESSION) "libtam: uninstall" $(MAKE) --no-print-directory _uninstall

_uninstall:
	@$(RUN_STAGE) "Uninstall libtam" $(MAKE) --no-print-directory uninstall-core uninstall-portal uninstall-dbus uninstall-render uninstall-display uninstall-kms uninstall-keymap uninstall-actions uninstall-font uninstall-vte uninstall-tui uninstall-tam-session uninstall-wire uninstall-session uninstall-man uninstall-lua

uninstall-wire:
	rm -f $(addprefix $(DESTDIR)$(PREFIX)/,$(WIRE_HEADERS) lib/libtam-wire.a)
	rm -f $(DESTDIR)$(PKGCONFIGDIR)/libtam-wire.pc

uninstall-tam-session:
	rm -f $(DESTDIR)$(PREFIX)/include/tam_session.h $(DESTDIR)$(PREFIX)/lib/libtam-session.a
	rm -f $(DESTDIR)$(PKGCONFIGDIR)/libtam-session.pc

uninstall-font:
	rm -f $(DESTDIR)$(PREFIX)/include/tam_font.h $(DESTDIR)$(PREFIX)/lib/libtam-font.a
	rm -f $(DESTDIR)$(PKGCONFIGDIR)/libtam-font.pc

uninstall-vte:
	rm -f $(addprefix $(DESTDIR)$(PREFIX)/,$(VTE_HEADERS)) $(DESTDIR)$(PREFIX)/lib/libtam-vte.a
	rm -f $(DESTDIR)$(PKGCONFIGDIR)/libtam-vte.pc

uninstall-tui:
	rm -f $(DESTDIR)$(PREFIX)/share/tamlinux/keys/standard.keys
	rm -f $(DESTDIR)$(PREFIX)/include/tam_tui.h $(DESTDIR)$(PREFIX)/lib/libtam-tui.a
	rm -f $(DESTDIR)$(PKGCONFIGDIR)/libtam-tui.pc

uninstall-keymap:
	rm -f $(DESTDIR)$(PREFIX)/include/tam_keymap.h $(DESTDIR)$(PREFIX)/include/tam_kbd.h $(DESTDIR)$(PREFIX)/lib/libtam-keymap.a
	rm -f $(DESTDIR)$(PKGCONFIGDIR)/libtam-keymap.pc

uninstall-actions:
	rm -f $(DESTDIR)$(PREFIX)/include/tam_actions.h $(DESTDIR)$(PREFIX)/lib/libtam-actions.a
	rm -f $(DESTDIR)$(PKGCONFIGDIR)/libtam-actions.pc

uninstall-man:
	rm -f $(foreach page,$(MAN3_PAGES),$(DESTDIR)$(MAN3DIR)/$(notdir $(page)))

uninstall-render:
	rm -f $(DESTDIR)$(PREFIX)/include/tam_render.h $(DESTDIR)$(PREFIX)/lib/libtam-render.a
	rm -f $(DESTDIR)$(PKGCONFIGDIR)/libtam-render.pc

uninstall-core:
	rm -f $(DESTDIR)$(PREFIX)/include/tam.h $(DESTDIR)$(PREFIX)/include/tam_chk.h \
		$(DESTDIR)$(PREFIX)/include/tam_arena.h $(DESTDIR)$(PREFIX)/include/tam_sv.h \
		$(DESTDIR)$(PREFIX)/include/tam_vec.h $(DESTDIR)$(PREFIX)/include/tam_map.h \
		$(DESTDIR)$(PREFIX)/include/tam_json.h $(DESTDIR)$(PREFIX)/include/tam_time.h $(DESTDIR)$(PREFIX)/include/tam_parse.h $(DESTDIR)$(PREFIX)/include/tam_uni.h \
		$(DESTDIR)$(PREFIX)/include/tam_key.h $(DESTDIR)$(PREFIX)/include/tam_tty.h \
		$(DESTDIR)$(PREFIX)/include/tam_pager.h $(DESTDIR)$(PREFIX)/include/tam_io.h \
		$(DESTDIR)$(PREFIX)/include/tam_loop.h $(DESTDIR)$(PREFIX)/include/tam_watch.h $(DESTDIR)$(PREFIX)/include/tam_proc.h \
		$(DESTDIR)$(PREFIX)/include/tam_sock.h $(DESTDIR)$(PREFIX)/include/tam_b64.h \
		$(DESTDIR)$(PREFIX)/include/tam_link.h $(DESTDIR)$(PREFIX)/include/tam_jtree.h \
		$(DESTDIR)$(PREFIX)/lib/libtam.a
	rm -f $(DESTDIR)$(PREFIX)/lib/libtam.so
	rm -f $(DESTDIR)$(PKGCONFIGDIR)/libtam.pc

uninstall-dbus:
	rm -f $(DESTDIR)$(PREFIX)/include/tam_dbus.h $(DESTDIR)$(PREFIX)/lib/libtam-dbus.a
	rm -f $(DESTDIR)$(PKGCONFIGDIR)/libtam-dbus.pc

uninstall-portal:
	rm -f $(DESTDIR)$(PREFIX)/include/tam_portal.h $(DESTDIR)$(PREFIX)/lib/libtam-portal.a
	rm -f $(DESTDIR)$(PKGCONFIGDIR)/libtam-portal.pc

uninstall-display:
	rm -f $(DESTDIR)$(PREFIX)/include/tam_display.h $(DESTDIR)$(PREFIX)/include/tam_vt.h $(DESTDIR)$(PREFIX)/lib/libtam-display.a
	rm -f $(DESTDIR)$(PKGCONFIGDIR)/libtam-display.pc

uninstall-kms:
	rm -f $(DESTDIR)$(PREFIX)/include/tam_kms.h $(DESTDIR)$(PREFIX)/lib/libtam-kms.a
	rm -f $(DESTDIR)$(PKGCONFIGDIR)/libtam-kms.pc

.PHONY: session _session install-session uninstall-session
install-session: install-display $(SESSION_LIB)
	install -m 644 include/tam_display_session.h $(DESTDIR)$(PREFIX)/include/
	install -m 644 $(SESSION_LIB) $(DESTDIR)$(PREFIX)/lib/
	printf '%s\n' 'prefix=$(PREFIX)' 'includedir=$${prefix}/include' \
		'libdir=$${prefix}/lib' \
		'archives=$${libdir}/libtam-display-session.a $${libdir}/libtam-display.a' '' 'Name: libtam-display-session' \
		'Description: Tamlinux optional seat access and session observation' 'Version: $(DISPLAY_VERSION)' \
		'Requires: libtam-display = $(DISPLAY_VERSION), $(SESSION_PC)' 'Cflags: -I$${includedir}' \
		'Libs: -L$${libdir} -ltam-display-session' > $(DESTDIR)$(PKGCONFIGDIR)/libtam-display-session.pc
	chmod 644 $(DESTDIR)$(PKGCONFIGDIR)/libtam-display-session.pc

uninstall-session:
	rm -f $(DESTDIR)$(PREFIX)/include/tam_display_session.h $(DESTDIR)$(PREFIX)/lib/libtam-display-session.a
	rm -f $(DESTDIR)$(PKGCONFIGDIR)/libtam-display-session.pc

build/test_display_owned: tests/test_display_owned.c $(DISPLAY_SAN_OBJS) build/display-asan/tam_parse.o build/.display-flags
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) -Isrc $< $(DISPLAY_SAN_OBJS) build/display-asan/tam_parse.o -Wl,--wrap=tam_display_inspect_with -o $@


VT_WRAPS = open close fstat ioctl tcgetpgrp
build/test_vt: tests/test_vt.c $(DISPLAY_SAN_OBJS) build/display-asan/tam_parse.o build/.display-flags
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SAN_FLAGS) -Isrc $< $(DISPLAY_SAN_OBJS) build/display-asan/tam_parse.o $(foreach s,$(VT_WRAPS),-Wl,--wrap=$(s)) -o $@

SESSION_WRAPS = tam_vt_check tam_vt_check_restore sd_pid_get_session sd_session_get_uid sd_session_get_vt sd_session_get_type sd_session_get_seat sd_session_is_active sd_session_is_remote sd_device_new_from_devnum sd_device_get_property_value sd_device_has_tag sd_device_unref lstat fstat open close ioctl sd_bus_open_system sd_bus_set_method_call_timeout sd_bus_call_method sd_bus_message_read sd_bus_message_unref sd_bus_match_signal sd_bus_slot_unref sd_bus_flush_close_unref sd_bus_process sd_bus_get_fd sd_bus_get_events
build/display-asan/tam_display_session.o: src/tam_display_session.c build/.session-flags | build/display-asan
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SESSION_CFLAGS) $(SAN_FLAGS) -MMD -MP -c $< -o $@
-include build/display-asan/tam_display_session.d
build/test_display_session: tests/test_display_session.c build/display-asan/tam_display_session.o $(DISPLAY_SAN_OBJS) build/display-asan/tam_parse.o build/.session-flags
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SESSION_CFLAGS) $(SAN_FLAGS) -Isrc $< build/display-asan/tam_display_session.o $(DISPLAY_SAN_OBJS) build/display-asan/tam_parse.o $(foreach s,$(SESSION_WRAPS),-Wl,--wrap=$(s)) -o $@ $(SESSION_LIBS)

.PHONY: test-session
test-session: build/test_display_session
	$(LUA) tests/run-native.lua bins $^
