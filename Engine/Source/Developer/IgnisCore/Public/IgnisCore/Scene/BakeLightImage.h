#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// rect 광원의 source texture다(Docs/Design/Ignis 14.10.7절). 첫 mip의 선형 RGB이고 행 우선이다.
// 사각형 좌표 (u, v)에서 읽는 자리는 (u, 1 − v) × scale + offset이고 가장자리에서 자른다(런타임
// rect atlas와 같다).
struct BakeLightImage {
    explicit BakeLightImage(Allocator& allocator) noexcept : texels(allocator) {
    }

    uint32 width = 0;
    uint32 height = 0;
    Vec2 scale{1.0f, 1.0f};
    Vec2 offset;
    // width × height개다(x, y, z = R, G, B).
    Array<Vec3> texels;
};

} // namespace rocks
