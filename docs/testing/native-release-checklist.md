# Native release checklist (manual GUI workflows)

This is the human half of release requirement R8 (design 10.8). The automated
half is `scripts/equivalence/native_smoke.py`, which runs the *extracted*
package for `cli-help`, `no-game-startup`, `selftest` and a Windows/Linux
`platform-startup`. A `--selftest` proves the window opens, frames draw and the
input pump runs. It proves nothing about selecting, editing, undoing, saving or
exporting, so those stay here and can only be marked done by a person who ran
them against the candidate package.

Nothing in this document is a pass until a result has been recorded as a
`ds1edit.case/1` file (see [Recording results](#recording-results)). A result
for one package says nothing about another build or platform.

## Status of this host

- **A clean-VM Windows run has not been done.** The development host has the
  Visual C++ redistributable and other tooling installed, so a run here cannot
  show that the package starts on a machine that has none. The case
  `native.windows-x86.clean-environment` therefore stays `unavailable`, and
  `native_smoke.py` emits it that way on purpose. Do not replace it with a
  developer-machine pass.
- The Windows package now ships `vcruntime140.dll` (checked by
  `package.windows-x86.runtime_closure`). That is a content check, not proof
  that a bare machine starts; only the clean-VM run is.
- Linux and macOS candidate packages have not been exercised by this
  checklist. Their cases are `unavailable`/`not_run` until someone runs them.
- **Open defect: fullscreen Direct3D exit hang (2026-10-22, Windows).**
  `--selftest` with `full_screen = YES` printed its final "rendered 30
  frame(s), exiting" lines and then the process did not exit; the harness
  killed it after 180 seconds. The same map with `full_screen = NO` exits 0.
  It reproduced 4 of 4 times on act1_town with fullscreen Direct3D. A sample of
  the hung process shows the main thread spinning in `al_destroy_display` ->
  `d3d_destroy_display_internals` -> `_al_convert_to_memory_bitmap`, that is,
  Allegro converting every remaining video bitmap to a memory bitmap while the
  display is torn down. The fault is not yet fixed. Candidate fixes: destroy
  the editor's bitmaps before the display, or skip `al_destroy_display` at
  process exit. Fullscreen is deprioritised for this release, the automated run
  uses a windowed owned INI, and item M4 below covers shutdown in both modes so
  the hang is looked at on a real machine until it is fixed.

## Ground rules for every run

1. **Test the candidate, extracted.** Obtain the exact archive the qualification
   candidate names. Extract it with
   `python -m scripts.equivalence.package_check --archive PKG --platform PLATFORM --version VERSION --out-dir OWNED_DIR`
   (or, on a machine without Python, unpack it yourself and record the archive's
   SHA-256). Run only the extracted executable. Never run `bin/`, a build tree,
   or a copy you have used before.
2. **Own the configuration.** The extraction must contain no `Ds1edit.ini`
   (the package forbids one). Create one beside the executable containing only:

   ```ini
   d2_install = <path to the vanilla 1.13c install>
   full_screen = NO
   screen_width = 1280
   screen_height = 720
   ```

   Preferences are stored per user (`%APPDATA%\ds1edit\preferences.ini`,
   `$XDG_CONFIG_HOME/ds1edit/preferences.ini` or `~/.config/ds1edit/`) and can
   seed `d2_install` on a later launch. Start from an account where that file
   does not exist, or launch with `APPDATA` / `XDG_CONFIG_HOME` pointed at an
   empty directory, and say which you did.
3. **Use a game install you can name.** Record the path and the four MPQ file
   sizes (`patch_d2.mpq`, `d2exp.mpq`, `d2data.mpq`, `d2char.mpq`). The
   reference build is Diablo II 1.13c (Lord of Destruction); other versions are
   out of scope.
4. **Work on copies.** Saving writes the map and a numbered backup. Edit maps
   you opened through a mod directory or a scratch copy, never the only copy of
   anything. Delete or re-extract between runs.
5. **Record what you saw, not what you expected.** A step that behaved
   differently, hung, flickered or needed a retry is a failure of the item
   unless the notes say why it is not.

## Environments

### Windows x86 (`windows-x86`)

- **Required for `clean-environment`:** a fresh VM or base image of Windows 10
  or 11 with no Visual C++ redistributable, no Visual Studio, no vcpkg, no
  Python, no Allegro, and no Diablo II registry key. Disclose its build number,
  any updates or runtimes it carries, and how you checked that
  `vcruntime140.dll` and friends are absent from `System32`/`SysWOW64`
  (`where vcruntime140.dll` finds nothing outside the extraction).
- The game files may live on a mapped or shared folder; say so.
- A developer machine may run sections E and M for functional coverage, but its
  results may be recorded only as `gui-edit-undo-save-reopen` /
  `gui-modal-input`, never as `clean-environment`.

### Linux x86_64 (`linux-x86_64`)

- A supported distribution with only the documented prerequisites installed:
  `liballegro5.2 liballegro-image5.2 liballegro-ttf5.2 liballegro-dialog5.2`
  (Debian/Ubuntu) or `allegro5 allegro5-addon-image allegro5-addon-ttf`
  (Fedora). No `-dev` packages and no compiler. Record `ldd ./ds1edit` and
  confirm nothing is `not found`.
- Run under a real desktop session; note X11 or Wayland.

### macOS arm64 (`macos-arm64`)

- Apple-silicon Mac with `brew install allegro` as the only prerequisite.
- Launch the **`ds1edit.app` bundle from the extracted package**, not just the
  bare `ds1edit` binary, because the bundle is the advertised entry point and
  the working-directory fix-up (`ds1_mac_fix_working_directory`) only matters
  there. The package is ad-hoc signed; the first launch needs
  right-click Open or `xattr -dr com.apple.quarantine`.
- Allegro's keyboard needs **Input Monitoring**. Record whether macOS prompted,
  whether you granted it to the app (System Settings, Privacy & Security), and
  whether the keyboard worked before and after. A build whose keys never reach
  the editor fails P-items even if the window draws.

## Case `gui-edit-undo-save-reopen` (items E1 to E16)

Use act 1 Town and at least two other maps from different acts.

- [ ] **E1 Launch.** Start the extracted executable with no arguments. The area
  browser lists areas; the window title and status bar render; no error box.
- [ ] **E2 Map browsing and switching.** Open three maps from three acts, switch
  between them and back. Each draws completely, the previous map's tiles and
  objects do not bleed into the next, and an edit made on map A is not visible
  on map B.
- [ ] **E3 Tile selection.** In tile mode: click, drag a rectangle, **Shift**
  adds, **Ctrl** removes. **I** selects identical tiles. **Alt+I** (strict
  identical) selects only cells whose complete visible floor, shadow and wall
  content matches the clicked cell; on a cell where plain **I** also picks up
  cells that merely share one tile, Alt+I selects fewer, and never more.
- [ ] **E4 Object selection.** In object mode: click, **Shift**/**Ctrl**,
  and **Alt-drag** from an unselected point box-selects every object whose
  centre is inside the rectangle. Alt-drag that starts on an already selected
  object moves it instead. Repeat for labels.
- [ ] **E5 Path selection.** In path mode select a path point, move it, and
  undo/redo the visible result; selection state is sane afterwards.
- [ ] **E6 Undo.** Make a tile edit and press **Ctrl+Z**: restored. Make another
  and press **Ctrl+U**: also restored. Undo several steps back to the start.
  After undoing and then editing, the old redo history is gone (per manual).
  Undo does not run while a paste preview is active.
- [ ] **E7 Properties panel ownership.** Open the properties panel and begin an
  edit (or leave edits pending): **Ctrl+Z** does *not* undo tiles; **Ctrl+U**
  still does. With the panel visible but idle, **Ctrl+Z** undoes tiles again.
- [ ] **E8 Zoom and resize.** Change zoom through each level and back, then
  resize the window by dragging an edge, maximise and restore. The map redraws
  at once, with no black map area, no crash, and the selection survives.
- [ ] **E9 Save and backup.** **Ctrl+S** after an edit. The save dialog or
  message appears, the file changes, and a numbered backup of the previous
  version (for example `name-000.ds1`) exists.
- [ ] **E10 Reopen.** Quit, relaunch the same extracted package, reopen the
  saved map: the edit is present and undo history starts empty.
- [ ] **E11 Unsaved-change handling.** With no unsaved edits, quitting asks
  nothing. With an unsaved edit, quit: the WARNING dialog offers (S) Save all and
  quit, (Q) Quit, (Esc) Cancel. Esc returns to the editor with the edit intact. Q
  quits and leaves a `.tmp` autosave and does not overwrite the map: next to a
  map opened from a file, in the project's `Global/Tiles` tree for a map from the
  area browser, and in the editor's `tmp` folder when no project is open or the
  map is inside the Diablo II install. S saves and quits. Opening another map from the browser with an unsaved edit asks first, and
  (Esc) keeps the map open with the edit intact.
- [ ] **E12 Failed save is non-fatal.** Make the target unwritable (read-only
  file, or a folder you cannot write), edit, press **Ctrl+S**. An error box
  titled "The map was not saved" appears with a reason; the editor stays open,
  the map still holds the edit, and the file on disk is byte-identical to
  before. Fix the permission and **Ctrl+S** succeeds. Do the same for the
  autosave (`.tmp`) path if you can.

- [ ] **E13 Scrolling and map navigation.** Arrow keys and **W A S D** scroll
  the map, including two keys at once (diagonals) and holding a key for a
  continuous scroll. **Ctrl+arrow** keys (not plain arrows) browse to the
  neighbouring map in the area browser; plain arrows never switch maps. With
  the default `mouse_edge_scroll = NO`, resting the mouse at the window edge
  does not scroll. Set `mouse_edge_scroll = YES` in `Ds1edit.ini`, restart, and
  edge scrolling works; set it back to `NO` afterwards. While a text field or
  modal is open, the arrow keys and **W A S D** do not scroll the map behind it.
- [ ] **E14 Project prompt and browser marks.** With no project open, edit a map
  from the game's archives and press **Ctrl+S**: the editor asks for a project,
  and (Esc) writes nothing. Create one: the map saves under
  `<project>/Global/Tiles/`, nothing changes in the game folder, and the browser
  row shows `M`. Unsaved edits show `*`.
- [ ] **E15 Menus and hotkeys.** Click each menu title, and open each with **Alt**
  plus its letter. Arrow keys move and wrap, **Enter** runs, and **Esc** closes the
  menu without reaching the quit dialog. While a menu is open, the map behind it
  ignores keys and clicks, and a click that closes the menu doesn't touch the map.
  Dimmed rows do nothing. **Ctrl+N** doesn't toggle night mode, **Ctrl+S** doesn't
  scroll, and **Insert** in tile mode creates no map. Side panels and the HUD sit
  below the bar with no overlap. **Ctrl+Del** names the on-screen map after a
  preset open and after a number-key switch, or stays dimmed; **No** leaves the
  map and **Yes** removes it. Hold **Enter** on a menu row: it runs once and
  doesn't answer the dialog it opens. Check **File > Save** and the Edit rows,
  **Insert** in object mode, and two HUD rows toggled with **~**. On Windows,
  check **Alt**+letter. On macOS, repeat with **Cmd**, and confirm **Cmd+W** and
  **Cmd+C** don't stick. Map lifecycle: **Map > New** with no project asks for
  one. New creates a map that appears in the browser, scrolled to, showing `N`, and
  opens when clicked. A bad, duplicate or too-long name keeps the dialog up with a message, and a full Def row says so. Clone of a
  map with unsaved edits keeps those edits in the copy and leaves the original
  unsaved, and Clone of an MPQ-only map works. **Ctrl+Del** on `N`, `M` and
  unmarked rows offers Delete, Revert and Remove. A Removed row is struck through
  and won't open, and **Restore Slot** brings it back. **Restore from Backup**
  round trips. `<project>/backup` holds the backups, and nothing changes in the
  game folder. Repeat on an Unlisted map: clone it, reopen the project, and the new
  row is still there; remove it, reopen, and it's still struck through. Saving a
  deleted map that's still open is refused with a message, and quitting still lets
  you discard it. New on Tristram is refused in the dialog with a short message, and
  Clone on Tristram works; both New and Clone are refused on Act 1's town. New on the
  Barracks starts at 11 by 15, and the size follows the tileset. Click a File cell in
  the properties panel: it's dim, and no edit starts. Remove on a row's only
  map is refused before any confirmation. After Remove, the row in `LvlPrest.txt` has
  `Files` lowered and no `0` before the last map, and restore returns the table byte
  for byte.
- [ ] **E16 Build and test a project.** Do the steps in order and record what each one showed.
  1. **Prerequisites.** Two real copies of the game folder, apart from the install the
     editor reads: a test copy, and a second copy standing for a player's game. In each,
     `patch_d2.mpq` is the size of the install's. Open a project, open **Build >
     Launch Profile**, and set the test copy. The defaults are `-w -direct -txt`, and
     choosing the install folder or the project folder is refused. On Linux and macOS
     the wrapper is `wine`, which hasn't been tested yet, so record what happened.
     The test copy shares its save folder and settings with your normal game, so use a
     throwaway character and back up your saves. On Linux and macOS the same applies
     per wine prefix, which hasn't been verified.
  2. **List `DATA`.** Before each **Build & Test**, list every file under `DATA` in the
     test copy with its size and date, and list it again afterward. Only files under
     `DATA/GLOBAL/TILES` and `DATA/GLOBAL/EXCEL` change, and `ds1edit-installed.txt`
     beside `DATA` appears or changes. Also list the install's `DATA` before step 3 and
     after step 6, and nothing in it has changed.
  3. **Change a map.** Edit a map you can reach at once. The Act 1 town has four maps
     (`TownN1`, `TownE1`, `TownS1`, `TownW1`) and which one a game uses wasn't
     determined, so for the town make the change in all four, or edit a map with a
     single version. Save, and run **Build & Test**. The game starts windowed from the test copy.
     Start a game, and the change is in the town.
  4. **Add a map and change the table.** Close the game from step 3. With **Map > New**
     on a row that has a size, create a map, and save. Run **Build & Test**. At the game's menu, before starting
     a game, run **Build MPQ**. It refuses and says the table has changed since the game
     last compiled it. A new map joins the row's random pick, so seeing it in the game
     can't be forced, and it may take several new games with new characters. Record the
     new map as seen, or as "not seen after N games", and that the project's
     `LvlPrest.txt` lists it. On a row that has a size, the map must match that size.
  5. **Build the MPQ.** Start a game in the test copy, so the game compiles the tables,
     then run **Build MPQ**. It succeeds and writes `<project>/build/patch_d2.mpq`.
  6. **Use the MPQ in a player's copy.** Replace `patch_d2.mpq` in the second copy with
     that file. On Linux, delete the old `Patch_D2.mpq` first, or the copy holds two
     names differing only in case and wine picks either. Start the game from it with `-w` and without `-direct -txt`, and the
     change from step 3 is in the game. Record the platform, the game and the wrapper
     used, and whether each step passed.

  Windows, 1.13c, 2026-11-03, partly run, so the item stays unchecked on every
  platform. A tent removed from `TownE1` was seen gone in the town in a D2Fleet slot,
  with the install's tree copied in by hand (step 3's `TownN1` was not the map in
  use). A new table was compiled by the game in that slot and entered town with no
  crash. Build MPQ refused before a game had compiled it, and succeeded once the
  slot's `.bin` files were copied to the test copy by hand. The built archive holds
  the 209 retail entries and the project's. Mounted into a running game, it served
  the edited map. Not shown: the new map drawn, a game entered from the editor's own
  launch, which reached the menu only, steps 4 and 5 as written, and the built archive
  mounting at startup in a player's copy (step 6). Linux and macOS are open.

Total items: 16.

## Case `gui-modal-input` (items M1 to M4)

- [ ] **M1 Modal key isolation.** Open a modal (a picker, text-input or the
  export dialog) with a tile selection active. Type **I**, **N**, **Z**, **U**,
  **Delete**, **S** and arrow keys. The selection, mode, tiles and undo state of
  the map behind it are unchanged; nothing is saved, deleted or undone.
- [ ] **M2 No stuck or replayed keys.** Close the modal with a key held; the map
  must not act on it afterwards. Switch to another application and back while a
  key is held; no key stays "down" in the editor.
- [ ] **M3 Export cancellation.** Start an export with many items. The progress
  window shows stage and counts. Press **Cancel**. The summary reads that the
  export was canceled with partial output kept, files already written are
  complete, and the editor remains responsive. Run a second export afterwards.
- [ ] **M4 Shutdown.** Quit normally with the window close button and again with
  the quit dialog. The process exits within a few seconds with status 0 (Windows:
  `echo %ERRORLEVEL%` after launching from a console), no process is left
  running, and `tmp/undo*.bin` is removed. Repeat once with `full_screen = YES`.
  On Windows with Direct3D this is the known fullscreen exit hang (see "Open
  defect" above: 4 of 4 reproductions, main thread in `al_destroy_display` ->
  `d3d_destroy_display_internals` -> `_al_convert_to_memory_bitmap`). Until the
  fix lands, record a fullscreen exit that does not complete within 10 seconds
  as a failure of M4 and name the process state you saw; after the fix, the
  fullscreen exit must meet the same few-second bound as windowed mode.

Total items: 4.

## Case `platform-startup` (items P1 to P3, per platform)

On Windows and Linux the automated run already starts `help` under a minimal
declared environment; these items cover what it cannot.

- [ ] **P1 First launch.** Windows: double-click the extracted `ds1edit.exe`.
  Linux: run `./ds1edit` from a desktop terminal and once from the file manager.
  macOS: open the extracted `ds1edit.app`. The window appears with no loader or
  missing-library error.
- [ ] **P2 Input reaches the editor.** Keyboard and mouse both work: move the
  mouse over the map, press **Tab** (mode change) and a letter hotkey.
  macOS: complete the Input Monitoring prompt and confirm keys work *after*
  granting, and say what happened before.
- [ ] **P3 Identity.** macOS: `codesign -dv ds1edit.app` shows the ad-hoc
  signature and bundle identifier from the package inspection; the version
  shown in Finder's Get Info matches the package version. Windows/Linux: the
  executable's embedded version (Windows: file Properties, Details; Linux: `strings
  ds1edit | grep X.Y.Z`) matches the package version.

Total items: 3.

## Case `clean-environment` (items C1 to C3, per platform)

Run only in the environments named above, and only after disclosing them.

- [ ] **C1** Start the package from the clean image with no development tools:
  `ds1edit.exe help` (or `./ds1edit help`) prints the usage text and exits 0.
- [ ] **C2** The GUI starts with the owned INI and reaches the area browser.
- [ ] **C3** Run the automated cases (`native_smoke.py run`) from that same
  image if Python is available, or `ds1edit --selftest=30 assets/act1_town.ini`
  with the owned INI and note the printed `display:` line and exit status.

Total items: 3.

## Recording results

Each case is recorded separately with `native_smoke.py manual`, which writes a
`ds1edit.case/1` file bound to the package hash and executable hash of the
automated run on the same extraction:

```text
python -m scripts.equivalence.native_smoke run ^
    --extracted-root OWNED\extracted ^
    --profile test/equivalence/profiles/native-core.json ^
    --out-dir OWNED\native-run --platform windows-x86 ^
    --game-install "<1.13c path>" --only selftest

python -m scripts.equivalence.native_smoke manual ^
    --case gui-edit-undo-save-reopen --platform windows-x86 --result pass ^
    --smoke-report OWNED\native-run\native-smoke-report.json ^
    --tester "Your Name" ^
    --environment "Windows 11 23H2 clean VM, no VC++ redist, 1.13c on D:\" ^
    --notes "E1-E16 all done; E8 needed a second resize to redraw" ^
    --items 16 --total 16 --out RESULTS\native.windows-x86.gui-edit-undo-save-reopen.json
```

`--only selftest` leaves out the cases CI already ran on the package; the gate
refuses two results for one entry.

Rules the tool enforces and `qualify.py` then checks:

- `--items` below `--total` records `partial`, and `--result fail` records
  `mismatch`. Neither qualifies. Only all items done with `pass` becomes `pass`.
- The case ID is `native.<platform>.<case>` and the platform must match the
  package. The package SHA-256 and executable SHA-256 come from the smoke
  report, so a result for a different archive fails `qualify.py` as stale.
- `clean-environment` is only marked as a clean environment when you pass
  `--case clean-environment`; do that only from the image described above.
- Put the case files in the same directory `qualify.py --results-dir` reads, or
  copy them next to the automated results in `OWNED\native-run\results\`.
  Keep screenshots, console output and the disclosed environment in the
  retained evidence bundle, named in `--notes`.

Items you could not run are not recorded as done. Record the count you did,
say which were skipped in `--notes`, and the case stays `partial`.

## Where the data path is already covered

The portable C suites check the saved-bytes behavior that the GUI relies on, so
this checklist does not repeat those byte-level checks:

- `test_ds1_save` (`ds1.save.backup`, `ds1.save.tmp`, `ds1.save.write-failure`,
  `project.save-redirection`): backup naming, temporary file, atomic failure
  handling, no partial writes.
- `test_editor_undo` and `test_object_path_edits`
  (`editor.undo.tiles`, `editor.edits.objects-paths`, `editor.map-isolation`):
  tile undo, object/path edits, isolation between loaded maps.
- `test_input_edges`: key edge handling and the Ctrl+Z / Ctrl+U ownership rule
  (`input_undo_shortcut_hit`).
- `test_selection_logic`, `test_editor_selection`: selection rules including
  strict identical matching.

The GUI items above check that the shipped executable actually wires those
paths to the keyboard and mouse and shows the right messages.
