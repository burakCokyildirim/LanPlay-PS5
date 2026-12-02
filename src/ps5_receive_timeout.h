/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef PS5_RECEIVE_TIMEOUT_H
#define PS5_RECEIVE_TIMEOUT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* SO_RCVTIMEO for sceNet sockets. sceNet takes the option as an int in
 * microseconds, portable code passes a struct timeval, so the adapter keeps
 * the value here and waits before receiving. A few sockets at a time use it
 * (STUN queries), hence the small table. */

/* Returns 0, or -1 when the table is full. 0 microseconds removes the entry. */
int ps5_receive_timeout_set(int socket_id, int64_t microseconds);
/* 0 when the socket has no timeout. */
int64_t ps5_receive_timeout_get(int socket_id);
void ps5_receive_timeout_clear(int socket_id);

#ifdef __cplusplus
}
#endif

#endif
