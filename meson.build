project('slynx', 'c',
  version : '0.7.0',
  license : 'GPL-3.0-or-later',
  meson_version : '>= 0.60',
  default_options : ['c_std=gnu11', 'warning_level=2', 'b_pie=true'])

# slynx depends on X11 and nothing else: no GTK, no GLib
x11 = dependency('x11')
xi = dependency('xi')                   # XInput2: fingers vs. the mouse (lib/touch.c)
xft = dependency('xft')
xrender = dependency('xrender')
fontconfig = dependency('fontconfig')    # font families, font names (Xft uses it anyway)
xcomposite = dependency('xcomposite')    # other windows' pictures (sx_draw_window)
libpng = dependency('libpng')            # PNG icons (the system's: it gets its fixes there)
# the keyring's Argon2id (lib/crypt.c) came with OpenSSL 3.2, its Secret Service sessions use 3.0's
# calls. With OpenSSL 1.1.1 (Slackware 15.0) libargon2 makes the same keys (the same files, an
# upgrade opens them) and the sessions take 1.1.1's own calls (-DSLYNX_OPENSSL11). Neither there:
# -Dkeyring=disabled (no keyring, no slynxvault; the rest needs 1.1.1). One clear sentence instead
# of a page of compiler errors
crypto32 = dependency('libcrypto', version : '>=3.2', required : false).found()
argon2 = dependency('libargon2', required : false)
old_ok = not crypto32 and argon2.found() and dependency('libcrypto', version : '>=1.1.1', required : false).found()
keyring = get_option('keyring').enabled() or (get_option('keyring').auto() and (crypto32 or old_ok))
if keyring and not crypto32 and not old_ok
  error('slynx needs OpenSSL 3.2 or newer for the keyring and slynxvault (Slackware -current, Debian 13, Arch), ' +
        'or OpenSSL 1.1.1 with libargon2 (Slackware 15.0: l/argon2). Without either: meson setup build -Dkeyring=disabled')
endif
argon2_dep = []                         # 3.2: OpenSSL's own Argon2id, nothing more
if keyring and not crypto32
  add_project_arguments('-DSLYNX_OPENSSL11', language : 'c')
  argon2_dep = [argon2]
endif
if not keyring
  if not dependency('libcrypto', version : '>=1.1.1', required : false).found()
    error('slynx needs OpenSSL 1.1.1 or newer.')
  endif
  add_project_arguments('-DSLYNX_NO_KEYRING', language : 'c')
endif

cc = meson.get_compiler('c')
m = cc.find_library('m', required : false)

# Hardening, as millerX 0.8.6 (rizitis, issue #5): stack protector, full RELRO, PIE (above, for new
# build folders). FORTIFY needs optimisation (glibc warns at -O0) and is left to the builder's own
# CFLAGS if they set it. Only flags the compiler knows.
add_project_arguments(cc.get_supported_arguments('-fstack-protector-strong'), language : 'c')
if get_option('optimization') != '0' and not ' '.join(get_option('c_args')).contains('_FORTIFY_SOURCE')
  add_project_arguments('-D_FORTIFY_SOURCE=2', language : 'c')
endif
add_project_link_arguments(cc.get_supported_link_arguments('-Wl,-z,relro', '-Wl,-z,now'), language : 'c')

# where the installed files are (the theme that comes with slynx …)
add_project_arguments('-DSLYNX_DATADIR="' + (get_option('prefix') / get_option('datadir') / 'slynx') + '"',
  language : 'c')
# not installed (tried from the build folder): the themes from the source tree (lib/theme.c)
add_project_arguments('-DSLYNX_SOURCE_THEMES="' + (meson.project_source_root() / 'data' / 'themes') + '"',
  language : 'c')

# the translations (po/): every slynx program reads them from here
add_project_arguments('-DSLYNX_LOCALEDIR="' + (get_option('prefix') / get_option('localedir')) + '"',
  language : 'c')

# the programs' function names in crash.log's stacks (lib/crash.c): a bit bigger, no slower
add_project_link_arguments('-rdynamic', language : 'c')

# libslynx: the toolkit, growing one element at a time
inc = include_directories('lib')
# one shared library for every slynx program: libslynx.so.0 (lib/libslynx.map: only its public
# names are seen from outside). libdbus goes with it: the build resolves every name at start (-z now)
libslynx_map = meson.current_source_dir() / 'lib' / 'libslynx.map'
# which slynx this is (lib/version.c): the version; when (SOURCE_DATE_EPOCH if a distro sets it, so
# builds stay the same) and on what it was built (the distro and the processor, never the machine's
# name); and where from, as git says it at every build (a tarball: the version)
build_info = configuration_data()
build_info.set_quoted('SX_VERSION_NUM', meson.project_version())
build_info.set_quoted('SX_BUILT', run_command('sh', '-c',
  'date -u -d "@${SOURCE_DATE_EPOCH:-$(date +%s)}" "+%Y-%m-%d %H:%M UTC" 2>/dev/null || date -u "+%Y-%m-%d %H:%M UTC"',
  check : false).stdout().strip())
build_info.set_quoted('SX_BUILT_ON', run_command('sh', '-c',
  '. /etc/os-release 2>/dev/null; n="${PRETTY_NAME:-${NAME:-Linux}}"; a=$(uname -m); ' +
  'case "$n" in *"$a"*) printf "%s" "$n" ;; *) printf "%s, %s" "$n" "$a" ;; esac',
  check : false).stdout().strip())
configure_file(output : 'sx_build.h', configuration : build_info)
version_git = vcs_tag(input : 'lib/version-git.h.in', output : 'sx_version_git.h',
  command : ['git', '-C', meson.project_source_root(), 'describe', '--tags', '--dirty', '--match', 'v*'],
  fallback : meson.project_version())
