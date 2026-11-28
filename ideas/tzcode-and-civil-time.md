# IANA tzcode and civil-date algorithms

The IANA time zone reference code (`~/Code/tz`, `7ae1247`,
`localtime.c`) read from source on 2026-11-28; Howard Hinnant's
"chrono-Compatible Low-Level Date Algorithms" (public-domain algorithms
paper) from its documentation; the POSIX.1-2024 `timegm` status checked
at pubs.opengroup.org. Added by the 2026-11-28 review of the W19 survey
for P06's `tam_time`.

## What it is

- **tzcode:** C, public domain. The reference implementation of
  `localtime`, `mktime`, `strftime` and `zic`, maintained with the tz
  database. glibc and musl each carry their own implementation that reads
  the same compiled zone files in `/usr/share/zoneinfo`.
- **Hinnant's algorithms:** `days_from_civil`, `civil_from_days` and
  `weekday_from_days`: branch-light integer formulas that convert between
  a (year, month, day) date and a day count, exact over a very large
  range, with no tables and no time zone.

## Ideas worth taking

- **Integer civil math with no time zone** (adopt, P06). Calendar grids,
  leap years, day differences and weekdays (fred.clock's month grid,
  tam-atom's calendar widget, fred.tides' day boundaries) need only
  `days_from_civil` / `civil_from_days` on `int64_t`. No `struct tm`, no
  `mktime`, no `TZ`, so the result is identical on glibc and musl.
- **Explicit time-zone objects** (consider, after P06). tzcode's
  `tzalloc()` / `localtime_rz()` / `mktime_z()` (NetBSD style) convert
  in a named zone without touching the global `TZ`. Neither glibc nor
  musl provides them. Only if a `fred.*` app needs several zones at once
  (world clocks, tide stations in another zone) would libtam read TZif
  files itself; until then, local time means the process's zone, through
  `localtime_r` and `mktime`.
- **Strict RFC 3339 / ISO 8601 subset, parsed by hand** (adopt, P06).
  Accept `YYYY-MM-DDTHH:MM:SS[.frac](Z|+HH:MM)`, the profile that
  weather and tide APIs emit, with exact field ranges, using
  `tam_parse_*`-style digit scanning.

## Things to avoid

- **`strptime`.** It is POSIX, but glibc and musl differ in which
  conversions they accept and how (musl added the POSIX.1-2024
  conversions only in 1.2.6), `%z` handling varies, and it follows the
  locale for names. It is the wrong tool for machine formats.
- **`timegm` as a portability assumption.** Both glibc and musl have it,
  and C23 standardized it, but POSIX.1-2024 does not include it
  (pubs.opengroup.org has no `timegm` page). With
  `days_from_civil`, libtam computes UTC seconds itself and needs no
  `timegm`.
- **`setenv("TZ", ...)` + `tzset()` to switch zones.** Process-global,
  not thread-safe, and surprising to every other part of the program.
- **Modelling leap seconds.** POSIX time ignores them; so does libtam.

## Where to look

- `~/Code/tz/localtime.c` (`tzalloc`, `localtime_rz`, `mktime_z`,
  `timegm`), `~/Code/tz/theory.html`
- Hinnant, "chrono-Compatible Low-Level Date Algorithms"
  (howardhinnant.github.io/date_algorithms.html)
- `libtam/include/tam_io.h` (`tam_monotonic_ms`, the existing clock)
