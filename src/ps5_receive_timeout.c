// SPDX-License-Identifier: GPL-3.0-or-later
#include "ps5_receive_timeout.h"

#include <pthread.h>
#include <stdatomic.h>

enum { TABLE_SIZE = 16 };

struct entry {
    int socket_id;
    int64_t microseconds; /* 0: free */
};

static pthread_mutex_t table_mutex = PTHREAD_MUTEX_INITIALIZER;
static struct entry table[TABLE_SIZE];
/* Lets the per-packet paths skip the lock when no socket has a timeout. */
static _Atomic int used_entries;

int ps5_receive_timeout_set(int socket_id, int64_t microseconds)
{
    if (microseconds <= 0) {
        ps5_receive_timeout_clear(socket_id);
        return 0;
    }
    struct entry *target = 0;
    pthread_mutex_lock(&table_mutex);
    for (int index = 0; index < TABLE_SIZE; ++index) {
        if (table[index].microseconds && table[index].socket_id == socket_id) {
            target = &table[index];
            break;
        }
        if (!target && !table[index].microseconds)
            target = &table[index];
    }
    if (target) {
        if (!target->microseconds)
            atomic_fetch_add(&used_entries, 1);
        target->socket_id = socket_id;
        target->microseconds = microseconds;
    }
    pthread_mutex_unlock(&table_mutex);
    return target ? 0 : -1;
}

int64_t ps5_receive_timeout_get(int socket_id)
{
    if (atomic_load_explicit(&used_entries, memory_order_relaxed) == 0)
        return 0;
    int64_t result = 0;
    pthread_mutex_lock(&table_mutex);
    for (int index = 0; index < TABLE_SIZE; ++index)
        if (table[index].microseconds && table[index].socket_id == socket_id)
            result = table[index].microseconds;
    pthread_mutex_unlock(&table_mutex);
    return result;
}

void ps5_receive_timeout_clear(int socket_id)
{
    if (atomic_load_explicit(&used_entries, memory_order_relaxed) == 0)
        return;
    pthread_mutex_lock(&table_mutex);
    for (int index = 0; index < TABLE_SIZE; ++index) {
        if (table[index].microseconds && table[index].socket_id == socket_id) {
            table[index].microseconds = 0;
            atomic_fetch_sub(&used_entries, 1);
        }
    }
    pthread_mutex_unlock(&table_mutex);
}