libslynx = shared_library('slynx',
  'lib/version.c', version_git, 'lib/w_menubar.c',
  'lib/app.c', 'lib/theme.c', 'lib/window.c', 'lib/draw.c', 'lib/widget.c',
  'lib/pointer.c',
  'lib/w_basic.c', 'lib/w_input.c', 'lib/w_wheel.c', 'lib/w_text.c', 'lib/w_code.c', 'lib/indent.c', 'lib/find.c', 'lib/w_grip.c', 'lib/clip.c', 'lib/dnd.c', 'lib/temperature.c', 'lib/apps.c', 'lib/spawn.c', 'lib/run.c', 'lib/crontab.c', 'lib/str.c', 'lib/json.c', 'lib/dbus.c', 'lib/tray.c', 'lib/one.c', 'lib/settings.c', 'lib/quiet.c', 'lib/w_list.c', 'lib/menu.c', 'lib/w_fold.c',
  'lib/w_sidebar.c', 'lib/scroll.c', 'lib/w_suggest.c', 'lib/w_font.c', 'lib/w_color.c', 'lib/w_colorpick.c', 'lib/palette.c', 'lib/termtheme.c', 'lib/notify.c', 'lib/w_preview.c', 'lib/w_cake.c', 'lib/w_tabs.c', 'lib/ask.c', 'lib/trash.c', 'lib/w_thumb.c', 'lib/image.c', 'lib/icon.c', 'lib/saver.c', 'lib/fortune.c', 'lib/text.c', 'lib/pic.c', 'lib/crash.c', 'lib/w_tree.c', 'lib/tip.c', 'lib/touch.c', 'lib/sysinfo.c', 'lib/gpu.c', 'lib/secret.c', 'lib/servers.c', 'lib/crypt.c', 'lib/contacts.c', 'lib/tags.c',
  dependencies : [x11, xi, xft, xrender, fontconfig, xcomposite, libpng, dependency('libjpeg'), dependency('libwebp'), m,
                  meson.get_compiler('c').find_library('dl', required : false),    # glibc before 2.34 (pointer.c)
                  dependency('xrandr'),       # popups and tooltips stay on the monitor they open on
                  dependency('dbus-1'),
                  dependency('libcrypto'), argon2_dep],   # crypt.c: Argon2id, AES-256-GCM (the keyring, slynxvault)
  version : '0.1.0', soversion : '0',
  link_args : ['-Wl,--version-script=' + libslynx_map], link_depends : libslynx_map,
  install : true)
install_headers('lib/slynx.h', 'lib/json.h', 'lib/crypt.h', 'lib/fits.h', 'lib/contacts.h', subdir : 'slynx')    # for programs built against slynx (AIcoveSX, your own)
slynx = declare_dependency(link_with : libslynx, include_directories : inc,
  dependencies : [x11, xi, xft, xrender, fontconfig, xcomposite, libpng, dependency('libjpeg'), dependency('libwebp'), m])

libexecdir = get_option('prefix') / get_option('libexecdir')
slynxsys_exe = executable('slynxsys', 'apps/slynxsys/main.c', 'apps/slynxsys/form.c', 'apps/slynxsys/dialog.c', 'apps/slynxsys/qr.c', 'apps/slynxsys/conndlg.c', 'apps/slynxsys/ovpndlg.c', 'apps/slynxsys/ovpntext.c', 'apps/slynxsys/pages/pages.c', 'apps/slynxsys/pages/machines.c', 'apps/slynxsys/askpass.c',
  'apps/slynxsys/bind.c', 'apps/slynxsys/pages/screen.c', 'apps/slynxsys/pages/timezone.c', 'apps/slynxsys/pages/workspaces.c', 'apps/slynxsys/pages/traffic.c', 'apps/slynxsys/pages/framecap.c', 'apps/slynxsys/pages/languages.c', 'apps/wm/tiling.c', 'apps/slynxsys/pages/terminal.c', 'apps/slynxsys/pages/saver.c',
  'apps/slynxsys/pages/appearance.c', 'apps/slynxsys/pages/menu.c', 'apps/slynxsys/pages/input.c', 'apps/slynxsys/pages/keys.c', 'apps/slynxsys/pages/autostart.c',
  'apps/slynxsys/input.c', 'apps/slynxsys/xkb.c', 'apps/slynxsys/xkbdlg.c', 'apps/slynxsys/actiondlg.c', 'apps/files/actions.c', 'apps/slynxsys/pages/sound.c', 'apps/slynxsys/sound.c',
  'apps/slynxsys/pages/user.c', 'apps/slynxsys/pages/network.c', 'apps/slynxsys/net.c', 'apps/slynxsys/netsx.c', 'apps/slynxsys/pages/power.c', 'apps/slynxsys/pages/keyring.c', 'apps/slynxsys/pages/vault.c', 'apps/slynxsys/pass.c', 'apps/slynxsys/passio.c', 'apps/slynxsys/savedpw.c', 'apps/slynxsys/savedwin.c', 'apps/vault/vault.c', 'apps/vault/import.c', 'apps/slynxsys/guard.c', 'apps/slynxsys/upd.c', 'apps/slynxsys/fw.c', 'apps/slynxsys/webdet.c', 'apps/slynxsys/bt.c', 'apps/slynxsys/pages/hardware.c', 'apps/slynxsys/pages/printers.c', 'apps/slynxsys/pages/disks.c', 'apps/slynxsys/dusage.c', 'apps/slynxsys/pages/sensors.c', 'apps/slynxsys/pages/monitor.c', 'apps/slynxsys/pages/tasks.c', 'apps/slynxsys/pages/models.c', 'apps/slynxsys/pages/aichat.c', 'apps/slynxsys/pages/news.c', 'apps/news/feeds.c', 'apps/slynxsys/llama.c', 'apps/slynxsys/remote.c', 'apps/slynxsys/pages/aidefaults.c', 'apps/slynxsys/pages/aihelp.c', 'apps/slynxsys/pages/updates.c', 'apps/slynxsys/pages/firewall.c', 'apps/slynxsys/pages/web.c', 'apps/slynxsys/pages/wireguard.c', 'apps/slynxsys/pages/remote.c', 'apps/slynxsys/pages/docs.c', 'apps/slynxsys/pages/handbook.c', 'apps/slynxsys/browsers.c', 'apps/slynxsys/pages/browsers.c', 'apps/slynxsys/ports.c', 'apps/slynxsys/pages/ports.c', 'apps/slynxsys/pages/ssh.c', 'apps/slynxsys/sshkeygen.c', 'apps/slynxsys/pages/tools.c', 'apps/slynxsys/pages/programs.c', 'apps/slynxsys/pages/defaults.c', 'apps/slynxsys/tools.c', 'apps/slynxsys/gpufit.c', 'apps/slynxsys/aiservers.c', 'apps/slynxsys/aicheck.c', 'apps/slynxsys/aiwhy.c', 'apps/slynxsys/pages/aicheck.c', 'apps/art/paint.c', 'apps/slynxsys/tooldlg.c', 'apps/slynxsys/pages/services.c', 'apps/slynxsys/svc.c', 'apps/power/powerconf.c', 'apps/power/battery.c', 'apps/slynxsys/pages/control.c',
  'apps/control/launchers.c', 'apps/bar/layout.c', 'apps/files/trust.c', 'apps/totp/totp.c',
  'apps/bridges/xft.c', 'apps/bridges/fontconfig.c', 'apps/bridges/util.c', 'apps/bridges/theirs.c',
  'apps/bridges/gtk.c', 'apps/bridges/qt.c', 'apps/bridges/icons.c', 'apps/bridges/xsettings.c', 'apps/nav/conf.c',
  include_directories : include_directories('apps/nav', 'apps/control', 'apps/power', 'apps/bar', 'apps/slynxsys', 'apps/vault'),
  c_args : ['-DLIBEXECDIR="' + libexecdir + '"', '-DSLYNX_BINDIR="' + (get_option('prefix') / get_option('bindir')) + '"'],
  dependencies : [slynx, dependency('xrandr'), dependency('xkbfile'), dependency('libpulse'), dependency('dbus-1'),
                  dependency('sqlite3'), dependency('libcrypto'), dependency('libqrencode')], install : true)
