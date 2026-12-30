#include "BakeShadowCells.h"

#include <Core/Math/MathUtility.h>

#include "../Estimate/BakeTexelRange.h"
#include "../Estimate/BakeTexelWeights.h"

namespace rocks::ignis {

ErrorCode BakeShadowCells::Build(const BakeTexelRect& tile, Span<const uint32> texels) noexcept {
    texels_.Clear();
    if (!texels_.TryAppend(texels) || !slots_.TryResize(tile.TexelCount()) ||
        !owners_.TryResize(texels.Size() * CellCount())) {
        return ErrorCode::OutOfMemory;
    }

    for (uint32& slot : slots_) {
        slot = BakeNoIndex;
    }

    for (uint32& owner : owners_) {
        owner = BakeNoIndex;
    }

    const uint32 resolution = context_->Resolution();
    for (usize slot = 0; slot < texels.Size(); ++slot) {
        const uint32 x = texels[slot] % resolution - tile.x;
        const uint32 y = texels[slot] / resolution - tile.y;
        slots_[static_cast<usize>(y) * tile.width + x] = static_cast<uint32>(slot);
    }

    for (const uint32 triangle : context_->TrianglesIn(tile)) {
        Rasterize(triangle, tile);
    }

    return ErrorCode::None;
}

Vec2d BakeShadowCells::CenterOf(uint32 x, uint32 y, uint32 cell) const noexcept {
    return Vec2d(x + (cell % upsample_ + 0.5) / upsample_,
                 y + (cell / upsample_ + 0.5) / upsample_);
}

// 삼각형을 번호 순서로 부르므로 먼저 적은 번호가 가장 작다.
void BakeShadowCells::Rasterize(uint32 triangle, const BakeTexelRect& tile) noexcept {
    BakeTexelTriangle corners;
    if (!context_->Maker().Reader().Read(triangle, corners)) {
        return;
    }

    const BakeTexelRange range = BakeTexelRangeOf(corners, context_->Resolution());
    const uint32 endX = math::Min(range.endX, tile.EndX());
    const uint32 endY = math::Min(range.endY, tile.EndY());
    for (uint32 y = math::Max(range.minY, tile.y); y < endY; ++y) {
        for (uint32 x = math::Max(range.minX, tile.x); x < endX; ++x) {
            const uint32 slot = slots_[static_cast<usize>(y - tile.y) * tile.width + (x - tile.x)];
            for (uint32 cell = 0; cell < CellCount() && slot != BakeNoIndex; ++cell) {
                uint32& owner = owners_[static_cast<usize>(slot) * CellCount() + cell];
                if (owner == BakeNoIndex &&
                    BakeTexelWeightsAt(corners, CenterOf(x, y, cell)).IsInside()) {
                    owner = triangle;
                }
            }
        }
    }
}

BakeTexelPoint BakeShadowCells::PointAt(usize slot, uint32 cell) const noexcept {
    const uint32 resolution = context_->Resolution();
    const Vec2d center = CenterOf(texels_[slot] % resolution, texels_[slot] / resolution, cell);
    // texel의 1/16을 쓰면 큰 배율에서 점이 옆 칸으로 옮겨진다.
    return context_->Maker().MakePoint(OwnerOf(slot, cell), center, BakeTexelEdgeInset / upsample_);
}

} // namespace rocks::ignis
