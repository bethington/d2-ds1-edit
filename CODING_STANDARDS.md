# DS1Edit coding standards

These rules are for anyone changing DS1Edit, and for the agent that reviews
changes. Each rule says what to do and why. A review that flags a change
names the section and the rule (for example "Reading game files, rule 2").

Formatting belongs to `.clang-format`; this file covers what a formatter
cannot check. When a reviewer misses a mistake that a rule would have
caught, add the rule here. When a rule can become a compiler warning, test
or CI check, make it that instead and delete it here.

Code inherited from Paul Siramy's win_ds1edit follows these rules as it is
touched. Don't rewrite working legacy code just to match them.

## Formatting

1. Before committing, run `git clang-format origin/main` to format the lines
   you changed (clang-format 23; `pip install clang-format==23.1.5` matches
   CI). The Format workflow fails a pull request whose changed lines aren't
   formatted.
2. The style is Allman braces and 3-space indents, as Siramy's code already
   uses, with `TYPE *name` pointers, `(long)x` casts, no column-aligned
   declarations and a 100-column limit.
3. Wrap a block clang-format must leave alone (a hand-aligned table, a
   bit-layout diagram) in `/* clang-format off */` and `/* clang-format on */`.
   Keep those blocks rare.

## Language and portability

1. Write C99 that compiles cleanly with GCC, Clang and MSVC, as 32-bit
   Windows x86 and as 64-bit Linux and macOS. Releases ship on all three
   platforms together, so a change that only builds on one isn't done.
2. Put new platform-specific code in `src/platform.c`, `src/mac_platform.c`
   or the `mac_*.m` files, behind a function declared in `platform.h`, rather
   than adding `#ifdef _WIN32` / `__APPLE__` to other files.
3. Use `<stdint.h>` types (`uint8_t`, `int32_t`, `uint32_t`) for every value
   whose width comes from a file format. Use `size_t` for sizes and buffer
   offsets.
4. Don't use `long` for a size, an offset or a file-format value. `long` is
   32 bits on Windows and 64 bits on Linux and macOS, so code that relies
   on its width behaves differently between platforms. Existing `long`
   fields change only with a reason and a test.
5. A new warning is a bug. The build turns on `-Wall -Wextra -Wshadow` (GCC,
   Clang) and `/W4` (MSVC). The Warnings workflow builds on all three
   platforms and fails a pull request that has a warning on a line it adds
   or changes. Old warnings on lines you don't touch don't fail it; fix
   them when it's cheap, but don't rewrite legacy code just for that. To
   check locally, see BUILDING.md, "Checks before a pull request".

## Static analysis

1. The clang-tidy workflow runs clang-tidy 23 (`.clang-tidy`: `bugprone-*`,
   `cert-*`, `clang-analyzer-*`, minus the noisy checks it lists) on each
   `.c` file a pull request changes, and fails on any finding on a line
   the pull request adds or changes. Fix the code. If a check is wrong for one line, put
   `// NOLINT(check-name): reason` on it. Don't turn a check off in
   `.clang-tidy` without a reason written beside it.

## Reading game files

DS1Edit reads DS1, DT1, COF, DCC, DC6, palette, text-table and MPQ data
that comes from mods and other tools, so treat every file as hostile input
(SEI CERT C, rules ARR30-C, INT30-C, INT32-C, FIO and ERR33-C).

1. Check the bytes remaining before every read from a file buffer. Read
   through a bounds-checked cursor like `DS1_CURSOR` in `src/core/ds1.c`,
   not through a raw pointer that moves on its own.
2. Before using a count or size read from a file to allocate, index or
   loop, check it against the bytes left and a sane maximum. Do the
   check in a form that can't overflow: write `count > left / size`,
   never `count * size > left`.
3. Decode multi-byte fields byte by byte in little-endian order
   (`p[0] | p[1] << 8 | ...`). Never cast a file buffer to a struct
   or to a `uint32_t *`: alignment and padding differ between platforms.
4. Report a malformed file as an error the caller can show (see "Errors")
   and leave editor state as it was before the load. Never crash on
   bad input, and never "fix up" bad data silently.
5. Every loop over file data has a bound you can name: a checked count or
   the bytes remaining. Never loop until a terminator that may not exist.
