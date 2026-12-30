#pragma once

#include <Base/Types.h>
#include <IgnisCore/Scene/BakeAllocation.h>

namespace rocks::ignis {

// 라이트맵 할당 안의 texel 사각형이다.
struct BakeTexelRect {
    constexpr uint32 EndX() const noexcept {
        return x + width;
    }

    constexpr uint32 EndY() const noexcept {
        return y + height;
    }

    constexpr usize TexelCount() const noexcept {
        return static_cast<usize>(width) * height;
    }

    friend constexpr bool operator==(const BakeTexelRect&, const BakeTexelRect&) noexcept = default;

    uint32 x = 0;
    uint32 y = 0;
    uint32 width = 0;
    uint32 height = 0;
};

// 할당 전체다.
constexpr BakeTexelRect WholeBakeAllocation(const BakeAllocation& allocation) noexcept {
    return BakeTexelRect{0, 0, allocation.resolution, allocation.resolution};
}

} // namespace rocks::ignis
