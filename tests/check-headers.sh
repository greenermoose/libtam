#!/bin/sh
# Every public header compiles on its own, with no feature macros from
# libtam: under strict C17 and C23 with POSIX, with GNU, under gnu17/gnu23,
# and under strict C17/C23 alone. tam_tty.h needs POSIX and says so.
# Arguments: extra compiler flags (include paths for D-Bus, DRM, systemd).
set -u
cc=${CC:-cc}
fail=0
pids=""
for path in include/*.h; do
	name=${path#include/}
	(
		sub_fail=0
		for mode in \
			"-std=c17 -D_POSIX_C_SOURCE=200809L" \
			"-std=c17 -D_GNU_SOURCE" \
			"-std=gnu17" \
			"-std=c17" \
			"-std=c23 -D_POSIX_C_SOURCE=200809L" \
			"-std=c23 -D_GNU_SOURCE" \
			"-std=gnu23" \
			"-std=c23"; do
			if [ "$name" = tam_tty.h ] && { [ "$mode" = "-std=c17" ] || [ "$mode" = "-std=c23" ]; }; then
				continue
			fi
			if ! printf '#include <%s>\n' "$name" |
				$cc $mode -Wall -Wextra -Wpedantic -Werror -Iinclude "$@" -fsyntax-only -x c -; then
				echo "check-headers: $name does not compile with $mode" >&2
				sub_fail=1
			fi
		done
		exit "$sub_fail"
	) &
	pids="$pids $!"
done
for pid in $pids; do
	wait "$pid" || fail=1
done
for std in -std=c17 -std=c23; do
	if ! printf '#include <tam_tty.h>\n' | $cc $std -Iinclude -fsyntax-only -x c - 2>&1 |
		grep -q 'needs POSIX.1-2008'; then
		echo "check-headers: tam_tty.h does not name its POSIX requirement under $std" >&2
		fail=1
	fi
	if printf '#include <tam_chk.h>\nsize_t f(int *p) { return TAM_ARRAY_LEN(p); }\n' |
		$cc $std -Wall -Wextra -Wpedantic -Werror -Iinclude -fsyntax-only -x c - 2>/dev/null; then
		echo "check-headers: TAM_ARRAY_LEN accepted a pointer under $std" >&2
		fail=1
	fi
done
[ "$fail" -eq 0 ] && echo "header checks passed (C17 + C23)"
exit "$fail"
