# libtam: static C17 libraries for Tamlinux programs.
#
# How this file works
#
#   Each library is described once, under "Libraries": its sources, the
#   headers it installs and the libraries it needs. The rules after that
#   build, install and remove every library from its description. The same
#   holds for "Tests" and "Examples".
#
#   Every source file is compiled at most once for each kind of build:
#     build/obj/   the libraries that are installed
#     build/san/   the same sources and the tests, with sanitizers
#     build/cov/   the same, for "make coverage"
#   The compiler records the headers each object uses, so nothing here
#   lists them.
#
# To add a source file, add it to <library>_SRCS. To add a test, add
# tests/<name>.c and put <name> in one of the lists under "Tests".

CFLAGS ?= -O2 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=3 -Wall -Wextra -Wpedantic
# Debug information names source files relative to the source tree, not
# the directory it was built in, so builds in different places are identical.
override CFLAGS += -g -fPIC -Iinclude -ffile-prefix-map=$(CURDIR)=.
# libtam is C17 with Linux and GNU interfaces. The public headers set no
# feature macros: programs choose theirs (tests/check-source.lua).
override CFLAGS += -std=c17 -D_GNU_SOURCE
# Keep stack frames under 4 KiB for musl's 128 KiB default thread stack.
FRAME_FLAGS = -Wframe-larger-than=4096
# Sanitizer builds use -Og: it compiles in half the time of -O2 and leaves
# more of the code as written for the sanitizers to check.
SAN_FLAGS ?= -fsanitize=address,undefined -fno-omit-frame-pointer
SAN_CFLAGS = $(CFLAGS) -Og $(SAN_FLAGS)
COV_CFLAGS = -O0 -g -U_FORTIFY_SOURCE -fPIC -Iinclude -std=c17 -D_GNU_SOURCE \
             -Wall -Wextra -Wpedantic --coverage

# Development installs default to $(HOME)/.local so they need no root;
# /usr/local is retired on Tamlinux. An explicit PREFIX still wins.
PREFIX ?= $(HOME)/.local
PKGCONFIGDIR ?= $(PREFIX)/lib/pkgconfig
LUADIR ?= $(PREFIX)/share/tamlinux/lua
MAN3DIR ?= $(PREFIX)/share/man/man3
INCLUDE_TO = $(DESTDIR)$(PREFIX)/include
LIB_TO = $(DESTDIR)$(PREFIX)/lib
PC_TO = $(DESTDIR)$(PKGCONFIGDIR)
KEYS_TO = $(DESTDIR)$(PREFIX)/share/tamlinux/keys

VERSION := $(strip $(shell cat VERSION))
LUA_MODULES = lua/tam/json.lua lua/tam/posix.lua lua/tam/proc.lua \
              lua/tam/cli.lua lua/tam/sha256.lua lua/tam/toml.lua lua/tam/re.lua
