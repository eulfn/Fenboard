# Fenboard — Complete Codebase Onboarding Guide

**Generated:** 2026-11-26 (WITA, UTC+08:00)
**Audited revision:** `3b0329c9986daf216ee2109133fca8adad9ff24e` (`origin/main`, HEAD)
**Commit:** `fix(inputvis): match evdev scancodes, ignore SIGPIPE, fix config parser` — eulfn, Thu 20 Aug 2026 17:52:32 +0800
**Method:** full source read of every tracked file on the audited revision + a real local build and a live 3-second run on this host. Claims marked **[verified]**, **[read]** (source-verified but not executed), or **[not verified]**.

---

## 1. What it actually is (mechanism, not the tagline)

Fenboard is a **single-purpose Wayland overlay that draws a live picture of what your keyboard and mouse are doing**. It is one small C program (`inputvis`) that:

1. Reads raw input events **directly from the kernel** via **libinput + libudev** (it opens `/dev/input/event*` itself — it does *not* listen to the compositor's input).
2. Draws a fixed set of keys and a mouse figure onto a **`wlr-layer-shell` overlay surface** rendered with **Cairo** into a shared-memory buffer.
3. Keys/buttons flash to an "active" colour for a configurable window after each press, so they appear lit while held and briefly after release.
4. Exposes a **Unix-socket IPC** (`/tmp/inputvis.sock`) so a tiny CLI (`fenboard`) and a **GTK4/Libadwaita settings app** can reposition, recolour, toggle and reload it at runtime.

The practical purpose is **screen recording**: it makes keystrokes/mouse clicks visible in a capture, primarily for **GPU Screen Recorder under Hyprland** (and any other `wlr-layer-shell` compositor: Sway, Wayfire, river, labwc). It is **click-through** by design — the surface sets an empty input region and requests no keyboard interactivity, so it never steals focus or clicks.

Contrast with the pitch in `README.md`: that is accurate about *features*, but see §9 for where the numbers and requirements drift from the source.

---

## 2. Ground truth / repository identity

| Field | Value | Source |
|---|---|---|
| Remote | `https://github.com/eulfn/Fenboard.git` | clone |
| Default branch | `main` | API |
| Branches | `main`, `gh-pages` | `git branch -r` |
| HEAD (audited) | `3b0329c…` = local `origin/main`, **0 commits behind** | `git rev-list --count HEAD..origin/main` |
| Total commits (all refs) | 13 | `git rev-list --all --count` |
| GitHub stars / forks / open issues | 1 / 0 / 0 | GitHub API |
| Repo size | 1040 KB | API |
| Language | C | API |
| License | **None** (API `license: null`) — but README claims MIT | API + `ls LICENSE*` |
| Created / last push | 2026-05-26 / 2026-08-20 | API |
| Working copy on this host | `/home/eulfen/Documents/Fenboard` (same remote, same HEAD) | `git remote -v` |
| Local config file | `/home/eulfen/.config/inputvis/config.ini` (exists, install-generated shape) | read |

Clone was clean: `git status --porcelain` empty.

### Naming is inconsistent across the project (real, worth knowing)

The repo/branding, the binaries, and the paths use **three different names**:

- **`Fenboard`** — repo name, desktop entry `Name=Fenboard`, docs site title.
- **`inputvis`** — the actual program/project name (`project('inputvis', …)`), both binaries' concept, config dir `~/.config/inputvis`, socket `/tmp/inputvis.sock`, the whole `inputvis.c` file, README's "inputvis" references.
- **`org.eulfen.fenboard`** — the GTK application ID in `gui.c`.
- Historic: the git log shows intermediate landing pages branded **"Feener"** (`Feener landing page v4.1.0`, `Feener landing page: zero emoji`) before it settled on Fenboard.

Nothing breaks from this, but anyone grepping for one name will miss the others.

---

## 3. Tree, sizes, and where the weight is

12 tracked files, **3,335 lines** total (includes a vendored protocol XML and a PNG counted as "lines" by `wc`).

```
inputvis.c                              1187 lines   ← the overlay: ~63% of all hand-written code
src/gui.c                                581 lines   ← GTK4/Libadwaita configurator
install.sh                               508 lines   ← preflight + build + install script
protocols/wlr-layer-shell-unstable-v1.xml 407 lines  ← vendored wlroots protocol
src/fenboard.c                           199 lines   ← CLI front-end + IPC client
src/config_parser.c                      166 lines   ← shared INI reader/writer
README.md                                125 lines
meson.build                               74 lines
image-reference.png                        —         ← design mockup (binary)
src/config_parser.h                       26 lines
.gitignore                                19 lines
fenboard.desktop                           7 lines
```

There are only **two real subsystems**: the overlay (`inputvis.c`) and everything user-facing that talks to it (`fenboard.c` + `gui.c` + `config_parser.c`). No vendored third-party C, no submodules (`.gitmodules` absent).

`image-reference.png` is the design mockup the renderer was built against: a dark transparent canvas, WASD + SHIFT + SPACE key cluster (left), a two-button mouse outline with wheel + two side buttons (right), and **yellow** used only for the pressed/active state. This maps 1:1 onto the Cairo draw routines in `inputvis.c` — see §5.

---

## 4. Architecture and data flow

```
                    ┌────────────────────────── inputvis (overlay, suid optional) ─┐
 /dev/input/*  ──►  │ libinput ─► app.keys[code].last_press/release_usec           │
                    │              │                                             │
                    │              ▼                                             │
                    │   render_frame()  ──► Cairo ──► memfd shm (double-buffered) │──► wl_surface (wlr-layer-shell OVERLAY)
                    │        ▲                                                    │
                    │        │ forced on config change                           │
                    │   IPC thread-less loop: accepts on /tmp/inputvis.sock       │
                    └────────┼────────────────────────────────────────────────────┘
                             │ "status" | "stop" | "reload" | "swap" | "set k v"
                             │
        ┌────────────────────┴─────────────────────┐
        │                                          │
   fenboard (CLI)                          fenboard gui (GTK4/Adw)
   - reads/writes config.ini               - reads config.ini, writes it back
   - sends IPC commands                    - sends IPC "reload" + live "set …" while dragging
   - start = system("inputvis &")           - master switch = system("inputvis &") / IPC "stop"
```

**Rule that governs everything:** `inputvis` owns live state in memory and only reads `config.ini` and startup or on an IPC `reload`. The GUI/CLI write the file, then send `reload` to push it into the running overlay. `fenboard gui` also pushes transient `set …` commands during drag so the overlay moves live without hammering the disk (`gui.c:230-243`, throttled to ~16 ms).

---

## 5. Component-by-component

### 5.1 `inputvis.c` — the overlay (1,187 lines) **[read + built + run]**

**Wayland side:** standard registry bind for `wl_compositor` (v4), `wl_shm` (v1), `zwlr_layer_shell_v1` (bound **v1** even though the vendored XML is v5 — only v1 requests are used). Creates one surface on layer `OVERLAY`, namespace `"inputvis"`, `exclusive_zone = -1`, `keyboard_interactivity = NONE`, and an **empty input region** for click-through (`inputvis.c:1057-1074`). Anchors/margins/size come from config.

**Rendering:**
- **Double-buffered** via two `frame_buffer`s, each backed by a `memfd_create` shm file mapped with `mmap` and wrapped in a Cairo `ARGB32` surface (`:338-385`). A buffer is picked only if not `busy`; if both are busy it skips the frame (`:780-790`).
- **60 fps cap** via `RENDER_INTERVAL_USEC 16000` (`:614`, enforced in the main loop `:1129-1141`). **[verified in source; the loop is time-gated]**
- **Skip-if-nothing-changed**: per-tracked-key previous state is compared (`:766-778`), plus a `force_render` flag for config/layout changes.
- Keyboard keys drawn as rounded rectangles with a label (radius 6), mouse as a hand-built polygon set: `draw_mouse_lmb`, `draw_mouse_rmb`, `draw_mouse_palm`, `draw_mouse_wheel`, `draw_side_btn1/2` (`:508-605`). Active state = fill with `color_active` + thicker stroke; inactive = outline only.
- The keyboard block is authored at a fixed **204×189 logical size**; mouse at **90×110**; both scaled by `scale` / `mouse_scale`.

**Input:** `libinput_udev_create_context` + `libinput_udev_assign_seat(app.li, "seat0")` — **seat is hard-coded to `seat0`** (`:1091`). Key and pointer-button events map the libinput/evdev code straight into `app.keys[code]` and timestamp it with the **kernel event time** (`libinput_event_*_get_time_usec`), avoiding a `clock_gettime` per event (`:867-913`).

**Active logic:** a key is "active" while held, or within `time_threshold` µs after release (`is_active`, `:315-325`).

**Layout engine** (`reconfigure_layout`, `:670-758`): computes the bounding box of the enabled components, resizes the surface to fit (`resize_surface`, tear-down + recreate both buffers), and auto-positions components. Two modes:
- **`auto`** — restores cached anchor/margins, places keyboard and (unless swapped) mouse side-by-side with a 10 px gap.
- **`manual`** — anchors top-left and derives margins from the min offset of the enabled components so the drawn content lands where the user dragged it.

**Event loop:** `poll()` over `[wayland fd, libinput fd, ipc socket fd]`, with an explicit **flush deadlock guard** — on `wl_display_flush` returning `EAGAIN` it adds `POLLOUT` instead of blocking (`:1143-1153`). SIGINT/SIGTERM set `should_close`; **SIGPIPE is ignored** (added in the HEAD commit).

**Config defaults** baked in: font `Inter`, size 16, scale 1.3, `time_threshold` 50 000 µs, `threshold_life` 150 000 µs, active `#fde047dd`, outline `#99999999`, text `#ffffffff`, background transparent, 350×200, anchor bottom-left, margins 0/0/18/38, mouse offset 214/48, mouse scale 1.3, key set = W/A/S/D/SHIFT/SPACE (evdev codes 17/30/31/32/42/57).

### 5.2 `src/fenboard.c` — CLI + IPC client (199 lines) **[read + run]**

Implements `start/stop/toggle/status/set/swap/reload/config/gui`. `start` and `toggle` launch the overlay with `system("inputvis &")` (needs `inputvis` on `PATH`). `status` first probes the socket (connect + `"status"`), then reads `config.ini` directly and prints a fixed key list. `set` has special handling for a `position <preset>` pseudo-key (maps 10 named presets to anchor + margin sets, `:158-177`) and for `color-active/outline/text` → underscore aliases; it writes the config, then sends `reload`.

Config path helper `get_config_path()` derives **`$HOME/.config/inputvis/config.ini` from `HOME` only** — see §9 finding.

### 5.3 `src/gui.c` — GTK4/Libadwaita configurator (581 lines) **[read + built]**

`AdwApplication` id `org.eulfen.fenboard`, single `AdwPreferencesPage` in a scrolled window, groups: **General** (overlay master switch, keyboard switch, mouse switch, keyboard/mouse scale float spinners), **Screen Position** (`AdwComboRow` with 10 presets matching `fenboard set position`), **Layout Mode** (Auto / Manual + a Swap button, shown only in Auto), **Manual Layout** (a Cairo **mini-map** you drag the two blocks around in, with collision blocking, plus four integer offset spinners), and **Colors** (three `GtkColorDialogButton` rows with alpha).

Notable internals:
- A **live drag → `set …` IPC** path throttled to ~16 ms so the real overlay tracks the drag without per-frame disk writes (`on_drag_update`, `:230-243`).
- An `initializing` guard so widget construction doesn't fire save callbacks, and a `suppress_spin` guard so drag-driven spin updates don't recurse.
- The mini-map scales itself from the **first monitor's geometry** (`gdk_monitor_get_geometry`, `:509-522`), defaulting to 1920×1080.

### 5.4 `src/config_parser.c` / `.h` (166 + 26 lines) **[read + built]**

**Two different config readers exist** and they are not the same code:
- `config_parser.c` — used by the CLI and GUI. Stores up to `MAX_CONFIG_KEYS` (64) generic key/value pairs plus up to **16** `key =` lines (`keys_list[16]`). `config_write` rewrites the file **in place-ish**: it copies comments and unknown lines verbatim, rewrites known keys, **skips original `key =` lines**, and re-appends all `key =` lines at the end after a blank line. It `mkdir -p`s the parent via `system()`.
- `inputvis.c`'s own private `load_config()` — the overlay's reader. Holds up to **`MAX_KEYS` = 768** key definitions and its own parsing of every field.

So the **CLI/GUI can only persist 16 key definitions while the overlay can hold 768** — an asymmetry (see §9).

### 5.5 `meson.build` (74 lines)

One project (`inputvis` 0.1.0, C11, warning_level=2) building **two executables that share no code**:
- `inputvis` ← `inputvis.c` + generated `xdg-shell` and `wlr-layer-shell` protocol code; deps `wayland-client, cairo, libinput, libudev, libm`.
- `fenboard` ← `src/fenboard.c` + `src/gui.c` + `src/config_parser.c`; deps `gtk4, libadwaita-1, libm`.
- Installs both binaries + `fenboard.desktop`.

**`gtk4` and `libadwaita-1` are unconditional `dependency()` calls**, so **GTK4 libadwaita dev packages are required even to build only the CLI/overlay**, since one `meson setup` configures the whole project. The `xdg-shell` protocol code is generated and compiled but the overlay never uses xdg-shell requests directly.

### 5.6 `install.sh` (508 lines) + `fenboard.desktop`

Bash, `set -euo pipefail`. Two phases: a **preflight** (OS/kernel, distro + package-manager detection, Wayland session, compositor detection via `HYPRLAND_INSTANCE_SIGNATURE` / `pgrep` for sway/wayfire/river, build tools, `pkg-config` library checks with per-distro package-name maps, `/dev/input` access, existing-install + running-process detection) that prints an exact install command for missing deps and aborts on any error; then **build+install** (`meson setup --reconfigure … -Dbuildtype=release`, `ninja`, `sudo ninja install`), sets the **suid bit on `inputvis`** (`chmod u+s`), and writes a default `~/.config/inputvis/config.ini` if none exists. Supports `--check`, `--yes`, `--prefix`, `--uninstall`.

`fenboard.desktop`: `Name=Fenboard`, `Exec=fenboard gui`, `Icon=preferences-desktop-keyboard`, categories `Utility;Settings;`.

### 5.7 `protocols/wlr-layer-shell-unstable-v1.xml` (407 lines)

The **upstream wlroots `wlr-layer-shell-unstable-v1` protocol, v5** (copyright © 2017 Drew DeVault; both interfaces declare `version="5"`; it includes the v3 `destroy`, v4 `on_demand` interactivity, and v5 `set_exclusive_edge` additions). Vendored so the build needs no external protocol package for layer-shell. The client binds it at **v1** only.

### 5.8 The `gh-pages` branch (docs site) **[verified via git]**

24 files: a **built** React 19 + Tailwind static site (`index.html`, `404.html`, hashed `assets/*.js|*.css`, `favicon.svg`, `icons.svg`, self-hosted **Geist** woff2 fonts). Current branding is Fenboard (`<title>Fenboard — Zero-bloat Wayland input overlay</title>`). **The landing-page source is not present on `main`** — `main` has no `package.json`/JSX/TSX anywhere, so only the compiled output is version-controlled, on `gh-pages` alone.

---

## 6. Configuration reference (`config.ini`)

Read by `inputvis.c` at start/reload; read+written by the CLI and GUI.

| Key | Meaning | Default (source) |
|---|---|---|
| `font`, `font_size` | Cairo font for key labels | `Inter`, `16` |
| `scale` | keyboard block scale factor | `1.3` |
| `mouse_scale` | mouse figure scale factor | `1.3` |
| `time_threshold` | µs a key stays "active" after release | `50000` |
| `threshold_life` | **parsed but never used** (see §9) | `150000` |
| `color_active` | pressed fill (RRGGBBAA) | `fde047dd` (yellow) |
| `color_inactive` | **parsed but never used** | `00000000` |
| `color_outline` | key/mouse outline | `99999999` |
| `color_text` | key label colour | `ffffffff` |
| `color_background` | canvas clear colour | `00000000` (transparent) |
| `width`, `height` | initial surface size (auto-overridden after layout) | `350`, `200` |
| `anchor` | `top/bottom/left/right` combos (substring match) | `bottom-left` |
| `margin_top/right/bottom/left` | layer-shell margins | `0/0/18/38` |
| `keyboard`, `mouse` | component toggles (`on`/`true`) | `on`, `on` |
| `layout_mode` | `auto` or `manual` | `auto` |
| `layout_swap` | swap keyboard↔mouse in auto mode | `false` |
| `keyboard_offset_x/y`, `mouse_offset_x/y` | manual-mode positions | `0,0,214,48` |
| `key = label,scancode,x,y,w,h` | key definitions; **scancode is the raw evdev/linux code** | W/A/S/D/SHIFT/SPACE |

The overlay also honours `$XDG_CONFIG_HOME/inputvis/config.ini`; the CLI/GUI do not (see §9).

---

## 7. IPC protocol (`/tmp/inputvis.sock`) **[verified live]**

Newline-terminated text, one request per connection; the overlay replies with one text line.

| Command | Effect | Reply |
|---|---|---|
| `status` | report liveness | `running` |
| `stop` | shut the overlay down | `stopping` |
| `reload` | re-read `config.ini`, rebuild tracked keys, re-apply layout | `ok` |
| `swap` | toggle `layout_swap` | `ok` |
| `set <key> <value>` | live-update `keyboard/mouse/color-*/layout_mode/*_offset_*/position` | `ok` or `error: …` |

**[verified]** I ran the freshly built `./build/inputvis` against the live compositor and `./build/fenboard status` returned `Overlay: running` — the socket path, accept loop and reply parsing all work end-to-end on this host.

---

## 8. Build & run — actually performed here

Toolchain present on this host: gcc 14.2.0, meson 1.7.0, ninja 1.12.1, wayland-scanner; all libs found (`wayland-client 1.23.1`, `cairo 1.18.4`, `libinput 1.28.1`, `libudev 257`, `gtk4 4.18.6`, `libadwaita-1 1.7.6`, `wayland-protocols 1.44`).

```
meson setup build -Dbuildtype=release   # OK, all deps found
ninja -C build                          # OK — inputvis + fenboard both linked
```

`inputvis` built and ran against the live compositor on this host (`WAYLAND_DISPLAY=wayland-0`, `XDG_RUNTIME_DIR=/run/user/1000`), created `/tmp/inputvis.sock` with mode `srw-rw-rw-`, served IPC `status`, and exited cleanly (exit 0 on SIGTERM), removing the socket. **The live session here is KDE Plasma 6.3.6 / KWin (Wayland)** — and `wayland-info` confirms KWin advertises `zwlr_layer_shell_v1` **version 5** (global name 56) plus `wl_compositor` v6 and `wl_shm` v1, which is why the overlay's global check passed (see finding 13 — this contradicts the README's support matrix). **No suid was needed on this machine** because the user is in the `input` group and `/dev/input/event*` are `crw-rw-rw-`.

