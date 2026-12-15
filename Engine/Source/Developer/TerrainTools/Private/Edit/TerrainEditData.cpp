// 편집 데이터 접점의 묶음·사각형·찾기(Docs/Design/Terrain 5.5절 TN1e 세부).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditDataInternal.h"

#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainSizing.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <TerrainTools/Edit/TerrainEditData.h>

namespace rocks {

namespace {

constexpr int64 EditInt32Max = NumericLimits<int32>::Max();

// 행 우선(y 먼저, 그다음 x) 순서다.
bool EditRowMajorLess(IntVec2 left, IntVec2 right) noexcept {
    if (left.y != right.y) {
        return left.y < right.y;
    }

    return left.x < right.x;
}

} // namespace

Result<TerrainEditData> TerrainEditData::Create(int32 componentSizeQuads,
                                                Span<const TerrainEditComponent> components,
                                                Span<const TerrainEditLayerState> layers,
                                                TerrainChangeSink& sink) noexcept {
    using CreateResult = Result<TerrainEditData>;
    if (!TerrainSizing::IsValidComponentSizeQuads(componentSizeQuads)) {
        return CreateResult::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < layers.Size(); ++index) {
        if (layers[index].layerGuid == Guid{}) {
            return CreateResult::Failure(ErrorCode::InvalidArgument);
        }

        for (usize other = 0; other < index; ++other) {
            if (layers[other].layerGuid == layers[index].layerGuid) {
                return CreateResult::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    for (const TerrainEditComponent& component : components) {
        if (component.data == nullptr || component.data->componentSizeQuads != componentSizeQuads ||
            component.sectionBase.x % componentSizeQuads != 0 ||
            component.sectionBase.y % componentSizeQuads != 0 ||
            static_cast<int64>(component.sectionBase.x) + componentSizeQuads > EditInt32Max ||
            static_cast<int64>(component.sectionBase.y) + componentSizeQuads > EditInt32Max) {
            return CreateResult::Failure(ErrorCode::InvalidArgument);
        }

        if (auto valid = component.data->Validate(); !valid) {
            return CreateResult::Failure(valid.Error());
        }

        for (const TerrainEditLayerState& layer : layers) {
            if (component.data->FindLayer(layer.layerGuid) == nullptr) {
                return CreateResult::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    TerrainEditData edit;
    edit.componentSizeQuads_ = componentSizeQuads;
    edit.sink_ = &sink;
    if (auto appended = edit.components_.TryAppend(components); !appended) {
        return CreateResult::Failure(appended.Error());
    }

    if (auto appended = edit.layers_.TryAppend(layers); !appended) {
        return CreateResult::Failure(appended.Error());
    }

    if (auto resized = edit.sorted_.TryResize(components.Size()); !resized) {
        return CreateResult::Failure(resized.Error());
    }

    for (usize index = 0; index < components.Size(); ++index) {
        edit.sorted_[index] = static_cast<int32>(index);
    }

    edit.sorted_.Sort([components](int32 left, int32 right) noexcept {
        return EditRowMajorLess(components[static_cast<usize>(left)].sectionBase,
                                components[static_cast<usize>(right)].sectionBase);
    });

    for (usize index = 1; index < edit.sorted_.Size(); ++index) {
        if (components[static_cast<usize>(edit.sorted_[index - 1])].sectionBase ==
            components[static_cast<usize>(edit.sorted_[index])].sectionBase) {
            return CreateResult::Failure(ErrorCode::InvalidArgument);
        }
    }

    return CreateResult::Success(Move(edit));
}

Result<void> TerrainEditData::ValidateRect(const TerrainVertexRect& rect,
                                           usize valueCount) const noexcept {
    if (rect.min.x > rect.max.x || rect.min.y > rect.max.y) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 곱이 넘치지 않게 나눗셈으로 비교한다(너비·높이는 각각 2³²까지).
    const uint64 width = static_cast<uint64>(static_cast<int64>(rect.max.x) - rect.min.x + 1);
    const uint64 height = static_cast<uint64>(static_cast<int64>(rect.max.y) - rect.min.y + 1);
    const uint64 count = valueCount;
    if (count % width != 0 || count / width != height) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

const TerrainEditLayerState* TerrainEditData::FindLayerState(const Guid& layerGuid) const noexcept {
    for (const TerrainEditLayerState& layer : layers_) {
        if (layer.layerGuid == layerGuid) {
            return &layer;
        }
    }

    return nullptr;
}

bool TerrainEditData::Overlap(int32 componentIndex, const TerrainVertexRect& rect,
                              LocalRect& local) const noexcept {
    const IntVec2 base = components_[static_cast<usize>(componentIndex)].sectionBase;
    const int64 lowX = math::Max<int64>(rect.min.x, base.x);
    const int64 highX =
        math::Min<int64>(rect.max.x, static_cast<int64>(base.x) + componentSizeQuads_);
    const int64 lowY = math::Max<int64>(rect.min.y, base.y);
    const int64 highY =
        math::Min<int64>(rect.max.y, static_cast<int64>(base.y) + componentSizeQuads_);
    if (lowX > highX || lowY > highY) {
        return false;
    }

    local.minX = static_cast<int32>(lowX - base.x);
    local.maxX = static_cast<int32>(highX - base.x);
    local.minY = static_cast<int32>(lowY - base.y);
    local.maxY = static_cast<int32>(highY - base.y);
    return true;
}

int32 TerrainEditData::FindComponentAt(int64 cellX, int64 cellY) const noexcept {
    const int64 baseX = cellX * componentSizeQuads_;
    const int64 baseY = cellY * componentSizeQuads_;
    usize low = 0;
    usize high = sorted_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const IntVec2 base = components_[static_cast<usize>(sorted_[middle])].sectionBase;
        const bool less = base.y != baseY ? base.y < baseY : base.x < baseX;
        if (less) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < sorted_.Size()) {
        const IntVec2 base = components_[static_cast<usize>(sorted_[low])].sectionBase;
        if (base.x == baseX && base.y == baseY) {
            return sorted_[low];
        }
    }

    return -1;
}

// 정점 (x, y)의 "주인 칸"은 (floor(x / CSQ), floor(y / CSQ))다. 칸 component가 있으면 칸의 정점은
// 모두 있다. 없으면 칸 왼쪽 열(x = 칸 x · CSQ)은 왼쪽 이웃이, 위쪽 행은 위 이웃이, 왼쪽 위
// 모서리는 셋 중 하나가 가진다.
usize TerrainEditData::CountSkippedVertices(const TerrainVertexRect& rect) const noexcept {
    const int64 size = componentSizeQuads_;
    const int64 firstCellX = TerrainEditFloorDiv(rect.min.x, size);
    const int64 lastCellX = TerrainEditFloorDiv(rect.max.x, size);
    const int64 firstCellY = TerrainEditFloorDiv(rect.min.y, size);
    const int64 lastCellY = TerrainEditFloorDiv(rect.max.y, size);
    usize skipped = 0;
    for (int64 cellY = firstCellY; cellY <= lastCellY; ++cellY) {
        const int64 lowY = math::Max<int64>(rect.min.y, cellY * size);
        const int64 highY = math::Min<int64>(rect.max.y, cellY * size + size - 1);
        const int64 height = highY - lowY + 1;
        for (int64 cellX = firstCellX; cellX <= lastCellX; ++cellX) {
            if (FindComponentAt(cellX, cellY) >= 0) {
                continue;
            }

            const int64 lowX = math::Max<int64>(rect.min.x, cellX * size);
            const int64 highX = math::Min<int64>(rect.max.x, cellX * size + size - 1);
            const int64 width = highX - lowX + 1;
            const bool hasLeftColumn = lowX == cellX * size;
            const bool hasTopRow = lowY == cellY * size;
            const bool left = hasLeftColumn && FindComponentAt(cellX - 1, cellY) >= 0;
            const bool top = hasTopRow && FindComponentAt(cellX, cellY - 1) >= 0;
            int64 covered = (left ? height : 0) + (top ? width : 0) - (left && top ? 1 : 0);
            if (hasLeftColumn && hasTopRow && !left && !top &&
                FindComponentAt(cellX - 1, cellY - 1) >= 0) {
                covered += 1;
            }

            skipped += static_cast<usize>(width * height - covered);
        }
    }

    return skipped;
}

Result<void> TerrainEditData::ComponentsInRect(const TerrainVertexRect& rect,
                                               Array<int32>& out) const noexcept {
    out.Clear();
    if (rect.min.x > rect.max.x || rect.min.y > rect.max.y) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bool outOfMemory = false;
    ForEachTouched(rect, TouchOrder::RowMajor,
                   [&](int32 componentIndex, const LocalRect&) noexcept {
                       if (!outOfMemory && !out.TryPushBack(componentIndex)) {
                           outOfMemory = true;
                       }
                   });
    if (outOfMemory) {
        out.Clear();
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

usize TerrainEditData::RemoveUnusedPaintLayers() noexcept {
    usize removed = 0;
    for (TerrainEditComponent& component : components_) {
        for (TerrainEditLayerData& layer : component.data->layers) {
            for (usize index = layer.weights.Size(); index > 0; --index) {
                // alpha 평면이 있으면 0 weight도 섞기 표지로 병합을 바꾸므로 남긴다.
                const TerrainEditLayerWeights& weights = layer.weights[index - 1];
                if (weights.alpha.IsEmpty() && TerrainEditIsAllZero(weights.weights.View())) {
                    // 범위 안 제거는 실패하지 않는다.
                    const bool erased = static_cast<bool>(layer.weights.TryRemoveAt(index - 1));
                    ROCKS_ASSERT(erased);
                    ++removed;
                }
            }
        }

        Array<TerrainMergedWeights>& merged = component.data->merged.weights;
        for (usize index = merged.Size(); index > 0; --index) {
            if (TerrainEditIsAllZero(merged[index - 1].weights.View())) {
                const bool erased = static_cast<bool>(merged.TryRemoveAt(index - 1));
                ROCKS_ASSERT(erased);
                ++removed;
            }
        }
    }

    return removed;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