# everything slynx needs root for, in one program: slynx-roothelper, through pkexec; polkit tells its jobs
# apart by the first argument (data/polkit/org.slynx.root.policy)
slynx_roothelper_exe = executable('slynx-roothelper', 'apps/roothelper/main.c', 'apps/roothelper/power.c', 'apps/roothelper/proc.c',
  'apps/roothelper/cifs.c', 'apps/roothelper/sshd.c', 'apps/roothelper/pam.c', 'apps/roothelper/framecap.c', 'apps/roothelper/timezone.c', 'apps/roothelper/xkb.c', 'apps/roothelper/file.c', 'apps/roothelper/net.c', 'apps/roothelper/rclocal.c', 'apps/roothelper/user.c', 'apps/totp/totp.c',
  'apps/roothelper/disk.c', 'apps/slynxsys/svcroot.c', 'apps/slynxsys/svc.c', 'apps/slynxsys/browsers.c',
  'apps/slynxsys/fw.c', 'lib/json.c', include_directories : include_directories('lib'),
  dependencies : [dependency('libparted'), dependency('libcrypto')], install : true,
  c_args : ['-DLIBEXECDIR="' + libexecdir + '"', '-DBINDIR="' + (get_option('prefix') / get_option('bindir')) + '"', '-DPAMDIR="' + (get_option('prefix') / get_option('libdir') / 'security') + '"'],
  install_dir : get_option('libexecdir'))
configure_file(input : 'data/polkit/org.slynx.root.policy.in', output : 'org.slynx.root.policy',
  configuration : { 'LIBEXECDIR' : libexecdir }, install : true, install_dir : '/usr/share/polkit-1/actions')
# slynx's network manager (apps/net), root: runs only where it's switched on (slynxsys → Network)
slynx_net_exe = executable('slynx-net', 'apps/net/netd.c', 'apps/net/wifi.c', 'apps/net/dns.c', 'apps/net/vpn.c', 'apps/net/switch.c', 'apps/net/vpnedit.c', 'apps/net/gone.c', 'lib/json.c', include_directories : include_directories('lib'), install : true)
# slynxdroid: AIchatSX on the phone, a web page (apps/droid); AIchatSX starts it
slynxdroid_exe = executable('slynxdroid', 'apps/droid/main.c', 'apps/droid/http.c', 'apps/droid/keys.c', 'lib/json.c',
  include_directories : include_directories('lib'),
  dependencies : [dependency('libssl'), dependency('libcrypto'), dependency('libqrencode'), m], install : true)
install_data('apps/droid/page.html', install_dir : get_option('datadir') / 'slynx' / 'slynxdroid')
# the traffic guard (apps/guard): slynx-guardd watches every new outgoing connection (root, through
# pkexec: data/polkit/org.slynx.guard.policy); slynxtraffic shows who talks to where
slynx_guardd_exe = executable('slynx-guardd', 'apps/guard/guardd.c', 'apps/guard/look.c', 'apps/roothelper/rclocal.c',
  dependencies : [dependency('libnetfilter_queue')], install : true, install_dir : get_option('libexecdir'))
