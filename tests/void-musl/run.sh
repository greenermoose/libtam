#!/bin/sh
set -eu

work=/tmp/libtam-void-musl
rm -rf "$work"
mkdir -p "$work"

tar -C /src --exclude='./build' --exclude='./.git' -cf - . | tar -C "$work" -xf -
cd "$work"

san_flags=""
if printf 'int main(void){return 0;}\n' |
	cc -fsanitize=undefined -fno-omit-frame-pointer -x c - -o /tmp/san-probe 2>/dev/null; then
	san_flags="-fsanitize=undefined -fno-omit-frame-pointer"
	rm -f /tmp/san-probe
fi

jobs=$(nproc 2>/dev/null || echo 1)
musl_ver=$(xbps-query -p pkgver musl 2>/dev/null || echo musl)
echo "void-musl-test: $(cc --version | head -n 1), ${musl_ver}, jobs=${jobs}, SAN_FLAGS='${san_flags}'"
make -j"$jobs" all test SAN_FLAGS="$san_flags"
