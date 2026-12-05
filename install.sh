#!/usr/bin/env bash
#
# Fenboard (inputvis) — Install Script
# https://github.com/eulfn/Fenboard
#
# Performs full environment/compatibility checks before building
# and installing the Wayland input overlay + GTK4 configurator.
#
set -euo pipefail

# ── Colors ─────────────────────────────────────────────────────
RED='\033[0;31m'; GREEN='\033[0;32m'; YELLOW='\033[1;33m'
CYAN='\033[0;36m'; BOLD='\033[1m'; DIM='\033[2m'; RESET='\033[0m'

ok()   { echo -e "  ${GREEN}✓${RESET} $1"; }
warn() { echo -e "  ${YELLOW}!${RESET} $1"; }
fail() { echo -e "  ${RED}✗${RESET} $1"; }
info() { echo -e "  ${CYAN}→${RESET} $1"; }
header() { echo -e "\n${BOLD}$1${RESET}"; }

ERRORS=0
WARNINGS=0

check_pass() { ok "$1"; }
check_warn() { warn "$1"; WARNINGS=$((WARNINGS + 1)); }
check_fail() { fail "$1"; ERRORS=$((ERRORS + 1)); }

# ── Parse Arguments ────────────────────────────────────────────
PREFIX="/usr"
SKIP_CONFIRM=false
UNINSTALL=false

usage() {
    echo "Usage: $0 [OPTIONS]"
    echo ""
    echo "Options:"
    echo "  --prefix PATH   Install prefix (default: /usr)"
    echo "  --yes, -y       Skip confirmation prompt"
    echo "  --uninstall      Remove installed files"
    echo "  --check          Run compatibility checks only (no install)"
    echo "  --help, -h       Show this help"
    exit 0
}

CHECK_ONLY=false
while [[ $# -gt 0 ]]; do
    case "$1" in
        --prefix)    PREFIX="$2"; shift 2 ;;
        --yes|-y)    SKIP_CONFIRM=true; shift ;;
        --uninstall) UNINSTALL=true; shift ;;
        --check)     CHECK_ONLY=true; shift ;;
        --help|-h)   usage ;;
        *)           echo "Unknown option: $1"; usage ;;
    esac
done

# ── Uninstall ──────────────────────────────────────────────────
if $UNINSTALL; then
    header "Uninstalling Fenboard"
    BINS=("$PREFIX/bin/inputvis" "$PREFIX/bin/fenboard")
    DESKTOP="$PREFIX/share/applications/fenboard.desktop"
    for f in "${BINS[@]}" "$DESKTOP"; do
        if [[ -f "$f" ]]; then
            info "Removing $f"
            sudo rm -f "$f"
            ok "Removed $f"
        else
            info "$f not found (skipped)"
        fi
    done
    echo -e "\n${GREEN}Uninstall complete.${RESET}"
    exit 0
fi

# ══════════════════════════════════════════════════════════════
#  PHASE 1: Environment & Compatibility Checks
# ══════════════════════════════════════════════════════════════

echo ""
echo -e "${BOLD}╔═══════════════════════════════════════════════════╗${RESET}"
echo -e "${BOLD}║         Fenboard Installer — Preflight Check      ║${RESET}"
echo -e "${BOLD}╚═══════════════════════════════════════════════════╝${RESET}"

# ── 1. Operating System ───────────────────────────────────────
header "1. Operating System"

if [[ "$(uname -s)" != "Linux" ]]; then
    check_fail "Fenboard requires Linux (detected: $(uname -s))"
else
    check_pass "Linux kernel $(uname -r)"
fi