configure_file(input : 'data/polkit/org.slynx.guard.policy.in', output : 'org.slynx.guard.policy',
  configuration : { 'LIBEXECDIR' : libexecdir }, install : true, install_dir : '/usr/share/polkit-1/actions')
# on at boot (Slackware): /etc/rc.d/rc.slynx-guard, put there by tools/guard-boot; its lines in rc.local come when it's switched on
guard_rc = configure_file(input : 'data/rc.slynx-guard.in', output : 'rc.slynx-guard',
  configuration : { 'LIBEXECDIR' : libexecdir })
# and on systemd: the guard's and the firewall's units (tools/guard-boot installs them only there)
# -Dinit=systemd (a package): straight into /usr/lib/systemd/system, the package enables them
units_dir = get_option('init') == 'systemd' ? get_option('prefix') / 'lib' / 'systemd' / 'system' : ''
guard_unit = configure_file(input : 'data/slynx-guard.service.in', output : 'slynx-guard.service',
  configuration : { 'LIBEXECDIR' : libexecdir }, install : units_dir != '', install_dir : units_dir)
firewall_unit = configure_file(input : 'data/slynx-firewall.service.in', output : 'slynx-firewall.service',
  configuration : { 'LIBEXECDIR' : libexecdir }, install : units_dir != '', install_dir : units_dir)
# the battery's charge limit at boot (slynxsys → Power → Also at boot): the same two ways, through
# tools/charge-boot; off until switched on
charge_rc = configure_file(input : 'data/rc.slynx-charge-limit.in', output : 'rc.slynx-charge-limit',
  configuration : { 'LIBEXECDIR' : libexecdir })
charge_unit = configure_file(input : 'data/slynx-charge-limit.service.in', output : 'slynx-charge-limit.service',
  configuration : { 'LIBEXECDIR' : libexecdir }, install : units_dir != '', install_dir : units_dir)
# slynx-net at boot (slynxsys → Network → Also at boot): the same, through tools/net-boot
net_rc = configure_file(input : 'data/rc.slynx-net.in', output : 'rc.slynx-net',
  configuration : { 'BINDIR' : get_option('prefix') / get_option('bindir') })
net_unit = configure_file(input : 'data/slynx-net.service.in', output : 'slynx-net.service',
  configuration : { 'BINDIR' : get_option('prefix') / get_option('bindir') }, install : units_dir != '', install_dir : units_dir)
# Debian/Ubuntu: the keyring's PAM lines through pam-auth-update (tools/pam-profile; elsewhere nothing)
pam_profile = configure_file(input : 'data/pam-configs/slynx-keyring.in', output : 'slynx-keyring.pam-config',
  configuration : { 'PAMDIR' : get_option('prefix') / get_option('libdir') / 'security' })
# millerSX, the file manager: Miller columns, preview, copy / paste / trash (apps/files)
# Open as root…: millerSX itself through pkexec, the administrator's password every time
configure_file(input : 'data/polkit/org.slynx.miller.policy.in', output : 'org.slynx.miller.policy',
  configuration : { 'BINDIR' : get_option('prefix') / get_option('bindir') }, install : true,
  install_dir : '/usr/share/polkit-1/actions')
millersx_exe = executable('millersx', 'apps/files/main.c', 'apps/files/actions.c', 'apps/files/openwith.c', 'apps/files/sums.c', 'apps/files/computer.c', 'apps/files/udisks.c', 'apps/files/trust.c', 'apps/files/git.c', 'apps/files/fm1.c', 'apps/files/preview.c', 'apps/files/util.c',
  'apps/files/ops.c', 'apps/files/search.c', 'apps/files/places.c', 'apps/files/trash.c', 'apps/files/thumb.c',
  'apps/files/props.c', 'apps/files/sort.c', 'apps/files/compare.c', 'apps/files/cache.c', 'apps/files/archive.c', 'apps/files/root.c',
  dependencies : [slynx, dependency('threads'), dependency('libjpeg'), dependency('libwebp'), dependency('libpng'), dependency('libarchive'),
                  dependency('libcrypto'), dependency('dbus-1')], install : true,
  c_args : ['-DSLYNX_BINDIR="' + (get_option('prefix') / get_option('bindir')) + '"'])
# "Show in folder" for browsers: D-Bus starts millersx --dbus (apps/files/fm1.c), for whoever chose millerSX for
# folders (lib/apps.c) and in a slynx session (tools/slynx-session); nothing is installed for everybody
# the code editor: a folder, tabs, colours by language from the theme (apps/edit)
slynxedit_exe = executable('slynxedit', 'apps/edit/main.c', 'apps/edit/blocks.c', 'apps/edit/serve.c',
  c_args : ['-DLIBEXECDIR="' + libexecdir + '"'], dependencies : [slynx], install : true)
# slynxmail: your mail, simple (apps/mail); Thunderbird's import reads its passwords with slynxsys's reader
slynxmail_exe = executable('slynxmail', 'apps/mail/main.c', 'apps/mail/imap.c', 'apps/mail/net.c', 'apps/mail/mime.c',
  'apps/mail/store.c', 'apps/mail/account.c', 'apps/mail/smtp.c', 'apps/mail/compose.c', 'apps/mail/html.c', 'apps/mail/contacts.c', 'apps/mail/tray.c', 'apps/mail/ai.c', 'apps/slynxsys/savedpw.c',
  dependencies : [slynx, dependency('threads'), dependency('libssl'), dependency('libcrypto'), dependency('sqlite3'), dependency('dbus-1')],
  install : true)
