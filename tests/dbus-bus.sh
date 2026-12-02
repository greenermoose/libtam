#!/bin/sh
# Keep the daemon PID so the client can exercise a transport loss.
set -eu
bin=$1
state=$(mktemp -d)
daemon=
cleanup() {
    if [ -n "$daemon" ]; then
        kill "$daemon" 2>/dev/null || :
        wait "$daemon" 2>/dev/null || :
    fi
    rm -f "$state/address"
    rmdir "$state"
}
trap cleanup EXIT
: > "$state/address"
dbus-daemon --session --nofork --address="unix:tmpdir=$state" --print-address=1 > "$state/address" &
daemon=$!
line=
for attempt in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do
    if IFS= read -r line < "$state/address" && [ -n "$line" ]; then
        break
    fi
    kill -0 "$daemon"
    sleep .05
done
test -n "$line"
DBUS_SESSION_BUS_ADDRESS=$line TAM_TEST_DBUS_PID=$daemon "$bin"
wait "$daemon" || :
daemon=
