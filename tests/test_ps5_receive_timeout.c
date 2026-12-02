// SPDX-License-Identifier: GPL-3.0-or-later
#include "ps5_receive_timeout.h"

#include <assert.h>
#include <stdio.h>

int main(void)
{
    assert(ps5_receive_timeout_get(5) == 0);
    assert(ps5_receive_timeout_set(5, 5000000) == 0);
    assert(ps5_receive_timeout_get(5) == 5000000);
    assert(ps5_receive_timeout_get(6) == 0);
    assert(ps5_receive_timeout_set(5, 1) == 0); /* replaces */
    assert(ps5_receive_timeout_get(5) == 1);
    assert(ps5_receive_timeout_set(5, 0) == 0); /* timeval {0, 0} turns it off */
    assert(ps5_receive_timeout_get(5) == 0);

    assert(ps5_receive_timeout_set(0, 7) == 0); /* socket 0 is a valid number */
    assert(ps5_receive_timeout_get(0) == 7);
    ps5_receive_timeout_clear(0);
    assert(ps5_receive_timeout_get(0) == 0);

    int stored = 0;
    while (ps5_receive_timeout_set(100 + stored, 9) == 0)
        assert(++stored < 1000);
    assert(stored == 16);
    assert(ps5_receive_timeout_set(100, 10) == 0); /* full, but already in it */
    ps5_receive_timeout_clear(101);
    assert(ps5_receive_timeout_set(500, 9) == 0);
    assert(ps5_receive_timeout_get(101) == 0);
    for (int index = 0; index < stored; ++index)
        ps5_receive_timeout_clear(100 + index);
    ps5_receive_timeout_clear(500);
    assert(ps5_receive_timeout_get(100) == 0);
    puts("ps5 receive timeout tests passed");
    return 0;
}
