# slynx for Fedora: built in CI (.github/workflows/release.yml, job fedora) on the current Fedora.
# Its build needs straight from meson.build, by their pkg-config names: Fedora finds the packages.
# The keyring's PAM lines aren't touched (Fedora's PAM belongs to authselect): added by hand, as on
# Slackware and Arch (handbook/slynx-keyring.txt). The traffic guard and the firewall come as systemd units,
# off until switched on.
Name:           slynx
Version:        0.7.0
Release:        1%{?dist}
Summary:        Light X11 desktop with its own toolkit: window manager, settings, file manager, terminal and more
License:        GPL-3.0-or-later
URL:            https://github.com/overcatbe/slynx
Source0:        %{url}/archive/v%{version}/%{name}-%{version}.tar.gz

BuildRequires:  gcc
BuildRequires:  meson
BuildRequires:  ninja-build
BuildRequires:  gettext
BuildRequires:  systemd-rpm-macros
BuildRequires:  pam-devel
BuildRequires:  pkgconfig(x11)
BuildRequires:  pkgconfig(xi)
BuildRequires:  pkgconfig(xft)
BuildRequires:  pkgconfig(xrender)
BuildRequires:  pkgconfig(fontconfig)
BuildRequires:  pkgconfig(xcomposite)
BuildRequires:  pkgconfig(xdamage)
BuildRequires:  pkgconfig(xext)
BuildRequires:  pkgconfig(xfixes)
BuildRequires:  pkgconfig(xkbfile)
BuildRequires:  pkgconfig(xkbcommon)
BuildRequires:  pkgconfig(xpresent)
BuildRequires:  pkgconfig(xrandr)
BuildRequires:  pkgconfig(xscrnsaver)
BuildRequires:  pkgconfig(xtst)
BuildRequires:  pkgconfig(libpng)
BuildRequires:  pkgconfig(libjpeg)
BuildRequires:  pkgconfig(libwebp)
BuildRequires:  pkgconfig(dbus-1)
BuildRequires:  pkgconfig(libpulse)
BuildRequires:  pkgconfig(sqlite3)
BuildRequires:  pkgconfig(libcrypto) >= 3.2
BuildRequires:  pkgconfig(libssl)
BuildRequires:  pkgconfig(libqrencode)
BuildRequires:  pkgconfig(libparted)
BuildRequires:  pkgconfig(libnetfilter_queue)
BuildRequires:  pkgconfig(libkeyutils)
BuildRequires:  pkgconfig(libarchive)

Requires:       polkit
Requires:       dbus
Requires:       xrdb
Recommends:     curl
Recommends:     nftables
Recommends:     openssh-clients
Recommends:     fuse-sshfs
Suggests:       dhcpcd
Suggests:       wpa_supplicant
Suggests:       dnsmasq
Suggests:       openvpn
Suggests:       wireguard-tools

%description
slynx is a whole desktop for X11, written in C on Xlib: its own toolkit, window manager
(slynx-wm), settings (slynxsys), file manager (millerSX), terminal, editor, mail, calendar,
screenshots, password vault and more. No GTK, no GNOME, no KDE, no Wayland. Pick "slynx" at
the login screen.

%prep
%autosetup

%build
%meson -Dinit=systemd
%meson_build

%install
%meson_install
%find_lang %{name}

%check
%meson_test

%post
%systemd_post slynx-guard.service slynx-firewall.service slynx-charge-limit.service slynx-net.service
if [ "$1" -eq 1 ]; then
    echo "slynx: pick \"slynx\" at the login screen."
    echo "       The traffic guard (slynxtraffic) is off until you switch it on: systemctl enable --now slynx-guard"
    echo "       The firewall goes on at boot from slynxsys -> Security -> Firewall -> \"On at boot\"."
fi

%preun
%systemd_preun slynx-guard.service slynx-firewall.service slynx-charge-limit.service slynx-net.service

%postun
%systemd_postun slynx-guard.service slynx-firewall.service slynx-charge-limit.service slynx-net.service