# Detect distro
DISTRO="unknown"
DISTRO_ID=""
PKG_MGR=""
if [[ -f /etc/os-release ]]; then
    # shellcheck source=/dev/null
    source /etc/os-release
    DISTRO="${PRETTY_NAME:-$NAME}"
    DISTRO_ID="${ID:-unknown}"

    # Detect package manager
    if command -v pacman &>/dev/null; then
        PKG_MGR="pacman"
    elif command -v apt &>/dev/null; then
        PKG_MGR="apt"
    elif command -v dnf &>/dev/null; then
        PKG_MGR="dnf"
    elif command -v zypper &>/dev/null; then
        PKG_MGR="zypper"
    fi
    check_pass "Distro: $DISTRO (pkg: ${PKG_MGR:-none detected})"
else
    check_warn "Cannot detect distribution (/etc/os-release missing)"
fi

# ── 2. Display Server ────────────────────────────────────────
header "2. Display Server"

if [[ -n "${WAYLAND_DISPLAY:-}" ]]; then
    check_pass "Wayland session active (WAYLAND_DISPLAY=$WAYLAND_DISPLAY)"
elif [[ -n "${DISPLAY:-}" ]]; then
    check_fail "X11 session detected — Fenboard requires Wayland"
    info "Set your session to Wayland and try again"
else
    check_warn "No display session detected (headless build is fine)"
fi

# ── 3. Compositor Compatibility ───────────────────────────────
header "3. Compositor (wlr-layer-shell)"

COMPOSITOR=""
if [[ -n "${HYPRLAND_INSTANCE_SIGNATURE:-}" ]]; then
    COMPOSITOR="Hyprland"
    check_pass "Hyprland detected — full wlr-layer-shell support"
elif pgrep -x sway &>/dev/null; then
    COMPOSITOR="Sway"
    check_pass "Sway detected — full wlr-layer-shell support"
elif pgrep -x wayfire &>/dev/null; then
    COMPOSITOR="Wayfire"
    check_pass "Wayfire detected — wlr-layer-shell supported"
elif pgrep -x river &>/dev/null; then
    COMPOSITOR="river"
    check_pass "river detected — wlr-layer-shell supported"
elif [[ -n "${WAYLAND_DISPLAY:-}" ]]; then
    COMPOSITOR="unknown"
    check_warn "Unknown Wayland compositor — may lack wlr-layer-shell support"
    info "Fenboard requires a compositor implementing wlr-layer-shell-unstable-v1"
    info "Supported: Hyprland, Sway, Wayfire, river, labwc, etc."
    info "NOT supported: GNOME (Mutter), KDE (KWin)"
else
    check_warn "No compositor detected (headless build is fine)"
fi

# ── 4. Build Tools ────────────────────────────────────────────
header "4. Build Tools"

MISSING_BUILD=()

for tool in meson ninja cc pkg-config wayland-scanner; do
    if command -v "$tool" &>/dev/null; then
        ver=$("$tool" --version 2>/dev/null | head -1) || ver="(version unknown)"
        check_pass "$tool — $ver"
    else
        # ninja is sometimes named ninja-build
        if [[ "$tool" == "ninja" ]] && command -v ninja-build &>/dev/null; then
            ver=$(ninja-build --version 2>/dev/null | head -1) || ver=""
            check_pass "$tool (as ninja-build) — $ver"
        else
            check_fail "$tool — not found"
            MISSING_BUILD+=("$tool")
        fi
    fi
done

# ── 5. Library Dependencies ──────────────────────────────────
header "5. Library Dependencies"

# Map pkg-config names → human-readable names → distro packages
declare -A LIB_NAMES=(
    [wayland-client]="Wayland client library"
    [wayland-protocols]="Wayland protocol definitions"
    [cairo]="Cairo 2D graphics library"
    [libinput]="libinput input device library"
    [libudev]="udev device manager library"
    [gtk4]="GTK4 toolkit"
    [libadwaita-1]="Libadwaita (GNOME/GTK4 adaptive widgets)"
)

# Package names per distro
declare -A PKG_ARCH=(
    [wayland-client]="wayland"
    [wayland-protocols]="wayland-protocols"
    [cairo]="cairo"
    [libinput]="libinput"
    [libudev]="systemd-libs"
    [gtk4]="gtk4"
    [libadwaita-1]="libadwaita"
)

