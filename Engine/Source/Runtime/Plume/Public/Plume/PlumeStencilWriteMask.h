#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// custom depth stencil 쓰기 mask다(UE ERendererStencilMask 10값과 같은 순서).
ROCKS_ENUM()
enum class PlumeStencilWriteMask : uint8 {
    // 장면 기본 mask다.
    Default = 0,
    // 255 — 모든 bit, 깊이 무시.
    All = 1,
    Bit1 = 2,
    Bit2 = 3,
    Bit4 = 4,
    Bit8 = 5,
    Bit16 = 6,
    Bit32 = 7,
    Bit64 = 8,
    Bit128 = 9,
};

} // namespace rocks
