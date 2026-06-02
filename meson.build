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
  xdg_shell_c,
  xdg_shell_h,
  wlr_layer_shell_c,
  wlr_layer_shell_h,
  dependencies : [wayland_client, cairo, libinput, libudev, m_dep],
  install : true,
)

gtk_dep = dependency('gtk4')
adw_dep = dependency('libadwaita-1')

executable('fenboard',
  'src/fenboard.c',
  'src/gui.c',
  'src/config_parser.c',
  dependencies: [gtk_dep, adw_dep, m_dep],
  install: true
)

install_data('fenboard.desktop', install_dir: get_option('datadir') / 'applications')
