// SPDX-License-Identifier: MIT
#include "demo_guest.h"

int demo_guest_step(int tick) {
    const int mixed = (tick * 7 + 3) % 1000;
    return mixed < 0 ? -mixed : mixed;
}
