# milang-bits

Optional "batteries" libraries for the [milang](https://github.com/klarh/milang)
programming language. Each library lives in its own directory and is imported as a
regular `.mi` module.

See the [milang documentation](https://klarh.github.io/milang/html) for the
language reference.

## Usage

Import a library from your milang source file using a relative path:

```
math = import "../math/math.mi"

main world = world.io.println (toString (math.factorial 10))
```

Functions that moved out of the milang prelude live in its standard modules
and are imported by name, e.g. `{startsWith; endsWith} = import "std/string"`
or `{sort; nub} = import "std/list"`.

Libraries that use C FFI (array, binary, collections, curl, regex, sdl,
sqlite, zlib) require the corresponding system libraries to be installed.

## Libraries

### Data Structures

| Library | Description |
|---------|-------------|
| **[array](array/)** | Contiguous growable arrays backed by C malloc/realloc. O(1) index, amortised O(1) push. Provides `new`, `from_list`, `get`, `set`, `push_back`, `pop_back`, `arr_map`, `arr_filter`, `arr_fold`, `arr_enumerate`, `arr_zip`, `sort_mut`. |
| **[collections](collections/)** | C-backed HashMap (string→int, `hm_*`), Deque (ring buffer, `deque_*`), MinHeap (priority queue, `heap_*`), and IntSet (`iset_*`). Also [odeque](collections/odeque.mi): a purely functional Okasaki deque (`push_front`, `push_back`, `pop_front`, `pop_back`, `peek_front`, `reverse`, `from_list`, `to_list`). |
| **[map](map/)** | Persistent ordered maps (AVL trees) with O(log n) updates: `empty`, `insert`, `insertWith`, `lookup`, `findWithDefault`, `member`, `adjust`, `delete`, `minEntry`/`maxEntry`, `foldWithKey`, `toList`, `keys`, `values`, `fromList`, `mapValues`, `filterWithKey`, `union`, `unionWith`. Also [set](map/set.mi): ordered sets built on the same trees, with `union`, `intersection`, `difference`, `isSubset`. |
| **[graph](graph/)** | Directed graph with edge-list representation. Construction, neighbor queries, in/out degree, sources/sinks, edge filtering. |

### Text & Parsing

| Library | Description |
|---------|-------------|
| **[strings](strings/)** | Extended string utilities: case conversion (`camel_to_snake`, `snake_to_camel`, `capitalize`), char predicates (`is_alpha`, `is_digit`), `str_repeat`, `str_reverse`, `str_take`, `str_drop`, `center`, `chars`. Also [strbuf](strings/strbuf.mi): a StringBuilder (`empty`, `append`, `append_all`, `build`) with O(1) append. |
| **[fmt](fmt/)** | String formatting with `interpolate` (positional `{}`), `pad_left`/`pad_right`, `surround`, `join_with`. |
| **[parsec](parsec/)** | Parser combinator library. Core combinators (`char`, `string`, `one_of`, `none_of`, `digit`, `letter`), repetition (`many`, `many1`, `sep_by`), sequencing (`seq2`, `keep_left`, `keep_right`, `between`), alternation (`alt`, `choice`), transforms (`pmap`), and `run`. |
| **[json](json/)** | Full JSON: `parse` (Ok value / Err with the byte offset; escapes, surrogate pairs), `stringify`, `pretty`, `encode` (any milang value), and access/editing with `get`, `at`, `path`, `pointer` (RFC 6901), `keys`, `set`, `asStr`/`asNum`/`asBool`/`asList`. |
| **[csv](csv/)** | RFC 4180 CSV: quoted fields with embedded delimiters, newlines and `""` escapes, CRLF. `parse`, `parseWith` (any delimiter), `table`, `records` (header-keyed records), `column`, `format`, `formatRow`, `formatRecords`, `quoteField`. |
| **[regex](regex/)** | Regular expressions via PCRE2. `re_compile`, `re_test`, `re_match`, `re_find_all`, `re_capture`, `re_capture_all`, `re_replace`, `re_replace_all`, `re_split`, `re_escape`. |
| **[template](template/)** | Mustache templates: `{{name}}` (HTML-escaped), `{{{raw}}}`, sections over lists / Maybe / records, inverted sections, comments, partials (`renderWith`) with standalone-line handling. `render`, `compile`, `renderNodes`, `escapeHtml`. |
| **[markdown](markdown/)** | Markdown to HTML (CommonMark-style): headings, lists (nested, tight/loose), block quotes, fenced and indented code, GitHub tables, emphasis, links, images, autolinks. `toHtml`, and `toHtmlSafe` for untrusted text (escapes HTML, drops `javascript:` links). |

### Serialization & Binary

| Library | Description |
|---------|-------------|
| **[serialization](serialization/)** | Flat JSON serialization (`to_json`, `to_json_array`), CSV (`parse_csv`, `parse_csv_table`, `format_csv`, using the csv package), INI parsing (`parse_ini`). |
| **[zlib](zlib/)** | Compression via zlib: `compress`/`decompress`, `gzip`/`gunzip`, raw `deflateRaw`/`inflateRaw`, compression levels, `crc32`/`adler32` (with running `*Update` forms). Works on any bytes. |
| **[binary](binary/)** | Binary data read/write with explicit endianness. Byte buffers, `write_u8`/`u16`/`u32`/`u64`, `read_u8`/`u16`/`u32`/`u64`, hex conversion. |
| **[encoding](encoding/)** | Pure-milang hex (`hex`, `unhex`), base64 (`base64`, `base64url`, `unbase64`), percent / form encoding (`urlEncode`, `urlDecode`, `formEncode`, `formDecode`, `formQuery`) and UUIDs (`uuid4`, `uuidFormat`, `uuidParse`). |
| **[toml](toml/)** | TOML 1.0: `parse` (Ok table / Err with the line), `stringify`, typed values (`TStr`, `TInt`, `TFloat`, `TBool`, `TDate`, `TArr`, `TTable`) with `get`, `path`, `at`, `keys` and `asStr`/`asInt`/`asFloat`/`asBool`/`asList`. |
| **[msgpack](msgpack/)** | MessagePack in pure milang: `pack`, `unpack`, `unpackAll`, `encode` (any milang value), `show`, accessors; all formats including floats, bin and ext. |
| **[crypto](crypto/)** | Self-contained hashes (no OpenSSL): `sha256`, `sha1`, `md5` (and `*Hex`), `hmacSha256`/`hmacSha1`/`hmacMd5`, `pbkdf2Sha256`, constant-time `equal`. |

### I/O & System

| Library | Description |
|---------|-------------|
| **[fileio](fileio/)** | Convenience wrappers for `world.fs`: `read_file`, `write_file`, `append_file`, `read_lines`, `write_lines`, `exists`. |
| **[fileio/stream](fileio/stream.mi)** | Streaming file handles: `open`/`openRead`/`openWrite`/`openAppend`, `withFile`, `readLine`, `read`, lazy `lines`/`chunks`, `foldLines`, `write`, `writeLine`, `seek`/`tell`, `tempFile`, `atomicWrite`. |
| **[path](path/)** | Pure path manipulation: `basename`, `dirname`, `extension`, `stem`, `join_path`, `is_absolute`, `normalize`. |
| **[os](os/)** | Capability-scoped OS helpers: environment (`getEnvOr`, `envInt`, `envFlag`, `expandVars`), directory trees (`walk`, `findFiles`, `isDir`, `isFile`, `fileSize`, `copyFile`, `removeTree`, `tempDir`) and processes (`exec`, `execLines`, `which`). |
| **[logging](logging/)** | Leveled, structured logging to any sink (`stderr`, `stdout`, `file`, or a function): `debug`/`info`/`warn`/`error` and `*With` key-value fields, `named` loggers, `withFields`, timestamps (`withClock`), JSON-lines output (`json`). |
| **[datetime](datetime/)** | Calendar dates and times (UTC): `fromUnix`/`toUnix`, `now`, `addDays`/`addMonths`/..., `diffDays`, `weekday`, `dayOfYear`, strftime-style `format`, `toIso`, and `parseIso` (with offsets and fractional seconds). |
| **[curl](curl/)** | HTTP(S) and other URL transfers via libcurl: `get`, `post`, `put`, `delete`, `send` for custom requests; responses carry `status`, `headers`, `body`, `url`. Also `header`, `escape`/`unescape`, `query`, `fileUrl`. |
| **[net](net/)** | TCP sockets (`connect`, `listen`, `accept`, `send`, `recv`, `recvLine`, `recvUntil`, `recvAll`, timeouts) and a small HTTP/1.1 server (`serve`, `serveN`, request parsing with headers and query, `text`/`html`/`json` responses). |
| **[sqlite](sqlite/)** | SQLite databases via libsqlite3: `open`, `exec`, `run` and `query` with `?` parameters (typed `Sql` values, including blobs), `records`, `transaction`, `lastInsertRowid`. |
| **[argparse](argparse/)** | Command-line argument parsing. Declarative specs with `flag` and `opt`; `parse` / `parse_world` return `ParseOk options args` or `ParseErr message`; `help_text` generates `--help` output. |

### Numeric & Query

| Library | Description |
|---------|-------------|
| **[math](math/)** | Numeric utilities: `abs`, `sign`, `clamp`, `min`/`max`, `factorial`, `pow`, `is_even`/`is_odd`, `min_list`/`max_list`. (Floating-point functions such as `sqrt`, `sin` and `log` are in milang's `std/math`.) |
| **[vector](vector/)** | 2D and 3D vectors as `(x = …; y = …)` / `(x = …; y = …; z = …)` records (`add2`, `dot3`, `cross`, `length`, `normalize`, `rotate`, `rotateAxis`, `lerp2`, `project2`, `reflect3`, ...) and n-dimensional list vectors (`add`, `dot`, `norm`, `cosine`, `centroid`). |
| **[random](random/)** | A pure, splittable pseudo-random generator (mulberry32): `seed`, `fromWorld`, `next`, `int`, `float`, `floatIn`, `bool`, `chance`, `split`, `replicate`, `ints`, `pick`, `shuffle`, `sample`, `weighted`. Each returns `(val = …; rng = …)`. |
| **[query](query/)** | LINQ-style collection query DSL: `where_`, `select`, `order_by`, `group_by`, `limit`, `offset`, `distinct`, `count`, `sum_of`, `avg_of`, `min_of`, `max_of`. |
| **[iter](iter/)** | List combinators beyond the prelude: `takeWhile`, `dropWhile`, `find`, `findIndex`, `partition`, `intersperse`, `zip_with`, `chunks`, `windows`, `span`, `uniq`. |
| **[iter/lazy](iter/lazy.mi)** | Lazy (possibly infinite) iterators: `range`, `from`, `iterate`, `repeat`, `cycle`, `unfold`, `map`, `filter`, `take`, `drop`, `zip`, `enumerate`, `scan`, `chunk`, `window`, `flatMap`, `fold`, `toList`, `find`, ... |
| **[ndarray](ndarray/)** | N-dimensional float arrays in C (NumPy-like): `zeros`/`ones`/`arange`/`linspace`/`eye`/`matrix`, broadcasting arithmetic and comparisons, elementwise math, reductions (all or along an axis), `reshape`, `transpose`, `slice'`, `concatAlong`, `matmul`, `dot`, `det`, `inv`, `solve`. |
| **[dataframe](dataframe/)** | Tables of named columns (pandas-like): `fromCsv` (typed columns), `fromRecords`, `select`, `filter`, `withColumn`, `sortBy`, `groupBy` with aggregates, `innerJoin`/`leftJoin`, `valueCounts`, `describe`, `show`, `toCsv`. |

### Composition & State

| Library | Description |
|---------|-------------|
| **[lens](lens/)** | Functional optics for nested record access. `field`, `compose`, `view`, `set`, `over`, `path_lens`, `first_lens`, `last_lens`. |
| **[state](state/)** | State machine DSL. Define states/events/transitions, `step` to advance, `valid_events` to query. Pure (`:~ []`). |

### Graphics

| Library | Description |
|---------|-------------|
| **[sdl](sdl/)** | SDL2 graphics bindings via FFI. Window management, 2D rendering (rects, lines, points), text rendering (SDL2_ttf), event handling, render-to-texture canvas. Includes [bouncing ball](sdl/examples/bouncing_ball.mi) and [drawing canvas](sdl/examples/canvas.mi) examples. |

### Testing & Output

| Library | Description |
|---------|-------------|
| **[testing](testing/)** | Lightweight test assertions: `eq`, `neq`, `ok`, `not_ok`, `gt`/`lt`, `str_contains`, `str_starts`, `has_length`; `fmt` labels a result. Returns PASS/FAIL strings. Also [hypothesis](testing/hypothesis.mi): property-based testing with generators (`gen_int`, `gen_string`, `gen_list`, `gen_pair`), shrinking, and `check` / `check_with`. |
| **[color](color/)** | ANSI terminal colors and styling: `bold`, `italic`, `underline`, 16 colors (`red`, `bg_blue`, ...), 256-color `fg256`/`bg256`, and RGB `fg_rgb`/`bg_rgb`. `strip` to remove escape codes. |

## System Requirements

- [milang](https://github.com/klarh/milang) compiler
- GCC or Clang (milang compiles to C)
- For **sdl**: `libsdl2-dev`, `libsdl2-ttf-dev`
- For **regex**: `libpcre2-dev`
- For **sqlite**, **zlib**, **curl**: `libsqlite3-dev`, `zlib1g-dev`, `libcurl4-openssl-dev` (Debian names; `sqlite`, `zlib`, `curl` on Arch)

## Running Tests

Each library has tests in its `tests/` directory. Tests print `PASS:` / `FAIL:`
lines:

```sh
milang run array/tests/test_array.mi
```

Run the whole suite in parallel with `milang test` (SDL tests need a
display, so leave them out unless you have one):

```sh
milang test --exclude sdl                # compiled
milang test --exclude sdl --interpret
```

`tests/run.py -m path/to/milang` does the same for older milang versions
(it skips SDL by default, and also runs the files in `bugs/`).

## License

MIT — see [LICENSE](LICENSE).
