#ifndef _CMD_H_
#define _CMD_H_

/*
 * Text command interpreter shared by the UDP interface (udp.c) and the
 * sattrack console (stdin, main.c). One command per line, case-insensitive.
 * The command list and reply format are in udp.h.
 */

int cmd_execute(char *line, char *reply, int len);   // modifies 'line'; returns reply length

/* The "status" reply (also pushed to UDP subscribers). Returns its length. */
int cmd_status(char *reply, int len);

#endif
