#!/bin/sh
# Core libtam.a (and libtam-render.a) promise: a binary built on them needs
# only the C library at run time. Sanitizer builds also link the sanitizer
# runtimes (libasan, libubsan) and libgcc_s; those are allowed, nothing else is.
#
#   tests/deps.sh BINARY [BINARY ...]
set -u
if [ "$#" -lt 1 ]; then
	echo "usage: tests/deps.sh BINARY [BINARY ...]" >&2
	exit 2
fi
if ! command -v readelf >/dev/null 2>&1; then
	echo "deps: FAILED: readelf is required" >&2
	exit 1
fi
fail=0
for bin in "$@"; do
	needed=$(readelf -d "$bin" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' | sort | tr '\n' ' ')
	extra=$(printf '%s\n' $needed | grep -v -E '^(libc\.so(\.[0-9]+)?|libc\.musl-[^.]+\.so\.[0-9]+|ld-linux.*|ld-musl-.*|libasan\.so\.[0-9]+|libubsan\.so\.[0-9]+|libgcc_s\.so\.[0-9]+)$' || true)
	if [ -n "$extra" ]; then
		echo "deps: FAILED: $bin needs $needed (unexpected: $extra)" >&2
		fail=1
	else
		echo "deps: $(basename "$bin") needs only: $needed: ok"
	fi
done
exit "$fail"