6. Add a case under `test/` (`test_adversarial_*.c` or that format's
   test file) for each new parser path, including at least one truncated
   or oversized input. A new reader also gets fuzz seeds in
   `test/fuzz/make_seeds.py`, or its own harness in `test/fuzz` if no
   existing one reaches it (BUILDING.md, "Fuzzing").

## Memory and strings

1. Check the result of every `malloc`, `calloc` and `realloc`. Assign
   `realloc` to a temporary first so the old block isn't lost on failure.
2. Each allocation has one owner and one free path. When a function hands
   ownership to its caller, say so in its comment.
3. Set a pointer to `NULL` after freeing it when the struct holding it lives
   on.
4. Write strings with `snprintf(buf, sizeof(buf), ...)`. Don't add new
   `sprintf`, `strcpy` or `strcat`. Replace them in code you're already
   changing.
5. Initialise every local before its first use.

## Errors

1. A function that can fail returns `0` on success and `-1` (or another
   negative code) on failure, as `ds1_read_checked()` does. Where the caller
   needs the reason, take a `char *error, size_t error_cap` pair.
2. A yes/no function (`is_*`, `has_*`, or a step like `ds1_cur_i32()` that
   either reads or doesn't) returns nonzero for yes and `0` for no. Name it
   so the reader can tell which kind it is.
3. Use `assert()` for something only a bug in DS1Edit could make false, such
   as an index the caller has already checked. It stops a debug build at
   the bug; Release builds define `NDEBUG` and drop it. Never `assert` on
   data from a file, the user or the system; that is an error to report.
4. Check the return value of every function that can fail, including
   `fopen`, `fread`, `fwrite` and Allegro loaders (CERT ERR33-C).
5. Use `ds1edit_error()` only for failures the editor can't continue past.
   A bad map or tile file is an ordinary error, not a fatal one.

## Naming and files

1. Functions: `lower_snake_case`, beginning with the module's prefix (`ds1_`,
   `dt1_`, `palette_`, `editobj_`). `static` for anything used in one file.
2. Pointer parameters that a function only reads are `const`
   (`const DS1_CURSOR *c`). The compiler then catches an accidental write,
   and the caller can see what the function leaves alone.
3. Types: `UPPER_SNAKE` typedefs. Structs shared across files end in `_S`.
4. Globals: start with `glb_`. Prefer to pass state to the function that
   needs it over adding a global.
5. Macros and constants: `UPPER_SNAKE`. Prefer an `enum` for integer
   constants (it can size an array; a `static const` can't in C) and a
   `static const` for other values, over a macro.
6. New header guards are `DS1EDIT_<DIR>_<FILE>_H`. Identifiers that start
   with an underscore and a capital letter (`_MISC_H_`) are reserved for the
   compiler (CERT DCL37-C). Don't add more of them.
7. A file derived from win_ds1edit keeps its two-line attribution header
   pointing to `NOTICE`.

## Functions and comments

1. Keep a function to one job. When a new function grows past about 80
   lines, split it into named helpers (Power of Ten rule 4).
2. Write a comment for why, not what: a game behaviour, a format quirk, a
   reverse-engineered constant and where it came from. `DS1_TAIL_SLACK` in
   `src/core/ds1.c` is the model.
3. Name game data the way the game's own tables and files do (`LevelType`,
   `Dt1Mask`, `Levels.Pal`), so a reader can look it up.

## Tests

1. A bug fix comes with a test that fails without the fix.
2. Tests use the Unity framework in `test/unity` and are registered in
   `test/CMakeLists.txt`. Label a test `portable` when it needs no game
   files and no display, so it runs in CI on every platform.
3. Run anything that opens a window in windowed mode, never fullscreen.
   A launcher that starts the editor or the game turns off Windows error
   dialogs (`SetErrorMode`, as `scripts/equivalence/adversarial.py` does)
   so a crash fails the run instead of hanging it.

## Commits and changelog

1. A commit subject is one plain sentence saying what changed, in the
   imperative ("Stop the side panels scrolling past their last row"). The
   body says why, when it isn't obvious.
2. A change a user would notice gets a line in `CHANGELOG.md` under the
   unreleased version, in its Added, Changed or Fixed section.
