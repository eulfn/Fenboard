# Fenboard

A zero-bloat Wayland input overlay that visualizes keyboard and mouse inputs in real time. Built for screen recording with GPU Screen Recorder on wlr-layer-shell compositors (Hyprland, Sway, etc.).

## Features

- **Single-binary C overlay** — sub-5MB RSS, 60fps-capped, double-buffered rendering
- **Native Wayland** — `wlr-layer-shell` overlay with click-through transparency
- **GTK4/Libadwaita configurator** — visual settings GUI with live drag-to-position
- **CLI control** — `fenboard start/stop/toggle/set/swap/reload`
- **IPC** — Unix socket at `/tmp/inputvis.sock` for runtime config changes
- **Cairo rendering** — Bezier-curve mouse shapes, rounded keyboard keys, configurable colors

## Requirements

**Compositor:** Any wlr-layer-shell compositor (Hyprland, Sway, Wayfire, river, labwc)
> GNOME (Mutter) and KDE (KWin) are **not** supported — they don't implement wlr-layer-shell.

**Dependencies:**

| Library | Arch | Debian/Ubuntu | Fedora |
|---------|------|---------------|--------|
| wayland-client | `wayland` | `libwayland-dev` | `wayland-devel` |
| wayland-protocols | `wayland-protocols` | `wayland-protocols` | `wayland-protocols-devel` |
| cairo | `cairo` | `libcairo2-dev` | `cairo-devel` |
| libinput | `libinput` | `libinput-dev` | `libinput-devel` |
| libudev | `systemd-libs` | `libudev-dev` | `systemd-devel` |
| gtk4 | `gtk4` | `libgtk-4-dev` | `gtk4-devel` |
| libadwaita | `libadwaita` | `libadwaita-1-dev` | `libadwaita-devel` |
| meson + ninja | `meson` | `meson ninja-build` | `meson ninja-build` |

## Install

The installer checks your system environment and compatibility before building:

```sh
git clone https://github.com/eulfn/Fenboard.git
cd Fenboard
./install.sh
```

Options:
```sh
./install.sh --check        # Run compatibility checks only (no install)
./install.sh --yes          # Skip confirmation prompt
./install.sh --prefix /usr  # Custom install prefix (default: /usr)
./install.sh --uninstall    # Remove installed files
```

### Manual Build

```sh
meson setup build -Dbuildtype=release
ninja -C build
sudo cp build/inputvis /usr/bin/inputvis
sudo chmod u+s /usr/bin/inputvis
sudo cp build/fenboard /usr/bin/fenboard
```

> `inputvis` needs the suid bit (`chmod u+s`) to read `/dev/input/*` devices.

## Usage

```sh
inputvis              # Start the overlay directly
fenboard gui          # Open the GTK4 configurator
fenboard toggle       # Toggle overlay on/off
fenboard stop         # Stop the overlay
fenboard status       # Check if overlay is running
fenboard swap         # Swap keyboard ↔ mouse positions
fenboard set color-active ff0000ff   # Set active color (RRGGBBAA)
fenboard reload       # Reload config from disk
```

### Autostart (Hyprland)

```
exec-once = inputvis
```

## Configuration

Config file: `~/.config/inputvis/config.ini`

```ini
# Appearance
font = Inter
font_size = 16
scale = 1.3

# Colors (RRGGBBAA hex)
color_active = fde047dd
color_outline = 99999999
color_text = ffffffff

# Position
anchor = bottom-left
margin_bottom = 220
margin_left = 18

# Components
keyboard = on
mouse = on

# Key definitions: label,scancode,x,y,w,h
key = W,17,76,10,60,60
key = A,30,10,76,60,60
key = S,31,76,76,60,60
key = D,32,142,76,60,60
key = SHIFT,42,10,142,86,45
key = SPACE,57,102,142,100,45
```

## Architecture

```
inputvis.c          → C overlay binary (Wayland + Cairo + libinput)
src/fenboard.c      → CLI entry point
src/gui.c           → GTK4/Libadwaita configurator
src/config_parser.c → Shared INI config reader/writer
```

## License

MIT
