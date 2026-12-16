// edit layer 하나의 데이터(Docs/Design/Terrain 2.3절 `layers[i]`).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Move.h>
#include <Terrain/Edit/TerrainEditLayerData.h>

namespace rocks {

TerrainEditLayerWeights* TerrainEditLayerData::FindWeights(const AssetId& layerInfo) noexcept {
    for (TerrainEditLayerWeights& entry : weights) {
        if (entry.layerInfo == layerInfo) {
            return &entry;
        }
    }

    return nullptr;
}

const TerrainEditLayerWeights*
TerrainEditLayerData::FindWeights(const AssetId& layerInfo) const noexcept {
    for (const TerrainEditLayerWeights& entry : weights) {
        if (entry.layerInfo == layerInfo) {
            return &entry;
        }
    }

    return nullptr;
}

usize TerrainEditLayerData::FindWeightsIndex(const AssetId& layerInfo) const noexcept {
    for (usize index = 0; index < weights.Size(); ++index) {
        if (weights[index].layerInfo == layerInfo) {
            return index;
        }
    }

    return weights.Size();
}

Result<TerrainEditLayerWeights*> TerrainEditLayerData::TryAddWeights(const AssetId& layerInfo,
                                                                     usize vertexCount) noexcept {
    return TryInsertWeights(weights.Size(), layerInfo, vertexCount);
}

Result<TerrainEditLayerWeights*>
TerrainEditLayerData::TryInsertWeights(usize index, const AssetId& layerInfo,
                                       usize vertexCount) noexcept {
    if (index > weights.Size() || layerInfo.IsNull() || vertexCount == 0) {
        return Result<TerrainEditLayerWeights*>::Failure(ErrorCode::InvalidArgument);
    }

    if (FindWeights(layerInfo) != nullptr) {
        return Result<TerrainEditLayerWeights*>::Failure(ErrorCode::AlreadyExists);
    }

    TerrainEditLayerWeights entry;
    entry.layerInfo = layerInfo;
    // TryResize는 늘어난 원소를 0으로 만든다(weight 0).
    if (auto resized = entry.weights.TryResize(vertexCount); !resized) {
        return Result<TerrainEditLayerWeights*>::Failure(resized.Error());
    }

    if (auto inserted = weights.TryInsert(Move(entry), index); !inserted) {
        return Result<TerrainEditLayerWeights*>::Failure(inserted.Error());
    }

    return Result<TerrainEditLayerWeights*>::Success(&weights[index]);
}

Result<TerrainEditLayerData> TerrainEditLayerData::TryClone() const noexcept {
    TerrainEditLayerData copy;
    copy.layerGuid = layerGuid;
    if (auto appended = copy.heights.TryAppend(heights); !appended) {
        return Result<TerrainEditLayerData>::Failure(appended.Error());
    }

    if (auto appended = copy.heightAlpha.TryAppend(heightAlpha); !appended) {
        return Result<TerrainEditLayerData>::Failure(appended.Error());
    }

    if (auto reserved = copy.weights.TryReserve(weights.Size()); !reserved) {
        return Result<TerrainEditLayerData>::Failure(reserved.Error());
    }

    for (const TerrainEditLayerWeights& entry : weights) {
        TerrainEditLayerWeights cloned;
        cloned.layerInfo = entry.layerInfo;
        if (auto appended = cloned.weights.TryAppend(entry.weights); !appended) {
            return Result<TerrainEditLayerData>::Failure(appended.Error());
        }

        if (auto appended = cloned.alpha.TryAppend(entry.alpha); !appended) {
            return Result<TerrainEditLayerData>::Failure(appended.Error());
        }

        if (auto pushed = copy.weights.TryPushBack(Move(cloned)); !pushed) {
            return Result<TerrainEditLayerData>::Failure(pushed.Error());
        }
    }

    return Result<TerrainEditLayerData>::Success(Move(copy));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
