// SPDX-License-Identifier: MIT
#ifndef HALDX_GFX_BACKEND_H
#define HALDX_GFX_BACKEND_H

#include "haldx/hal.h"

namespace haldx {

/* The renderer seam. v0.1 ships NullGfx; the DXVK/D3D9 backend will implement
 * the same interface. A context owns exactly one backend for its lifetime. */
class GfxBackend {
public:
    virtual ~GfxBackend() = default;

    virtual haldx_status begin_frame() = 0;
    virtual haldx_status present() = 0;
    virtual haldx_status end_frame() = 0;
};

} // namespace haldx

#endif // HALDX_GFX_BACKEND_H
