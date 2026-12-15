// component 편집 원천(Docs/Design/Terrain 2.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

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

bool HasValidLayerWeights(const TerrainEditLayerData& layer, usize vertexCount) noexcept {
    for (usize index = 0; index < layer.weights.Size(); ++index) {
        const TerrainEditLayerWeights& entry = layer.weights[index];
        if (entry.layerInfo.IsNull() ||
            !IsComponentPlaneSize(entry.weights.Size(), vertexCount, false) ||
            !IsComponentPlaneSize(entry.alpha.Size(), vertexCount, true)) {
            return false;
        }

        for (usize other = 0; other < index; ++other) {
            if (layer.weights[other].layerInfo == entry.layerInfo) {
                return false;
            }
        }
    }

    return true;
}

bool HasValidMergedData(const TerrainMergedData& merged, usize vertexCount) noexcept {
    if (!IsComponentPlaneSize(merged.heights.Size(), vertexCount, false) ||
        !IsComponentPlaneSize(merged.normalX.Size(), vertexCount, false) ||
        !IsComponentPlaneSize(merged.normalY.Size(), vertexCount, false)) {
        return false;
    }

    for (usize index = 0; index < merged.weights.Size(); ++index) {
        const TerrainMergedWeights& entry = merged.weights[index];
        if (entry.layerInfo.IsNull() ||
            !IsComponentPlaneSize(entry.weights.Size(), vertexCount, false)) {
            return false;
        }

        for (usize other = 0; other < index; ++other) {
            if (merged.weights[other].layerInfo == entry.layerInfo) {
                return false;
            }
        }
    }

    return true;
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

Result<TerrainEditLayerData*>
TerrainComponentEditData::TryAddLayer(const Guid& layerGuid) noexcept {
    if (layerGuid == Guid{}) {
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

Result<void> TerrainComponentEditData::Validate() const noexcept {
    if (!TerrainSizing::IsValidComponentSizeQuads(componentSizeQuads)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize vertexCount = VertexCount();
    for (usize index = 0; index < layers.Size(); ++index) {
        const TerrainEditLayerData& layer = layers[index];
        if (layer.layerGuid == Guid{} ||
            !IsComponentPlaneSize(layer.heights.Size(), vertexCount, false) ||
            !IsComponentPlaneSize(layer.heightAlpha.Size(), vertexCount, true) ||
            !HasValidLayerWeights(layer, vertexCount)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize other = 0; other < index; ++other) {
            if (layers[other].layerGuid == layer.layerGuid) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    if (!HasValidMergedData(merged, vertexCount)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize direction = 0; direction < TerrainNeighborEdges::DirectionCount; ++direction) {
        const usize size = neighborEdges.directions[direction].heights.Size();
        if (!IsComponentPlaneSize(
                size, TerrainNeighborEdges::EdgeLength(direction, componentSizeQuads), true)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