slynxview_exe = executable('slynxview', 'apps/view/view.c', dependencies : [slynx, m], install : true)   # pictures (apps/view)
slynxshot_exe = executable('slynxshot', 'apps/shot/shot.c', 'apps/shot/pick.c',
  dependencies : [slynx, dependency('xfixes'), dependency('libpng'), dependency('libjpeg'), dependency('libwebp')],
  install : true)
slynxmedia_exe = executable('slynxmedia', 'apps/media/main.c', 'apps/media/meter.c', 'apps/media/rec.c', 'apps/shot/pick.c', 'apps/media/cam.c', 'apps/media/tray.c', 'apps/media/edit_model.c', 'apps/media/edit_media.c', 'apps/media/edit_render.c', 'apps/media/edit_text.c', 'apps/media/edit_ui.c',
  dependencies : [slynx, dependency('libpulse'), dependency('dbus-1'), m], install : true)   # recording the screen, its sound, the microphone (ffmpeg does it)
slynxtraffic_exe = executable('slynxtraffic', 'apps/traffic/main.c', dependencies : [slynx], install : true,
  c_args : ['-DLIBEXECDIR="' + libexecdir + '"'])
# the window manager is also the compositor: X.Org's own extensions, nothing else
slynx_wm_exe = executable('slynx-wm', 'apps/wm/wm.c', 'apps/wm/plug.c', 'apps/wm/devices.c', 'apps/wm/tiling.c', 'apps/wm/comp.c', 'apps/wm/media.c', 'apps/bridges/xft.c', 'apps/bridges/fontconfig.c',
  'apps/bridges/util.c', 'apps/bridges/theirs.c', 'apps/bridges/gtk.c', 'apps/bridges/qt.c', 'apps/bridges/icons.c', 'apps/bridges/xsettings.c',
  dependencies : [slynx, dependency('xcomposite'), dependency('xdamage'), dependency('xfixes'),
                  dependency('xpresent'), dependency('xext'), dependency('xtst'), dependency('xrandr'), xi], install : true)
slynxterm_exe = executable('slynxterm', 'apps/term/term.c', 'apps/term/order.c', dependencies : slynx, install : true)
slynxcontrol_exe = executable('slynxcontrol', 'apps/control/control.c', 'apps/control/tray.c', 'apps/control/launchers.c', 'apps/power/battery.c',
  'apps/nav/conf.c', 'apps/bar/status.c', 'apps/slynxsys/net.c', 'apps/slynxsys/netsx.c',     # the bar's status: told, not polled
  include_directories : include_directories('apps/nav', 'apps/bar', 'apps/slynxsys'),
  dependencies : [slynx, dependency('dbus-1'), dependency('libpulse'), dependency('threads'), dependency('xfixes'), m],
  install : true)
slynx_btsend_exe = executable('slynx-btsend', 'apps/btsend/btsend.c', 'apps/slynxsys/bt.c',   # files to a phone: OBEX through obexd
  include_directories : include_directories('apps/slynxsys'),
  dependencies : [slynx, dependency('dbus-1')], install : true)
slynxdisk_exe = executable('slynxdisk', 'apps/disk/main.c', c_args : ['-DLIBEXECDIR="' + libexecdir + '"'],
  dependencies : slynx, install : true)   # an image (ISO, .img) onto a USB stick or an SD card
slynxnews_exe = executable('slynxnews', 'apps/news/main.c', 'apps/news/feeds.c', 'apps/news/feed.c', 'apps/news/store.c', 'apps/news/images.c', 'apps/news/window.c', 'apps/aicovesx/buf.c',
  dependencies : [slynx, m], install : true)   # news from RSS and Atom feeds, collected by cron
slynxcal_exe = executable('slynxcal', 'apps/cal/main.c', 'apps/cal/ics.c', 'apps/cal/store.c', 'apps/cal/year.c', 'apps/cal/edit.c', 'apps/cal/pick.c', 'apps/cal/remind.c', dependencies : slynx, install : true)   # the calendar: the year window, and the month beside slynxbar's clock
slynxclip_exe = executable('slynxclip', 'apps/clip/clip.c', dependencies : [slynx, dependency('xfixes')], install : true)   # the clipboard keeper
slynxnote_exe = executable('slynxnote', 'apps/note/note.c', 'apps/note/tray.c', 'apps/note/xembed.c', 'apps/note/keys.c', dependencies : [slynx, dependency('dbus-1'), dependency('xkbfile'),
                  dependency('xcomposite'), dependency('xdamage'), dependency('xext'), dependency('xtst')],
  install : true)
if keyring
slynx_keyring_exe = executable('slynx-keyring', 'apps/keyring/main.c', 'apps/keyring/service.c',
  'apps/keyring/session.c', 'apps/keyring/store.c', 'apps/keyring/import.c', 'apps/keyring/nmagent.c', 'apps/keyring/polagent.c',
  dependencies : [slynx, dependency('dbus-1'), dependency('libcrypto'), dependency('libkeyutils')], install : true)
else                                    # -Dkeyring=disabled: only polkit's agent, the administrator's password
slynx_keyring_exe = executable('slynx-keyring', 'apps/keyring/agentonly.c', 'apps/keyring/polagent.c',
  dependencies : [slynx, dependency('dbus-1')], install : true)
endif
slynx_power_exe = executable('slynx-power', 'apps/power/main.c', 'apps/power/powerconf.c', 'apps/power/battery.c', 'apps/power/diskfull.c',
  'apps/slynxsys/bt.c',               # Bluetooth off at login
  include_directories : include_directories('apps/slynxsys'),
  c_args : ['-DLIBEXECDIR="' + libexecdir + '"'],
  dependencies : [slynx, dependency('dbus-1'), dependency('xscrnsaver'), dependency('xext')], install : true)
