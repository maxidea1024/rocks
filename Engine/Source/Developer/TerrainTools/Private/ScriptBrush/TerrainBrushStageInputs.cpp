// 스크립트 brush의 저장된 결과와 임시 값을 병합에 넣기(Docs/Design/Terrain 18.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainBrushStageInputs.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <TerrainTools/Merge/TerrainMerge.h>
#include <TerrainTools/Merge/TerrainWeightBlendMode.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageResult.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageSet.h>

namespace rocks {

namespace {

// 단의 값을 out에 쓴다. 입력이 결과를 만든 때와 같거나 그때 입력(before)을 모르면 결과 그대로이고,
// 다르면 임시 값이다: 입력이 달라진 만큼 결과를 옮긴다. brush가 앞 결과에 더하는 모양이면 맞는 값과
// 같다.
template <typename T>
void BrushStageValues(Span<const T> input, Span<const T> before, Span<const T> output,
                      bool isCurrent, Span<T> out) noexcept {
    const bool isMoved = !isCurrent && !before.IsEmpty();
    for (usize index = 0; index < out.Size(); ++index) {
        const int32 moved =
            isMoved ? static_cast<int32>(input[index]) - static_cast<int32>(before[index]) : 0;
        out[index] = static_cast<T>(math::Clamp(static_cast<int32>(output[index]) + moved, 0,
                                                static_cast<int32>(NumericLimits<T>::Max())));
    }
}

// planes에 길이 count의 평면 하나를 더한다.
template <typename T>
Result<Span<T>> AddBrushPlane(Array<Array<T>>& planes, usize count) noexcept {
    using PlaneResult = Result<Span<T>>;
    Array<T> plane(TerrainAllocator());
    if (auto resized = plane.TryResize(count); !resized) {
        return PlaneResult::Failure(resized.Error());
    }

    if (auto added = planes.TryPushBack(Move(plane)); !added) {
        return PlaneResult::Failure(added.Error());
    }

    return PlaneResult::Success(planes.Last().View());
}

} // namespace

void TerrainBrushStageInputs::Begin(Span<const TerrainBrushStageData> rows,
                                    usize vertexCount) noexcept {
    rows_ = rows;
    vertexCount_ = vertexCount;
    heightPlanes_.Clear();
    weightPlanes_.Clear();
    lines_.Clear();
    heightUses_.Clear();
    weightUses_.Clear();
}

bool TerrainBrushStageInputs::UsedStale() const noexcept {
    for (const auto* uses : {&heightUses_, &weightUses_}) {
        for (const TerrainBrushStageUse& use : *uses) {
            if (use.isStale) {
                return true;
            }
        }
    }

    return false;
}

const TerrainBrushStageData* TerrainBrushStageInputs::FindRow(const Guid& layer) const noexcept {
    for (const TerrainBrushStageData& row : rows_) {
        if (row.layer == layer) {
            return &row;
        }
    }

    return nullptr;
}

Result<void> TerrainBrushStageInputs::AddHeights(const Guid& layer,
                                                 Array<TerrainHeightMergeLayer>& layers) noexcept {
    const TerrainBrushStage* const stage = stages_ != nullptr ? stages_->Find(layer) : nullptr;
    if (stage == nullptr || !stage->changesHeights) {
        return Result<void>::Success();
    }

    const TerrainBrushStageData* const row = FindRow(layer);
    if (row == nullptr || row->heightState == ContentHash{}) {
        // 한 번도 성공하지 못했다. 입력 그대로 둔다.
        return heightUses_.TryPushBack(TerrainBrushStageUse{layer, true});
    }

    if (auto resized = heightInput_.TryResize(vertexCount_); !resized) {
        return resized;
    }

    if (auto merged = TerrainMerge::MergeHeights(layers.View(), heightInput_.View()); !merged) {
        return merged;
    }

    const Span<const uint16> input = heightInput_.View();
    const bool isCurrent = TerrainBrushPlaneHash(input) == row->heightInput;
    if (!row->heights.IsEmpty()) {
        auto plane = AddBrushPlane(heightPlanes_, vertexCount_);
        if (!plane) {
            return Result<void>::Failure(plane.Error());
        }

        BrushStageValues<uint16>(input, row->inputHeights.View(), row->heights.View(), isCurrent,
                                 plane.Value());
        // 상대 0에 alpha 1로 더하는 layer 하나는 정수 그대로 그 높이다.
        TerrainHeightMergeLayer result;
        result.heights = plane.Value();
        layers.Clear();
        if (auto added = layers.TryPushBack(result); !added) {
            return added;
        }
    }

    return heightUses_.TryPushBack(TerrainBrushStageUse{layer, !isCurrent});
}

Result<void> TerrainBrushStageInputs::AddPaintLayers(const Guid& layer,
                                                     Array<AssetId>& out) noexcept {
    const TerrainBrushStage* const stage = stages_ != nullptr ? stages_->Find(layer) : nullptr;
    const TerrainBrushStageData* const row = stage != nullptr ? FindRow(layer) : nullptr;
    if (row == nullptr) {
        return Result<void>::Success();
    }

    for (const AssetId& paintLayer : stage->paintLayers) {
        if (row->FindWeights(paintLayer) == nullptr || out.Contains(paintLayer)) {
            continue;
        }

        if (auto added = out.TryPushBack(paintLayer); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainBrushStageInputs::AddWeights(const Guid& layer,
                                                 Span<const TerrainPaintLayerBlend> blends,
                                                 Span<const AssetId> ids,
                                                 Array<TerrainWeightMergeLayer>& layers) noexcept {
    const TerrainBrushStage* const stage = stages_ != nullptr ? stages_->Find(layer) : nullptr;
    if (stage == nullptr || stage->paintLayers.IsEmpty()) {
        return Result<void>::Success();
    }

    const TerrainBrushStageData* const row = FindRow(layer);
    if (row == nullptr || row->weightState == ContentHash{}) {
        return weightUses_.TryPushBack(TerrainBrushStageUse{layer, true});
    }

    if (auto resized = weightInputs_.TryResize(ids.Size() * vertexCount_); !resized) {
        return resized;
    }

    // brush가 받는 값과 같은 8 bit다. Replace도 이 반올림으로 견준다.
    if (auto merged = TerrainMerge::MergeUnfinishedWeights(blends, layers.View(), vertexCount_,
                                                           weightInputs_.View());
        !merged) {
        return merged;
    }

    Array<TerrainWeightMergePlane> line(TerrainAllocator());
    if (auto resized = line.TryResize(ids.Size()); !resized) {
        return resized;
    }

    for (TerrainWeightMergePlane& plane : line) {
        plane.blendMode = TerrainWeightBlendMode::Excluded;
    }

    bool isStale = false;
    bool hasResult = false;
    for (const AssetId& paintLayer : stage->paintLayers) {
        const TerrainBrushStageWeights* const entry = row->FindWeights(paintLayer);
        if (entry == nullptr) {
            isStale = true;
            continue;
        }

        usize paint = 0;
        while (paint < ids.Size() && ids[paint] != paintLayer) {
            ++paint;
        }

        if (paint == ids.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const Span<const uint8> input(weightInputs_.Data() + paint * vertexCount_, vertexCount_);
        const bool isCurrent = TerrainBrushPlaneHash(input) == entry->input;
        isStale = isStale || !isCurrent;
        if (entry->weights.IsEmpty()) {
            continue;
        }

        auto plane = AddBrushPlane(weightPlanes_, vertexCount_);
        if (!plane) {
            return Result<void>::Failure(plane.Error());
        }

        BrushStageValues<uint8>(input, entry->inputWeights.View(), entry->weights.View(), isCurrent,
                                plane.Value());
        line[paint].weights = plane.Value();
        line[paint].blendMode = TerrainWeightBlendMode::Replace;
        hasResult = true;
    }

    if (hasResult) {
        if (auto kept = lines_.TryPushBack(Move(line)); !kept) {
            return kept;
        }

        TerrainWeightMergeLayer result;
        result.planes = lines_.Last().View();
        if (auto added = layers.TryPushBack(result); !added) {
            return added;
        }
    }

    return weightUses_.TryPushBack(TerrainBrushStageUse{layer, isStale});
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
