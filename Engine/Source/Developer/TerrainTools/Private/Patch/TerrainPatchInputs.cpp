// 패치 layer의 병합 입력(Docs/Design/Terrain 15.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPatchInputs.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <TerrainTools/Edit/TerrainEditLayerState.h>
#include <TerrainTools/Patch/TerrainPatchSet.h>
#include <TerrainTools/World/TerrainWorldEditLayer.h>

namespace rocks {

namespace {

// pool에서 count개짜리 배열을 하나 꺼낸다. 모자라면 더한다. 꺼낸 자리는 Begin 뒤에 다시 쓴다.
template <typename T>
Result<Span<T>> PatchTakeArray(Array<Array<T>>& pool, usize& used, usize count) noexcept {
    if (used == pool.Size()) {
        if (auto added = pool.TryPushBack(Array<T>(TerrainAllocator())); !added) {
            return Result<Span<T>>::Failure(added.Error());
        }
    }

    Array<T>& taken = pool[used];
    if (auto resized = taken.TryResize(count); !resized) {
        return Result<Span<T>>::Failure(resized.Error());
    }

    ++used;
    return Result<Span<T>>::Success(taken.View());
}

bool PatchPaints(Span<const AssetId> paintLayers, const AssetId& paintLayer) noexcept {
    for (const AssetId& painted : paintLayers) {
        if (painted == paintLayer) {
            return true;
        }
    }

    return false;
}

} // namespace

void TerrainPatchInputs::Begin(IntVec2 component, usize vertexCount) noexcept {
    component_ = component;
    vertexCount_ = vertexCount;
    wordPlaneCount_ = 0;
    bytePlaneCount_ = 0;
    rowCount_ = 0;
    isTextureMissing_ = false;
}

Result<void> TerrainPatchInputs::AddHeights(const TerrainEditLayerState& layer,
                                            Array<TerrainHeightMergeLayer>& out) noexcept {
    if (layer.heightAlpha == 0.0f) {
        return Result<void>::Success();
    }

    if (auto found = FindTouching(layer); !found) {
        return found;
    }

    for (const uint32 patch : touching_) {
        if (!patches_->AffectsHeights(patch)) {
            continue;
        }

        if (const ErrorCode failure = patches_->HeightTextureFailure(patch);
            failure != ErrorCode::None) {
            isTextureMissing_ = true;
            return Result<void>::Failure(failure);
        }

        auto heights = PatchTakeArray(wordPlanes_, wordPlaneCount_, vertexCount_);
        if (!heights) {
            return Result<void>::Failure(heights.Error());
        }

        auto alpha = PatchTakeArray(wordPlanes_, wordPlaneCount_, vertexCount_);
        if (!alpha) {
            return Result<void>::Failure(alpha.Error());
        }

        if (auto filled = patches_->FillHeights(patch, component_, heights.Value(), alpha.Value());
            !filled) {
            return filled;
        }

        TerrainHeightMergeLayer input;
        input.heights = heights.Value();
        input.heightAlpha = alpha.Value();
        input.blendMode = TerrainHeightBlendMode::AlphaBlend;
        input.alpha = layer.heightAlpha;
        if (auto added = out.TryPushBack(input); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainPatchInputs::AddPaintLayers(const TerrainWorldEditLayer& layer,
                                                Array<AssetId>& out) noexcept {
    if (layer.weightAlpha == 0.0f) {
        return Result<void>::Success();
    }

    if (auto found = FindTouching(layer.state); !found) {
        return found;
    }

    for (const uint32 patch : touching_) {
        for (const AssetId& paintLayer : patches_->PaintLayers(patch)) {
            if (out.Contains(paintLayer)) {
                continue;
            }

            if (auto added = out.TryPushBack(paintLayer); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainPatchInputs::AddWeights(const TerrainWorldEditLayer& layer,
                                            Span<const AssetId> ids,
                                            Array<TerrainWeightMergeLayer>& out) noexcept {
    if (layer.weightAlpha == 0.0f) {
        return Result<void>::Success();
    }

    if (auto found = FindTouching(layer.state); !found) {
        return found;
    }

    for (const uint32 patch : touching_) {
        if (patches_->PaintLayers(patch).IsEmpty()) {
            continue;
        }

        auto row = MakeRow(patch, layer.weightAlpha, ids);
        if (!row) {
            return Result<void>::Failure(row.Error());
        }

        if (row.Value().IsEmpty()) {
            continue;
        }

        // layer alpha는 정점 alpha에 이미 곱했다.
        TerrainWeightMergeLayer input;
        input.planes = row.Value();
        if (auto added = out.TryPushBack(input); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainPatchInputs::FindTouching(const TerrainEditLayerState& layer) noexcept {
    touching_.Clear();
    if (layer.storesData || !layer.visible) {
        return Result<void>::Success();
    }

    return patches_ != nullptr ? patches_->Touching(layer.layerGuid, component_, touching_)
                               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<Span<const TerrainWeightMergePlane>>
TerrainPatchInputs::MakeRow(uint32 patch, float layerAlpha, Span<const AssetId> ids) noexcept {
    using RowResult = Result<Span<const TerrainWeightMergePlane>>;
    auto row = PatchTakeArray(rows_, rowCount_, ids.Size());
    if (!row) {
        return RowResult::Failure(row.Error());
    }

    bool changesAny = false;
    for (usize paint = 0; paint < ids.Size(); ++paint) {
        TerrainWeightMergePlane& plane = row.Value()[paint];
        plane = TerrainWeightMergePlane{};
        plane.blendMode = TerrainWeightBlendMode::Excluded;
        if (!PatchPaints(patches_->PaintLayers(patch), ids[paint])) {
            continue;
        }

        if (const ErrorCode failure = patches_->WeightTextureFailure(patch, ids[paint]);
            failure != ErrorCode::None) {
            isTextureMissing_ = true;
            return RowResult::Failure(failure);
        }

        auto weights = PatchTakeArray(bytePlanes_, bytePlaneCount_, vertexCount_);
        if (!weights) {
            return RowResult::Failure(weights.Error());
        }

        auto alpha = PatchTakeArray(wordPlanes_, wordPlaneCount_, vertexCount_);
        if (!alpha) {
            return RowResult::Failure(alpha.Error());
        }

        auto filled = patches_->FillWeights(patch, ids[paint], layerAlpha, component_,
                                            weights.Value(), alpha.Value());
        if (!filled) {
            return RowResult::Failure(filled.Error());
        }

        if (!filled.Value()) {
            continue;
        }

        plane.weights = weights.Value();
        plane.alpha = alpha.Value();
        // 섞는 방식은 정점 alpha의 마커가 정한다.
        plane.blendMode = TerrainWeightBlendMode::AlphaBlend;
        changesAny = true;
    }

    return RowResult::Success(changesAny ? Span<const TerrainWeightMergePlane>(row.Value())
                                         : Span<const TerrainWeightMergePlane>());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
