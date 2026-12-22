#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>

namespace rocks {

// 표면 채널 하나의 값이다(Docs/Design/Ignis 14.9.5·14.9.9절). 값은 float16 bit이고 모두 유한하다.
//
// - 격자(BakeSurfaceSampling::Grid): size는 한 변(texel)이다. 행 우선이고 texel마다 성분
// components개를
//   잇는다. values 길이 = size × size × components.
// - 정점(Vertex): size는 메시 정점 수다. values 길이 = size × components.
// - 없는 채널: components가 0이고 size 0, values가 빈다.
//
// 예(texel (x, y)의 둘째 성분):
//   const uint16 bits = image.values[(y * image.size + x) * image.components + 1];
//   const float value = Float16::FromBits(bits).ToFloat();
struct BakeSurfaceImage {
    explicit BakeSurfaceImage(Allocator& allocator) noexcept : values(allocator) {
    }

    // 이 채널이 있는지다.
    bool IsPresent() const noexcept {
        return components != 0;
    }

    uint32 size = 0;
    uint8 components = 0;
    Array<uint16> values;
};

} // namespace rocks