**Measured memory (real run, idle, one thread, 25 fds):** RSS **11,436 KB (~11.2 MB)**, PSS **3,907 KB (~3.8 MB)**, private dirty **2,432 KB**, VSZ 17,004 KB.

---

## 9. Findings — where docs and source disagree, and real defects

Each is scoped and evidenced. Nothing here is a "the project is wrong" headline; these are the specific deltas.

1. **README: "sub-5MB RSS" — [verified] misleading as written.** Measured **RSS ≈ 11.2 MB** on this host. It is only defensible as **PSS ≈ 3.8 MB** (or private-dirty 2.4 MB). Plain RSS counts the shared cairo/wayland/libinput/udev/freetype/fontconfig pages the process maps, so the sub-5MB number is not an RSS figure on a normal desktop. *Doc value 5 MB (unsourced); measured RSS 11,436 KB / PSS 3,907 KB.*

2. **Two `config.ini` readers that can diverge.** The overlay (`inputvis.c:load_config`) supports **768** key definitions and honours `$XDG_CONFIG_HOME`; the CLI/GUI (`config_parser.c`) supports **16** keys in `keys_list[16]` and the CLI's `get_config_path()` builds the path from **`HOME` only**, ignoring `XDG_CONFIG_HOME`. Set `XDG_CONFIG_HOME` and the overlay reads one file while `fenboard set`/`fenboard gui` read and rewrite another — a silent split-brain. Evidence: `src/config_parser.h:17`, `src/fenboard.c:16-23`, `src/config_parser.c:37-42` vs `inputvis.c:169-174, 225-237`.

