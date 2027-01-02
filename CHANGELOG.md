# Changelog

Notable changes to DS1Edit. Releases before 2.1.1 are described on the
[GitHub releases page](https://github.com/bethington/d2-ds1-edit/releases).

## 2.3.0 (unreleased)

### Added

- **Readable bars and side panels at any resolution.** The menu bar and its
  menus, the top and bottom bars, both side panels and the area browser's
  right-click menu now use a real font (Inter) and a UI scale, picked from the
  screen height (200% at 2160 pixels tall) or set with `ui_scale` in
  `Ds1edit.ini` (100 to 300). A window opens at its configured size times the
  scale of the primary screen, so it keeps its layout on a denser screen. The
  object details on the map (**F4**) and the object labels scale too.
  Dialogs and other screens are not scaled yet.

- **Menu bar.** File, Edit, Map, View and Build menus, opened with a click or **Alt** plus the first letter. Commands that have a hotkey show it; six rows (Project Settings, Revert to Game Version, Remove from Project, Restore Slot, Restore from Backup, Launch Profile) have none. Some rows are dimmed when they don't apply, and Project Settings and the Build commands are dimmed until a project is open.

- **Hotkeys for maps.** **Ctrl+N** creates a map, **Ctrl+D** clones the open one, and **Ctrl+Del** deletes, reverts or removes the open one by its state, after asking. These replace **Insert** and **Shift+Insert**, and **Insert** keeps its object-mode role.

- **Map > New and Clone open a dialog** for the name, area, tileset and size.
  Clone copies the map as it is in memory, so it includes unsaved edits and works
  on maps that exist only in an MPQ. A failed table write removes the new map.
  The new row is scrolled to in the area browser, where a click opens it.

- **Deleting follows the map's state.** A map new to the project is deleted, a
  modified one is reverted to the game's version, and a game map is removed from
  the project's table, where it stays listed, struck through, until its slot is
  restored. Each one asks first and can be undone. An open map whose file has gone
  this way can't be saved until it's reopened or restored. Remove and Delete move
  the row's later maps back and lower its `Files` column, so the game never meets a
  blank map below `Files`, and Restore Slot raises it again. A row's only map, and a
  map in a row that picks its maps by its own rules, can't be removed: Remove and Delete
  say so before they ask to confirm and change nothing. Delete does clear a new map from a
  cell past `Files`, as 2.2.0 could write, and leaves `Files` alone. Any of them refuses a row
  with an empty cell below `Files`, which needs fixing by hand. New adds a map to the end of a
  row and raises `Files`, and it joins the game's random pick at once. A row with `Files` of 0,
  with cells past `Files`, or that's full takes no new map. A row that is a whole level with no
  fixed size, like Tristram or the towns of Acts 3 and 5, takes a clone but not an empty new map.
  New's size starts at the row's size. Restore from Backup can be refused when the row can't
  take the map back, or its path is over the limit, in which case the file must be renamed by
  hand. A map's whole path can be at most 41 characters. A game map the game's own
  table doesn't list has nothing to take out of the row, so Remove stops with a message. In a
  project over a mod overlay, game files the overlay replaced show struck through
  after the project's first table write. A row's File cells can't be edited in the
  properties panel any more, since an edit there could leave a blank that crashes the game.

- **Build MPQ and Build & Test.** **Build > Build MPQ** (**Ctrl+B**) packs the project's maps, tiles and tables into `<project>/build/patch_d2.mpq`, on top of a copy of the game's own `patch_d2.mpq`, so a player installs it by replacing that file in a copy of the same game version. The base comes from the folder the editor's archives were opened from at start, `d2_install` in `Ds1edit.ini` or the install the editor found or remembered. A project's Game folder isn't used for this. It stops before writing anything, and lists why, if a map in a File cell the project added can't be found, a project map is in no table, a map's size differs from its row's, a row has a new empty cell within its `Files` count (a hole the game's own table ships, like Def 915, is allowed, though that row hasn't been tested), or a table hasn't been compiled by the game since it last changed. A `<stem>-NNN.ds1` beside `<stem>.ds1` that no table lists is a save's backup and isn't packed. **Build > Build & Test** (**Ctrl+Shift+B**) saves, copies the project's loose files into a separate test copy of the game and starts the game from it with `-w -direct -txt`, with no MPQ. **Build > Launch Profile** sets the test copy, program, arguments and wrapper, which are stored in `project.ini`; the test copy can't overlap your install, the folder of an open archive, or your project, since an install into the project would delete its maps. The editor writes in a game folder only there, only under `DATA/GLOBAL/TILES`, `DATA/GLOBAL/EXCEL` and `ds1edit-installed.txt`, and removes only what the last install listed, plus the compiled `.bin` of each table it installs. **The game compiles tables when a game starts, not at launch**, so after a table changes, Build MPQ needs a Build & Test and a game started in the test copy first. Linux and macOS run the game through `wine`, which hasn't been tested yet. A run on Windows, 1.13c, on 2026-11-03 showed a changed map in a D2Fleet slot, with the install's tree copied in by hand, a new table compiled by the game, and a built MPQ that mounts into a running game and serves the edited map. The `.bin` files for that build were copied by hand. No game was entered from the editor's own launch, and the manual's Build sequence has not been run as written. A built MPQ has been run at game startup in D2Fleet slots: on 1.13c under Wine, and on Windows on copies of 1.14b and Project Diablo 2 Season 14. A map changed through it was drawn on all three, and a new map on 1.14b. Those archives came from a test tool calling the same build code, not from the editor's window. On a copy of 1.14b on Windows, the editor's own Build & Test and Build MPQ have also run on a changed `TownE1`, with no table. Build & Test reached the game's menu. The same change was then drawn in a game in D2Fleet slots, through both the installed file and the built MPQ, because a game entered from the editor's own launch would use your real characters. Project Diablo 2's `pd2data.mpq` outranks `patch_d2.mpq` and has its own compiled `LvlPrest`, so a new or removed map doesn't reach the game there, and Build MPQ warns when it packs a table for a PD2 folder. The Act 1 town has four maps and which one a game uses wasn't determined, so test all four and ship all four. A test run uses real characters through the registry's `Save Path`, and shared settings, so use a throwaway character and back up your saves. Clearing every wall of a town map stopped the game at load, and the cause wasn't found.

- **Backups now live in the project's `backup` folder**, and a second backup of a
  map on the same day no longer replaces the first.

### Changed

- **The release gate is workable.** It still fails closed, but it can now be
  satisfied from CI plus a few local lanes instead of being impossible.
  The source-state digest hashes committed Git blob ids and `.gitattributes`
  keeps the text inputs LF, so Windows (`core.autocrlf`), Linux and macOS
  checkouts of one commit compute the same digest. Every CI job now writes
  `ds1edit.case/1` evidence from its CTest results (`ctest --output-junit`,
  `scripts/equivalence/ci_evidence.py`) for the 72 portable and sanitizer
  entries a CTest or Python test proves, bound to that job's source digest and
  executables; the sanitizer job gains a seeded-overflow detector control
  (`sanitizer_detector_control`) and the coverage job emits `coverage.production`.
  A maintainer waiver (`kind: waiver`) may excuse a required entry that never
  ran, for one release version only, never a mismatch, `package.*`,
  `portable.ctest`, `portable.python-unittest` or a sanitizer result; waived
  checks are listed apart in the record and in the draft release notes.
  `python -m scripts.equivalence.release_record` builds the record from a CI
  run and `--dry-run-release` rehearses `release.yml`, which now uses the same
  verification code. See `release/qualification/README.md`.

- **Maps older than DS1 version 4 can no longer be saved.** Saving one wrote a
  version 18 file without its tag layer, with only the numbered backup left to
  recover it. The save now fails with a message and writes nothing. The `.tmp`
  autosave still works. Among the vanilla maps this is one file:
  `act1\court\court1b.ds1`.

- **Saved maps go into a project.** The first save asks you to create or open one, and maps opened from the game's archives now save into it, instead of failing or writing to a relative path. If the project already has its own copy of the map, the save asks before replacing it, and the old copy becomes a numbered backup. A project can't be created inside the game's folder, and a map opened from inside that folder is refused rather than saved over the game's files. `mod_dir` still works as a read overlay behind the project. Closing a project restores it.

- **Unsaved edits are tracked.** Opening a map from the area browser used to discard every open map's edits with no warning; it now asks first. So do closing a project, changing project (which now closes the old project's maps) and quitting, and only when something is unsaved. The browser marks unsaved maps with `*`, project copies of game maps with `M`, and project-only maps with `N`.

