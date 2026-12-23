#include "BakeDistanceField.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Backend/BakeShadowUnitData.h>
#include <IgnisCore/Estimate/BakeLightCenter.h>
#include <IgnisCore/Estimate/BakeLightReach.h>

#include "BakeOccluderBatch.h"
#include "BakeShadowDistance.h"
#include "BakeShadowWidth.h"

namespace rocks::ignis {

namespace BakeDistanceField_cpp {

// 거리를 퍼뜨리는 범위의 상한(texel)이다(UE TextureMapping.cpp의 100).
constexpr uint32 MaxSpreadTexels = 100;

// 경계 번호와 칸이다.
struct CellTag {
    uint32 border = 0;
    uint32 cell = 0;
};

// 위·아래·오른쪽·왼쪽이다.
struct Offset {
    int32 x = 0;
    int32 y = 0;
};

constexpr Offset Neighbors[] = {{0, 1}, {0, -1}, {1, 0}, {-1, 0}};

// 칸 크기(cm)로 거리를 퍼뜨릴 texel 수를 정한다.
uint32 SpreadRangeOf(float cellSize, uint32 upsample) noexcept {
    const float texels = BakeShadowTransitionDistance / (cellSize * static_cast<float>(upsample));
    // 크기가 0이면 무한대나 NaN이라 상한이다.
    return texels < static_cast<float>(MaxSpreadTexels)
               ? math::Min(static_cast<uint32>(texels) + 1, MaxSpreadTexels)
               : MaxSpreadTexels;
}

} // namespace BakeDistanceField_cpp

ErrorCode BakeDistanceField::FindVisibility() noexcept {
    Array<uint32> visibleCounts(context_->Memory());
    if (!states_.TryResize(context_->TexelCount()) ||
        !visibleCounts.TryResize(context_->TileCount())) {
        return ErrorCode::OutOfMemory;
    }

    const ErrorCode error =
        context_->Splitter().ForEach(context_->TileCount(), [&](usize tile) noexcept {
            const BakeTexelRect rect = context_->TileAt(tile);
            const ErrorCode traced = TraceTile(rect, visibleCounts[tile]);
            context_->Splitter().AddProgress(rect.TexelCount() * BakeShadowLowWork);
            return traced;
        });
    for (const uint32 count : visibleCounts) {
        visibleCount_ += count;
    }

    return error;
}

ErrorCode BakeDistanceField::TraceTile(const BakeTexelRect& tile, uint32& visibleCount) noexcept {
    BakeOccluderBatch<usize> batch(*context_);
    const auto answer = [&](usize texel, float distance) noexcept {
        if (distance < 0.0f) {
            states_[texel] |= VisibleState;
            ++visibleCount;
        }
    };
    for (uint32 y = tile.y; y < tile.EndY(); ++y) {
        for (uint32 x = tile.x; x < tile.EndX(); ++x) {
            const usize texel = context_->TexelAt(x, y);
            if (!texels_->HasPoint(texel)) {
                continue;
            }

            const BakeShadowPoint& point = texels_->PointAt(texel);
            if (!DoesBakeLightReach(*emitter_, point.position)) {
                continue;
            }

            // 고해상도 점의 일부는 앞쪽일 수 있으므로 표면이 광원을 등져도 쏜다.
            states_[texel] |= ReachedState;
            const BakeRay ray =
                context_->RayTo(point, texels_->IsTwoSided(texel),
                                BakeLightCenter(*emitter_, point.position, point.normal));
            if (const ErrorCode error = batch.Add(ray, texel, answer); error != ErrorCode::None) {
                return error;
            }
        }
    }

    return batch.Flush(answer);
}

bool BakeDistanceField::IsBorder(uint32 x, uint32 y) const noexcept {
    const usize texel = context_->TexelAt(x, y);
    if (!IsReached(texel)) {
        return false;
    }

    // UE는 이웃 번호를 > 0으로 검사해 0번 줄과 칸을 빠뜨린다(15.2절).
    const uint32 last = context_->Resolution() - 1;
    const auto differs = [&](uint32 neighborX, uint32 neighborY) noexcept {
        const usize neighbor = context_->TexelAt(neighborX, neighborY);
        return IsReached(neighbor) && IsVisible(neighbor) != IsVisible(texel);
    };
    return (y < last && differs(x, y + 1)) || (y > 0 && differs(x, y - 1)) ||
           (x < last && differs(x + 1, y)) || (x > 0 && differs(x - 1, y));
}

ErrorCode BakeDistanceField::CollectBorders() noexcept {
    const uint32 resolution = context_->Resolution();
    if (!rowBorders_.TryResize(static_cast<usize>(resolution) + 1)) {
        return ErrorCode::OutOfMemory;
    }

    for (uint32 y = 0; y < resolution; ++y) {
        for (uint32 x = 0; x < resolution; ++x) {
            if (!IsBorder(x, y)) {
                continue;
            }

            Border border;
            border.texel = static_cast<uint32>(context_->TexelAt(x, y));
            if (!borders_.TryPushBack(border)) {
                return ErrorCode::OutOfMemory;
            }
        }

        rowBorders_[y + 1] = static_cast<uint32>(borders_.Size());
    }

    return ErrorCode::None;
}

uint32 BakeDistanceField::FindBorder(uint32 x, uint32 y) const noexcept {
    const uint32 texel = static_cast<uint32>(context_->TexelAt(x, y));
    uint32 low = rowBorders_[y];
    uint32 high = rowBorders_[y + 1];
    while (low < high) {
        const uint32 middle = low + (high - low) / 2;
        if (borders_[middle].texel < texel) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < rowBorders_[y + 1] && borders_[low].texel == texel ? low : BakeNoIndex;
}

ErrorCode BakeDistanceField::CollectTileBorders(const BakeTexelRect& tile,
                                                Array<uint32>& borders) const noexcept {
    const uint32 resolution = context_->Resolution();
    for (uint32 y = tile.y; y < tile.EndY(); ++y) {
        for (uint32 border = rowBorders_[y]; border < rowBorders_[y + 1]; ++border) {
            const uint32 x = borders_[border].texel % resolution;
            if (x >= tile.x && x < tile.EndX() && !borders.TryPushBack(border)) {
                return ErrorCode::OutOfMemory;
            }
        }
    }

    return ErrorCode::None;
}

bool BakeDistanceField::IsLightBehind(const BakeShadowPoint& point) const noexcept {
    const Vec3d toLight = emitter_->light->type == BakeLightType::Directional
                              ? -emitter_->normal
                              : emitter_->position - Vec3d(point.position);
    return Dot(toLight, Vec3d(point.normal)) < 0.0;
}

// 거리를 받는 자리다: 가운데 칸, 비었으면 칸 번호 거리가 가장 가까운 덮인 칸(같으면 번호가 작은
// 칸).
uint32 BakeDistanceField::ReceiverCellOf(const Border& border) const noexcept {
    const int32 middle = static_cast<int32>(upsample_ / 2);
    uint32 best = CellCount() / 2;
    int32 bestDistance = NumericLimits<int32>::Max();
    for (uint32 cell = 0; cell < CellCount(); ++cell) {
        const int32 x = static_cast<int32>(cell % upsample_) - middle;
        const int32 y = static_cast<int32>(cell / upsample_) - middle;
        if (border.covered.Test(cell) && x * x + y * y < bestDistance) {
            best = cell;
            bestDistance = x * x + y * y;
        }
    }

    return best;
}

BakeDistanceField::CellPoint BakeDistanceField::PointOf(const Border& border,
                                                        const BakeShadowCells& cells, usize slot,
                                                        uint32 cell) const noexcept {
    if (border.usesLowPoint) {
        return CellPoint{texels_->PointAt(border.texel), texels_->IsTwoSided(border.texel)};
    }

    const BakeTexelPoint point = cells.PointAt(slot, cell);
    return CellPoint{BakeShadowPoint{point.position, point.geometricNormal},
                     context_->IsTwoSided(point.triangle)};
}

ErrorCode BakeDistanceField::TraceCells(const BakeTexelRect& tile) noexcept {
    using namespace BakeDistanceField_cpp;
    Array<uint32> borders(context_->Memory());
    if (const ErrorCode error = CollectTileBorders(tile, borders);
        error != ErrorCode::None || borders.IsEmpty()) {
        return error;
    }

    Array<uint32> texels(context_->Memory());
    for (const uint32 border : borders) {
        if (!texels.TryPushBack(uint32{borders_[border].texel})) {
            return ErrorCode::OutOfMemory;
        }
    }

    BakeShadowCells cells(*context_, upsample_);
    if (const ErrorCode error = cells.Build(tile, texels.View()); error != ErrorCode::None) {
        return error;
    }

    BakeOccluderBatch<CellTag> batch(*context_);
    const auto answer = [&](const CellTag& tag, float distance) noexcept {
        if (distance < 0.0f) {
            borders_[tag.border].visible.Set(tag.cell);
        }
    };
    for (usize slot = 0; slot < borders.Size(); ++slot) {
        Border& border = borders_[borders[slot]];
        border.usesLowPoint = true;
        for (uint32 cell = 0; cell < CellCount(); ++cell) {
            if (cells.IsCovered(slot, cell)) {
                border.covered.Set(cell);
                border.usesLowPoint = false;
            }
        }

        if (border.usesLowPoint) {
            border.covered.Set(CellCount() / 2);
        }

        border.receiver = PointOf(border, cells, slot, ReceiverCellOf(border)).point.position;
        for (uint32 cell = 0; cell < CellCount(); ++cell) {
            if (!border.covered.Test(cell)) {
                continue;
            }

            const CellPoint at = PointOf(border, cells, slot, cell);
            if ((!at.isTwoSided && IsLightBehind(at.point)) ||
                !DoesBakeLightReach(*emitter_, at.point.position)) {
                continue;
            }

            const BakeRay ray =
                context_->RayTo(at.point, at.isTwoSided,
                                BakeLightCenter(*emitter_, at.point.position, at.point.normal));
            if (const ErrorCode error = batch.Add(ray, CellTag{borders[slot], cell}, answer);
                error != ErrorCode::None) {
                return error;
            }
        }
    }

    if (const ErrorCode error = batch.Flush(answer); error != ErrorCode::None) {
        return error;
    }

    for (const uint32 index : borders) {
        Border& border = borders_[index];
        border.isReceiverVisible = border.visible.Test(ReceiverCellOf(border));
    }

    return ErrorCode::None;
}

bool BakeDistanceField::IsVisibleCell(int64 x, int64 y) const noexcept {
    // 배율로 나누기 전에 본다. −1 / upsample은 0이라 나눈 뒤에 보면 범위 밖을 읽는다.
    const int64 cells = int64{context_->Resolution()} * upsample_;
    if (x < 0 || y < 0 || x >= cells || y >= cells) {
        return false;
    }

    const uint32 texelX = static_cast<uint32>(x / upsample_);
    const uint32 texelY = static_cast<uint32>(y / upsample_);
    if (const uint32 index = FindBorder(texelX, texelY); index != BakeNoIndex) {
        return borders_[index].visible.Test(static_cast<uint32>(y % upsample_) * upsample_ +
                                            static_cast<uint32>(x % upsample_));
    }

    return IsVisible(context_->TexelAt(texelX, texelY));
}

bool BakeDistanceField::IsEdgeCell(const Border& border, uint32 cell) const noexcept {
    using namespace BakeDistanceField_cpp;
    if (!border.covered.Test(cell) || border.visible.Test(cell)) {
        return false;
    }

    const uint32 resolution = context_->Resolution();
    const int64 x = int64{border.texel % resolution} * upsample_ + cell % upsample_;
    const int64 y = int64{border.texel / resolution} * upsample_ + cell / upsample_;
    for (const Offset& offset : Neighbors) {
        if (IsVisibleCell(x + offset.x, y + offset.y)) {
            return true;
        }
    }

    return false;
}

usize BakeDistanceField::EdgeSlotOf(const Border& border) const noexcept {
    const uint32 x = border.texel % context_->Resolution();
    const usize y = border.texel / context_->Resolution();
    return y * context_->TilesPerSide() + x / BakeTileSize;
}

BakeDistanceField::Edge BakeDistanceField::EdgeOf(const Border& border,
                                                  const BakeShadowCells& cells, usize slot,
                                                  uint32 cell) const noexcept {
    using namespace BakeDistanceField_cpp;
    constexpr float Unknown = NumericLimits<float>::Max();
    // 같은 texel 안에 이웃이 하나도 없을 때의 칸 크기(cm)다.
    constexpr float DefaultCellSize = 1.0f;
    Edge out;
    out.position = PointOf(border, cells, slot, cell).point.position;
    out.x = border.texel % context_->Resolution();
    out.y = border.texel / context_->Resolution();
    float sizeX = Unknown;
    float sizeY = Unknown;
    const int32 count = static_cast<int32>(upsample_);
    for (const Offset& offset : Neighbors) {
        const int32 x = static_cast<int32>(cell % upsample_) + offset.x;
        const int32 y = static_cast<int32>(cell / upsample_) + offset.y;
        const uint32 neighbor = static_cast<uint32>(y * count + x);
        if (x < 0 || y < 0 || x >= count || y >= count || !border.covered.Test(neighbor)) {
            continue;
        }

        const Vec3 at = PointOf(border, cells, slot, neighbor).point.position;
        float& size = offset.x != 0 ? sizeX : sizeY;
        size = math::Min(size, (at - out.position).Length());
    }

    if (sizeX == Unknown) {
        sizeX = sizeY == Unknown ? DefaultCellSize : sizeY;
    }

    out.rangeX = SpreadRangeOf(sizeX, upsample_);
    out.rangeY = SpreadRangeOf(sizeY == Unknown ? sizeX : sizeY, upsample_);
    return out;
}

ErrorCode BakeDistanceField::CountTileEdges(const BakeTexelRect& tile,
                                            Array<usize>& starts) const noexcept {
    Array<uint32> borders(context_->Memory());
    if (const ErrorCode error = CollectTileBorders(tile, borders); error != ErrorCode::None) {
        return error;
    }

    for (const uint32 index : borders) {
        const Border& border = borders_[index];
        usize& count = starts[EdgeSlotOf(border)];
        for (uint32 cell = 0; cell < CellCount(); ++cell) {
            count += IsEdgeCell(border, cell) ? 1 : 0;
        }
    }

    return ErrorCode::None;
}

ErrorCode BakeDistanceField::FillTileEdges(const BakeTexelRect& tile,
                                           Array<usize>& starts) noexcept {
    Array<uint32> borders(context_->Memory());
    if (const ErrorCode error = CollectTileBorders(tile, borders); error != ErrorCode::None) {
        return error;
    }

    // 경계 점이 있는 texel만 칸을 다시 만든다.
    Array<uint32> active(context_->Memory());
    Array<uint32> texels(context_->Memory());
    for (const uint32 index : borders) {
        const Border& border = borders_[index];
        bool hasEdge = false;
        for (uint32 cell = 0; cell < CellCount() && !hasEdge; ++cell) {
            hasEdge = IsEdgeCell(border, cell);
        }

        if (hasEdge &&
            (!active.TryPushBack(uint32{index}) || !texels.TryPushBack(uint32{border.texel}))) {
            return ErrorCode::OutOfMemory;
        }
    }

    if (active.IsEmpty()) {
        return ErrorCode::None;
    }

    BakeShadowCells cells(*context_, upsample_);
    if (const ErrorCode error = cells.Build(tile, texels.View()); error != ErrorCode::None) {
        return error;
    }

    for (usize slot = 0; slot < active.Size(); ++slot) {
        const Border& border = borders_[active[slot]];
        usize& next = starts[EdgeSlotOf(border)];
        for (uint32 cell = 0; cell < CellCount(); ++cell) {
            if (IsEdgeCell(border, cell)) {
                edges_[next] = EdgeOf(border, cells, slot, cell);
                ++next;
            }
        }
    }

    return ErrorCode::None;
}

ErrorCode BakeDistanceField::CollectEdges() noexcept {
    // 점이 많으면 GB 단위라 한 벌만 둔다. (줄, tile 칸)마다 수를 먼저 세어 쓸 자리를 정한다.
    const usize rows = context_->Resolution();
    const usize columns = context_->TilesPerSide();
    Array<usize> starts(context_->Memory());
    if (!starts.TryResize(rows * columns) || !rowEdges_.TryResize(rows + 1)) {
        return ErrorCode::OutOfMemory;
    }

    const ErrorCode counted =
        context_->Splitter().ForEach(context_->TileCount(), [&](usize tile) noexcept {
            return CountTileEdges(context_->TileAt(tile), starts);
        });
    if (counted != ErrorCode::None) {
        return counted;
    }

    usize total = 0;
    for (usize row = 0; row < rows; ++row) {
        rowEdges_[row] = total;
        for (usize column = 0; column < columns; ++column) {
            usize& start = starts[row * columns + column];
            const usize count = start;
            start = total;
            total += count;
        }
    }

    rowEdges_[rows] = total;
    if (!edges_.TryResize(total)) {
        return ErrorCode::OutOfMemory;
    }

    return context_->Splitter().ForEach(context_->TileCount(), [&](usize tile) noexcept {
        return FillTileEdges(context_->TileAt(tile), starts);
    });
}

ErrorCode BakeDistanceField::SpreadRow(uint32 y, Array<float>& channel, float gain) const noexcept {
    using namespace BakeDistanceField_cpp;
    constexpr float Untouched = NumericLimits<float>::Max();
    const uint32 resolution = context_->Resolution();
    // 거리를 받는 자리와 지금까지 가장 가까운 거리의 제곱이다.
    Array<Vec3> receivers(context_->Memory());
    Array<uint8> isVisible(context_->Memory());
    Array<float> nearest(context_->Memory());
    if (!receivers.TryResize(resolution) || !isVisible.TryResize(resolution) ||
        !nearest.TryResize(resolution)) {
        return ErrorCode::OutOfMemory;
    }

    for (uint32 x = 0; x < resolution; ++x) {
        const usize texel = context_->TexelAt(x, y);
        receivers[x] = texels_->PointAt(texel).position;
        isVisible[x] = IsVisible(texel) ? 1 : 0;
        nearest[x] = Untouched;
    }

    for (uint32 index = rowBorders_[y]; index < rowBorders_[y + 1]; ++index) {
        const Border& border = borders_[index];
        receivers[border.texel % resolution] = border.receiver;
        isVisible[border.texel % resolution] = border.isReceiverVisible ? 1 : 0;
    }

    const uint32 firstRow = y > MaxSpreadTexels ? y - MaxSpreadTexels : 0;
    const uint32 endRow = math::Min(y + MaxSpreadTexels + 1, resolution);
    for (usize index = rowEdges_[firstRow]; index < rowEdges_[endRow]; ++index) {
        const Edge& edge = edges_[index];
        if ((edge.y > y ? edge.y - y : y - edge.y) > edge.rangeY) {
            continue;
        }

        const uint32 endX = math::Min(edge.x + edge.rangeX + 1, resolution);
        for (uint32 x = edge.x > edge.rangeX ? edge.x - edge.rangeX : 0; x < endX; ++x) {
            if (IsReached(context_->TexelAt(x, y))) {
                nearest[x] = math::Min(nearest[x], (receivers[x] - edge.position).LengthSquared());
            }
        }
    }

    for (uint32 x = 0; x < resolution; ++x) {
        const usize texel = context_->TexelAt(x, y);
        if (!IsReached(texel) || channel[texel] != BakeShadowNotCovered) {
            continue;
        }

        if (nearest[x] == Untouched) {
            channel[texel] = IsVisible(texel) ? 1.0f : 0.0f;
            continue;
        }

        const float distance =
            math::Min(math::Sqrt(nearest[x]) / BakeShadowTransitionDistance, 1.0f);
        const float value = isVisible[x] != 0 ? 0.5f + 0.5f * distance : 0.5f - 0.5f * distance;
        channel[texel] = SteepenBakeShadow(value, gain);
    }

    return ErrorCode::None;
}

ErrorCode BakeDistanceField::WriteTo(Array<float>& channel, float gain) noexcept {
    if (const ErrorCode error = CollectBorders(); error != ErrorCode::None) {
        return error;
    }

    const ErrorCode traced =
        context_->Splitter().ForEach(context_->TileCount(), [&](usize tile) noexcept {
            const BakeTexelRect rect = context_->TileAt(tile);
            const ErrorCode error = TraceCells(rect);
            context_->Splitter().AddProgress(rect.TexelCount() * BakeShadowHighWork);
            return error;
        });
    if (traced != ErrorCode::None) {
        return traced;
    }

    if (const ErrorCode error = CollectEdges(); error != ErrorCode::None) {
        return error;
    }

    return context_->Splitter().ForEach(context_->Resolution(), [&](usize row) noexcept {
        const ErrorCode error = SpreadRow(static_cast<uint32>(row), channel, gain);
        context_->Splitter().AddProgress(context_->Resolution() * BakeShadowSpreadWork);
        return error;
    });
}

} // namespace rocks::ignis
