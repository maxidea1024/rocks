// component 편집 소스(Docs/Design/Terrain 2.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/TerrainSizing.h>

namespace rocks {

namespace {

template <typename T>
Result<void> FillComponentEditPlane(Array<T>& plane, usize count, T value) noexcept {
    if (auto resized = plane.TryResize(count); !resized) {
        return resized;
    }

    for (usize index = 0; index < count; ++index) {
        plane[index] = value;
    }

    return Result<void>::Success();
}

bool IsComponentPlaneSize(usize size, usize vertexCount, bool optional) noexcept {
    return size == vertexCount || (optional && size == 0);
}

// entries의 식별자(getId)에 겹침이 있는지 본다. 정렬 사본으로 O(n log n)이다(손상된 bulk가 큰 n을
// 줘도 시간이 n²로 늘지 않게 — 2.3절). 할당 실패는 OutOfMemory다.
template <typename Entry, typename GetId>
Result<bool> HasDuplicateComponentIds(const Array<Entry>& entries, GetId getId) noexcept {
    if (entries.Size() < 2) {
        return Result<bool>::Success(false);
    }

    Array<Guid> ids(TerrainAllocator());
    if (auto resized = ids.TryResize(entries.Size()); !resized) {
        return Result<bool>::Failure(resized.Error());
    }

    for (usize index = 0; index < entries.Size(); ++index) {
        ids[index] = getId(entries[index]);
    }

    algo::Sort(ids.View(),
               [](const Guid& left, const Guid& right) noexcept { return GuidLess(left, right); });
    for (usize index = 1; index < ids.Size(); ++index) {
        if (ids[index - 1] == ids[index]) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

Result<void> CloneBrushStage(const TerrainBrushStageData& source,
                             TerrainBrushStageData& target) noexcept {
    target.layer = source.layer;
    target.heightState = source.heightState;
    target.weightState = source.weightState;
    target.heightInput = source.heightInput;
    target.staleInputs = source.staleInputs;
    target.staleStates = source.staleStates;
    if (auto copied = target.heights.TryAppend(source.heights.View()); !copied) {
        return copied;
    }

    if (auto copied = target.inputHeights.TryAppend(source.inputHeights.View()); !copied) {
        return copied;
    }

    if (auto reserved = target.weights.TryReserve(source.weights.Size()); !reserved) {
        return reserved;
    }

    for (const TerrainBrushStageWeights& entry : source.weights) {
        TerrainBrushStageWeights cloned;
        cloned.layerInfo = entry.layerInfo;
        cloned.input = entry.input;
        if (auto copied = cloned.weights.TryAppend(entry.weights.View()); !copied) {
            return copied;
        }

        if (auto copied = cloned.inputWeights.TryAppend(entry.inputWeights.View()); !copied) {
            return copied;
        }

        (void)target.weights.TryPushBack(Move(cloned));
    }

    return Result<void>::Success();
}

Result<void> CloneComponentMerged(const TerrainMergedData& source,
                                  TerrainMergedData& target) noexcept {
    target.pending = source.pending;
    if (auto copied = target.heights.TryAppend(source.heights.View()); !copied) {
        return copied;
    }

    if (auto copied = target.normalX.TryAppend(source.normalX.View()); !copied) {
        return copied;
    }

    if (auto copied = target.normalY.TryAppend(source.normalY.View()); !copied) {
        return copied;
    }

    if (auto reserved = target.weights.TryReserve(source.weights.Size()); !reserved) {
        return reserved;
    }

    for (const TerrainMergedWeights& weights : source.weights) {
        TerrainMergedWeights cloned;
        cloned.layerInfo = weights.layerInfo;
        if (auto copied = cloned.weights.TryAppend(weights.weights.View()); !copied) {
            return copied;
        }

        (void)target.weights.TryPushBack(Move(cloned));
    }

    if (auto reserved = target.brushStages.TryReserve(source.brushStages.Size()); !reserved) {
        return reserved;
    }

    for (const TerrainBrushStageData& stage : source.brushStages) {
        TerrainBrushStageData cloned;
        if (auto copied = CloneBrushStage(stage, cloned); !copied) {
            return copied;
        }

        (void)target.brushStages.TryPushBack(Move(cloned));
    }

    return target.patches.TryAppend(source.patches.View());
}

Result<void> ValidateLayerWeights(const TerrainEditLayerData& layer, usize vertexCount) noexcept {
    for (const TerrainEditLayerWeights& entry : layer.weights) {
        if (entry.layerInfo.IsNull() ||
            !IsComponentPlaneSize(entry.weights.Size(), vertexCount, false) ||
            !IsComponentPlaneSize(entry.alpha.Size(), vertexCount, true)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto duplicate =
        HasDuplicateComponentIds(layer.weights, [](const TerrainEditLayerWeights& entry) noexcept {
            return entry.layerInfo.value;
        });
    if (!duplicate) {
        return Result<void>::Failure(duplicate.Error());
    }

    return duplicate.Value() ? Result<void>::Failure(ErrorCode::InvalidArgument)
                             : Result<void>::Success();
}

// 패치 행은 순서대로이고 겹치지 않으며 빈 행이 없다.
bool AreAppliedPatchesValid(const Array<TerrainAppliedPatch>& patches) noexcept {
    for (usize index = 0; index < patches.Size(); ++index) {
        const TerrainAppliedPatch& patch = patches[index];
        if (patch.key == Guid{} || patch.layer == Guid{} || patch.IsEmpty() ||
            (index > 0 && !TerrainAppliedPatch::Less(patches[index - 1], patch))) {
            return false;
        }
    }

    return true;
}

// 높이와 weight만 낡을 수 있다.
bool AreBrushStageKindsValid(TerrainMergeKind kinds) noexcept {
    constexpr TerrainMergeKind Both = TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap;
    return (kinds | Both) == Both;
}

// brush 단의 행은 layer 순서이고 겹치지 않으며, 결과가 없는 종류에는 값이 없다.
Result<void> ValidateBrushStages(const Array<TerrainBrushStageData>& stages,
                                 usize vertexCount) noexcept {
    const auto fail = []() noexcept { return Result<void>::Failure(ErrorCode::InvalidArgument); };
    for (usize index = 0; index < stages.Size(); ++index) {
        const TerrainBrushStageData& stage = stages[index];
        const bool hasHeights = stage.heightState != ContentHash{};
        const bool hasWeights = stage.weightState != ContentHash{};
        if (stage.layer == Guid{} || stage.IsEmpty() ||
            !AreBrushStageKindsValid(stage.StaleKinds()) ||
            (index > 0 && !TerrainBrushStageData::Less(stages[index - 1], stage))) {
            return fail();
        }

        if (!IsComponentPlaneSize(stage.heights.Size(), vertexCount, true) ||
            !IsComponentPlaneSize(stage.inputHeights.Size(), vertexCount, true) ||
            (!hasHeights && (!stage.heights.IsEmpty() || stage.heightInput != ContentHash{})) ||
            (!hasWeights && !stage.weights.IsEmpty())) {
            return fail();
        }

        for (const TerrainBrushStageWeights& entry : stage.weights) {
            if (entry.layerInfo.IsNull() ||
                !IsComponentPlaneSize(entry.weights.Size(), vertexCount, true) ||
                !IsComponentPlaneSize(entry.inputWeights.Size(), vertexCount, true)) {
                return fail();
            }
        }

        auto duplicate = HasDuplicateComponentIds(
            stage.weights,
            [](const TerrainBrushStageWeights& entry) noexcept { return entry.layerInfo.value; });
        if (!duplicate) {
            return Result<void>::Failure(duplicate.Error());
        }

        if (duplicate.Value()) {
            return fail();
        }
    }

    return Result<void>::Success();
}

Result<void> ValidateMergedData(const TerrainMergedData& merged, usize vertexCount) noexcept {
    if (!IsComponentPlaneSize(merged.heights.Size(), vertexCount, false) ||
        !IsComponentPlaneSize(merged.normalX.Size(), vertexCount, false) ||
        !IsComponentPlaneSize(merged.normalY.Size(), vertexCount, false) ||
        !AreAppliedPatchesValid(merged.patches)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto stages = ValidateBrushStages(merged.brushStages, vertexCount); !stages) {
        return stages;
    }

    for (const TerrainMergedWeights& entry : merged.weights) {
        if (entry.layerInfo.IsNull() ||
            !IsComponentPlaneSize(entry.weights.Size(), vertexCount, false)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto duplicate =
        HasDuplicateComponentIds(merged.weights, [](const TerrainMergedWeights& entry) noexcept {
            return entry.layerInfo.value;
        });
    if (!duplicate) {
        return Result<void>::Failure(duplicate.Error());
    }

    return duplicate.Value() ? Result<void>::Failure(ErrorCode::InvalidArgument)
                             : Result<void>::Success();
}

} // namespace

usize TerrainComponentEditData::VertexCount() const noexcept {
    if (componentSizeQuads <= 0) {
        return 0;
    }

    const usize side = static_cast<usize>(componentSizeQuads) + 1;
    return side * side;
}

Result<TerrainComponentEditData>
TerrainComponentEditData::TryCreate(int32 componentSizeQuads) noexcept {
    if (!TerrainSizing::IsValidComponentSizeQuads(componentSizeQuads)) {
        return Result<TerrainComponentEditData>::Failure(ErrorCode::InvalidArgument);
    }

    TerrainComponentEditData data;
    data.componentSizeQuads = componentSizeQuads;
    const usize count = data.VertexCount();
    Result<void> filled = FillComponentEditPlane<uint16>(data.merged.heights, count,
                                                         TerrainHeightCodec::DefaultHeight);
    if (filled) {
        filled = FillComponentEditPlane<uint8>(data.merged.normalX, count,
                                               TerrainHeightCodec::DefaultNormal);
    }

    if (filled) {
        filled = FillComponentEditPlane<uint8>(data.merged.normalY, count,
                                               TerrainHeightCodec::DefaultNormal);
    }

    if (!filled) {
        return Result<TerrainComponentEditData>::Failure(filled.Error());
    }

    return Result<TerrainComponentEditData>::Success(Move(data));
}

Result<TerrainComponentEditData> TerrainComponentEditData::TryClone() const noexcept {
    using CloneResult = Result<TerrainComponentEditData>;
    TerrainComponentEditData copy;
    copy.componentSizeQuads = componentSizeQuads;
    if (auto reserved = copy.layers.TryReserve(layers.Size()); !reserved) {
        return CloneResult::Failure(reserved.Error());
    }

    for (const TerrainEditLayerData& layer : layers) {
        auto cloned = layer.TryClone();
        if (!cloned) {
            return CloneResult::Failure(cloned.Error());
        }

        (void)copy.layers.TryPushBack(Move(cloned.Value()));
    }

    if (auto cloned = CloneComponentMerged(merged, copy.merged); !cloned) {
        return CloneResult::Failure(cloned.Error());
    }

    for (usize direction = 0; direction < TerrainNeighborEdges::DirectionCount; ++direction) {
        const TerrainNeighborEdge& edge = neighborEdges.directions[direction];
        TerrainNeighborEdge& target = copy.neighborEdges.directions[direction];
        target.terrainGuid = edge.terrainGuid;
        if (auto copied = target.heights.TryAppend(edge.heights.View()); !copied) {
            return CloneResult::Failure(copied.Error());
        }
    }

    copy.grass = grass;
    return CloneResult::Success(Move(copy));
}

Result<TerrainEditLayerData*>
TerrainComponentEditData::TryAddLayer(const Guid& layerGuid) noexcept {
    if (layerGuid == Guid{} || !TerrainSizing::IsValidComponentSizeQuads(componentSizeQuads)) {
        return Result<TerrainEditLayerData*>::Failure(ErrorCode::InvalidArgument);
    }

    if (FindLayer(layerGuid) != nullptr) {
        return Result<TerrainEditLayerData*>::Failure(ErrorCode::AlreadyExists);
    }

    TerrainEditLayerData layer;
    layer.layerGuid = layerGuid;
    if (auto filled = FillComponentEditPlane<uint16>(layer.heights, VertexCount(),
                                                     TerrainHeightCodec::DefaultHeight);
        !filled) {
        return Result<TerrainEditLayerData*>::Failure(filled.Error());
    }

    if (auto pushed = layers.TryPushBack(Move(layer)); !pushed) {
        return Result<TerrainEditLayerData*>::Failure(pushed.Error());
    }

    return Result<TerrainEditLayerData*>::Success(&layers.Last());
}

TerrainEditLayerData* TerrainComponentEditData::FindLayer(const Guid& layerGuid) noexcept {
    for (TerrainEditLayerData& layer : layers) {
        if (layer.layerGuid == layerGuid) {
            return &layer;
        }
    }

    return nullptr;
}

const TerrainEditLayerData*
TerrainComponentEditData::FindLayer(const Guid& layerGuid) const noexcept {
    for (const TerrainEditLayerData& layer : layers) {
        if (layer.layerGuid == layerGuid) {
            return &layer;
        }
    }

    return nullptr;
}

Result<usize> TerrainComponentEditData::FindLayerIndex(const Guid& layerGuid) const noexcept {
    for (usize index = 0; index < layers.Size(); ++index) {
        if (layers[index].layerGuid == layerGuid) {
            return Result<usize>::Success(index);
        }
    }

    return Result<usize>::Failure(ErrorCode::NotFound);
}

Result<TerrainEditLayerData>
TerrainComponentEditData::TryRemoveLayer(const Guid& layerGuid) noexcept {
    auto index = FindLayerIndex(layerGuid);
    if (!index) {
        return Result<TerrainEditLayerData>::Failure(index.Error());
    }

    TerrainEditLayerData removed = Move(layers[index.Value()]);
    if (auto erased = layers.TryRemoveAt(index.Value()); !erased) {
        layers[index.Value()] = Move(removed);
        return Result<TerrainEditLayerData>::Failure(erased.Error());
    }

    return Result<TerrainEditLayerData>::Success(Move(removed));
}

Result<TerrainEditLayerData*>
TerrainComponentEditData::TryInsertLayer(usize position, TerrainEditLayerData&& layer) noexcept {
    const usize vertexCount = VertexCount();
    if (position > layers.Size() || layer.layerGuid == Guid{} ||
        !TerrainSizing::IsValidComponentSizeQuads(componentSizeQuads) ||
        !IsComponentPlaneSize(layer.heights.Size(), vertexCount, false) ||
        !IsComponentPlaneSize(layer.heightAlpha.Size(), vertexCount, true)) {
        return Result<TerrainEditLayerData*>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto weights = ValidateLayerWeights(layer, vertexCount); !weights) {
        return Result<TerrainEditLayerData*>::Failure(weights.Error());
    }

    if (FindLayer(layer.layerGuid) != nullptr) {
        return Result<TerrainEditLayerData*>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto inserted = layers.TryInsert(Move(layer), position); !inserted) {
        return Result<TerrainEditLayerData*>::Failure(inserted.Error());
    }

    return Result<TerrainEditLayerData*>::Success(&layers[position]);
}

Result<void> TerrainComponentEditData::Validate() const noexcept {
    if (!TerrainSizing::IsValidComponentSizeQuads(componentSizeQuads)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize vertexCount = VertexCount();
    for (const TerrainEditLayerData& layer : layers) {
        if (layer.layerGuid == Guid{} ||
            !IsComponentPlaneSize(layer.heights.Size(), vertexCount, false) ||
            !IsComponentPlaneSize(layer.heightAlpha.Size(), vertexCount, true)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto weights = ValidateLayerWeights(layer, vertexCount); !weights) {
            return weights;
        }
    }

    auto duplicate = HasDuplicateComponentIds(
        layers, [](const TerrainEditLayerData& layer) noexcept { return layer.layerGuid; });
    if (!duplicate) {
        return Result<void>::Failure(duplicate.Error());
    }

    if (duplicate.Value()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateMergedData(merged, vertexCount); !valid) {
        return valid;
    }

    for (usize direction = 0; direction < TerrainNeighborEdges::DirectionCount; ++direction) {
        const TerrainNeighborEdge& edge = neighborEdges.directions[direction];
        const usize length = TerrainNeighborEdges::EdgeLength(direction, componentSizeQuads);
        if (!IsComponentPlaneSize(edge.heights.Size(), length, true) ||
            (edge.IsEmpty() && edge.terrainGuid != Guid{})) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (grass.map && grass.map->ComponentSizeQuads() != componentSizeQuads) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
