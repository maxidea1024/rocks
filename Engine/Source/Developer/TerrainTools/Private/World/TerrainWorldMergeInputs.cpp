// 병합 입력 만들기(Docs/Design/Terrain 2.7절 TN2d1·5.5절 TN2d2b2 — 병합 처리와 Collapse가 나눠 씀).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainWorldMergeInputs.h"

#include "../Merge/TerrainMergeHeightAlpha.h"
#include "../TerrainToolsLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/World/TerrainPaintLayerSource.h>
#include <TerrainTools/World/TerrainWorldEditLayer.h>

namespace rocks {

namespace {

// 칠 layer 하나의 정렬 열쇠다(info 칠 layer 테이블 순서, 테이블에 없는 것은 그 뒤 AssetId 순).
struct TerrainWorldPaintOrder {
    usize rank = 0;
    AssetId layerInfo{};
};

bool TerrainWorldPaintLess(const TerrainWorldPaintOrder& left,
                           const TerrainWorldPaintOrder& right) noexcept {
    if (left.rank != right.rank) {
        return left.rank < right.rank;
    }

    if (left.layerInfo.value.high != right.layerInfo.value.high) {
        return left.layerInfo.value.high < right.layerInfo.value.high;
    }

    return left.layerInfo.value.low < right.layerInfo.value.low;
}

// info 칠 layer 테이블의 자리다(없으면 테이블 크기 — 그 뒤에 놓인다).
usize TerrainWorldPaintRank(const TerrainInfo& info, const AssetId& layerInfo) noexcept {
    for (usize index = 0; index < info.LayerCount(); ++index) {
        if (info.LayerAt(index).layerInfo == layerInfo) {
            return index;
        }
    }

    return info.LayerCount();
}

// 처음 보는 칠 layer면 ordered에 더한다.
Result<void> TerrainWorldAddPaintOrder(const TerrainInfo& info, const AssetId& layerInfo,
                                       Array<TerrainWorldPaintOrder>& ordered) noexcept {
    for (const TerrainWorldPaintOrder& order : ordered) {
        if (order.layerInfo == layerInfo) {
            return Result<void>::Success();
        }
    }

    return ordered.TryPushBack(
        TerrainWorldPaintOrder{TerrainWorldPaintRank(info, layerInfo), layerInfo});
}

} // namespace

Result<void> TerrainWorldOrderPaintLayers(const TerrainInfo& info,
                                          Span<const TerrainEditLayerData* const> entries,
                                          Span<const AssetId> patched,
                                          Array<AssetId>& out) noexcept {
    out.Clear();
    Array<TerrainWorldPaintOrder> ordered(TerrainAllocator());
    for (const TerrainEditLayerData* entry : entries) {
        if (entry == nullptr) {
            continue;
        }

        for (const TerrainEditLayerWeights& weights : entry->weights) {
            if (auto added = TerrainWorldAddPaintOrder(info, weights.layerInfo, ordered); !added) {
                return added;
            }
        }
    }

    for (const AssetId& layerInfo : patched) {
        if (auto added = TerrainWorldAddPaintOrder(info, layerInfo, ordered); !added) {
            return added;
        }
    }

    ordered.Sort(&TerrainWorldPaintLess);
    if (auto reserved = out.TryReserve(ordered.Size()); !reserved) {
        return reserved;
    }

    for (const TerrainWorldPaintOrder& order : ordered) {
        (void)out.TryPushBack(order.layerInfo);
    }

    return Result<void>::Success();
}

ErrorCode TerrainWorldFindPaintBlends(const Guid& terrainGuid, IntVec2 key,
                                      TerrainPaintLayerSource& paintLayers, Span<const AssetId> ids,
                                      Array<TerrainPaintLayerBlend>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(ids.Size()); !reserved) {
        return reserved.Error();
    }

    for (const AssetId& id : ids) {
        TerrainPaintLayerBlend blend;
        auto found = paintLayers.Find(id, blend);
        // 소스는 물은 칠 layer의 값이어야 하고, 구멍 마커는 구멍 layer id와 맞아야 한다(틀리면
        // 구멍이 빼기·edit layer alpha로 섞인다).
        const bool consistent =
            blend.layerInfo == id && blend.hole == (id == EngineTerrainHoleLayerId);
        const ErrorCode error = !found        ? found.Error()
                                : !consistent ? ErrorCode::InvalidArgument
                                              : ErrorCode::None;
        if (error != ErrorCode::None) {
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} paint layer {Layer} has no blend settings for the "
                       "component at grid key ({X}, {Y}): {Error}",
                       terrainGuid, id, key.x, key.y, ErrorCodeName(error));
            return error;
        }

        (void)out.TryPushBack(blend);
    }

    return ErrorCode::None;
}

ErrorCode TerrainWorldFindEntry(const TerrainComponentEditData& data,
                                const TerrainWorldEditLayer& layer,
                                const TerrainEditLayerData*& entry) noexcept {
    entry = layer.state.storesData ? data.FindLayer(layer.state.layerGuid) : nullptr;
    return layer.state.storesData && entry == nullptr ? ErrorCode::InvalidArgument
                                                      : ErrorCode::None;
}

Result<TerrainHeightMergeLayer> TerrainWorldHeightInput(const TerrainWorldEditLayer& layer,
                                                        const TerrainEditLayerData& entry,
                                                        usize vertexCount,
                                                        Array<uint16>& zeroAlpha) noexcept {
    auto alpha = terrain_merge_height_alpha::HeightAlphaInput(
        layer.state.heightBlendMode, entry.heightAlpha.View(), vertexCount, zeroAlpha);
    if (!alpha) {
        return Result<TerrainHeightMergeLayer>::Failure(alpha.Error());
    }

    TerrainHeightMergeLayer input;
    input.heights = entry.heights.View();
    input.heightAlpha = alpha.Value();
    input.blendMode = layer.state.heightBlendMode;
    input.alpha = layer.state.heightAlpha;
    input.visible = layer.state.visible;
    return Result<TerrainHeightMergeLayer>::Success(input);
}

TerrainWeightMergeLayer TerrainWorldWeightInput(const TerrainWorldEditLayer& layer,
                                                const TerrainEditLayerData& entry,
                                                Span<const AssetId> ids,
                                                Span<TerrainWeightMergePlane> row) noexcept {
    for (usize paint = 0; paint < ids.Size(); ++paint) {
        TerrainWeightMergePlane plane;
        // 구멍 layer는 병합이 늘 Additive·alpha 1로 섞는다(TerrainMerge::MergeWeights).
        plane.blendMode = layer.IsSubtractive(ids[paint]) ? TerrainWeightBlendMode::Subtractive
                                                          : TerrainWeightBlendMode::Additive;
        const TerrainEditLayerWeights* const weights = entry.FindWeights(ids[paint]);
        if (weights != nullptr) {
            plane.weights = weights->weights.View();
            plane.alpha = weights->alpha.View();
        }

        row[paint] = plane;
    }

    TerrainWeightMergeLayer input;
    input.planes = Span<const TerrainWeightMergePlane>(row.Data(), ids.Size());
    input.alpha = layer.weightAlpha;
    input.visible = layer.state.visible;
    return input;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
