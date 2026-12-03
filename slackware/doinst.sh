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

if [ -x /usr/bin/update-desktop-database ]; then
  /usr/bin/update-desktop-database -q usr/share/applications >/dev/null 2>&1
fi

if [ -e usr/share/icons/hicolor/icon-theme.cache ]; then
  if [ -x /usr/bin/gtk-update-icon-cache ]; then
    /usr/bin/gtk-update-icon-cache -f usr/share/icons/hicolor >/dev/null 2>&1
  fi
fi
