/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-roothelper: everything slynx needs root for, in one program, always through
 * pkexec. polkit tells the jobs apart by the first argument (data/polkit/org.slynx.root.policy:
 * exec.argv1), so each keeps its own rule: the battery's limit without a password, the rest with
 * the administrator's (kept a few minutes). Each job checks its arguments strictly itself.
 *
 *   charge-limit N                        slynx-power: the battery charges up to N %    (power.c)
 *   charge-limit-boot N | off | apply      slynxsys → Power: that limit at boot too       (power.c)
 *   disk-write IMAGE DEVICE               slynxdisk: an image onto a USB stick / SD card (disk.c)
 *   disk-format DEVICE FS NAME UID GID    slynxdisk: a stick formatted                   (disk.c)
 *   proc-end PID TERM|KILL                slynxsys → Monitor: another user's process     (proc.c)
 *   cifs-mount HOST PORT SHARE USER, cifs-unmount NAME   slynx-mount: an smb share (cifs.c)
 *   sshd apply | new-device on|off | code-new | code-confirm CODE | code-remove
 *                                         slynxsys → Security → SSH: logins over SSH (sshd.c)
 *   keyring-pam on                        slynxsys → Passwords & keyring: the login opens
 *                                         the slynx keyring (pam.c)
 *   framecap on|off                       slynxsys → System → Frame rate limit: Xorg loads
 *                                         slynxcap from the next login, or not (framecap.c)
 *   timezone ZONE                         slynxsys → Appearance → Language & locale: the
 *                                         computer's time zone (timezone.c)
 *   xkb-layout put|remove NAME            slynxsys → Input: your own keyboard layout in X's
 *                                         folder, where setxkbmap finds it (xkb.c)
 *   file-save PATH                        slynxedit: save one file over a private pipe (file.c)
 *   user-groups +GROUP|-GROUP …, user-expiry password|account …   slynxsys → User: the one who asks  (user.c)
 *   network slynx-net | networkmanager | boot-on | boot-off   slynxsys → Network     (net.c)
 *   service ACT NAME, browser …, firewall …, wireguard …, ports, updates refresh
 *                                         slynxsys (../slynxsys/svcroot.c) */
#include "roothelper.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "charge-limit"))
        return charge_limit(argc, argv);      /* argv[2]: the percent */
    if (argc >= 2 && !strcmp(argv[1], "charge-limit-boot"))
        return charge_limit_boot(argc, argv);
    if (argc >= 2 && (!strcmp(argv[1], "disk-write") || !strcmp(argv[1], "disk-format")))
        return disk(argc, argv);
    if (argc >= 2 && !strcmp(argv[1], "proc-end"))
        return proc_end(argc, argv);
    if (argc >= 2 && (!strcmp(argv[1], "cifs-mount") || !strcmp(argv[1], "cifs-unmount")))
        return cifs(argc, argv);
    if (argc >= 2 && !strcmp(argv[1], "sshd"))
        return sshd_root(argc, argv);
    if (argc >= 2 && !strcmp(argv[1], "keyring-pam"))
        return keyring_pam(argc, argv);
    if (argc >= 2 && !strcmp(argv[1], "framecap"))
        return framecap(argc, argv);
    if (argc >= 2 && !strcmp(argv[1], "timezone"))
        return timezone_set(argc, argv);
    if (argc >= 2 && !strcmp(argv[1], "xkb-layout"))
        return xkb_layout(argc, argv);
    if (argc >= 2 && !strcmp(argv[1], "file-save"))
        return file_save(argc, argv);
    if (argc >= 2 && !strcmp(argv[1], "network"))
        return network(argc, argv);
    if (argc >= 2 && !strcmp(argv[1], "user-groups"))
        return user_groups(argc, argv);
    if (argc >= 2 && !strcmp(argv[1], "user-expiry"))
        return user_expiry(argc, argv);
    if (argc >= 2)
        return sys_root(argc, argv);
    fprintf(stderr, "use: slynx-roothelper charge-limit | charge-limit-boot | disk-write | disk-format | service | browser | firewall | "
                    "wireguard | ports | updates …\n");
    return 2;
}
