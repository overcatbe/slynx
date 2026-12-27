/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* indent.c: how far in each line of a text belongs, by its brackets (slynxedit: Indentation) */
#ifndef SX_INDENT_H
#define SX_INDENT_H
enum { IND_C = 1, IND_CSS, IND_JS, IND_PHP, IND_JSON, IND_RUST, IND_GO };
enum { IND_OK, IND_BRACKETS, IND_HTML, IND_MEMORY };

/* lines from … to (of n): cols[l] = the column line l should begin at, -1: it stays as it is (outside
 * from … to, empty, inside a string over several lines, the preprocessor's). step: columns a level,
 * tab: a tab's width, was: the step the text has now. IND_BRACKETS, IND_HTML: can't, *bad the line */
int indent_cols_for(char *const *line, const int *len, int n, int kind, int from, int to,
                    int step, int tab, int was, int *cols, int *bad);
/* the same for no indentation at all: 0, or -1 for a line that stays (inside a string); kind 0: any text */
int indent_none_for(char *const *line, const int *len, int n, int kind, int from, int to, int *cols, int *bad);
/* where blocks begin ({ or [ over several lines): blk[l] = how many lines after l belong to it (with the closing
 * one when nothing else is on that), 0 none. Never fails: a bracket without its partner is passed over */
void indent_blocks(char *const *line, const int *len, int n, int kind, int *blk);
#endif
