/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* All pages, in sidebar order. A page that isn't built yet shows its plan; a real page has its
 * own file and replaces its line here. */
#include "../sys.h"
#include <stdio.h>

/* a page that isn't built yet: what it is for, and what will be on it */
__attribute__((unused)) static void plan_build(SysForm *f)     /* for pages still to come */
{
    const SysPage *p = form_page(f);
    form_heading(f, N_("What will be here"));
    char line[512];
    for (const char *const *s = p->plan; s && *s; s++) {
        snprintf(line, sizeof line, "•  %s", *s);
        form_text(f, line);
    }
}

#define PLAN(var, AREA, NAME, ID, WORDS, ABOUT, ...)                                              \
    static const char *const var##_plan[] = { __VA_ARGS__, NULL };                               \
    static const SysPage var = { .area = AREA, .name = NAME, .id = ID, .words = WORDS,           \
                                 .about = ABOUT, .plan = var##_plan, .build = plan_build }

/* ---- Desktop ---- */
extern const SysPage page_appearance;   /* appearance.c */
extern const SysPage page_terminal;     /* terminal.c */
extern const SysPage page_input;        /* input.c */
extern const SysPage page_keys;         /* keys.c */
extern const SysPage page_menu;         /* menu.c */
extern const SysPage page_control;      /* control.c: slynxcontrol */
extern const SysPage page_autostart;    /* autostart.c (a tab of Startup) */
extern const SysPage page_programs;     /* programs.c: Desktop → Programs (a group) */
extern const SysPage page_startup;      /* programs.c: System → Startup (a group) */

/* ---- System ---- */
extern const SysPage page_user;         /* user.c */
extern const SysPage page_sound;        /* sound.c */
extern const SysPage page_network;      /* network.c */
extern const SysPage page_power;        /* power.c */
extern const SysPage page_hardware;     /* hardware.c */
extern const SysPage page_printers;     /* printers.c */
extern const SysPage page_framecap;     /* framecap.c */
extern const SysPage page_disks;        /* disks.c */
extern const SysPage page_sensors;      /* sensors.c */
extern const SysPage page_monitor;      /* monitor.c */
extern const SysPage page_tasks;        /* tasks.c */
extern const SysPage page_aidefaults;   /* aidefaults.c */
extern const SysPage page_models;       /* models.c: Chat */
extern const SysPage page_aichat;       /* aichat.c: AIchatSX */
extern const SysPage page_machines;     /* machines.c */
extern const SysPage page_pictures;     /* aihelp.c */
extern const SysPage page_voice;        /* aihelp.c */
extern const SysPage page_search;       /* aihelp.c */
extern const SysPage page_listen;       /* aihelp.c */
extern const SysPage page_aicheck;      /* aicheck.c */
extern const SysPage page_keyring;      /* keyring.c */
extern const SysPage page_tools;        /* tools.c */
extern const SysPage page_services;     /* services.c */
extern const SysPage page_ports;        /* ports.c */
extern const SysPage page_ssh;          /* ssh.c */
extern const SysPage page_browsers;     /* browsers.c */
extern const SysPage page_updates;      /* updates.c */
extern const SysPage page_firewall;     /* firewall.c */
extern const SysPage page_traffic;      /* traffic.c */
extern const SysPage page_web;          /* web.c */
extern const SysPage page_wireguard;    /* wireguard.c */
extern const SysPage page_remote;       /* remote.c */
extern const SysPage page_handbook, page_doc_keys;          /* handbook.c */
extern const SysPage page_doc_icons, page_doc_about;        /* docs.c */

/* ---- AI ---- */

/* ---- Services ---- */

/* ---- Security ---- */

/* ---- Server ---- */

/* the areas that are one page, their pages as tabs (a calmer sidebar) */
#define TAB(label, p) { label, &(p), NULL }
static const SysTab AI_TABS[] = { TAB(N_("Check"), page_aicheck), TAB(N_("Defaults"), page_aidefaults),
                                  TAB(N_("Machines"), page_machines),
                                  TAB(N_("Chat"), page_models), TAB(N_("AIchatSX"), page_aichat), TAB(N_("Pictures"), page_pictures),
                                  TAB(N_("Voice"), page_voice), TAB(N_("Listen"), page_listen),
                                  TAB(N_("Search"), page_search) };
static const SysTab SECURITY_TABS[] = { TAB(N_("Open ports"), page_ports), TAB(N_("SSH"), page_ssh),
                                        TAB(N_("Browsers"), page_browsers), TAB(N_("Firewall"), page_firewall),
                                        TAB(N_("Traffic"), page_traffic),
                                        TAB(N_("Updates"), page_updates),
#ifndef SLYNX_NO_KEYRING                /* -Dkeyring=disabled: no keyring to set */
                                        TAB(N_("Passwords & keyring"), page_keyring),
#endif
};
static const SysTab SERVER_TABS[] = { TAB(N_("Web"), page_web), TAB(N_("WireGuard"), page_wireguard),
                                      TAB(N_("Remote machines"), page_remote) };
static const SysTab DOC_TABS[] = { TAB(N_("Handbook"), page_handbook), TAB(N_("All keys"), page_doc_keys),
                                   TAB(N_("Icons"), page_doc_icons), TAB(N_("About slynx"), page_doc_about) };
#define N(a) (int) (sizeof a / sizeof a[0])
static const SysTab SYSTEM_TABS[] = { TAB(N_("User"), page_user), TAB(N_("Input"), page_input), TAB(N_("Keys"), page_keys), TAB(N_("Sound"), page_sound), TAB(N_("Network"), page_network),
                                      TAB(N_("Power"), page_power), TAB(N_("Hardware"), page_hardware), TAB(N_("Printers"), page_printers), TAB(N_("Disks"), page_disks), TAB(N_("Frame rate limit"), page_framecap),
                                      TAB(N_("Sensors"), page_sensors), TAB(N_("Monitor"), page_monitor), TAB(N_("Task manager"), page_tasks),
                                      TAB(N_("Startup"), page_startup) };
static const SysPage page_system = { .area = N_("System"), .name = N_("System"), .id = "system",
                                     .words = "system machine hardware",
                                     .about = "User and machine: keyboard and mouse, sound, network, power, startup.",
                                     .tabs = SYSTEM_TABS, .n_tabs = N(SYSTEM_TABS) };
static const SysPage page_ai = { .area = N_("AI"), .name = N_("AI"), .id = "ai", .words = "ai artificial intelligence llm",
                                 .about = "Local AI on this machine: models, pictures, voice, search.",
                                 .tabs = AI_TABS, .n_tabs = N(AI_TABS) };
static const SysPage page_security = { .area = N_("Security"), .name = N_("Security"), .id = "security",
                                       .words = "security safety privacy",
                                       .about = "What can reach this machine, and what it keeps safe.",
                                       .tabs = SECURITY_TABS, .n_tabs = N(SECURITY_TABS), .side_column = 1 };
static const SysPage page_server = { .area = N_("Server"), .name = N_("Server"), .id = "server", .words = "server hosting",
                                     .about = "Sites and machines this one serves or reaches.",
                                     .tabs = SERVER_TABS, .n_tabs = N(SERVER_TABS), .side_column = 1 };
static const SysPage page_docs = { .area = N_("Documentation"), .name = N_("Documentation"), .id = "doc",
                                   .words = "documentation help manual docs",
                                   .about = "How slynx works, to read.", .tabs = DOC_TABS, .n_tabs = N(DOC_TABS) };

const SysPage *const PAGES[] = {
    &page_appearance, &page_programs, &page_system,
    &page_tools, &page_ai, &page_security, &page_server, &page_docs,
};
const int N_PAGES = sizeof PAGES / sizeof PAGES[0];
