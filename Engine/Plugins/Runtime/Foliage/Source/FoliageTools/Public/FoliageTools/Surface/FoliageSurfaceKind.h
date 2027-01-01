#pragma once

#include <Base/Types.h>

namespace rocks {

// 광선이 닿은 면의 종류다(FoliageSurfaceFilter가 고르는 단위).
enum class FoliageSurfaceKind : uint8 {
    // 필터가 받지 않는 면이다. 필터 없이 찾을 때만 나온다(예: 충돌 상자).
    Other,
    Foliage,
    Terrain,
    Mesh
};

} // namespace rocks