3. **`threshold_life` and `color_inactive` are dead config.** Both are defaulted and parsed but **never read anywhere** in `inputvis.c` (grep: only the struct field, the default, and the parse line). `install.sh` even ships both in the generated config, so users can set keys that do nothing. `is_active()` uses only `time_threshold`.

4. **`config_write` is not idempotent — it accumulates blank lines.** It copies blank lines verbatim *and* appends a fresh `"\n"` before the re-emitted `key =` block on every save, and it moves all `key =` lines to the end (orphaning them from their `# Key definitions…` comment). **Evidence — your live file** `~/.config/inputvis/config.ini` already shows four blank lines between the mouse section and the `key =` lines, i.e. it has been rewritten ~4 times. Cosmetic, but it grows unbounded and relocates the keys.

5. **"inputvis needs the suid bit" is environment-specific.** The README and installer present suid as necessary; here it is not (input group + world-readable devices). The installer still unconditionally `chmod u+s`es a **root-owned setuid binary** — worth a conscious decision rather than a default. See the security note in §10.

6. **Seat is hard-coded to `seat0`** (`inputvis.c:1091`). On a machine whose primary seat is not `seat0`, input capture silently yields nothing.

7. **README Architecture block is incomplete**, listing only the 4 C files; it omits `install.sh`, `meson.build`, the vendored protocol XML, the desktop file, and the `gh-pages` docs site. Minor, but it understates the tree.

