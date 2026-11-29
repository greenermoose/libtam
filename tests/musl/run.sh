#!/bin/sh
set -eu

work=/tmp/libtam-musl
rm -rf "$work"
mkdir -p "$work"

# Copy the read-only source tree into a scratch directory, omitting any host
# build/ outputs or .git metadata so the host checkout is never written to.
tar -C /src --exclude='./build' --exclude='./.git' -cf - . | tar -C "$work" -xf -

cd "$work"

# Alpine GCC on musl supports UBSan (-fsanitize=undefined) when libubsan is
# present, while ASan on musl is unsupported. Detect UBSan availability once
# so the container runs with the strongest sanitizer Alpine provides.
san_flags=""
if printf 'int main(void){return 0;}\n' |
	cc -fsanitize=undefined -fno-omit-frame-pointer -x c - -o /tmp/ubsan-probe 2>/dev/null; then
	san_flags="-fsanitize=undefined -fno-omit-frame-pointer"
	rm -f /tmp/ubsan-probe
fi

jobs=$(nproc 2>/dev/null || echo 1)
echo "musl-test: $(cat /etc/alpine-release), $(cc --version | head -n 1), jobs=${jobs}, SAN_FLAGS='${san_flags}'"
make -j"$jobs" all test SAN_FLAGS="$san_flags"
