#!/bin/sh
# Run the libtam-portal bus tests on a private session bus. The test binary
# takes the portal's bus name, so it never runs on the desktop's own bus.
bin=${1:?usage: portal-bus.sh test-binary}
if ! command -v dbus-run-session >/dev/null 2>&1; then
	echo "  [SKIP] test_portal_bus: dbus-run-session is not installed"
	exit 0
fi
exec dbus-run-session -- env TAM_PORTAL_TEST_BUS=private "$bin" --bus
