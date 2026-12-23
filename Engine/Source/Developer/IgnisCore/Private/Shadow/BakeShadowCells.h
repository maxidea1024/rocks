#pragma once

#include <Core/Containers/Array.h>

#include "BakeShadowContext.h"

namespace rocks::ignis {

// tile에서 고른 texel들을 배율²로 나눈 칸마다의 점이다(Docs/Design/Ignis 14.11.7절 5단계). 칸
// 중심이 놓인 삼각형만 기억하고 점은 물을 때 만든다. 칸 번호는 texel 안 줄 순서다.
class BakeShadowCells {
public:
    BakeShadowCells(const BakeShadowContext& context, uint32 upsample) noexcept
        : context_(&context), upsample_(upsample), texels_(context.Memory()),
          slots_(context.Memory()), owners_(context.Memory()) {
    }

    // texels는 tile 안 texel의 할당 번호다. 아래 함수의 slot은 이 순서의 번호다.
    ErrorCode Build(const BakeTexelRect& tile, Span<const uint32> texels) noexcept;

    bool IsCovered(usize slot, uint32 cell) const noexcept {
        return OwnerOf(slot, cell) != BakeNoIndex;
    }

    // 덮인 칸의 점이다.
    BakeTexelPoint PointAt(usize slot, uint32 cell) const noexcept;

private:
    uint32 CellCount() const noexcept {
        return upsample_ * upsample_;
    }

    uint32 OwnerOf(usize slot, uint32 cell) const noexcept {
        return owners_[slot * CellCount() + cell];
    }

    Vec2d CenterOf(uint32 x, uint32 y, uint32 cell) const noexcept;
    void Rasterize(uint32 triangle, const BakeTexelRect& tile) noexcept;

    const BakeShadowContext* context_;
    uint32 upsample_;
    Array<uint32> texels_;
    // tile 안 texel마다의 slot이나 BakeNoIndex다.
    Array<uint32> slots_;
    // slot × 칸마다의 삼각형 번호나 BakeNoIndex다.
    Array<uint32> owners_;
};

} // namespace rocks::ignis