8. **No `LICENSE` file**, though `README.md` ends with `## License / MIT`. GitHub reports no license. If MIT is intended, the file is missing.

9. **Build needs GTK4/libadwaita even for the CLI/overlay.** `meson.build` calls `dependency('gtk4')` / `dependency('libadwaita-1')` unconditionally and builds both binaries in one project, so you cannot compile just `inputvis`/`fenboard`-CLI on a box without GTK4 dev packages.

10. **`width`/`height` keys are effectively cosmetic.** After the first `configure`, `reconfigure_layout()` always resizes the surface to the computed content bounds, overwriting the configured size. They only affect the very first surface commit.

11. **Machine-generated warnings at build (non-fatal):** `-Wstringop-truncation` on three `strncpy` calls (config_parser.c:68, 93; inputvis.c:232), `-Wsign-compare` (fenboard.c:131), `-Wunused-parameter` (gui.c:91 ×2), and an `-Warray-bounds` at `inputvis.c:1117` on `last_active_state[code]` that is a **false positive** — `code` comes from `tracked_codes`, which `build_tracked_keys()` filters to `< MAX_KEYS`, but the compiler cannot prove it.

12. **Vestigial "smoothing" variables.** `current_kb_ox/oy`, `current_m_ox/oy` exist to interpolate toward `target_*`, but every code path assigns `current = target` immediately (inputvis.c:748-751 and 800-803). There is no easing/animation; live movement comes from repeated IPC `set …` during a GUI drag, not from interpolation. The names imply a feature that isn't there.

