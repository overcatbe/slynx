/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Web servers on this machine: found and read (webdet.c). */
#ifndef SYS_WEBDET_H
#define SYS_WEBDET_H

#define WEB_SITES 64

typedef struct {
    char name[200];                 /* ServerName / server_name ("" none: the main site) */
    char root[400];                 /* DocumentRoot / root */
    int port;
} WebSite;

typedef struct {
    int present;                    /* installed and set up (its main config is there) */
    char conf[200];                 /* the main config file */
    int running;
    char service[64];               /* its service for start / stop ("" none found) */
    int ports[16], n_ports;         /* Listen / listen */
    WebSite site[WEB_SITES];
    int n_sites;
    char log[300];                  /* the error log; "" none found */
    int log_readable;
    char off_include[300];          /* a sites file that's switched off (#Include …), with sites in it */
    /* what is installed and where (the Apache tab shows it, with open buttons) */
    char bin[200], version[80];     /* /usr/sbin/httpd, "Apache/2.4.66 (Unix)" */
    char access_log[300];
    char off_file[300];             /* the switched-off sites file itself */
    struct {
        char path[300];
        int sites;                  /* it has sites in it (<VirtualHost>, server { }) */
    } file[24];                     /* every config file read, the main one first */
    int n_files;
} WebServer;

void web_apache(WebServer *w);
void web_nginx(WebServer *w);
int web_wwwdev(void);               /* ~/bin/wwwdev and its sites.conf are there */

#endif
