#pragma once

// 지형 component 더하기와 지우기 시험의 공용 틀이다(Docs/Design/Terrain 7.9.8절 — 에디터 데이터
// 빌드): 작은 지형 만들기, 병합 처리, component의 편집 소스와 병합 결과 비교.
// TerrainComponentAddTests, TerrainComponentRemoveTests, TerrainAddCandidatesTests,
// TerrainEditorComponentsTests가 쓴다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Terrain/Edit/TerrainMergedData.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/World/TerrainCreate.h>
#include <TerrainTools/World/TerrainCreateParams.h>

#include "TerrainEditLayerOpsTestSupport.h"

namespace rocks::test::terrain_component_ops {

using namespace terrain_edit_layer_ops;

inline constexpr int32 PartsQuads = 7;
inline constexpr usize PartsVerts = static_cast<usize>(PartsQuads) + 1;

// 높이 무늬다. 정점마다 다르고 직선이 아니라 이웃이 달라지면 경계 법선도 달라진다.
inline constexpr uint32 PartsHeightBase = 30000;
inline constexpr uint32 PartsHeightStepX = 37;
inline constexpr uint32 PartsHeightStepY = 101;
inline constexpr uint32 PartsHeightWave = 13;
inline constexpr uint32 PartsHeightWaveStep = 90;

// 병합을 처리하는 종류다.
inline constexpr TerrainMergeKind PartsAllKinds =
    TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap;

inline TerrainCreateParams PartsParams(int32 countX, int32 countY) noexcept {
    TerrainCreateParams params;
    params.sizing.subsectionSizeQuads = PartsQuads;
    params.sizing.numSubsections = 1;
    params.sizing.componentCountX = countX;
    params.sizing.componentCountY = countY;
    return params;
}

inline uint16 PartsHeight(usize x, usize y) noexcept {
    const uint32 column = static_cast<uint32>(x);
    const uint32 row = static_cast<uint32>(y);
    return static_cast<uint16>(PartsHeightBase + column * PartsHeightStepX +
                               row * PartsHeightStepY +
                               (column * row) % PartsHeightWave * PartsHeightWaveStep);
}

// (0, 0) 칸에서 시작하는 지형 전체의 높이 무늬다(행 우선).
inline bool PartsHeights(const TerrainSizing& sizing, Array<uint16>& out) noexcept {
    const usize width = static_cast<usize>(sizing.VertexCountX());
    const usize height = static_cast<usize>(sizing.VertexCountY());
    if (!out.TryResize(width * height)) {
        return false;
    }

    for (usize y = 0; y < height; ++y) {
        for (usize x = 0; x < width; ++x) {
            out[y * width + x] = PartsHeight(x, y);
        }
    }

    return true;
}

inline bool PartsMerge(World& world, const Guid& guid) noexcept {
    OpsNoPaintLayers paint;
    return TerrainWorldMerge::Process(world, guid, paint, TerrainTestCollision(), world.Access())
        .IsOk();
}

// 기록 없이 지형을 만들고 병합까지 한다. 실패하면 빈 Guid다. heights가 비면 높이는 0이다.
inline Guid PartsCreate(World& world, const TerrainCreateParams& params,
                        Span<const uint16> heights) noexcept {
    TerrainDiscardChangeSink sink;
    auto created = CreateTerrain(world, params, heights, sink);
    if (!created) {
        return Guid{};
    }

    auto guid = world.With<Terrain>(created.Value(),
                                    [](Terrain& owner) noexcept { return owner.terrainGuid; });
    return guid && PartsMerge(world, guid.Value()) ? guid.Value() : Guid{};
}

// 무늬 높이의 countX × countY 지형이다.
inline Guid PartsCreatePattern(World& world, int32 countX, int32 countY) noexcept {
    const TerrainCreateParams params = PartsParams(countX, countY);
    Array<uint16> heights(TerrainAllocator());
    return PartsHeights(params.sizing, heights) ? PartsCreate(world, params, heights.View())
                                                : Guid{};
}

inline const TerrainInfo* PartsInfo(World& world, const Guid& guid) noexcept {
    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    return subsystem != nullptr ? subsystem->FindInfo(guid) : nullptr;
}

inline ObjectHandle PartsComponent(World& world, const Guid& guid, IntVec2 key) noexcept {
    const TerrainInfo* info = PartsInfo(world, guid);
    return info != nullptr ? info->FindComponent(key) : ObjectHandle{};
}

// component 하나의 편집 소스와 병합 결과의 사본이다.
struct PartsValues {
    IntVec2 key;
    ObjectHandle component{};
    // 첫 edit layer의 높이다.
    Array<uint16> layerHeights{TerrainAllocator()};
    // 모든 edit layer 항목이다(높이, weight, alpha).
    Array<TerrainEditLayerData> layers{TerrainAllocator()};
    Array<uint16> heights{TerrainAllocator()};
    Array<uint8> normalX{TerrainAllocator()};
    Array<uint8> normalY{TerrainAllocator()};
    // 병합 weight 평면을 순서대로 이은 것과 그 칠 layer다.
    Array<AssetId> weightLayers{TerrainAllocator()};
    Array<uint8> weights{TerrainAllocator()};
};

inline bool PartsCopyLayers(const TerrainComponentEditData& data, PartsValues& out) noexcept {
    for (const TerrainEditLayerData& layer : data.layers) {
        auto copy = layer.TryClone();
        if (!copy || !out.layers.TryPushBack(Move(copy.Value()))) {
            return false;
        }
    }

    for (const TerrainMergedWeights& merged : data.merged.weights) {
        if (!out.weightLayers.TryPushBack(merged.layerInfo) ||
            !out.weights.TryAppend(merged.weights.View())) {
            return false;
        }
    }

    return true;
}

// 지형의 모든 component 값을 행 우선으로 읽는다.
inline bool PartsRead(World& world, const Guid& guid, Array<PartsValues>& out) noexcept {
    out.Clear();
    const TerrainInfo* info = PartsInfo(world, guid);
    Array<ObjectHandle> components(TerrainAllocator());
    if (info == nullptr || !info->ComponentsInRowMajorOrder(components)) {
        return false;
    }

    for (const ObjectHandle component : components) {
        PartsValues values;
        values.component = component;
        values.key = *info->ComponentKey(component);
        auto read = world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
            const TerrainComponentEditData* data = value.EditData();
            return data != nullptr && !data->layers.IsEmpty() && PartsCopyLayers(*data, values) &&
                   values.layerHeights.TryAppend(data->layers[0].heights.View()).IsOk() &&
                   values.heights.TryAppend(data->merged.heights.View()).IsOk() &&
                   values.normalX.TryAppend(data->merged.normalX.View()).IsOk() &&
                   values.normalY.TryAppend(data->merged.normalY.View()).IsOk();
        });
        if (!read || !read.Value() || !out.TryPushBack(Move(values))) {
            return false;
        }
    }

    return true;
}

