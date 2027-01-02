# milang-bits

Optional "batteries" libraries for the [milang](https://github.com/klarh/milang)
programming language. Each library lives in its own directory and is imported as a
regular `.mi` module.

See the [milang documentation](https://klarh.github.io/milang/html) for the
language reference.

## Usage

Import a library from your milang source file using a relative path:

```
ini = import "../ini/ini.mi"

main world = world.io.println (ini.parse "name = milang").name
```

Functions that moved out of the milang prelude live in its standard modules
and are imported by name, e.g. `{startsWith; endsWith} = import "std/string"`
or `{sort; nub} = import "std/list"`.

Names are camelCase throughout.

Libraries that use C FFI (array, binary, collections, curl, regex, sdl,
sqlite, zlib) require the corresponding system libraries to be installed.

Libraries for particular platforms live in their own repositories:

- [milang-bits-web](https://github.com/klarh/milang-bits-web): for programs
  compiled for the web (`--target web`): DOM events, page updates that keep
  focus, and page architectures (loom, knot, mailbox).
- [milang-gpu](https://github.com/klarh/milang-gpu): ordinary milang
  functions run on an NVIDIA GPU, as fused lazy arrays, reductions and
  tensor-core matrix products.

## Libraries

### Data Structures

| Library | Description |
|---------|-------------|
| **[array](array/)** | Contiguous growable arrays backed by C malloc/realloc. O(1) index, amortised O(1) push. Provides `new`, `fromList`, `get`, `set`, `pushBack`, `popBack`, `arrMap`, `arrFilter`, `arrFold`, `arrEnumerate`, `arrZip`, `sortMut`. |
| **[collections](collections/)** | C-backed HashMap (string→int, `hm*`), Deque (ring buffer, `deque*`), MinHeap (priority queue, `heap*`), and IntSet (`iset*`). Also [odeque](collections/odeque.mi): a purely functional Okasaki deque (`pushFront`, `pushBack`, `popFront`, `popBack`, `peekFront`, `reverse`, `fromList`, `toList`). |
| **[map](map/)** | Persistent ordered maps (AVL trees) with O(log n) updates: `empty`, `insert`, `insertWith`, `lookup`, `findWithDefault`, `member`, `adjust`, `delete`, `minEntry`/`maxEntry`, `foldWithKey`, `toList`, `keys`, `values`, `fromList`, `mapValues`, `filterWithKey`, `union`, `unionWith`. Also [set](map/set.mi): ordered sets built on the same trees, with `union`, `intersection`, `difference`, `isSubset`. |
| **[graph](graph/)** | Directed graph with edge-list representation. Construction, neighbor queries, in/out degree, sources/sinks, edge filtering. |

### Text & Parsing

| Library | Description |
|---------|-------------|
| **[fmt](fmt/)** | String formatting with `interpolate` (positional `{}`), `padLeft`/`padRight`, `surround`, `joinWith`. |
| **[parsec](parsec/)** | Parser combinator library. Core combinators (`char`, `string`, `oneOf`, `noneOf`, `digit`, `letter`), repetition (`many`, `many1`, `sepBy`), sequencing (`seq2`, `keepLeft`, `keepRight`, `between`), alternation (`alt`, `choice`), transforms (`pmap`), and `run`. |
| **[html](html/)** | HTML as values: `el`, `text` (escaped), `raw`, `attr`, `flag`, `on` (a `data-on-EVENT` attribute, for [milang-bits-web](https://github.com/klarh/milang-bits-web)'s events), `render`, `renderAll`, `escape`. Works natively as on the web. |
| **[json](json/)** | Full JSON: `parse` (Ok value / Err with the byte offset; escapes, surrogate pairs), `stringify`, `pretty`, `encode` (any milang value), and access/editing with `get`, `at`, `path`, `pointer` (RFC 6901), `keys`, `set`, `asStr`/`asNum`/`asBool`/`asList`. |
| **[builder](builder/)** | Build a string (or binary data) piece by piece in linear time: `new`, `from`, `add`, `addAll`, `addLine`, `addByte`, `addBytes`, `size`, `toString`. |
| **[strings](strings/)** | String helpers beyond the builtins and `std/string`: `repeat`, `padLeft`/`padRight`/`center`, `occurrences`, `isBlank`, `capitalize`, `titleCase`, `snakeToCamel`/`camelToSnake`, and ASCII classes `isDigit`, `isAlpha`, `isAlnum`, `isUpper`, `isLower`, `isSpace`. |
| **[csv](csv/)** | RFC 4180 CSV: quoted fields with embedded delimiters, newlines and `""` escapes, CRLF. `parse`, `parseWith` (any delimiter), `table`, `records` (header-keyed records), `column`, `format`, `formatRow`, `formatRecords`, `quoteField`. |
| **[ini](ini/)** | INI / config files: `parse` gives a record of the keys, with a nested record per `[section]`; `#` and `;` comments. |
| **[regex](regex/)** | Regular expressions via PCRE2. `reCompile`, `reTest`, `reMatch`, `reFindAll`, `reCapture`, `reCaptureAll`, `reReplace`, `reReplaceAll`, `reSplit`, `reEscape`. |
| **[template](template/)** | Mustache templates: `{{name}}` (HTML-escaped), `{{{raw}}}`, sections over lists / Maybe / records, inverted sections, comments, partials (`renderWith`) with standalone-line handling. `render`, `compile`, `renderNodes`, `escapeHtml`. |
| **[markdown](markdown/)** | Markdown to HTML (CommonMark-style): headings, lists (nested, tight/loose), block quotes, fenced and indented code, GitHub tables, emphasis, links, images, autolinks. `toHtml`, and `toHtmlSafe` for untrusted text (escapes HTML, drops `javascript:` links). |

### Serialization & Binary

| Library | Description |
|---------|-------------|
| **[zlib](zlib/)** | Compression via zlib: `compress`/`decompress`, `gzip`/`gunzip`, raw `deflateRaw`/`inflateRaw`, compression levels, `crc32`/`adler32` (with running `*Update` forms). Works on any bytes. |
| **[binary](binary/)** | Binary data read/write with explicit endianness. Byte buffers, `writeU8`/`u16`/`u32`/`u64`, `readU8`/`u16`/`u32`/`u64`, hex conversion. |
| **[encoding](encoding/)** | Pure-milang hex (`hex`, `unhex`), base64 (`base64`, `base64url`, `unbase64`), percent / form encoding (`urlEncode`, `urlDecode`, `formEncode`, `formDecode`, `formQuery`) and UUIDs (`uuid4`, `uuidFormat`, `uuidParse`). |
| **[toml](toml/)** | TOML 1.0: `parse` (Ok table / Err with the line), `stringify`, typed values (`TStr`, `TInt`, `TFloat`, `TBool`, `TDate`, `TArr`, `TTable`) with `get`, `path`, `at`, `keys` and `asStr`/`asInt`/`asFloat`/`asBool`/`asList`. |
| **[msgpack](msgpack/)** | MessagePack in pure milang: `pack`, `unpack`, `unpackAll`, `encode` (any milang value), `show`, accessors; all formats including floats, bin and ext. `save` and `load`: any value (but functions) to bytes and back whole, tagged records included, made again with the unions `load` is given; `fromMsg` for a Msg from elsewhere. |
| **[literal](literal/)** | Milang values as milang source and back: `show` writes the expression that makes a value (`Circle (r = 1.5)`, records, tuples, lists, any bytes), `module` a file a program can `import`, and `read` reads the text back, making tagged records with the unions it is given (as msgpack's `load`). |
| **[crypto](crypto/)** | Self-contained hashes (no OpenSSL): `sha256`, `sha1`, `md5` (and `*Hex`), `hmacSha256`/`hmacSha1`/`hmacMd5`, `pbkdf2Sha256`, constant-time `equal`. |

### I/O & System

| Library | Description |
|---------|-------------|
| **[fileio](fileio/)** | Files whole, through `world.fs` (`readFile`, `readFileMaybe`, `writeFile`, `appendFile`, `readLines`, `writeLines`, `exists`, `removeFile`), or as streaming handles: `open`/`openRead`/`openWrite`/`openAppend`, `withFile`, `readLine`, `read`, lazy `lines`/`chunks`, `foldLines`, `write`, `writeLine`, `seek`/`tell`, `tempFile`, `atomicWrite`. |
| **[path](path/)** | Pure path manipulation: `basename`, `dirname`, `extension`, `stem`, `joinPath`, `isAbsolute`, `normalize`. |
| **[os](os/)** | Capability-scoped OS helpers: environment (`getEnvOr`, `envInt`, `envFlag`, `expandVars`), directory trees (`walk`, `findFiles`, `isDir`, `isFile`, `fileSize`, `copyFile`, `removeTree`, `tempDir`) and processes (`exec`, `execLines`, `which`). |
| **[logging](logging/)** | Leveled, structured logging to any sink (`stderr`, `stdout`, `file`, or a function): `debug`/`info`/`warn`/`error` and `*With` key-value fields, `named` loggers, `withFields`, timestamps (`withClock`), JSON-lines output (`json`). |
| **[datetime](datetime/)** | Calendar dates and times (UTC): `fromUnix`/`toUnix`, `now`, `addDays`/`addMonths`/..., `diffDays`, `weekday`, `dayOfYear`, strftime-style `format`, `toIso`, and `parseIso` (with offsets and fractional seconds). |
| **[docsite](docsite/)** | A static documentation site from `milang doc --json`: a page for each module with its docstrings, links made from the names they mention, an index, and a search over names, docstrings and comments. `docsite/site.sh OUT [SOURCE]` builds this repository's; the Pages workflow publishes it for each version tag. Needs milang 0.13.0 or newer. |
| **[curl](curl/)** | HTTP(S) and other URL transfers via libcurl: `get`, `post`, `put`, `delete`, `send` for custom requests; responses carry `status`, `headers`, `body`, `url`. Also `header`, `escape`/`unescape`, `query`, `fileUrl`. |
| **[net](net/)** | TCP sockets (`connect`, `listen`, `accept`, `send`, `recv`, `recvLine`, `recvUntil`, `recvAll`, timeouts) and a small HTTP/1.1 server (`serve`, `serveN`, request parsing with headers and query, `text`/`html`/`json` responses). |
| **[sqlite](sqlite/)** | SQLite databases via libsqlite3: `open`, `exec`, `run` and `query` with `?` parameters (typed `Sql` values, including blobs), `records`, `transaction`, `lastInsertRowid`. |
| **[argparse](argparse/)** | Command-line argument parsing. Declarative specs with `flag` and `opt`; `parse` / `parseWorld` return `ParseOk options args` or `ParseErr message`; `helpText` generates `--help` output. |

### Numeric & Query

| Library | Description |
|---------|-------------|
| **[math](math/)** | Integer helpers: `clamp`, `sign`, `isEven`, `isOdd`, `factorial`, `gcd`, `lcm`. (Floating-point functions such as `sqrt`, `sin` and `log` are in milang's `std/math`.) |
| **[vector](vector/)** | 2D and 3D vectors as `(x = …; y = …)` / `(x = …; y = …; z = …)` records (`add2`, `dot3`, `cross`, `length`, `normalize`, `rotate`, `rotateAxis`, `lerp2`, `project2`, `reflect3`, ...). For n-dimensional vectors and matrices see ndarray. |
| **[random](random/)** | A pure, splittable pseudo-random generator (mulberry32): `seed`, `fromWorld`, `next`, `int`, `float`, `floatIn`, `bool`, `chance`, `split`, `replicate`, `ints`, `pick`, `shuffle`, `sample`, `weighted`. Each returns `(val = …; rng = …)`. |
| **[parallel](parallel/)** | List operations spread over threads with `par`: `map`, `reduce`, `mapReduce`, `sort`, `sortBy` (and `mapN`/`reduceN` with an explicit piece size). Same results as the sequential versions; the functions given must be pure. |
| **[lists](lists/)** | List helpers beyond the prelude and `std/list`: `find`, `findIndex`, `takeWhile`, `dropWhile`, `span` (a tuple), `intersperse`, `zipWith`, `count`, `sumBy`, `chunks`, `windows`, `dedup`. |
| **[function](function/)** | Small combinators: `id`, `const`, `flip`, `on` (compare by a projection), `curry`/`uncurry` over tuples. |
| **[result](result/)** | Working with `Result` values: `andThen`, `map`, `mapErr`, `withDefault`, `orElse`, `collect`, `partition`, `isOk`/`isErr`, `fromMaybe`, `toMaybe`. |
| **[monad](monad/)** | Do-notation blocks built with quote/splice: `monad (bind = …; return = …)` makes a block processor; `maybe` is the `Maybe` monad. |
| **[iter](iter/)** | Lazy (possibly infinite) iterators: `range`, `from`, `iterate`, `repeat`, `cycle`, `unfold`, `map`, `filter`, `take`, `drop`, `zip`, `enumerate`, `scan`, `chunk`, `window`, `flatMap`, `fold`, `toList`, `find`, ... |
| **[packed](packed/)** | Arrays of numbers packed in bytes (a string): `of fmt xs` (`f32s`, `i32s`, `u8s`, ...), `count`, `at`, `toList`, `sub`, `append`, `fromBytes`; and records packed as structs, `layout "wgsl"` / `"c"` / `"packed"` of `field name fmt n`, `structs` and `fromStructs`, for GPU buffers, binary files and other programs. Pure milang over the `pack` builtins: needs milang 0.7.0 or newer. |
| **[ndarray](ndarray/)** | N-dimensional float arrays in C (NumPy-like): `zeros`/`ones`/`arange`/`linspace`/`eye`/`matrix`, broadcasting arithmetic and comparisons, elementwise math, reductions (all or along an axis), `reshape`, `transpose`, `slice'`, `concatAlong`, `matmul`, `dot`, `det`, `inv`, `solve`. |
| **[dataframe](dataframe/)** | Tables of named columns (pandas-like): `fromCsv` (typed columns), `fromRecords`, `select`, `filter`, `withColumn`, `sortBy`, `groupBy` with aggregates, `innerJoin`/`leftJoin`, `valueCounts`, `describe`, `show`, `toCsv`. |

### Composition & State

| Library | Description |
|---------|-------------|
| **[lens](lens/)** | Functional optics for nested record access. `field`, `compose`, `view`, `set`, `over`, `pathLens`, `firstLens`, `lastLens`. |
| **[state](state/)** | State machine DSL. Define states/events/transitions, `step` to advance, `validEvents` to query. Pure (`:~ []`). |

### Graphics

| Library | Description |
|---------|-------------|
| **[sdl](sdl/)** | SDL2 graphics bindings via FFI. Window management, 2D rendering (rects, lines, points), text rendering (SDL2_ttf), event handling, render-to-texture canvas. Includes [bouncing ball](sdl/examples/bouncing_ball.mi) and [drawing canvas](sdl/examples/canvas.mi) examples. |
| **[shader](shader/)** | Milang functions as GPU shader code, GLSL (ES 3.00 and desktop) and WGSL: `compile name params f` gives a function of parameters of those types (`f32`, `i32`, `bool`, `vec n`, `mat n`, `struct`) computing `f`, read after partial evaluation (`reflect`). Numbers, vectors (records `x y z` or `r g b`, so the vector package's), matrices (records of columns `c0 c1 ..`), structs, lets, ifs and matches, helpers (inlined), std/math and tail-recursive loops; values from outside become uniforms (`compileWith (prefix = ..)` keeps two stages' apart). A `buffers` parameter is what a compute kernel reads: `b.pos j`. [ops](shader/ops.mi) gives `+ - * /` of vectors and matrices, computed on the CPU and the GPU's own in shader code. Pure milang: the graphics library declares the uniforms and draws (scene3d does). Needs milang 0.6.2 or newer (0.6.4 compiles it much faster). |
| **[kernels](kernels/)** | Milang functions as compiled kernels, in modules importable on their own (`kernels/cpu`, `kernels/lazy`). **[cpu](kernels/cpu/)**: Milang functions compiled to C++ and run on the CPU without boxed values or allocation, through shader's front end: `kernel name params f` (element i of a range, over packed buffers), `reduce name params f combine identity` (those combined into one), `compile` (a function of numbers), each imported by the program (`import' name k.options`) and run by `launch k m n args`. Backends `serial` and `openmp` (`kernelWith (backend = ..)`), each two primitives, `parallel_for` and `parallel_reduce`, in [prelude.hpp](cpu/prelude.hpp); `bundle` imports many kernels at once; a buffer field's `edge` (`zero`, `clamp`, `wrap`) says how it reads outside its elements. Needs milang 0.12.0 or newer (import''s `source`, computed imports). `scan`/`scanWith` give all n running combinations (a prefix sum; `exclusive = True`). **[lazy](kernels/lazy/)**: Arrays described, not computed, until they are run: `input`, `generate`, `map`, `zipWith`, `imap`, `backpermute`, `shift`, `stencil`, and `fold`/`sum` and `scan` of them, fused into one cpu kernel per result, with no arrays in between; `compute name a` makes a a stage of its own, computed once. `bundle name (a = ..; b = ..)` compiles them all for one `import'`, and `run` runs one. Inputs read outside their elements give zeros, or the nearest or wrapped element (`inputWith (edge = ..)`). Needs milang 0.12.0 or newer. |
| **[scene3d-core](scene3d-core/)** | 3D scenes as values, and the messages that draw them through `world.page`: meshes (`box`, `sphere`, `torus`, `grid` (a height field), `meshOf`) sent once, then frames of a camera, a light, fog and items (a mesh placed, turned, scaled and colored). Items can be placed per vertex (`vertex`) and `shaded` per pixel by milang functions run on the GPU (through shader); buffers kept on the GPU are computed by milang kernels (`kernel`, `buffer`, `run`, `read`), and an item can be drawn once for each element of one (`instances`). Drawn by scene3d-native in a window, or by [milang-bits-web](https://github.com/klarh/milang-bits-web)'s scene3d-web on a page: the same program draws with either. Needs milang 0.7.1 or newer. |
| **[scene3d-native](scene3d-native/)** | scene3d's scenes in windows of their own, with wgpu-native (Vulkan, Metal or DX12): `world w` is `w` with its page a renderer process (C, built with `make -C scene3d-native WGPU=...`: needs [wgpu-native](https://github.com/gfx-rs/wgpu-native/releases) and GLFW), started with `w.process`; frames, pointer and key messages come back as a page's do, so loom programs run unchanged. Re-exports scene3d-core. `offscreen` draws without windows (tests: `pixel`); `make demo` runs an example (milang-web-demos' shapes among them). Needs milang 0.7.1 or newer. |
| **[tk](tk/)** | Tk GUIs through a `wish` process: `open`, `eval`/`evalList` for any Tcl, `widget`, `configure`, `cget`, `pack`/`grid`/`place`, `bind`, `wm`, Tcl variables (`setVar`/`getVar`), and events from Tk callbacks (`event`, `eventWith`, `nextEvent` with a timeout); `quote`, `word` and `options` write Tcl words. Needs `wish` (Tk 8.6) and a milang with `world.process.spawn` (newer than 0.1.1). |

### Testing & Output

| Library | Description |
|---------|-------------|
| **[testing](testing/)** | Lightweight test assertions: `eq`, `neq`, `ok`, `notOk`, `gt`/`lt`, `strContains`, `strStarts`, `hasLength`; `fmt` labels a result. Returns PASS/FAIL strings. Also [hypothesis](testing/hypothesis.mi): property-based testing with generators (`genInt`, `genString`, `genList`, `genPair`), shrinking, and `check` / `checkWith`. |
| **[color](color/)** | ANSI terminal colors and styling: `bold`, `italic`, `underline`, 16 colors (`red`, `bgBlue`, ...), 256-color `fg256`/`bg256`, and RGB `fgRgb`/`bgRgb`. `strip` to remove escape codes. |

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

Run the whole suite in parallel with `milang test` (the SDL and Tk tests
open windows, so leave them out unless you have a display):

```sh
milang test --exclude sdl --exclude tk                # compiled
milang test --exclude sdl --exclude tk --interpret
```

`tests/run.py -m path/to/milang` does the same for older milang versions
(it skips SDL and Tk by default, and also runs the files in `bugs/`).

## Documenting a package

The documentation site shows docstrings only; comments are searched but
never shown as documentation. Give each module a docstring, and each
public name one of its own:

```milang
module :? """
  What the module is for, in a sentence or two.

  More about it, in Markdown: `name` and `alias.name` in backticks
  become links (to this module's names and those of what it imports).

  ```milang
  m = import "pkg/pkg.mi"
  m.f 3
  ```
  """

f :? "What `f x` gives, in one sentence."
f x = x + 1

g :? (
  summary = "What `g` does."
  params = (a = "The first argument."; b = "The second.")
  returns = "What it gives."
)
g a b = a * b
```

Write examples as fenced code blocks (```` ```milang ````): an indented
block right after a list is read as more of the list's last item.

Build the site with `docsite/site.sh _site` (with `MILANG` set to the
compiler to use) and open `_site/index.html`.

## Releasing

Releases are tagged `vX.Y.Z`. Before tagging one, `tests/api.py` compares
every module's public names with the last release and prints the version
the changes call for: a removed or changed name is a major release, an
added one a minor release, and anything else a bugfix release (0.y.z too:
the numbers are always major.minor.bugfix):

```sh
python tests/api.py -m path/to/milang -v
```

## License

MIT — see [LICENSE](LICENSE).
