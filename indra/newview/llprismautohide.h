// TEMPORARY STUB for the macOS port.
// llviewerdisplay.cpp includes this header, but the real llprismautohide.{h,cpp}
// are not committed to bella-by-design/Prism (only the PrismAutoHide* settings are).
// Replace with the developer's real implementation. This stub applies no HUD slide.
#pragma once
#include "stdtypes.h"

namespace PrismAutoHide
{
    inline void getHUDSlideOffset(F32 /*aspect_ratio*/, F32& dx, F32& dy)
    {
        dx = 0.f;
        dy = 0.f;
    }
}
