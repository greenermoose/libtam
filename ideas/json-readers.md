# JSON readers: pdjson, jsmn, yajl, json.h, cJSON, yyjson, JSONTestSuite

pdjson (`57eb2c4`), jsmn (`25647e6`) and JSONTestSuite (`master`) read
from source on 2026-11-28; yajl, sheredom json.h, cJSON and yyjson from
their documentation. Added by the 2026-11-28 review of the W19 survey to
settle P06's open point (tokenizer, pull reader, or DOM).

## What it is

| Library | Licence | Shape | Note |
|---|---|---|---|
| pdjson | Unlicense | pull reader: `json_next()` returns the next event | one heap stack of nesting levels; optional cap |
| jsmn | MIT | tokenizer into a caller array of `{type, start, end, size}` | about 470 lines; no string decoding |
| yajl | ISC | push (SAX) callbacks, and a tree on top | mature, larger |
| sheredom json.h | Unlicense | single header, DOM in one allocation | many extension flags |
| cJSON | MIT | recursive descent into a heap DOM | very widely copied |
| yyjson | MIT | fast DOM, reader and writer | large; performance-first |
| JSONTestSuite | MIT | 318 conformance files | 95 `y_` (must accept), 188 `n_` (must reject), 35 `i_` (either) |

Who needs a JSON reader in Tamlinux today: tam-keys carries its own
251-line reader (`tam-keys/src/json.c`, including `tk_json_skip_value`),
tam-edit parses JSON5 key/value pairs (`tam-edit/src/config.c`),
Tamlinux menu configuration is JSONC (`extension.jsonc`), and the nine
`fred.*` apps read weather, tide and agent data.

## Ideas worth taking

- **A pull reader as the base API** (adopt, P06). pdjson's shape,
  `json_next()` / `json_get_string()` / `json_skip()` /
  `json_get_depth()`, lets a caller walk exactly the keys it wants and
  skip the rest, with memory proportional to the longest string, not the
  document. That is how tam-keys already uses its own reader
  (`tk_json_skip_value`). A DOM can be built on top later, in an arena,
  if callers show they want one.
- **Report numbers as text, not as `double`** (adopt, P06). pdjson's
  `json_get_number()` calls `strtod()` (`pdjson.c:904`), which loses
  64-bit integer precision and follows `LC_NUMERIC`. `tam_json` should
  hand back the validated number's bytes and let the caller use
  `tam_parse_i64` / `tam_parse_f64` (P04), which are exact and
  locale-independent.
- **A mandatory depth cap** (adopt, P06). pdjson's cap
  (`PDJSON_STACK_MAX`) is opt-in at compile time; without it the
  nesting stack grows without bound. `tam_json` takes the cap at open
  time, with a default of 64 and a hard ceiling. Track nesting in a
  bitset (one bit per level: object or array) so the cap costs 8 bytes,
  not a heap stack.
- **Line and byte position in errors** (adopt, P06). pdjson's
  `json_get_lineno()` / `json_get_position()` / `json_get_error()` map
  onto libtam's stack-allocated parser error struct (`tam_rec` style).
- **JSONTestSuite as the acceptance test** (adopt, P06). Every `y_` file
  must parse, every `n_` file must fail cleanly under ASan/UBSan, and each
  `i_` file gets a recorded decision. Copying the files into `tests/` is
  taking data: record it in `UPSTREAM.md` and `COPYRIGHT` (MIT).
- **An opt-in JSONC mode: `//` and `/* */` comments, trailing commas**
  (adopt, P06). Tamlinux already ships JSONC config files; sheredom
  json.h shows the extensions can be separate flags on a strict core.
  Strict JSON stays the default.

## Things to avoid

- **jsmn's model as the public API.** The caller must guess the token
  count up front (or re-parse on `JSMN_ERROR_NOMEM`), offsets are `int`
  (wrong past 2 GiB), strings are not unescaped, and without
  `JSMN_STRICT` it accepts bare words as primitives. Good for a 400-line
  embedded parser, wrong for a foundation library.
- **Recursive descent into a heap DOM (cJSON).** Recursion depth equals
  input nesting, which can overflow a 128 KiB musl thread stack on
  hostile input, and every value is a separate allocation.
- **Reading through `FILE *`.** pdjson's `json_open_stream()` ties the
  reader to stdio buffering; libtam reads whole bounded buffers with
  `tam_fs_read` / `tam_fd_read_all` first.
- **Performance-first designs (yyjson, simdjson).** Tamlinux documents
  are kilobytes; auditability beats throughput.
- **Full JSON5.** Single quotes, hex numbers and unquoted keys widen the
  grammar for little gain; JSONC covers the config files we have.

## Where to look

- `~/Code/pdjson/pdjson.h` (API), `pdjson.c` (`push`, `json_get_number`)
- `~/Code/jsmn/jsmn.h` (`jsmntok_t`, `JSMN_STRICT`)
- `~/Code/JSONTestSuite/test_parsing/`
- `tam-keys/src/json.c`, `tam-edit/src/config.c` (current readers)
- `libtam/include/tam.h` (`tam_str_cat_json*` writers)
