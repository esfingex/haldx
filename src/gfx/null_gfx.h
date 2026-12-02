// SPDX-License-Identifier: MIT
#ifndef HALDX_NULL_GFX_H
#define HALDX_NULL_GFX_H

#include "gfx/backend.h"

namespace haldx {

/* Headless backend: accepts frames and does nothing. Used by tests and by the
 * console until a real backend is selected. */
class NullGfx final : public GfxBackend {
public:
    haldx_status begin_frame() override {
        return HALDX_OK;
    }
    haldx_status present() override {
        return HALDX_OK;
    }
    haldx_status end_frame() override {
        return HALDX_OK;
    }
};

} // namespace haldx

#endif // HALDX_NULL_GFX_H