template <class T>
bool PartsSameArray(const Array<T>& left, const Array<T>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 두 component의 모든 edit layer 항목이 같은지다.
inline bool PartsSameLayers(const PartsValues& left, const PartsValues& right) noexcept {
    if (left.layers.Size() != right.layers.Size()) {
        return false;
    }

    for (usize index = 0; index < left.layers.Size(); ++index) {
        if (!OpsSameEntry(left.layers[index], right.layers[index])) {
            return false;
        }
    }

    return true;
}

// 두 지형의 칸과 병합 결과가 모두 같은지다. withHandles면 component handle과 편집 소스 전체도
// 견준다(같은 지형의 앞뒤 비교).
inline bool PartsSame(const Array<PartsValues>& left, const Array<PartsValues>& right,
                      bool withHandles) noexcept {
    if (left.Size() != right.Size() || left.IsEmpty()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        const PartsValues& a = left[index];
        const PartsValues& b = right[index];
        if (!(a.key == b.key) || !PartsSameArray(a.heights, b.heights) ||
            !PartsSameArray(a.normalX, b.normalX) || !PartsSameArray(a.normalY, b.normalY) ||
            !PartsSameArray(a.weightLayers, b.weightLayers) ||
            !PartsSameArray(a.weights, b.weights)) {
            return false;
        }

        if (withHandles && (a.component != b.component || !PartsSameLayers(a, b))) {
            return false;
        }
    }

    return true;
}

// 지형의 병합 결과가, 같은 높이로 한 번에 만든 countX × countY 지형과 같은지다. 지형의 칸은 모두
// 차 있고 (0, 0)에서 시작해야 한다.
inline bool PartsMatchesFresh(World& world, const Guid& guid, int32 countX, int32 countY) noexcept {
    Array<PartsValues> values(TerrainAllocator());
    if (!PartsRead(world, guid, values) ||
        values.Size() != static_cast<usize>(countX) * static_cast<usize>(countY)) {
        return false;
    }

    const TerrainCreateParams params = PartsParams(countX, countY);
    const usize width = static_cast<usize>(params.sizing.VertexCountX());
    Array<uint16> heights(TerrainAllocator());
    if (!heights.TryResize(width * static_cast<usize>(params.sizing.VertexCountY()))) {
        return false;
    }

    for (const PartsValues& part : values) {
        const usize originX = static_cast<usize>(part.key.x * PartsQuads);
        const usize originY = static_cast<usize>(part.key.y * PartsQuads);
        for (usize vertex = 0; vertex < part.heights.Size(); ++vertex) {
            heights[(originY + vertex / PartsVerts) * width + originX + vertex % PartsVerts] =
                part.heights[vertex];
        }
    }

    const Guid fresh = PartsCreate(world, params, heights.View());
    Array<PartsValues> expected(TerrainAllocator());
    return fresh != Guid{} && PartsRead(world, fresh, expected) &&
           PartsSame(values, expected, false);
}

// 이 지형에 예약된 병합을 꺼내 component마다의 종류를 센다. 전체 예약이 있거나 kinds와 다른 예약이
// 있으면 거짓이다.
inline bool PartsTakeRequests(World& world, const Guid& guid, TerrainMergeKind kinds,
                              Array<ObjectHandle>& out) noexcept {
    out.Clear();
    TerrainMergeBatch batch;
    if (!world.GetSubsystem<TerrainWorldSubsystem>()->TakeMergeRequests(guid, batch) ||
        batch.full != TerrainMergeKind::None) {
        return false;
    }

    for (const auto& request : batch.components) {
        if (request.kind != kinds || !out.TryPushBack(request.component)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::test::terrain_component_ops

#endif // ROCKS_WITH_EDITOR_DATA