declare -A PKG_DEBIAN=(
    [wayland-client]="libwayland-dev"
    [wayland-protocols]="wayland-protocols"
    [cairo]="libcairo2-dev"
    [libinput]="libinput-dev"
    [libudev]="libudev-dev"
    [gtk4]="libgtk-4-dev"
    [libadwaita-1]="libadwaita-1-dev"
)

declare -A PKG_FEDORA=(
    [wayland-client]="wayland-devel"
    [wayland-protocols]="wayland-protocols-devel"
    [cairo]="cairo-devel"
    [libinput]="libinput-devel"
    [libudev]="systemd-devel"
    [gtk4]="gtk4-devel"
    [libadwaita-1]="libadwaita-devel"
)

MISSING_LIBS=()
MISSING_PKG_NAMES=()

for lib in wayland-client wayland-protocols cairo libinput libudev gtk4 libadwaita-1; do
    name="${LIB_NAMES[$lib]}"
    if pkg-config --exists "$lib" 2>/dev/null; then
        ver=$(pkg-config --modversion "$lib" 2>/dev/null) || ver="?"
        check_pass "$name ($lib $ver)"
    else
        if [[ $lib == gtk4 || $lib == libadwaita-1 ]]; then
            check_warn "$name ($lib) — not found, GUI will be skipped (CLI + overlay still build)"
        else
            check_fail "$name ($lib) — not found"
        fi
        MISSING_LIBS+=("$lib")
        # Suggest package name based on distro
        case "$PKG_MGR" in
            pacman) MISSING_PKG_NAMES+=("${PKG_ARCH[$lib]:-$lib}") ;;
            apt)    MISSING_PKG_NAMES+=("${PKG_DEBIAN[$lib]:-$lib}") ;;
            dnf)    MISSING_PKG_NAMES+=("${PKG_FEDORA[$lib]:-$lib}") ;;
            *)      MISSING_PKG_NAMES+=("$lib") ;;
        esac
    fi
done

# ── 6. Input Device Access ───────────────────────────────────
header "6. Input Device Access"

NEED_INPUT_GROUP=false
if [[ -r /dev/input/event0 ]] 2>/dev/null; then
    check_pass "/dev/input/* is readable by current user"
elif id -nG 2>/dev/null | grep -qw input; then
    check_pass "User is in 'input' group"
else
    NEED_INPUT_GROUP=true
    check_warn "Cannot read /dev/input/* — installer will add $USER to the 'input' group (re-login needed)"
fi

# ── 7. Existing Installation ─────────────────────────────────
header "7. Existing Installation"

if command -v inputvis &>/dev/null; then
    existing=$(command -v inputvis)
    check_warn "inputvis already installed at $existing — will be overwritten"
else
    check_pass "No existing inputvis installation found"
fi

if pgrep -x inputvis &>/dev/null; then
    check_warn "inputvis is currently running (PID $(pgrep -x inputvis)) — will be stopped before install"
else
    check_pass "No running inputvis process"
fi

# ══════════════════════════════════════════════════════════════
#  RESULTS SUMMARY
# ══════════════════════════════════════════════════════════════

header "Preflight Summary"
echo ""

if [[ $ERRORS -gt 0 ]]; then
    echo -e "  ${RED}${BOLD}$ERRORS error(s)${RESET}, ${YELLOW}$WARNINGS warning(s)${RESET}"
else
    echo -e "  ${GREEN}${BOLD}0 errors${RESET}, ${YELLOW}$WARNINGS warning(s)${RESET}"
fi

