config() {
  NEW="$1"
  OLD="$(dirname $NEW)/$(basename $NEW .new)"
  # If there's no config file by that name, mv it over:
  if [ ! -r $OLD ]; then
    mv $NEW $OLD
  elif [ "$(cat $OLD | md5sum)" = "$(cat $NEW | md5sum)" ]; then
    # toss the redundant copy
    rm $NEW
  fi
  # Otherwise, we leave the .new copy for the admin to consider...
}

preserve_perms() {
  NEW="$1"
  OLD="$(dirname $NEW)/$(basename $NEW .new)"
  if [ -e $OLD ]; then
    cp -a $OLD ${NEW}.incoming
    cat $NEW > ${NEW}.incoming
    mv ${NEW}.incoming $NEW
  fi
  config $NEW
}

# the traffic guard: off (not executable) the first time; after that on or off stays as it was
[ -e etc/rc.d/rc.slynx-guard.new ] && preserve_perms etc/rc.d/rc.slynx-guard.new

# the battery's charge limit and slynx-net at boot: the same way. rc.local isn't touched here: slynx writes
# its lines there when one of the three is switched on at boot in slynxsys
[ -e etc/rc.d/rc.slynx-charge-limit.new ] && preserve_perms etc/rc.d/rc.slynx-charge-limit.new
[ -e etc/rc.d/rc.slynx-net.new ] && preserve_perms etc/rc.d/rc.slynx-net.new

# slynx's own rc.firewall from before the rename calls slynxsys-root, which is gone (the firewall
# stayed off at boot): ours (the "# slynx firewall" line) gets the new name, its mode kept;
# someone else's is left alone
if [ -f etc/rc.d/rc.firewall ] && [ ! -L etc/rc.d/rc.firewall ] \
   && grep -q '^# slynx firewall' etc/rc.d/rc.firewall && grep -q 'slynxsys-root' etc/rc.d/rc.firewall; then
  sed -i 's/slynxsys-root/slynx-roothelper/g' etc/rc.d/rc.firewall
fi

if [ -x /usr/bin/update-mime-database ]; then
  /usr/bin/update-mime-database usr/share/mime >/dev/null 2>&1
fi
if [ -x /usr/bin/update-desktop-database ]; then
  /usr/bin/update-desktop-database -q usr/share/applications >/dev/null 2>&1
fi

if [ -e usr/share/icons/hicolor/icon-theme.cache ]; then
  if [ -x /usr/bin/gtk-update-icon-cache ]; then
    /usr/bin/gtk-update-icon-cache -f usr/share/icons/hicolor >/dev/null 2>&1
  fi
fi