%files -f %{name}.lang
%license COPYING
%doc README.md docs/changes.md
%config(noreplace) %{_sysconfdir}/X11/xinit/xinitrc.slynx
%config(noreplace) %{_sysconfdir}/xdg/autostart/slynx-leave.desktop
%{_bindir}/*
%{_libdir}/libslynx.so
%{_libdir}/libslynx.so.0*
%{_libdir}/security/pam_slynx_keyring.so
%{_libdir}/security/pam_slynx_totp.so
%{_includedir}/slynx/
%{_libexecdir}/slynx-guardd
%{_libexecdir}/slynx-roothelper
%{_unitdir}/slynx-charge-limit.service
%{_unitdir}/slynx-net.service
%{_unitdir}/slynx-firewall.service
%{_unitdir}/slynx-guard.service
%{_datadir}/applications/*.desktop
%{_datadir}/applications/slynx-mimeapps.list
%{_datadir}/mime/packages/slynx-voice.xml
%{_datadir}/icons/hicolor/scalable/apps/*.svg
%{_datadir}/icons/slynx/
%{_datadir}/polkit-1/actions/org.slynx.*.policy
%{_datadir}/slynx/
%{_datadir}/xsessions/slynx.desktop

%changelog
* Thu Dec 31 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.7.0-1
- slynx 0.7.0 (docs/changes.md)

* Wed Dec 30 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.6.2-1
- slynx 0.6.2 (docs/changes.md)

* Mon Dec 28 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.6.1-1
- slynx 0.6.1 (docs/changes.md)

* Mon Dec 28 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.6.0-1
- slynx 0.6.0 (docs/changes.md)

* Sun Dec 27 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.5.9-1
- slynx 0.5.9 (docs/changes.md)

* Sat Dec 26 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.5.8-1
- slynx 0.5.8 (docs/changes.md)

* Sat Dec 26 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.5.7-1
- slynx 0.5.7 (docs/changes.md)

* Fri Dec 25 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.5.6-1
- slynx 0.5.6 (docs/changes.md)

* Thu Dec 24 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.5.5-1
- slynx 0.5.5 (docs/changes.md)

* Wed Dec 23 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.5.4-1
- slynx 0.5.4 (docs/changes.md)

* Tue Dec 22 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.5.3-1
- slynx 0.5.3 (docs/changes.md)

* Tue Dec 22 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.5.2-1
- slynx 0.5.2 (docs/changes.md)

* Tue Dec 22 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.5.1-1
- slynx 0.5.1 (docs/changes.md)

* Mon Dec 21 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.5.0-1
- slynx 0.5.0 (docs/changes.md)

* Sun Dec 20 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.4.9-1
- slynx 0.4.9 (docs/changes.md)

* Sat Dec 19 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.4.3.1-1
- slynx 0.4.3.1 (docs/changes.md)

* Sat Dec 19 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.4.3-1
- slynx 0.4.3 (docs/changes.md)

* Fri Dec 18 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.4.2-1
- slynx 0.4.2 (docs/changes.md)

* Fri Dec 18 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.4.1-1
- slynx 0.4.1 (docs/changes.md)

* Wed Dec 16 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.4.0-1
- slynx 0.4.0 (docs/changes.md)

* Mon Dec 14 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.3.2-1
- slynx 0.3.2 (docs/changes.md)

* Sun Dec 13 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.2.10-1
- slynx 0.2.10 (docs/changes.md)

* Sun Dec 13 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.2.9-1
- slynx 0.2.9 (docs/changes.md)

* Sun Dec 13 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.2.8-1
- slynx 0.2.8 (docs/changes.md)

* Sun Dec 13 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.2.7-1
- slynx 0.2.7 (docs/changes.md)

* Sat Dec 12 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.2.6-1
- slynx 0.2.6 (docs/changes.md)

* Sat Dec 12 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.2.5-1
- slynx 0.2.5 (docs/changes.md)

* Fri Dec 11 2026 overcatbe <1771834+overcatbe@users.noreply.github.com> - 0.2.4-1
- First Fedora package: slynx 0.2.4 (docs/changes.md)