# Show install commands for missing packages
if [[ ${#MISSING_BUILD[@]} -gt 0 || ${#MISSING_LIBS[@]} -gt 0 ]]; then
    echo ""
    header "Missing Dependencies"

    ALL_MISSING=("${MISSING_PKG_NAMES[@]}")
    for tool in "${MISSING_BUILD[@]}"; do
        case "$PKG_MGR" in
            pacman)
                case "$tool" in
                    meson) ALL_MISSING+=("meson") ;;
                    ninja) ALL_MISSING+=("ninja") ;;
                    cc)    ALL_MISSING+=("gcc") ;;
                    pkg-config) ALL_MISSING+=("pkgconf") ;;
                    wayland-scanner) ALL_MISSING+=("wayland") ;;
                esac ;;
            apt)
                case "$tool" in
                    meson) ALL_MISSING+=("meson") ;;
                    ninja) ALL_MISSING+=("ninja-build") ;;
                    cc)    ALL_MISSING+=("gcc") ;;
                    pkg-config) ALL_MISSING+=("pkg-config") ;;
                    wayland-scanner) ALL_MISSING+=("libwayland-dev") ;;
                esac ;;
            dnf)
                case "$tool" in
                    meson) ALL_MISSING+=("meson") ;;
                    ninja) ALL_MISSING+=("ninja-build") ;;
                    cc)    ALL_MISSING+=("gcc") ;;
                    pkg-config) ALL_MISSING+=("pkgconf") ;;
                    wayland-scanner) ALL_MISSING+=("wayland-devel") ;;
                esac ;;
            *) ALL_MISSING+=("$tool") ;;
        esac
    done

    # Deduplicate
    UNIQUE_MISSING=($(printf '%s\n' "${ALL_MISSING[@]}" | sort -u))

    case "$PKG_MGR" in
        pacman) info "sudo pacman -S ${UNIQUE_MISSING[*]}" ;;
        apt)    info "sudo apt install ${UNIQUE_MISSING[*]}" ;;
        dnf)    info "sudo dnf install ${UNIQUE_MISSING[*]}" ;;
        *)      info "Install: ${UNIQUE_MISSING[*]}" ;;
    esac
    echo ""
fi

# Abort if errors
if [[ $ERRORS -gt 0 ]]; then
    echo -e "  ${RED}Cannot proceed with $ERRORS unresolved error(s).${RESET}"
    echo -e "  ${DIM}Install missing dependencies and re-run this script.${RESET}"
    exit 1
fi

if $CHECK_ONLY; then
    echo -e "\n  ${GREEN}All checks passed.${RESET} Re-run without ${BOLD}--check${RESET} to install."
    exit 0
fi

# ══════════════════════════════════════════════════════════════
#  PHASE 2: Build & Install
# ══════════════════════════════════════════════════════════════

echo ""
header "Ready to Install"
echo ""
info "Install prefix: $PREFIX"
info "Binaries: $PREFIX/bin/inputvis, $PREFIX/bin/fenboard"
info "Desktop: $PREFIX/share/applications/fenboard.desktop"
$NEED_INPUT_GROUP && info "$USER will be added to the 'input' group for /dev/input access"
echo ""

if ! $SKIP_CONFIRM; then
    read -rp "  Proceed with build and install? [Y/n] " answer
    case "$answer" in
        [Nn]*) echo "Aborted."; exit 0 ;;
    esac
fi

# Stop running instance
if pgrep -x inputvis &>/dev/null; then
    info "Stopping running inputvis..."
    if [[ -S /tmp/inputvis.sock ]]; then
        python3 -c "
import socket
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s.connect('/tmp/inputvis.sock')
s.send(b'stop\n')
s.close()
" 2>/dev/null || true
        sleep 0.5
    fi
    pkill -x inputvis 2>/dev/null || true
    sleep 0.3
    ok "Stopped running instance"
fi

# Determine source directory (script may be run from repo root or via curl)
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
if [[ -f "$SCRIPT_DIR/inputvis.c" && -f "$SCRIPT_DIR/meson.build" ]]; then
    SRC_DIR="$SCRIPT_DIR"
else
    # Running from outside repo — look for current directory
    if [[ -f "./inputvis.c" && -f "./meson.build" ]]; then
        SRC_DIR="$(pwd)"
    else
        fail "Cannot find Fenboard source files."
        info "Run this script from the Fenboard repository root."
        exit 1
    fi