13. **README's compositor support matrix is outdated for modern KDE — [verified] contradicted on this host.** `README.md:17` states flatly: "GNOME (Mutter) and KDE (KWin) are **not** supported — they don't implement wlr-layer-shell." The live session on this machine is **KDE Plasma 6.3.6 / KWin (Wayland)**, and `wayland-info` shows KWin advertising **`zwlr_layer_shell_v1` version 5** — the very global the README says KWin lacks. The freshly-built overlay bound it and ran to exit 0. The accurate statement is "requires any compositor that advertises `zwlr_layer_shell_v1`", which contemporary KWin now does. Whether the surface is *visually* honoured by KWin was not confirmed (see §11).

---

## 10. Security notes (read before distributing)

- **The IPC socket is world-accessible.** `setup_socket()` `chmod(SOCK_PATH, 0666)` on `/tmp/inputvis.sock` (`inputvis.c:927`). Any local user/sandbox that can reach `/tmp` can `stop`/`reload`/`swap` the overlay and change its colours, layout mode and positions — and `fenboard set …` writes to the owner's config. If this is a single-user box it is low risk; on a shared host it is an unauthenticated local control channel.
- **Setuid + user-owned config.** `install.sh` sets `chmod u+s` on `inputvis`. The program reads a config file from the invoking user's `$HOME` and connects to a world-writable socket. The binary itself does not drop privileges; the suid bit is only about `/dev/input` access. Prefer the **`input` group** (or a udev/uaccess rule) over suid where possible — this host already proves the group approach works.
- **`config_write` shells out** with `system("mkdir -p \"%s\"")` (`config_parser.c:96-99`) and uses `dirname()` on a mutable buffer. The path is derived from `$HOME`/`XDG_CONFIG_HOME`, so exploitation is constrained, but a shell-out on a config write is a smell.