slynxbar_exe = executable('slynxbar', 'apps/bar/bar.c', 'apps/bar/status.c', 'apps/bar/music.c', 'apps/bar/layout.c', 'apps/control/tray.c',
  'apps/power/battery.c',             # the battery: slynx-power's own reading
  'apps/control/launchers.c', 'apps/nav/conf.c',
  'apps/slynxsys/net.c', 'apps/slynxsys/netsx.c',              # the VPNs, up and down: the Network page's own code
  'apps/slynxsys/bt.c',               # Bluetooth: the Network page's own BlueZ code (no agent here)
  include_directories : include_directories('apps/nav', 'apps/control', 'apps/slynxsys', 'apps/power'),
  dependencies : [slynx, dependency('dbus-1'), dependency('libpulse'), dependency('threads'), dependency('xfixes'), m],
  install : true)
slynxlock_exe = executable('slynxlock', 'apps/lock/main.c', 'apps/kbd/board.c', 'apps/slynxsys/xkb.c', 'apps/power/powerconf.c', 'apps/power/battery.c', dependencies : [slynx, dependency('pam'), dependency('dbus-1'), dependency('xkbcommon')], install : true)
slynxhandle_exe = executable('slynxhandle', 'apps/handle/handle.c', dependencies : [slynx, dependency('xext')], install : true)   # touch mode's handle
slynxkbd_exe = executable('slynxkbd', 'apps/kbd/main.c', 'apps/kbd/board.c', dependencies : [slynx, dependency('xtst'), dependency('xkbcommon')], install : true)   # the on-screen keyboard (off unless switched on)
slynxsaver_exe = executable('slynxsaver', 'apps/saver/main.c', dependencies : [slynx, m, dependency('xrandr'), dependency('xrender')], install : true)   # the screensaver: the slynx flip clock, an SVG skin
slynxsvg_exe = executable('slynxsvg', 'apps/svg/main.c', dependencies : [slynx, m], install : true)   # pull the points of an SVG
# the PAM module: the login password opens slynx-keyring (installed under the prefix; the
# pam.d line names its whole path, so nothing lands in the system's own folders)
keyring_pam = []
if keyring
pam_slynx_keyring_mod = shared_module('pam_slynx_keyring', 'apps/keyring/pam_slynx_keyring.c', 'apps/keyring/store.c',
  'lib/crypt.c', include_directories : include_directories('lib'),   # the cryptography, without libslynx
  name_prefix : '', dependencies : [dependency('pam'), dependency('libcrypto'), dependency('libkeyutils'), argon2_dep],
  install : true, install_dir : get_option('libdir') / 'security')
keyring_pam = [pam_slynx_keyring_mod]
endif
# the phone code for SSH logins with a password (apps/totp): slynx-roothelper sets it up, sshd asks it
pam_slynx_totp_mod = shared_module('pam_slynx_totp', 'apps/totp/pam_slynx_totp.c', 'apps/totp/totp.c',
  name_prefix : '', dependencies : [dependency('pam'), dependency('libcrypto')],
  install : true, install_dir : get_option('libdir') / 'security')
# slynx-mount: network places as folders (sftp through sshfs; apps/mount), ssh's questions as slynx windows
slynx_mount_exe = executable('slynx-mount', 'apps/mount/mount.c', dependencies : slynx, install : true,
  c_args : ['-DLIBEXECDIR="' + libexecdir + '"'])
# slynxcap, the frame rate limit's Xorg module, is an extra built on its own (apps/framecap: make),
# as it only loads into the Xorg it was built for
slynxnav_exe = executable('slynxnav', 'apps/nav/main.c', 'apps/nav/conf.c', 'apps/wm/tiling.c',
  'apps/bar/layout.c', 'apps/control/launchers.c',    # a window's menu: Add to a bar…
  include_directories : include_directories('apps/bar', 'apps/control'),
  dependencies : [slynx, dependency('dbus-1')], install : true)
# slynxvoice: a voice tried on any text, with moods, breaths and pauses (apps/voice); through the
# voice server slynxsys runs, the personas' voices from AIcoveSX
slynxvoice_exe = executable('slynxvoice', 'apps/voice/main.c', 'apps/voice/render.c', 'apps/voice/voiceset.c',
  'apps/aicovesx/voices.c', 'apps/aicovesx/persona.c', 'apps/aicovesx/buf.c', 'apps/aicovesx/listen.c',
  'apps/slynxsys/llama.c', 'apps/slynxsys/tools.c', 'apps/slynxsys/gpufit.c', 'apps/slynxsys/aiservers.c', 'apps/slynxsys/remote.c',
  include_directories : include_directories('apps/aicovesx', 'apps/slynxsys'),
  dependencies : [slynx, m], install : true)
# slynxart: pictures with your own AI, and looks for the personas (apps/art); through the picture server
# slynxsys runs
slynxart_exe = executable('slynxart', 'apps/art/main.c', 'apps/art/job.c', 'apps/art/pics.c', 'apps/art/paint.c', 'apps/art/look.c',
  'apps/aicovesx/voices.c', 'apps/aicovesx/persona.c', 'apps/aicovesx/buf.c',
  'apps/slynxsys/llama.c', 'apps/slynxsys/tools.c', 'apps/slynxsys/gpufit.c', 'apps/slynxsys/aiservers.c', 'apps/slynxsys/remote.c',
  include_directories : include_directories('apps/aicovesx', 'apps/slynxsys'),
  dependencies : [slynx, m], install : true)