fi

cd "$SRC_DIR"

# Build
header "Building"
echo ""

if [[ -d build ]]; then
    info "Reconfiguring existing build directory..."
    meson setup build --reconfigure --prefix="$PREFIX" -Dbuildtype=release 2>&1 | sed 's/^/  /'
else
    info "Configuring build..."
    meson setup build --prefix="$PREFIX" -Dbuildtype=release 2>&1 | sed 's/^/  /'
fi
echo ""

info "Compiling..."
ninja -C build 2>&1 | sed 's/^/  /'
echo ""
ok "Build successful"

# Install
header "Installing"
echo ""

info "Installing binaries and desktop file..."
sudo ninja -C build install 2>&1 | sed 's/^/  /'
echo ""

# /dev/input access via the 'input' group, not a setuid-root binary
INPUTVIS_BIN="$PREFIX/bin/inputvis"
[[ -u "$INPUTVIS_BIN" ]] && sudo chmod u-s "$INPUTVIS_BIN"
if $NEED_INPUT_GROUP; then
    info "Adding $USER to the 'input' group..."
    sudo usermod -aG input "$USER"
    ok "Added — log out and back in for it to take effect"
fi

# Create default config if none exists
CONFIG_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/inputvis"
if [[ ! -f "$CONFIG_DIR/config.ini" ]]; then
    info "Creating default config at $CONFIG_DIR/config.ini..."
    mkdir -p "$CONFIG_DIR"
    cat > "$CONFIG_DIR/config.ini" << 'EOF'
# Fenboard (inputvis) configuration
font = Inter
font_size = 16
scale = 1.3
time_threshold = 50000

# Colors (RRGGBBAA hex)
color_active = fde047dd
color_outline = 99999999
color_text = ffffffff
color_background = 00000000

# Surface dimensions
width = 350
height = 200

# Overlay position (layer-shell anchoring)
anchor = bottom-left
margin_bottom = 220
margin_left = 18

# Component toggles
keyboard = on
mouse = on

# Layout
layout_mode = auto
layout_swap = false

# Key definitions: label,scancode,x,y,w,h
key = W,17,76,10,60,60
key = A,30,10,76,60,60
key = S,31,76,76,60,60
key = D,32,142,76,60,60
key = SHIFT,42,10,142,86,45
key = SPACE,57,102,142,100,45

# Mouse section
mouse_offset_x = 214
mouse_offset_y = 48
mouse_scale = 1.3
EOF
    ok "Default config created"
else
    ok "Config already exists at $CONFIG_DIR/config.ini"
fi

# ══════════════════════════════════════════════════════════════
#  DONE
# ══════════════════════════════════════════════════════════════

echo ""
echo -e "${BOLD}╔═══════════════════════════════════════════════════╗${RESET}"
echo -e "${BOLD}║          Fenboard installed successfully!         ║${RESET}"
echo -e "${BOLD}╚═══════════════════════════════════════════════════╝${RESET}"
echo ""
echo -e "  ${BOLD}Quick Start:${RESET}"
echo -e "    ${CYAN}inputvis${RESET}              Start the overlay"
echo -e "    ${CYAN}fenboard gui${RESET}          Open the configurator"
echo -e "    ${CYAN}fenboard toggle${RESET}       Toggle overlay on/off"
echo -e "    ${CYAN}fenboard set ...${RESET}      Change settings live"
echo ""
echo -e "  ${BOLD}Autostart (Hyprland):${RESET}"
echo -e "    Add to your config:  ${DIM}exec-once = inputvis${RESET}"
echo ""
echo -e "  ${BOLD}Config:${RESET}  ${DIM}$CONFIG_DIR/config.ini${RESET}"
echo -e "  ${BOLD}Docs:${RESET}    ${DIM}https://github.com/eulfn/Fenboard${RESET}"
echo ""