---

## 11. What I could not verify (honest gaps)

- **Key→keycode correctness against a real keyboard press.** I built and ran the overlay but did not synthesise input events, so I did not empirically confirm that pressing `W` lights the `W` box. The HEAD commit *did* fix the mapping (`libinput_event_keyboard_get_key()` no longer `+ 8`, and defaults changed from X11-style codes 25/38/39/40/50/65 to evdev 17/30/31/32/42/57), which is consistent, but it is **source-verified, not press-verified**.
- **The 60 fps cap and skip-no-change behaviour under load** — read from the loop logic, not measured with an fps probe.
- **Multi-monitor / multi-seat behaviour** — not tested; the seat is hard-coded and the GUI mini-map uses only the first monitor.
- **Whether KWin actually *displays* the layer surface.** The overlay passed the `zwlr_layer_shell_v1` check and ran, but I did not visually confirm a window appeared on the (KDE/KWin) desktop — KWin advertising the global does not guarantee it honours an unanchored-in-surface overlay the way wlroots compositors do.
- **The `gh-pages` site rendering** — inspected as files, not loaded in a browser.
- **Anything on branches other than `main` at HEAD** was only inspected at the tree/document level (the built site), not audited line-by-line.

---

## 12. Quick reference

```
# Build
meson setup build -Dbuildtype=release && ninja -C build

# Run / control
inputvis                         # start overlay directly
fenboard start|stop|toggle|status|swap|reload|config
fenboard set color-active ff0000ff
fenboard set position bottom-right
fenboard gui                     # GTK4 configurator
./install.sh [--check|--yes|--prefix /usr|--uninstall]

# Autostart (Hyprland)
exec-once = inputvis

# Files
~/.config/inputvis/config.ini    # config (overlay also honours $XDG_CONFIG_HOME)
/tmp/inputvis.sock               # IPC (mode 0666)
```

**One-line model:** a ~1.2k-line C program that reads `/dev/input` through libinput and paints a Cairo keyboard+mouse picture onto a click-through `wlr-layer-shell` overlay, driven at runtime over a tiny Unix-socket IPC by a GTK4 settings app and a `fenboard` CLI that share one INI file.