- **Ctrl+Shift+S saves every map with unsaved edits, and Ctrl+S with no map open does nothing,** instead of reporting a save that never happened.

### Fixed

- **Walls, roofs and other objects no longer cover the animation speeds** that
  **F4** shows on the map. They are now drawn on top, like its other details (#66).

- **Animations with an empty frame open.** A DCC file with a frame of zero width
  or height failed to decode. The editor now skips such a frame, as the game does.

- **A macOS package built on a Mac no longer carries a `._` twin of every file.**
  macOS gives every file a `com.apple.provenance` attribute that cannot be
  removed, and CPack stored each file's attributes as an AppleDouble `._` entry,
  including inside the signed `ds1edit.app`. `package_check` rejected such a
  package. The `.tar.gz` is now written again with the system `tar`, leaving that
  metadata out. CI-built packages were never affected.

- **Holding the right button on a tile no longer makes the window flicker.** The
  quick tile menu redrew only itself, so while it was open the window could switch
  between two older frames: the highlight jumped between two cells (#51), or the
  whole map blinked to black (#52). The area browser's right-click menu had the
  same fault. Both now redraw the map behind them on every frame.
- **Esc in a right-click menu only closes the menu.** Pressing it to cancel the
  quick tile menu, or the area browser's right-click menu, also quit the editor.
  A cancelled tile menu now stays closed until you right-click again.
- **The map browser files maps where they belong.** Maps that `LvlPrest` names
  under a different word than their area, such as Burbs, Slums and Fortress, no
  longer land in "Unlisted", so Act 3 Kurast and Act 4 Town are no longer empty.
  A row's level now outranks its name, so `tempEnter.ds1` and `MtnTop.ds1` open
  with Barricade tiles instead of mostly missing ones. Maps no table names are
  placed by the DT1 names saved in the file, which also corrects guesses such as
  `chaos08x08_4.ds1` in Act 3 Kurast, then by folder. Guild and arena maps have
  explicit homes. Five of the 952 unlisted maps remain, because nothing in them
  points to one tileset. Empty areas and repeated maps are gone.
- **Thirteen maps no longer close the editor.** A map no `LvlPrest` row names,
  such as `expansion\\lavaE.ds1` or `ACT1\\OUTDOORS\\ruin1.ds1`, stopped the editor
  with a fatal error if rows in other folders used its filename. Those rows are
  other maps, so they no longer count, and a map several rows really do name
  opens with all its tiles enabled.
- **Maps use the palette the game uses.** The game loads a level's `Pal` column
  from `Levels.txt`, but the editor used `LvlTypes.txt`'s `Act` and guessed from
  folder names. Now the map's own level decides, then the levels sharing its
  tileset. Vanilla maps look the same, and Project Diablo 2's Zhar Rivers, Djinns
  Domain and guild maps get their real colors. A map with no tileset took its
  palette from its folder's act even when the file named another; a file naming
  Act 2 to 5 is now believed.
- **Project Diablo 2 maps have their own section.** Maps only PD2 ships appear
  under "Project Diablo 2", named by their `LvlPrest` row, and open with the
  tileset `Levels.txt` gives them, so they draw in full. A map with no level uses
  the tileset nearest its saved DT1 names, which may draw only part of it. This
  needs PD2's current tables: an older `mod_dir` copy of them overrides these
  names and tilesets.

- **The properties panel shows and edits the open map's row.** Hovering another map
  in the area browser, or opening a map by Restore from Backup or Revert, showed a
  different map's `LvlPrest.txt` row. An edit made while that row showed, once
  applied, changed the other map's row. If you edited a row's `Name`, `Def`,
  `Dt1Mask` or `LevelId` in the panel, or its `File` cells in 2.2.0, check the
  project's `LvlPrest.txt`. A map opened without a row now shows no table rows at
  all, where it used to show `Def` 0's.

- **The panel's table rows stay after Apply.** They went blank until another map
  was opened. Changing a row's `Def` or LvlTypes `Id` also left the panel without a
  row, because the area browser kept the old value; its rows now follow the edit.

- **The panel dims and blocks the right DS1 header fields.** `file`, `width`,
  `height`, `txt_act`, `walls`, `floors`, `shadows`, `tags` and `objects` are dimmed
  and a click on one starts no edit. They could be clicked before, while unrelated
  table rows further up were dimmed. With a section above collapsed, an edit box also
  opened on the wrong row.

- **The side panels stop at their last row.** The mouse wheel could scroll the area
  browser and the properties panel past their content, leaving them blank.
- **Clicking a side panel no longer edits the map behind it.** With a tile picked,
  a left-click in the area browser painted it there, even one that only opened
  another map. A right-click on either panel opened the quick tile menu for the
  hidden cell. A click that starts on a panel now stays with it until you release.
  The bars across the top and bottom of the window do the same.

- **The Delete key no longer deletes the map.** One press in the map view also
  ran the area browser's map delete on the last row the mouse had hovered, in
  tile and object mode alike, with no confirmation: under a mod folder that
  removed the map's file and cleared its `LvlPrest.txt` slot, and Ctrl+Z could not
  bring it back. Delete now acts only on the selected tiles or objects. To delete
  a map, right-click its row in the area browser and choose **Delete map...**,
  which asks first and names the file. **Delete permanently** on a backup asks
  too. A command that changes a map asks for a project first if none is open.
- **A map is no longer deleted when its backup fails.** A backup that could not
  be written still counted as a success, so the delete went on to remove the
  original. Every write is now checked, a failure stops the delete, and the
  editor reports it.
- **A map is no longer deleted when its `LvlPrest.txt` slot can't be cleared.**
  With no table in the mod folder, or a second delete in the same session, the
  file was removed and the slot left naming it. The slot is now found in the
  table on disk before anything changes, and a table that can't be read or
  written stops the delete with a message. A new map the project's table doesn't
  list can still be deleted, as long as that table can be read. In a project with
  no table of its own, the delete stops with the same message.
- **One Delete press makes one undo step in tile mode.** It ran once per frame
  while the key was down, stacking empty undo steps, so the first Ctrl+Z could
  appear to do nothing.
- **Native dialogs no longer crash the Linux build on Wayland.** Allegro's GTK dialogs wrap the editor's X11 window, and segfaulted when GTK chose its Wayland backend, so an error box such as "The map was not saved" took the editor and any unsaved work with it. The editor now sets `GDK_BACKEND=x11` at startup.
- **The pointer works on any Mac, including over a remote desktop.** macOS now
  reads the pointer from Cocoa events instead of Allegro's mouse driver, which
  refuses to install on a Mac with no HID pointing device, as with Jump Desktop
  or Screen Sharing. No custom Allegro build is needed, and a denied Input
  Monitoring permission no longer stops startup.
- **The editor starts without a mouse.** If no pointer is available at all, the
  editor runs keyboard-only and says so in the window title and on stderr
  instead of exiting.
- **`DS1EDIT_TEST_OFFSCREEN=1` no longer aborts on macOS.** AppKit threw on the
  frameless window; on macOS the test window now keeps its title bar.
- **Reading `.txt` tables no longer returns freed memory.** `txt_read_in_mem` returned its old pointer after `realloc`, so `LvlTypes`, `LvlPrest` and `Objects` were parsed from a freed block whenever `realloc` moved it.
- **DCC frames too large for the direction box are refused in the frame header.** A width of `0xFFFFFFFF` wrapped a 32-bit `long` to an empty frame box and got past the direction box check on the Windows build; huge widths, heights and offsets at the end of the 32-bit range now fail there.
- **`--selftest` no longer fails healthy runs on a busy machine.** The frame-time rule that backs up the MEMORY-bitmap draw guard compared the mean *wall* time of a frame with 250 ms. With parallel test lanes, frames waited seconds for a core (act1_town at 1:8: about 50 ms of CPU per frame, 200 ms to several seconds of wall time), and roughly one windowed GPU run in 150 exited 1 with nothing wrong. The rule now uses the main thread's CPU time per frame, which a host under load does not inflate; the direct MEMORY-bitmap guard is unchanged. The selftest summary and `--selftest-report` JSON now include it (`frame cpu ms avg`, `frame_cpu_ms_avg`).

- **A damaged COF no longer crashes the editor.** The object animation loader used a
  COF's layer, frame and direction counts without checking them against the file, so a
  truncated or corrupt one from a mod could read or write out of bounds, or divide by
  zero. The file is now checked first and skipped. A COF that names a layer twice no
  longer leaks the first copy's frames.
- **Path editing with no object no longer crashes.** If the object was removed while
  its path was being edited, the next click used it anyway. Path editing now ends.
- **Archive file names that are too long are refused** instead of overrunning a buffer.

- **Hotkeys match their exact modifiers.** **Ctrl+N** no longer also toggles night mode, **Ctrl+Shift+N** no longer does either, and **Ctrl+S** no longer scrolls the map.

- **Closing the window during the "saved" message no longer quits without asking.**

- **Selected tiles show their colour again.** Since the Allegro 5 port a selection was only drawn half see-through, which hardly showed on a dark map. A selected wall is blue again, a floor grey, a selection being dragged orange, and a paste green or red, as in the original editor.

- **A message box no longer shows the one before it.** After Save asked for a project and one was chosen, "Your DS1 has been saved" was drawn over what was left of the project prompt.

- **macOS: alerts show what happened.** Allegro's macOS alert drops the heading, so boxes showed only the command's name and the detail, never "The MPQ was built." or "The game wasn't started.". The heading now leads the box.

- **macOS: New Project's folder picker can make a folder.** It had no New Folder button, said Open, and didn't show its own instruction to click New folder. It now has the button, shows the instruction and says Select.

- **macOS: the first Cmd shortcut after a folder picker works.** A picker opened with **Cmd+Shift+O** kept the Cmd release, so the next Cmd shortcut, such as **Cmd+Shift+B**, did nothing until it was pressed a second time.

## 2.2.0

### Added

- **Install auto-detection, including Project Diablo 2.** With `d2_install`
  blank the editor now finds Diablo II from, in order, `HKCU\Software\Blizzard
  Entertainment\Diablo II`, the HKLM key (64-bit and WOW6432Node views), the
  `Diablo II` Uninstall entry (HKCU, HKLM, WOW6432Node), then common folders.
  Trailing slashes are normalised and an invalid registry path falls through to
  the next step. Project Diablo 2 is found from `pd2_dir`, its Uninstall entry
  or the `ProjectD2` folder next to Diablo II; an automatically found PD2 is
  used only when it lives in the selected Diablo II install (otherwise startup
  logs that it was not used), while an explicit `pd2_dir` always applies. New `use_pd2 = auto | yes | no`
  (default `auto`): when PD2 is in use its archives (`pd2data`, `pd2maps`,
  `pd2assets`, `pd2monchars`, `ProjectD2\patch_d2`) are searched after `mod_dir`
  and before `patch_d2`, `d2exp`, `d2data`, `d2char`. Startup logs which data
  set is active. Windows reads the registry; Linux and macOS probe common
  folders. The CLI gains `--pd2-dir=` and `--use-pd2=`. The scripted vanilla
  lanes (smoke, render cases, frame-rate test) pin `use_pd2 = no`.

- **Project Diablo 2 compatibility lane (local only).** `scripts/equivalence/pd2_lane.py`
  (CTest label `pd2`, registered only with `-DDS1EDIT_PD2_DIR=...`, never in CI)
  binds results to the SHA-256 of the PD2 archives and reads every PD2 map, table,
  decoder input and a fixed headless render set through the editor; it never
  commits PD2 art. See BUILDING.md.

- **Frame-rate test.** `scripts/perf/fps_test.py` measures render time per map,
  driver and window size, fails on memory-bitmap draws or >16.7 ms at 1080p,
  and can profile failing cases with WPR or perf. Local CTest `perf_fps`.

- **Arrow keys and WASD scroll the map.** **Ctrl+arrows** browse maps (plain
  arrows used to).

- **Ctrl+Z undoes map edits** (while the properties panel is editing, it owns
  Ctrl+Z; **Ctrl+U** still undoes tiles). Ctrl+U now acts once per key press
  instead of repeating.

- **Alt+I** selects strictly identical tiles; **Alt-drag** box-selects objects.

- **Palette per map comes from the game tables first**, and maps no table lists
  are resolved by their exact `LvlPrest.txt` path, so a same-named map in
  another folder is no longer confused with them.

- **Old DS1 files load their tiles** through `.tg1` fallback tile loading.

- Build options `DS1EDIT_ENABLE_SANITIZERS` (AddressSanitizer and
  UndefinedBehaviorSanitizer; AddressSanitizer only on MSVC) and
  `DS1EDIT_ENABLE_COVERAGE` (GCC gcov, Clang source-based coverage).

- A much larger automated test inventory: about 70 CTest suites (was 29),
  including Python suites (`py_*`), an adversarial malformed-input campaign
  (6,717 cases), a DS1 sweep over the vanilla corpus, and a replay of recorded
  original-game answers.
- `scripts/run_golden_tests.py` is strict: exit 0 only if every selected map
  passes, 1 for a failure or a skip, 2 for a bad configuration. Each run keeps
  `results.json` under `tmp/golden-runs/`, and `--update` replaces references
  atomically.

- **Fast, check and full test tiers.** `ctest --preset fast` (about 20 s, every
  portable unit suite), `check` (about 35 s, adds the core golden images, a
  seeded 500-case slice of the adversarial campaign and the display self-test)
  and `full` (everything, including the full campaign and the local lanes), with
  matching `ci-*`, `linux-*` and `macos-*` names. See BUILDING.md.
- **Tests no longer take over your desktop.** Test launchers start child
  processes without console windows, and tests that open the editor run with
  `DS1EDIT_TEST_OFFSCREEN=1`, which keeps its window off-screen, non-activating
  and out of the taskbar (never in fullscreen). `scripts/perf/focus_watch.py`
  measures it.

### Changed

- **Edge-of-window mouse scrolling is off by default.** Set
  `mouse_edge_scroll = YES` in `Ds1edit.ini` to restore it.
- Building and testing now need CMake 3.21 and Python 3 with Pillow
  (`pip install -r test/python/requirements.txt`).
- Release packages are built and inspected by CI, and a release publishes only
  those exact packages after a reviewed qualification record is found. See
  `docs/release-readiness.md`.
- The `test_placeholder` suite was removed.

### Fixed

- **Translucent tints no longer draw too dark.** Fades (50 % selection tint, transparent layers, COF 25/50/75 % modes) were tinted with a premultiplied colour under a non-premultiplied blender, so the source was weighted by alpha twice (`0.25*src + 0.5*dst` for a 50 % tint). They now blend as `src*a + dst*(1-a)`. Additive, multiply, screen and shadow draws are unchanged. Four core golden images were regenerated; only translucent-tint pixels changed.
- **Zero-layer COFs compose to nothing instead of failing.** Project Diablo 2 ships
  three COFs with a layer count of 0 (`zznuhth`, `zzonhth`, `zzophth`); the map
  renderer accepted them but the export composer rejected them. They now parse as
  valid-but-empty, and exporting one writes no file and logs
  `compose: <cof> has no layers; nothing to export`. Every other COF check is
  unchanged (a header claiming more than 16 layers, such as `amblxbow.cof`, and
  truncated headers are still rejected).
- **The GPU path is guarded against silent slowdowns.** Every bitmap draw now
  checks for a memory bitmap on a video target and warns once; `--selftest`
  fails on any, and reports frame-time percentiles (`--selftest-report=`). The
  display-lost/found events restore bitmaps to the GPU, and exit frees them
  first (OpenGL exit 2.6 s to 0.14 s on a large map). This should also remove
  the Direct3D fullscreen exit hang, which is not yet re-verified.
- **Saving a map is safer.** A save now goes through a staging file, keeps a
  backup, and rolls back if anything fails. A failed save shows an error and
  leaves the editor open with your edits intact; it no longer ends the program.
- **Corrupt or truncated maps no longer crash the editor.** The DS1 reader
  checks every length and offset before using it. Opening a damaged map from
  the area browser now shows an error instead of exiting. All 2,276 DS1 files in
  vanilla 1.13c read and resave cleanly, and 2,238 of them are identical to what
  the original game's loader produces; the other 38 are the next item.
- **Objects outside the map grid are kept.** Objects beyond the map's width x 5
  by height x 5 grid (80 objects in 38 vanilla maps) used to be dropped on
  load. They are now kept, drawn with a warning tint, selectable and saved, and
  all 2,276 vanilla maps match the original game's loader.
- **Undo handles large edits and large maps.** Undo records used 8-bit counts
  and coordinates, which broke runs of more than 255 tiles and maps wider than
  256. They are now 32-bit.
- **Delete with nothing selected no longer creates a ghost object.**
- **Saving a project copy** handles sibling folders that share a name prefix,
  over-long paths and trailing separators, and a project copy now finds its
  preset.
- **Maps outside the area lists keep their folder's Act palette.** A DS1 with no
  preset or LvlTypes row and no act field of its own had been drawn with the Act 1
  palette; the browser group's Act is now used as a last resort.
- **The core golden screenshots are rebuilt from vanilla 1.13c inputs.** Five of
  the six references were regenerated (the old ones encoded the previous tile
  variant choice, and `act5_town` was a PD2 mod render); all six pass at
  tolerance 4.
- **Tile variants are picked by rarity as the game does**
  (`misc_check_tiles_conflicts`). Some maps drew a different variant of a tile
  than the original game.
- **Sprites and tiles decode correctly in edge cases.** One raw index-frame
  decode path now serves DCC, DC6 and DT1 (no more RGBA-to-palette recovery).
  Fixed: DCC 32-bit signed fields; a crash on a malformed DCC header; a DCC
  sub-stream overrun; AnimData lookup (file extension, bucket position, overrun;
  names are compared exactly after uppercasing, as the game does); DT1 RLE
  overrun and an offset crash; stale transparent pixels in DT1 tiles; two DT1
  32-bit wraparounds; DT1 sub-tile length now read as 16 bits; DT1 flags bit 0
  accepted; DT1 `roof_y` zero-extended; a block-table scan that read past the
  end.
- **Exports:** APNG frame delays no longer overflow, a failed APNG export
  removes its partial file, and transparent PNG pixels are written
  deterministically.
- **Palette:** the PL2 channel order is red, green, blue, confirmed against the
  running game. Nearest-colour matching agrees with the original D2CMP 1.13c on
  all 336 test vectors. The cached palette never overrides the archive palette,
  and the colour-map cache is keyed by palette and gamma.
- **Map memory leaks** in `ds1_free` fixed, along with a `dcc_destroy` heap
  overflow found by AddressSanitizer and an undefined-behaviour call to
  `mod_load_in_mem` (mismatched prototype).
- **The editor was unusably slow on Direct3D (under 1 frame per second)** on
  some machines: the built-in font glyphs created before the window stayed in
  system memory. They are now converted to video bitmaps once the display
  exists. `--selftest` now prints the average render time and fails above 250 ms
  per frame.
- **Windows package starts on a clean Windows 10 or later** without a separate
  Visual C++ Redistributable: the x86 `vcruntime140.dll` now ships in the ZIP
  (it needs the Universal C Runtime that Windows 10 already includes). The
  generated `assets/editor/version` stamp is no longer packaged.
- **macOS package** now contains `ds1edit.app` beside `assets/`, and its
  `Info.plist` carries the real version number instead of an empty one. Not yet
  verified on a Mac.
- `I` key repeat condition fixed.

## 2.1.1

### Fixed

- **Rendering could fall off the GPU entirely, costing a thousandfold in frame
  rate while still drawing a correct picture.** Reported on a GTX 1060 at
  0.26 fps. Four causes, addressed together:
  - The executable now asks for the discrete GPU (`NvOptimusEnablement`,
    `AmdPowerXpressRequestHighPerformance`). A laptop with two of them hands
    OpenGL to the integrated chip otherwise.
  - The offscreen render targets no longer inherit whatever bitmap flags
    happened to be set, so a window resize can no longer move the editor's
    compositing surface into system memory.
  - The DCC and DC6 sprite decoders take one bitmap lock per frame instead of
    one per pixel. Against a video bitmap the old path cost a texture lock for
    every pixel written.

### Added

- Startup now reports the renderer the graphics context actually bound, not
  just the driver name, and warns when it is a software rasterizer:

  ```text
  display: 2560x1440, OpenGL driver
  display: renderer "NVIDIA GeForce RTX 5060 Ti/PCIe/SSE2", vendor "NVIDIA Corporation"
  ```

- A one-time warning when a memory bitmap is drawn into the map, or when the
  render target itself is one. Both are silent thousandfold slowdowns
  otherwise.
- The `[perf]` block reports `present` separately from `render`, which
  separates slow compositing from a stalled `al_flip_display`.
- Troubleshooting notes in `README.md` for an editor that draws correctly but
  at well under one frame per second.