# AIcoveSX: personas and the chat with them, on the model slynxsys runs (apps/aicovesx)
aicovesx_exe = executable('aicovesx', 'apps/aicovesx/main.c', 'apps/aicovesx/persona.c', 'apps/aicovesx/buf.c', 'apps/aicovesx/stream.c', 'apps/aicovesx/chat.c',
  'apps/aicovesx/editor.c', 'apps/aicovesx/face.c', 'apps/aicovesx/history.c', 'apps/aicovesx/log.c', 'apps/aicovesx/jobs.c', 'apps/aicovesx/jobwin.c', 'apps/aicovesx/aitools.c', 'apps/slynxsys/aiwhy.c', 'apps/art/paint.c', 'apps/art/look.c', 'apps/aicovesx/picwin.c', 'apps/aicovesx/plist.c', 'apps/aicovesx/notice.c', 'apps/aicovesx/md.c', 'apps/aicovesx/voice.c', 'apps/aicovesx/voices.c', 'apps/voice/voiceset.c', 'apps/aicovesx/voicewin.c', 'apps/aicovesx/listen.c', 'apps/aicovesx/longchat.c', 'apps/aicovesx/knowledge.c', 'apps/aicovesx/knowwin.c', 'apps/aicovesx/files.c', 'apps/aicovesx/mailtool.c', 'apps/aicovesx/newstool.c', 'apps/aicovesx/machines.c', 'apps/aicovesx/writing.c', 'apps/aicovesx/writewin.c', 'apps/aicovesx/never.c', 'apps/aicovesx/persona-settings.c', 'apps/aicovesx/export.c', 'apps/aicovesx/share.c', 'apps/aicovesx/talk.c', 'apps/aicovesx/suggest.c', 'apps/aicovesx/memory.c', 'apps/aicovesx/memwin.c', 'apps/aicovesx/notes.c', 'apps/aicovesx/review.c', 'apps/aicovesx/castwin.c', 'apps/slynxsys/form.c', 'apps/slynxsys/dialog.c', 'apps/slynxsys/llama.c', 'apps/slynxsys/tools.c', 'apps/slynxsys/gpufit.c', 'apps/slynxsys/aiservers.c', 'apps/slynxsys/remote.c',
  dependencies : [slynx], install : true)
# AIchatSX: shared room for CLI agents and AIcoveSX personas across your machines (apps/aichat)
aichatsx_exe = executable('aichatsx', 'apps/aichat/main.c', 'apps/aichat/code.c', 'apps/edit/blocks.c', 'apps/aichat/hub.c', 'apps/aichat/link.c',
  'apps/aichat/personas.c', 'apps/aichat/paint.c', 'apps/aichat/droid.c',
  'apps/aicovesx/chat.c', 'apps/aicovesx/md.c', 'apps/aicovesx/persona.c', 'apps/aicovesx/buf.c', 'apps/art/paint.c',
  'apps/slynxsys/llama.c', 'apps/slynxsys/tools.c', 'apps/slynxsys/gpufit.c', 'apps/slynxsys/aiservers.c', 'apps/slynxsys/remote.c',
  include_directories : include_directories('apps/aicovesx', 'apps/slynxsys'),
  dependencies : [slynx, m], install : true)

# lesson 1: a window with text in it
executable('hello', 'examples/hello.c', dependencies : [x11, xft])

# ---- installing: ninja -C build install (as root; /usr/local by default) ----
# the start command and the session script, next to the programs
install_data('tools/slynx', 'tools/slynx-session', install_dir : get_option('bindir'),
  install_mode : 'rwxr-xr-x')
# going back: what slynx wrote outside its package (run it before removing the package)
install_data('extras/slynx-clean', install_dir : get_option('bindir'), install_mode : 'rwxr-xr-x')
slynx_data = get_option('datadir') / 'slynx'
install_data('data/Xresources', install_dir : slynx_data)
install_data('data/dgl/z-image.dgl', 'data/dgl/qwen-image-turbo.dgl', 'data/dgl/qwen-image.dgl', install_dir : slynx_data / 'dgl')   # the scripts sd-server paints with (slynxsys aiservers.c)
install_subdir('data/saver/digits', install_dir : slynx_data / 'saver')   # the slynx clock's digits (slynxsaver)
install_data('data/saver/lynx.svg', install_dir : slynx_data / 'saver')    # the lynx alone, for slynxsaver's logo
# slynx as a choice: startx / xwmconfig (xinitrc.slynx), and login managers (SDDM, LightDM …)
# the full path in both: SDDM checks TryExec, and XDM runs xinitrc, with a PATH that may lack
# /usr/local/bin (a source install would be missing from the login screen's list)
session_paths = { 'BINDIR' : get_option('prefix') / get_option('bindir') }
configure_file(input : 'data/xinitrc.slynx.in', output : 'xinitrc.slynx', configuration : session_paths,
               install : true, install_dir : get_option('xinitdir'), install_mode : 'rwxr-xr-x')
configure_file(input : 'data/xsession/slynx.desktop.in', output : 'slynx.desktop', configuration : session_paths,
               install : true, install_dir : get_option('datadir') / 'xsessions')
# another desktop starts after slynx ended without a logout (a crash): its own look comes back
configure_file(input : 'data/slynx-leave.desktop.in', output : 'slynx-leave.desktop', configuration : session_paths,
               install : true, install_dir : get_option('autostartdir'))
install_data('data/themes/mars', 'data/themes/sunny', 'data/themes/slynx', 'data/themes/TheOriginalSlynx', 'data/themes/Cobalt_Dawn', install_dir : slynx_data / 'themes')   # the themes that come with slynx (mars: the first one, lib/theme.c)
# the terminal themes that come with slynx (lib/termtheme.c; Solarized's with its notice inside)
install_data('data/terminal-themes/theme', 'data/terminal-themes/night', 'data/terminal-themes/paper',
             'data/terminal-themes/solarized-dark', 'data/terminal-themes/solarized-light',
             'data/terminal-themes/haze', 'data/terminal-themes/mist',
             'data/terminal-themes/slynx', 'data/terminal-themes/mars',
             install_dir : slynx_data / 'terminal-themes')
