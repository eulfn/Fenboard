project('inputvis', 'c',
  version : '0.1.0',
  default_options : ['c_std=c11', 'warning_level=2'],
)

cc = meson.get_compiler('c')

wayland_client = dependency('wayland-client')
cairo          = dependency('cairo')
libinput       = dependency('libinput')
libudev        = dependency('libudev')

wayland_scanner = find_program('wayland-scanner')
wayland_protos  = dependency('wayland-protocols')
wl_proto_dir    = wayland_protos.get_variable('pkgdatadir')

# xdg-shell protocol (required by wlr-layer-shell)
xdg_shell_xml = wl_proto_dir / 'stable' / 'xdg-shell' / 'xdg-shell.xml'

xdg_shell_c = custom_target(
  'xdg-shell-protocol-code',
  input  : xdg_shell_xml,
  output : 'xdg-shell-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

xdg_shell_h = custom_target(
  'xdg-shell-client-header',
  input  : xdg_shell_xml,
  output : 'xdg-shell-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)

# wlr-layer-shell protocol (vendored)
wlr_layer_shell_xml = files('protocols/wlr-layer-shell-unstable-v1.xml')

wlr_layer_shell_c = custom_target(
  'wlr-layer-shell-protocol-code',
  input  : wlr_layer_shell_xml,
  output : 'wlr-layer-shell-unstable-v1-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

wlr_layer_shell_h = custom_target(
  'wlr-layer-shell-client-header',
  input  : wlr_layer_shell_xml,
  output : 'wlr-layer-shell-unstable-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)

m_dep = cc.find_library('m', required : false)

executable('inputvis',
  'inputvis.c',
  'src/match_timer.c',
  'src/gamepad.c',
  xdg_shell_c,
  xdg_shell_h,
  wlr_layer_shell_c,
  wlr_layer_shell_h,
  dependencies : [wayland_client, cairo, libinput, libudev, m_dep],
  install : true,
)

# GUI is optional: without gtk4/libadwaita, fenboard is built as CLI-only.
gtk_dep = dependency('gtk4', required : get_option('gui'))
adw_dep = dependency('libadwaita-1', required : get_option('gui'))
have_gui = gtk_dep.found() and adw_dep.found()

fenboard_src = ['src/fenboard.c', 'src/config_parser.c']
fenboard_deps = [m_dep]
fenboard_args = []
if have_gui
  fenboard_src += 'src/gui.c'
  fenboard_deps += [gtk_dep, adw_dep]
  fenboard_args += '-DHAVE_GUI'
endif

executable('fenboard',
  fenboard_src,
  dependencies: fenboard_deps,
  c_args: fenboard_args,
  install: true
)

if have_gui
  install_data('fenboard.desktop', install_dir: get_option('datadir') / 'applications')
endif

test('match_timer', executable('test_match_timer',
  'tests/test_match_timer.c', 'src/match_timer.c',
  include_directories : include_directories('src')))

test('gamepad', executable('test_gamepad',
  'tests/test_gamepad.c', 'src/gamepad.c',
  include_directories : include_directories('src'),
  dependencies : m_dep))