MAN3_PAGES = $(wildcard man/man3/*.3)

DBUS_CFLAGS ?= $(shell pkg-config --cflags dbus-1)
DBUS_LIBS ?= $(shell pkg-config --libs dbus-1)
SESSION_PC = $(if $(shell pkg-config --exists libsystemd 2>/dev/null && echo yes),libsystemd,libelogind)
SESSION_CFLAGS ?= $(shell pkg-config --cflags $(SESSION_PC) 2>/dev/null)
SESSION_LIBS ?= $(shell pkg-config --libs $(SESSION_PC) 2>/dev/null)
WAYLAND_INTEROP_CFLAGS ?= $(shell pkg-config --cflags wayland-client wayland-server 2>/dev/null)
WAYLAND_INTEROP_LIBS ?= $(shell pkg-config --libs wayland-client wayland-server 2>/dev/null)

LUA ?= lua5.5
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
SUBMAKE      = $(MAKE) $(PAR) --no-print-directory

# "make" alone builds the libraries.
.DEFAULT_GOAL := all

# ---------------------------------------------------------------------------
# Libraries
#
#   <name>_SRCS     source files
#   <name>_HEADERS  headers it installs
#   <name>_NEEDS    libraries a program links after it, in that order
#   <name>_DESC     the pkg-config description
# and only where a library differs from the others:
#   <name>_FILE     file name without .a, if not libtam-<name>
#   <name>_VERSION  version, if not libtam's own
#   <name>_PC       other pkg-config packages it needs
#   <name>_CFLAGS   compiler flags its users need
#   <name>_LIBS     system libraries its users link
#
# Programs link them statically, so each carries only the objects it uses.

# "make" builds the first list, and "make install" installs the second. It
# installs them all, because each pkg-config file asks for the libtam version
# it was installed with: one left behind stops working at the next version.
DEFAULT_LIBRARIES = core portal dbus render tui
LIBRARIES = $(DEFAULT_LIBRARIES) keymap actions font wire vte \
            display session kms tam-session

# The core. Needs only libc.
core_FILE = libtam
core_DESC = Tamlinux C foundation library
core_SRCS = $(addprefix src/tam_,version.c term.c str.c exec.c fs.c path.c ini.c \
            sha256.c walk.c rec.c fs_tree.c cultivar.c uni.c key.c tty.c pager.c \
            io.c proc.c sock.c b64.c chk.c arena.c sv.c vec.c map.c json.c time.c \
            parse.c loop.c watch.c link.c jtree.c exec_async.c ui.c guide.c)
core_HEADERS = include/tam.h \
               $(addprefix include/tam_,chk.h arena.h sv.h vec.h map.h json.h \
               time.h parse.h uni.h key.h tty.h pager.h io.h loop.h watch.h \
               proc.h sock.h b64.h link.h jtree.h ui.h \
               guide.h)

# Asynchronous D-Bus on tam_loop.
dbus_DESC = D-Bus integration for tam_loop
dbus_SRCS = src/tam_dbus.c src/tam_power.c
dbus_HEADERS = include/tam_dbus.h include/tam_power.h
dbus_NEEDS = core
dbus_PC = dbus-1

# Desktop portals.
portal_DESC = Tamlinux desktop portal library
portal_SRCS = src/tam_portal.c
portal_HEADERS = include/tam_portal.h
portal_NEEDS = core
portal_PC = dbus-1

# tam-view's document source, layout and Markdown, HTML and Mermaid renderers.
render_DESC = Tamlinux document source, layout and Markdown/HTML/Mermaid rendering
render_SRCS = $(addprefix src/render/,source.c layout.c render.c render_md.c \
              render_html.c render_mermaid.c html_document.c)
render_HEADERS = include/tam_render.h
render_NEEDS = core
render_CFLAGS = -D_FILE_OFFSET_BITS=64

# Compiled keymaps, XKB export and Compose sequences.
keymap_DESC = Tamlinux compiled keymaps, XKB_V1 export and Compose sequences
keymap_SRCS = $(addprefix src/tam_,keymap_syms.c keymap_map.c keymap_state.c \
              keymap_xkb.c keymap_compose.c kbd.c kbd_compose.c) \
              build/keymap_tables_gen.c
keymap_HEADERS = include/tam_keymap.h include/tam_kbd.h
keymap_NEEDS = core

# Keyboard action files.
actions_DESC = Tamlinux keyboard action file parser, validator, lookup and writer
actions_SRCS = $(addprefix src/tam_actions_,key.c parse.c check.c write.c \
               compose.c expand.c keys.c)
actions_HEADERS = include/tam_actions.h
actions_NEEDS = core keymap

# TrueType parsing, kerning and antialiased filling, shared by tam-atom and
# the terminal core.
font_DESC = Tamlinux TrueType parsing, kerning and antialiased filling
font_SRCS = src/font/ttf.c src/font/kern.c src/font/raster.c
font_HEADERS = include/tam_font.h
font_LIBS = -lm

# The terminal itself (parser, grid, fonts, key encoding, pty and software
# drawing), shared by tam-last and tam-balm. It carries the font objects, so
# its programs need not link that library too.
vte_DESC = Tamlinux terminal core: parser, grid, fonts, keys and drawing
vte_SRCS = $(addprefix src/vte/,vt.c osc.c term.c select.c search.c url.c \
           render.c pty.c keys_encode.c keys_trace.c font.c box.c symbols.c) \
           $(font_SRCS)
vte_HEADERS = $(wildcard include/tam_vte_*.h)
vte_NEEDS = keymap core
vte_LIBS = -lm

# The shared terminal interface (plans/P12): screen, color roles, splits,
# tabs, lists, views and the status line, menus, prompts and the mouse.
tui_DESC = Tamlinux shared terminal interface
tui_SRCS = $(addprefix src/tui/,screen.c text.c layout.c list.c view.c status.c \
           actions.c reload.c input.c field.c modal.c)
tui_HEADERS = include/tam_tui.h
tui_NEEDS = actions keymap core

# The Wayland wire protocol. Extension protocols are written as
# <name in our files>:<file in protocols/>.
WIRE_EXT = xdg:xdg-shell viewporter:viewporter fractional:fractional-scale-v1 \
           cursor_shape:cursor-shape-v1 tablet:tablet-v2 \
           panel_hover:tam-panel-hover-v1 guide:tam-guide-v1 \
           pointer_warp:tam-pointer-warp-v1 \
           primary_selection:primary-selection-unstable-v1 \
           text_input:text-input-unstable-v3 \
           layer_shell:wlr-layer-shell-unstable-v1 \
           shortcuts_inhibit:keyboard-shortcuts-inhibit-unstable-v1
WIRE_EXT_NAMES = $(foreach p,$(WIRE_EXT),$(firstword $(subst :, ,$(p))))
wire_DESC = Tamlinux experimental Wayland wire protocol library
wire_SRCS = $(addprefix src/tam_wire_,msg.c map.c conn.c sock.c protocol_gen.c \
            $(WIRE_EXT_NAMES:%=%_protocol_gen.c))
wire_HEADERS = include/tam_wire.h include/tam_wire_protocol.h \
               $(WIRE_EXT_NAMES:%=include/tam_wire_%_protocol.h)
wire_NEEDS = core

# Direct display (DRM) operations. It has its own version.
display_DESC = Tamlinux experimental owned DRM display operations
display_SRCS = $(addprefix src/tam_,display_discovery.c display_kms.c \
               display_plan.c display_fbcon.c vt.c display_access.c \
               display_restore.c display_atomic.c)
display_HEADERS = include/tam_display.h include/tam_vt.h
display_NEEDS = core
display_VERSION = $(shell sed -n 's/^\#define TAM_DISPLAY_API_VERSION "\(.*\)"$$/\1/p' include/tam_display.h)

# Seat access for the display library, through logind.
session_FILE = libtam-display-session
session_DESC = Tamlinux optional seat access and session observation
session_SRCS = src/tam_display_session.c
session_HEADERS = include/tam_display_session.h
session_NEEDS = display
session_PC = $(SESSION_PC)
session_VERSION = $(display_VERSION)

# Atomic mode setting for a compositor.
kms_DESC = Tamlinux compositor-mode atomic KMS library
kms_SRCS = $(addprefix src/tam_kms_,read.c solve.c req.c apply.c dumb.c event.c \
           uevent.c) src/tam_display_discovery.c
kms_HEADERS = include/tam_kms.h
kms_NEEDS = core

# Device access from logind without libsystemd.
tam-session_FILE = libtam-session
tam-session_DESC = Tamlinux libc-only logind device session library
tam-session_SRCS = $(addprefix src/tam_session_,dbus.c logind.c gpu.c)
tam-session_HEADERS = include/tam_session.h
tam-session_NEEDS = core

# Extra compiler flags for a source file, or for a directory (with a "/").
flags-render/ = $(render_CFLAGS)
flags-tam_dbus = $(DBUS_CFLAGS)
flags-tam_power = $(DBUS_CFLAGS)
flags-tam_portal = $(DBUS_CFLAGS)
flags-tam_display_session = $(SESSION_CFLAGS)
flags-keymap_tables_gen = -Isrc
flags-tam_keymap_compose = -Ibuild
# These two tables name an interface from another extension.
flags-tam_wire_cursor_shape_protocol_gen = -include include/tam_wire_tablet_protocol.h
flags-tam_wire_layer_shell_protocol_gen = -include include/tam_wire_xdg_protocol.h
# One function has a 4,192-byte frame (bugs/B1).
flags-tam_display_atomic = -Wno-frame-larger-than

# ---------------------------------------------------------------------------
# Tests
#
# tests/<name>.c becomes build/<name>, with sanitizers.
#   libs-<name>     libraries it links, in order; core if not set
#   objs-<name>     other objects it links, before the libraries
#   flags-tests/<name>, wrap-<name>, ldlibs-<name>
#                   compiler flags, functions it replaces, system libraries

# "make coverage" runs the first list; "make test" runs both.
CORE_TESTS = test_tam test_tam_files test_cultivar test_terminal \
             test_primitives test_chk test_parse test_uni test_loop test_watch \
             test_arena test_sv test_vec test_map test_json test_time \
             test_jtree test_link test_ui test_render_layout test_render test_wipe oom fuzz
VTE_TESTS = test_vte_term test_vte_font test_vte_keys test_vte_render
TUI_TESTS = test_guide_pty test_tui test_tui_input test_keys
MORE_TESTS = test_tam_portal test_tam_dbus test_font $(VTE_TESTS) $(TUI_TESTS)

# Each of these is run by the goal of the same name: "make test-kms".
GROUPS = terminal actions font vte tui keymap display kms tam-session session wire
group-terminal = test_terminal
group-actions = test_actions
group-font = test_font
group-vte = $(VTE_TESTS)
group-tui = $(TUI_TESTS)
group-keymap = test_keymap test_kbd
group-display = test_display test_display_owned test_vt
group-kms = test_kms
group-tam-session = test_session
group-session = test_display_session
group-wire = test_wire test_wire_cap test_wire_protocol test_wire_client
TESTS = $(sort $(CORE_TESTS) $(MORE_TESTS) $(foreach g,$(GROUPS),$(group-$(g))) \
        test_wire_interop)

# These link the libraries as they are installed, without sanitizers inside.
INSTALLED_CODE_TESTS = test_tam test_tam_files test_tam_portal

flags-tests/ = -D_FILE_OFFSET_BITS=64 -Isrc -Isrc/render -Isrc/vte

libs-test_render = render core
libs-test_render_layout = render core
libs-fuzz = render core
wrap-oom = malloc calloc realloc strdup strndup
wrap-test_wipe = free realloc

flags-tests/test_tam_portal = $(DBUS_CFLAGS)
libs-test_tam_portal = portal core
ldlibs-test_tam_portal = $(DBUS_LIBS)
flags-tests/test_tam_dbus = $(DBUS_CFLAGS)
libs-test_tam_dbus = dbus core
ldlibs-test_tam_dbus = $(DBUS_LIBS)

libs-test_keymap = keymap
libs-test_kbd = keymap
libs-test_actions = actions keymap core
libs-test_font = font
ldlibs-test_font = -lm
$(foreach t,$(VTE_TESTS),$(eval libs-$(t) = vte keymap core))
$(foreach t,$(VTE_TESTS),$(eval ldlibs-$(t) = -lm))

# The terminal core reads back what a frame writes.
libs-test_tui = tui vte actions keymap core
ldlibs-test_tui = -lm
wrap-test_tui = malloc
libs-test_tui_input = tui actions keymap core
libs-test_guide_pty = core
libs-test_keys = tui actions keymap core

libs-test_display = display core
libs-test_display_owned = display core
wrap-test_display_owned = tam_display_inspect_with
libs-test_vt = display core
wrap-test_vt = open close fstat ioctl tcgetpgrp
libs-test_kms = kms core
libs-test_session = tam-session
libs-test_display_session = session display core
flags-tests/test_display_session = $(SESSION_CFLAGS)
ldlibs-test_display_session = $(SESSION_LIBS)
wrap-test_display_session = tam_vt_check tam_vt_check_restore lstat fstat open \
    close ioctl sd_pid_get_session sd_session_get_uid sd_session_get_vt \
    sd_session_get_type sd_session_get_seat sd_session_is_active \
    sd_session_is_remote sd_device_new_from_devnum \
    sd_device_get_property_value sd_device_has_tag sd_device_unref \
    sd_bus_open_system sd_bus_set_method_call_timeout sd_bus_call_method \
    sd_bus_message_read sd_bus_message_unref sd_bus_match_signal \
    sd_bus_slot_unref sd_bus_flush_close_unref sd_bus_process sd_bus_get_fd \
    sd_bus_get_events

WIRE_WRAPS = malloc calloc realloc
libs-test_wire = wire
wrap-test_wire = $(WIRE_WRAPS)
libs-test_wire_cap = wire
objs-test_wire_cap = build/san/wire_map_cap.o
wrap-test_wire_cap = $(WIRE_WRAPS)
libs-test_wire_protocol = wire
libs-test_wire_client = wire
libs-test_wire_interop = wire
flags-tests/test_wire_interop = $(WAYLAND_INTEROP_CFLAGS)
ldlibs-test_wire_interop = $(WAYLAND_INTEROP_LIBS)

# ---------------------------------------------------------------------------
# Examples: examples/<name>.c, linked with the installed libraries

CORE_EXAMPLES = data containers files system terminal tui
EXAMPLES = $(CORE_EXAMPLES) render portal display session
example-libs-tui = tui actions keymap core
example-libs-render = render core
example-libs-portal = portal core
example-ldlibs-portal = $(DBUS_LIBS)
example-libs-display = display core
example-libs-session = session display core
example-ldlibs-session = $(SESSION_LIBS)
EXAMPLE_BINS = $(EXAMPLES:%=build/examples/%)

# ---------------------------------------------------------------------------
# Goals

# Each goal here runs its _goal as one timed session.
SESSIONS = all $(LIBRARIES) test test-c test-lua uninstall clean

.PHONY: $(SESSIONS) $(SESSIONS:%=_%) install _install install-man install-lua \
        install-keys uninstall-man uninstall-lua uninstall-keys \
        $(LIBRARIES:%=install-%) $(LIBRARIES:%=uninstall-%) $(GROUPS:%=test-%) \
        test-wire-interop test-wire-protocol check-wire-protocol wire-tables \
        check-man examples run-examples check-examples coverage \
        test-musl test-void-glibc test-void-musl test-distros FORCE

# These goals each start a sub-make, which cannot see what the others are
# building. Named together under -j, they would write the same archives at
# once, so run them one after another. Each still builds in parallel.
ifneq ($(word 2,$(MAKECMDGOALS)),)
ifneq ($(filter $(SESSIONS) test-%,$(MAKECMDGOALS)),)
.NOTPARALLEL:
endif
endif

$(SESSIONS):
	+@$(RUN_SESSION) "libtam: $@" $(MAKE) --no-print-directory _$@

# lib_name <library>, and archive <library> <obj, san or cov>: its file.
lib_name = $(or $($(1)_FILE),libtam-$(1))
archive = $(if $(filter obj,$(2)),build,build/$(2))/$(call lib_name,$(1)).a
version = $(or $($(1)_VERSION),$(VERSION))

_all:
	+@$(RUN_STAGE) "Build default archives" $(SUBMAKE) \
		$(foreach l,$(DEFAULT_LIBRARIES),$(call archive,$(l),obj))

$(LIBRARIES:%=_%): _%:
	+@$(RUN_STAGE) "Build $(call lib_name,$*).a" $(SUBMAKE) $(call archive,$*,obj)

_clean:
	@$(RUN_STAGE) "Remove build output" rm -rf build

# ---------------------------------------------------------------------------
# Compiling and linking

# VERSION is the one place to change the version. tam.h and the manual pages
# hold copies, which this step updates. Only the files below use the number in
# tam.h (tests/check-source.lua makes sure), so tam.h keeps its old time and
# nothing else is compiled again for a new version.
VERSION_PARTS = $(subst ., ,$(VERSION))
build/.version: VERSION
	@mkdir -p $(@D); touch -r include/tam.h $@.time
	@sed -i \
	  -e 's/^#define TAM_VERSION_MAJOR .*/#define TAM_VERSION_MAJOR $(word 1,$(VERSION_PARTS))/' \
	  -e 's/^#define TAM_VERSION_MINOR .*/#define TAM_VERSION_MINOR $(word 2,$(VERSION_PARTS))/' \
	  -e 's/^#define TAM_VERSION_PATCH .*/#define TAM_VERSION_PATCH $(word 3,$(VERSION_PARTS))/' \
	  -e 's/^#define TAM_VERSION_STRING .*/#define TAM_VERSION_STRING "$(VERSION)"/' include/tam.h
	@touch -r $@.time include/tam.h; rm -f $@.time
	@sed -i '1s/"libtam [0-9][^"]*"/"libtam $(VERSION)"/' $(MAN3_PAGES)
	@echo '$(VERSION)' > $@

$(foreach kind,obj san cov,build/$(kind)/tam_version.o build/$(kind)/tests/test_tam.o): VERSION

# The flags of each kind of build. A changed flag rebuilds its objects, and
# an unchanged one leaves the file, and so the objects, alone.
COMPILE_obj = $(CC) $(CPPFLAGS) $(CFLAGS) $(FRAME_FLAGS)
COMPILE_san = $(CC) $(CPPFLAGS) $(SAN_CFLAGS)
COMPILE_cov = $(CC) $(CPPFLAGS) $(COV_CFLAGS)

build/.%-flags: FORCE
	@mkdir -p $(@D); tmp="$@.tmp.$$$$"; \
	printf '%s\n' '$(COMPILE_$*) $(DBUS_CFLAGS) $(SESSION_CFLAGS)' > "$$tmp" && \
	{ cmp -s "$$tmp" $@ && rm -f "$$tmp" || mv -f "$$tmp" $@; }

# $* is the source file without its directory src/ and without .c.
OWN_FLAGS = $(flags-$(*D)/) $(flags-$*)
TO_OBJECT = -MMD -MP -c $< -o $@

# compile_rules <obj, san or cov>
define compile_rules
build/$(1)/%.o: src/%.c build/.$(1)-flags | build/.version
	@mkdir -p $$(@D)
	$$(COMPILE_$(1)) $$(OWN_FLAGS) $$(TO_OBJECT)

build/$(1)/%.o: build/%.c build/.$(1)-flags
	@mkdir -p $$(@D)
	$$(COMPILE_$(1)) $$(OWN_FLAGS) $$(TO_OBJECT)

build/$(1)/tests/%.o: tests/%.c build/.$(1)-flags | build/.version
	@mkdir -p $$(@D)
	$$(COMPILE_$(1)) $$(flags-tests/) $$(flags-tests/$$*) $$(TO_OBJECT)

build/$(1)/tam_keymap_compose.o: build/compose_rules_gen.h
endef
$(foreach kind,obj san cov,$(eval $(call compile_rules,$(kind))))

# The archive of each library lists its objects here; this makes them all.
objects = $(patsubst build/%.c,build/$(2)/%.o,$(patsubst src/%.c,build/$(2)/%.o,$($(1)_SRCS)))
$(foreach kind,obj san cov,$(foreach l,$(LIBRARIES),\
    $(eval $(call archive,$(l),$(kind)): $(call objects,$(l),$(kind)))))

ARCHIVES = $(foreach kind,obj san cov,$(foreach l,$(LIBRARIES),$(call archive,$(l),$(kind))))
$(ARCHIVES):
	rm -f $@
	$(AR) rcs $@ $^

# Keymap tables are generated from layouts/. us comes first, so that
# "include us" resolves.
KEYMAP_LAYOUTS = $(addprefix layouts/,us.layout uk.layout de.layout fr.layout \
                 us-intl.layout dvorak.layout colemak.layout)

build/gen-keymap: tools/gen-keymap.c build/.obj-flags | build/.version
	$(COMPILE_obj) -Isrc -MMD -MP -MF $@.d -MT $@ $< -o $@

build/keymap_tables_gen.c: build/gen-keymap $(KEYMAP_LAYOUTS)
	./build/gen-keymap -o $@ $(KEYMAP_LAYOUTS)

build/compose_rules_gen.h: tools/gen-compose.lua layouts/compose
	@mkdir -p $(@D)
	$(LUA) tools/gen-compose.lua layouts/compose $@

# Test programs. The cov copies are only used by "make coverage".
test_libs = $(or $(libs-$(1)),core)
wraps = $(patsubst %,-Wl$(comma)--wrap=%,$(wrap-$(1)))
comma = ,
$(foreach t,$(TESTS),$(eval build/$(t): build/san/tests/$(t).o $(objs-$(t)) \
    $(foreach l,$(call test_libs,$(t)),\
        $(call archive,$(l),$(if $(filter $(t),$(INSTALLED_CODE_TESTS)),obj,san)))))
$(foreach t,$(CORE_TESTS),$(eval build/cov/$(t): build/cov/tests/$(t).o \
    $(foreach l,$(call test_libs,$(t)),$(call archive,$(l),cov))))

$(TESTS:%=build/%):
	$(CC) $(SAN_CFLAGS) $^ -o $@ $(call wraps,$(@F)) $(ldlibs-$(@F))

$(CORE_TESTS:%=build/cov/%):
	$(CC) $(COV_CFLAGS) $^ -o $@ $(call wraps,$(@F)) $(ldlibs-$(@F))

# test_wire_cap is test_wire with room for only 64 objects. Its own copy of
# the map is linked before libtam-wire.a, so the linker does not take that one.
WIRE_CAP = -DTAM_WIRE_MAP_MAX_TEST=64
build/san/tests/test_wire_cap.o: tests/test_wire.c build/.san-flags
	@mkdir -p $(@D)
	$(COMPILE_san) $(flags-tests/) $(WIRE_CAP) $(TO_OBJECT)

build/san/wire_map_cap.o: src/tam_wire_map.c build/.san-flags
	@mkdir -p $(@D)
	$(COMPILE_san) $(WIRE_CAP) $(TO_OBJECT)

# Example programs.
$(foreach e,$(EXAMPLES),$(eval build/examples/$(e): examples/$(e).c \
    $(foreach l,$(or $(example-libs-$(e)),core),$(call archive,$(l),obj))))
$(EXAMPLE_BINS):
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -D_FILE_OFFSET_BITS=64 $^ -o $@ $(example-ldlibs-$(@F))

# What the compiler recorded about headers in earlier builds.
-include $(wildcard build/*.d build/*/*.d build/*/*/*.d)

# ---------------------------------------------------------------------------
# Running the tests

TEST_BINS = $(addprefix build/,$(CORE_TESTS) $(MORE_TESTS))
RUN_BINS = $(LUA) tests/run-native.lua bins

_test: _test-c _test-lua

# test_tam_dbus needs a private bus, so it runs only in the "bus" check.
_test-c:
	+@$(RUN_STAGE) "Build C test binaries" $(SUBMAKE) $(TEST_BINS) build/examples/tui
	@$(RUN_EACH) "C, source and D-Bus tests" $(addprefix ./,$(filter-out build/test_tam_dbus,$(TEST_BINS))) \
		"$(MAKE) --no-print-directory check-man" "$(LUA) tests/tam_test/run.lua tests/test_framework.lua" \
		"$(LUA) tests/run-native.lua bus ./build/test_tam_portal ./build/test_tam_dbus" \
		$(foreach c,c17 c23,"env CC='$(CC)' $(LUA) tests/check-source.lua headers $(c) $(DBUS_CFLAGS) $(SESSION_CFLAGS)") \
		"$(LUA) tests/check-source.lua deps $(CORE_TESTS:%=build/%) build/examples/tui"

_test-lua:
	@$(RUN_STAGE) "Lua library tests" $(LUA) tests/tam_test/run.lua tests/test_lua_lib.lua

$(foreach g,$(GROUPS),$(eval test-$(g): $(addprefix build/,$(group-$(g)))))
$(GROUPS:%=test-%): test-%:
	$(RUN_BINS) $(addprefix build/,$(group-$*))
	$(test-also-$*)

# What some groups check after their programs have run.
test-also-keymap = $(LUA) tests/tam_test/run.lua tests/test_gen_compose.lua
test-also-actions = $(LUA) tests/check-source.lua deps build/test_actions
test-wire: check-wire-protocol

test-wire-protocol: build/test_wire_protocol check-wire-protocol
	$(RUN_BINS) $<

test-wire-interop:
	@if pkg-config --exists wayland-client wayland-server 2>/dev/null; then \
		$(MAKE) build/test_wire_interop && $(RUN_BINS) build/test_wire_interop; \
	else \
		echo "test-wire-interop: skipped (wayland-client/wayland-server not found via pkg-config)"; \
	fi

# $(1) is --check to compare the checked-in tables, or empty to write them.
define wire_tables
	sh ./tools/gen-wire-protocol $(1) -o src/tam_wire_protocol_gen.c \
		--header include/tam_wire_protocol.h protocols/wayland.xml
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

check-man: build/.version
	$(LUA) tests/check-source.lua man $(VERSION) $(MAN3_PAGES)

examples: $(EXAMPLE_BINS)

run-examples check-examples: examples
	$(RUN_BINS) $(EXAMPLE_BINS)

coverage:
	rm -rf build/cov
	$(SUBMAKE) $(CORE_TESTS:%=build/cov/%)
	$(RUN_BINS) $(CORE_TESTS:%=build/cov/%)
	$(LUA) tools/coverage-report.lua $(core_SRCS) $(render_SRCS)

# The suite in rootless containers of the other rootstocks.
PODMAN ?= podman
TAM_MOON_DIR ?= $(CURDIR)/../tam-moon
image-musl ?= libtam-musl:alpine-3.23
image-void-glibc ?= libtam-void:glibc
image-void-musl ?= libtam-void:musl
DISTROS = musl void-glibc void-musl

$(DISTROS:%=test-%): test-%:
	@command -v $(PODMAN) >/dev/null 2>&1 || { \
		echo "$@: $(PODMAN) not found; install extra/podman for rootless container builds" >&2; \
		exit 1; \
	}
	@if ! $(PODMAN) image exists $(image-$*) || [ ! -f build/.$*-image ] || \
	    [ tests/$*/Containerfile -nt build/.$*-image ]; then \
		mkdir -p build && $(PODMAN) build --build-context tam-moon="$(TAM_MOON_DIR)" -t $(image-$*) tests/$* && touch build/.$*-image; \
	fi
	$(PODMAN) run --rm -v "$(CURDIR):/src:ro" $(image-$*)

test-distros: test $(DISTROS:%=test-%)

# ---------------------------------------------------------------------------
# Installing

INSTALL_GOALS = $(LIBRARIES:%=install-%) install-man install-lua

# A sub-make cannot see what this make is already building, so under -j two
# of them rebuild the same archives at once. Use one only when "install" is
# the sole goal; otherwise keep every goal in this make.
ifeq ($(MAKECMDGOALS),install)
install:
	+@$(RUN_SESSION) "libtam: install" $(MAKE) --no-print-directory _install
else
install: $(INSTALL_GOALS)
endif

_install:
	+@$(RUN_STAGE) "Install every library, man pages and Lua modules" $(SUBMAKE) $(INSTALL_GOALS)

# A library is installed with the ones it needs, and always with the core.
$(foreach l,$(LIBRARIES),$(eval install-$(l): $(call archive,$(l),obj) \
    $(addprefix install-,$(filter-out $(l),core $($(l)_NEEDS)))))
install-vte: install-font
install-tui: install-keys

# The Requires line of a pkg-config file: "libtam = 1.2.3, dbus-1".
space = $(subst ,, )
requires = $(subst @, ,$(subst $(space),$(comma) ,$(strip \
    $(foreach n,$($(1)_NEEDS),$(call lib_name,$(n))@=@$(call version,$(n))) $($(1)_PC))))

# libtam 0.3.0 and earlier installed a shared libtam.so, and 0.42 a
# tam_vte_ttf.h. Remove them, so that nothing uses them by accident.
$(LIBRARIES:%=install-%): install-%:
	install -d $(INCLUDE_TO) $(LIB_TO) $(PC_TO)
	rm -f $(LIB_TO)/libtam.so $(INCLUDE_TO)/tam_vte_ttf.h
	install -m 644 $($*_HEADERS) $(INCLUDE_TO)/
	install -m 644 $(call archive,$*,obj) $(LIB_TO)/
	printf '%s\n' 'prefix=$(PREFIX)' 'includedir=$${prefix}/include' \
		'libdir=$${prefix}/lib' \
		'archives=$(foreach l,$* $($*_NEEDS),$${libdir}/$(call lib_name,$(l)).a)' \
		'' 'Name: $(call lib_name,$*)' 'Description: $($*_DESC)' \
		'Version: $(call version,$*)' \
		$(if $(call requires,$*),'Requires: $(call requires,$*)') \
		'Cflags: $(strip -I$${includedir} $($*_CFLAGS))' \
		'Libs: $(strip -L$${libdir} -l$(patsubst lib%,%,$(call lib_name,$*)) $($*_LIBS))' \
		> $(PC_TO)/$(call lib_name,$*).pc
	chmod 644 $(PC_TO)/$(call lib_name,$*).pc

install-keys:
	install -d $(KEYS_TO)
	install -m 644 src/tui/standard.keys $(KEYS_TO)/

install-man: build/.version
	install -d $(DESTDIR)$(MAN3DIR)
	install -m 644 $(MAN3_PAGES) $(DESTDIR)$(MAN3DIR)/

install-lua:
	install -d $(DESTDIR)$(LUADIR)/tam
	install -m 644 $(LUA_MODULES) $(DESTDIR)$(LUADIR)/tam/

_uninstall:
	+@$(RUN_STAGE) "Uninstall libtam" $(MAKE) --no-print-directory \
		$(LIBRARIES:%=uninstall-%) uninstall-man uninstall-lua

$(LIBRARIES:%=uninstall-%): uninstall-%:
	rm -f $(addprefix $(DESTDIR)$(PREFIX)/,$($*_HEADERS)) \
		$(LIB_TO)/$(call lib_name,$*).a $(PC_TO)/$(call lib_name,$*).pc
uninstall-tui: uninstall-keys

uninstall-keys:
	rm -f $(KEYS_TO)/standard.keys

uninstall-man:
	rm -f $(addprefix $(DESTDIR)$(MAN3DIR)/,$(notdir $(MAN3_PAGES)))

uninstall-lua:
	rm -f $(addprefix $(DESTDIR)$(LUADIR)/tam/,$(notdir $(LUA_MODULES)))