install_data('data/wallpapers/slynx.svg', 'data/wallpapers/christmas.svg', 'data/wallpapers/bethlehem.svg', install_dir : slynx_data / 'wallpapers')   # the wallpapers that come with slynx: Christmas, and the logo, white, in the theme's colours
install_data('data/console/us_at.map', install_dir : slynx_data / 'console')
install_data('data/news-feeds.json', install_dir : slynx_data)   # slynxnews' prepared feeds
install_data('data/term-words', install_dir : slynx_data)   # slynxterm's suggestions after your history (apps/term/term.c)
install_data('data/mime/slynx-voice.xml', install_dir : get_option('datadir') / 'mime' / 'packages')   # *.voice.zip: a slynx voice (slynxvoice)
install_data('data/llama/common.patch', 'data/llama/s2-pro.patch', install_dir : slynx_data / 'llama')   # llama.cpp's voice knobs (docs: slynxvoice)
# slynx's own icon theme (tools/icons/draw.py)
install_subdir('data/icons/slynx', install_dir : get_option('datadir') / 'icons')
# the programs' icons for other desktops too (XFCE's menu, KDE …): they don't know the slynx icon theme
# and look in hicolor, the one every icon theme falls back to. Ours colour themselves from the theme
# (currentColor); these copies have the slynx blue in them instead
sed = find_program('sed')
foreach app : ['slynxterm', 'slynxsys', 'slynxtraffic', 'slynxedit', 'millersx', 'slynxsvg', 'slynxshot', 'slynxview', 'slynxvault', 'slynxmedia', 'slynxvoice', 'slynxart', 'aicovesx', 'aichatsx', 'slynxnews']
  custom_target('hicolor-' + app, input : 'data/icons/slynx/scalable/apps/' + app + '.svg', output : app + '.svg',
    command : [sed, '-e', 's/class="slynx-1" stop-color="currentColor"/stop-color="#5c9cf5"/',
                    '-e', 's/class="slynx-2" stop-color="currentColor"/stop-color="#5ce9f5"/', '@INPUT@'],
    capture : true, install : true, install_dir : get_option('datadir') / 'icons' / 'hicolor' / 'scalable' / 'apps')
endforeach
# so menus find them
install_data('data/applications/slynxterm.desktop', 'data/applications/slynxsys.desktop', 'data/applications/slynxtraffic.desktop', 'data/applications/slynxedit.desktop', 'data/applications/slynxmail.desktop', 'data/applications/slynxnews.desktop', 'data/applications/slynxcal.desktop', 'data/applications/slynxdisk.desktop', 'data/applications/millersx.desktop', 'data/applications/slynxsvg.desktop', 'data/applications/slynxshot.desktop', 'data/applications/slynxmedia.desktop', 'data/applications/slynxvoice.desktop', 'data/applications/slynxart.desktop', 'data/applications/slynxview.desktop', 'data/applications/aicovesx.desktop', 'data/applications/aichatsx.desktop', 'data/applications/slynx-mimeapps.list',
  install_dir : get_option('datadir') / 'applications')
if keyring                              # slynxvault: a page of slynxsys, with the keyring only
  install_data('data/applications/slynxvault.desktop', install_dir : get_option('datadir') / 'applications')
endif

# after every install: old names away, the menu cache other programs read made again
meson.add_install_script('tools/post-install')
if get_option('init') == 'auto'         # a package (-Dinit=systemd) has its units and turns them on itself
  meson.add_install_script('tools/guard-boot', guard_rc, guard_unit, firewall_unit)
  meson.add_install_script('tools/charge-boot', charge_rc, charge_unit)
  meson.add_install_script('tools/net-boot', net_rc, net_unit)
endif
if keyring
  meson.add_install_script('tools/pam-profile', pam_profile)
endif

# the rule, checked: no GNOME, KDE or Wayland library in slynx's own programs (meson test)
test('no GNOME, KDE or Wayland', find_program('tools/check-deps'),
  args : [slynx_wm_exe, slynxsys_exe, slynxterm_exe, slynxcontrol_exe, slynxnav_exe, slynxnote_exe, slynx_keyring_exe, slynx_power_exe, slynxlock_exe, slynxbar_exe, slynxhandle_exe, slynxsvg_exe,
          millersx_exe, slynxedit_exe, slynxshot_exe, slynxview_exe, slynxtraffic_exe, aicovesx_exe, aichatsx_exe, slynx_roothelper_exe, slynx_guardd_exe, slynx_net_exe, slynxdroid_exe,
          keyring_pam, pam_slynx_totp_mod])

# slynxedit: an AI's proposal while you go on typing (apps/edit/blocks.c)
test('proposals fit or say so', executable('test-blocks', 'apps/edit/test-blocks.c', 'apps/edit/blocks.c'))
# AIchatSX: a model's answer becomes a proposal, or none (apps/aichat/code.c)
test('answers become code or say why not', executable('test-code', 'apps/aichat/test-code.c', 'apps/aichat/code.c', 'apps/edit/blocks.c'))

# slynx's logo (tools/icons/logo.py): for the README, the website, slides
# AIcoveSX's starting personas (besides Buddy): copied into ~/AIcoveSX/personas the first time
install_subdir('data/aicovesx/personas', install_dir : slynx_data / 'aicovesx')
install_data('data/logo/slynx-logo.svg', 'data/logo/slynx-logo-wide.svg', install_dir : get_option('datadir') / 'slynx' / 'logo')

subdir('po')                            # the translations

# the Handbook slynxsys shows (Documentation), a text file a page: in English only
install_subdir('handbook', install_dir : get_option('datadir') / 'slynx')
