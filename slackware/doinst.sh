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

# rc.local starts it and rc.local_shutdown stops it: the lines are added once, if they're missing;
# nothing else in those files is touched. They only do something while rc.slynx-guard is there and
# executable, so after removepkg they're harmless (README: how to take them out).
slynx_hook() {
  f="$1"
  [ -L "$f" ] && return
  grep -q "rc.slynx-guard" "$f" 2>/dev/null && return
  if [ ! -e "$f" ]; then
    printf '#!/bin/sh\n' > "$f"
    chmod 755 "$f"
  fi
  printf '\n# the slynx traffic guard (on while rc.slynx-guard is executable)\nif [ -x /etc/rc.d/rc.slynx-guard ]; then\n  /etc/rc.d/rc.slynx-guard %s\nfi\n' "$2" >> "$f"
}
slynx_hook etc/rc.d/rc.local start
slynx_hook etc/rc.d/rc.local_shutdown stop

# the battery's charge limit at boot (slynxsys → Power → Also at boot): off the first time, then as it
# was; rc.local runs it, the line added once, harmless while the script isn't executable
[ -e etc/rc.d/rc.slynx-charge-limit.new ] && preserve_perms etc/rc.d/rc.slynx-charge-limit.new
if [ ! -L etc/rc.d/rc.local ] && ! grep -q "rc.slynx-charge-limit" etc/rc.d/rc.local 2>/dev/null; then
  if [ ! -e etc/rc.d/rc.local ]; then
    printf '#!/bin/sh\n' > etc/rc.d/rc.local
    chmod 755 etc/rc.d/rc.local
  fi
  printf '\n# the battery'"'"'s charge limit, set by slynx (on while rc.slynx-charge-limit is executable)\nif [ -x /etc/rc.d/rc.slynx-charge-limit ]; then\n  /etc/rc.d/rc.slynx-charge-limit start\nfi\n' >> etc/rc.d/rc.local
fi

# slynx-net at boot (slynxsys → Network → Also at boot): the same way
[ -e etc/rc.d/rc.slynx-net.new ] && preserve_perms etc/rc.d/rc.slynx-net.new
if [ ! -L etc/rc.d/rc.local ] && ! grep -q "rc.slynx-net" etc/rc.d/rc.local 2>/dev/null; then
  if [ ! -e etc/rc.d/rc.local ]; then
    printf '#!/bin/sh\n' > etc/rc.d/rc.local
    chmod 755 etc/rc.d/rc.local
  fi
  printf '\n# slynx-net runs the network (on while rc.slynx-net is executable)\nif [ -x /etc/rc.d/rc.slynx-net ]; then\n  /etc/rc.d/rc.slynx-net start\nfi\n' >> etc/rc.d/rc.local
fi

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
