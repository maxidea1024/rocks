// World 병합 처리: 병합 결과를 앞의 것과 견줘 바뀐 바닥을 적기(Docs/Design/Terrain 6.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainWorldMergeState.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/Edit/TerrainMergedWeights.h>
#include <Terrain/Layers/TerrainHoleWeight.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/World/TerrainHeightChanges.h>
#include <TerrainTools/World/TerrainWorldEdit.h>

namespace rocks {

namespace {

// 구멍 마스크를 이만큼씩 만들어 해시에 넣는다.
constexpr usize TerrainWorldHoleHashChunk = 256;

// component 정점 격자(side × side)에서 differs(정점 번호)가 참인 정점의 사각형을 area에 담는다.
// 바뀐 정점이 없으면 거짓이다.
template <typename Differs>
bool TerrainWorldChangedArea(IntVec2 base, int32 side, const Differs& differs,
                             TerrainHeightsArea& area) noexcept {
    bool isChanged = false;
    for (int32 y = 0; y < side; ++y) {
        for (int32 x = 0; x < side; ++x) {
            const usize vertex =
                static_cast<usize>(y) * static_cast<usize>(side) + static_cast<usize>(x);
            if (!differs(vertex)) {
                continue;
            }

            const IntVec2 at(base.x + x, base.y + y);
            area.min = isChanged ? IntVec2(math::Min(area.min.x, at.x), area.min.y) : at;
            area.max = isChanged ? IntVec2(math::Max(area.max.x, at.x), at.y) : at;
            isChanged = true;
        }
    }

    return isChanged;
}

// 구멍 평면이다. 그 layer가 없으면 비어 있다.
Span<const uint8> TerrainWorldHolePlane(Span<const TerrainMergedWeights> weights) noexcept {
    for (const TerrainMergedWeights& layer : weights) {
        if (layer.layerInfo == EngineTerrainHoleLayerId) {
            return layer.weights.View();
        }
    }

    return Span<const uint8>();
}

bool TerrainWorldIsHole(Span<const uint8> plane, usize vertex) noexcept {
    return vertex < plane.Size() && plane[vertex] > TerrainHoleWeightThreshold;
}

ContentHash TerrainWorldHashHoles(Span<const uint8> plane, usize vertexCount) noexcept {
    ContentHasher hasher;
    uint8 chunk[TerrainWorldHoleHashChunk];
    for (usize first = 0; first < vertexCount; first += TerrainWorldHoleHashChunk) {
        const usize count = math::Min(TerrainWorldHoleHashChunk, vertexCount - first);
        for (usize offset = 0; offset < count; ++offset) {
            chunk[offset] = TerrainWorldIsHole(plane, first + offset) ? 1 : 0;
        }

        hasher.Update(Span<const uint8>(chunk, count));
    }

    return hasher.Finish();
}

ContentHash TerrainWorldHashHeights(Span<const uint16> heights) noexcept {
    return ContentHasher::Hash(Span<const uint8>(reinterpret_cast<const uint8*>(heights.Data()),
                                                 heights.Size() * sizeof(uint16)));
}

IntVec2 TerrainWorldComponentBase(const TerrainWorldMergeState& state, usize index) noexcept {
    const IntVec2 key = state.edit.ComponentKey(index);
    const int32 quads = state.info.ComponentSizeQuads();
    return IntVec2(key.x * quads, key.y * quads);
}

void TerrainWorldReportNote(const TerrainWorldMergeState& state, usize index,
                            const Result<void>& noted) noexcept {
    if (noted) {
        return;
    }

    const IntVec2 key = state.edit.ComponentKey(index);
    Log::Error(LogTerrainTools,
               "Terrain {Terrain} component at grid key ({X}, {Y}) changed its surface but the "
               "change could not be recorded; objects placed on it keep their old place: {Error}",
               state.info.TerrainGuid(), key.x, key.y, ErrorCodeName(noted.Error()));
}

} // namespace

void TerrainWorldMergeNoteHeights(TerrainWorldMergeState& state, usize index,
                                  Span<const uint16> before, Span<const uint16> after) noexcept {
    if (state.heightChanges == nullptr) {
        return;
    }

    const Guid& guid = state.info.TerrainGuid();
    const IntVec2 key = state.edit.ComponentKey(index);
    const int32 quads = state.info.ComponentSizeQuads();
    if (before.Size() != after.Size()) {
        // 처음 병합한 component다.
        TerrainWorldReportNote(state, index, state.heightChanges->AddComponent(guid, key, quads));
        return;
    }

    TerrainHeightsArea area;
    if (TerrainWorldChangedArea(
            TerrainWorldComponentBase(state, index), quads + 1,
            [&](usize vertex) noexcept { return before[vertex] != after[vertex]; }, area)) {
        TerrainWorldReportNote(state, index,
                               state.heightChanges->Add(guid, key,
                                                        TerrainHeightChanges::Part::Heights, area,
                                                        TerrainWorldHashHeights(before),
                                                        TerrainWorldHashHeights(after)));
    }
}

void TerrainWorldMergeNoteHoles(TerrainWorldMergeState& state, usize index,
                                Span<const TerrainMergedWeights> before,
                                Span<const TerrainMergedWeights> after) noexcept {
    if (state.heightChanges == nullptr) {
        return;
    }

    const Span<const uint8> oldPlane = TerrainWorldHolePlane(before);
    const Span<const uint8> newPlane = TerrainWorldHolePlane(after);
    if (oldPlane.IsEmpty() && newPlane.IsEmpty()) {
        return;
    }

    const int32 side = state.info.ComponentSizeQuads() + 1;
    const usize vertexCount = static_cast<usize>(side) * static_cast<usize>(side);
    TerrainHeightsArea area;
    if (TerrainWorldChangedArea(
            TerrainWorldComponentBase(state, index), side,
            [&](usize vertex) noexcept {
                return TerrainWorldIsHole(oldPlane, vertex) != TerrainWorldIsHole(newPlane, vertex);
            },
            area)) {
        TerrainWorldReportNote(
            state, index,
            state.heightChanges->Add(state.info.TerrainGuid(), state.edit.ComponentKey(index),
                                     TerrainHeightChanges::Part::Holes, area,
                                     TerrainWorldHashHoles(oldPlane, vertexCount),
                                     TerrainWorldHashHoles(newPlane, vertexCount)));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
