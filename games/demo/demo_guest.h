// SPDX-License-Identifier: MIT
#ifndef HALDX_DEMO_GUEST_H
#define HALDX_DEMO_GUEST_H

#ifdef __cplusplus
extern "C" {
#endif

/* Stand-in for recompiled guest code: plain C, called from the C++ cartridge.
 * Keeping this boundary in C is intentional; the real cartridges will link the
 * lifted game code the same way. */
int demo_guest_step(int tick);

#ifdef __cplusplus
}
#endif

#endif /* HALDX_DEMO_GUEST_H */
