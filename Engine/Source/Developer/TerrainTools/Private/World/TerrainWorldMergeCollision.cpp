// World 병합 처리의 충돌 단계: 다시 만들 component 고르기·입력 모으기·짝에 넣기(Docs/Design/Terrain
// 4.6절 5 TN3c1 세부 — UE RecreateCollisionComponents·UpdateCollisionHeightData,
// LandscapeEdit.cpp:1757–1963).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainWorldMergeState.h"
#include "TerrainWorldNames.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/Collision/TerrainCollisionBuild.h>
#include <TerrainTools/Collision/TerrainCollisionSource.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

// component·proxy에서 읽은 만들기 입력 값이다(배치 순서의 layer info, bounds, proxy 충돌 값).
struct TerrainWorldCollisionFields {
    Array<AssetId> allocations{TerrainAllocator()};
    Box<double> cachedLocalBox{};
    int32 collisionMipLevel = 0;
    int32 simpleCollisionMipLevel = 0;
    AssetId defaultPhysicalMaterial{};
};

// 충돌을 다시 만들어야 하는 component인지다(Collision 예약, 높이·weight 병합, 배치 씀).
bool TerrainWorldNeedsCollision(const TerrainWorldMergeEntry& entry) noexcept {
    return HasTerrainMergeKind(entry.requested, TerrainMergeKind::Collision) ||
           entry.heightsMerged || entry.weightsMerged || entry.allocationsWritten;
}

// 이번 처리에서 만들면 안 되는 component인지다(실패·미룸, 예약한 높이·weight를 병합하지 못함 —
// 낡은 값으로 만들지 않고 다음 처리가 만든다).
bool TerrainWorldCollisionBlocked(const TerrainWorldMergeEntry& entry) noexcept {
    const bool heightsMissing =
        HasTerrainMergeKind(entry.requested, TerrainMergeKind::Heightmap) && !entry.heightsMerged;
    const bool weightsMissing =
        HasTerrainMergeKind(entry.requested, TerrainMergeKind::Weightmap) && !entry.weightsMerged;
    return entry.heightsFailed || entry.weightsFailed || entry.heightsDeferred ||
           entry.weightsDeferred || heightsMissing || weightsMissing;
}

// component의 배치 순서 layer info·cachedLocalBox와 그 proxy의 충돌 mip·기본 물리 재질을 읽는다.
Result<void> TerrainWorldReadCollisionFields(TerrainWorldMergeState& state, usize index,
                                             TerrainWorldCollisionFields& fields) noexcept {
    const ObjectHandle component = state.edit.ComponentAt(index);
    auto read = state.world.With<TerrainComponent>(
        component, [&](TerrainComponent& value) noexcept -> Result<void> {
            if (auto reserved =
                    fields.allocations.TryReserve(value.weightmapLayerAllocations.Size());
                !reserved) {
                return reserved;
            }

            for (const TerrainWeightmapAllocation& allocation : value.weightmapLayerAllocations) {
                (void)fields.allocations.TryPushBack(allocation.layerInfo.asset);
            }

            fields.cachedLocalBox = value.cachedLocalBox;
            return Result<void>::Success();
        });
    if (!read) {
        return read;
    }

    const ObjectHandle proxy = state.info.ComponentProxy(state.edit.ComponentKey(index));
    return state.world.With<TerrainProxy>(proxy, [&](TerrainProxy& value) noexcept {
        fields.collisionMipLevel = value.collisionMipLevel;
        fields.simpleCollisionMipLevel = value.simpleCollisionMipLevel;
        fields.defaultPhysicalMaterial = value.defaultPhysicalMaterial.asset;
    });
}

// 배치 순서로 merged weight 평면을 짝짓는다. 배치에 있는데 평면이 없으면 InvalidArgument다(배치와
// 병합 결과가 어긋났다 — 0으로 두지 않는다). 빈 id 배치는 후보가 아니라 넘긴다.
ErrorCode TerrainWorldCollisionLayers(TerrainWorldMergeState& state, usize index,
                                      Span<const AssetId> allocations,
                                      const TerrainMergedData& merged,
                                      Array<TerrainCollisionLayerWeights>& layers) noexcept {
    if (auto reserved = layers.TryReserve(allocations.Size()); !reserved) {
        return reserved.Error();
    }

    for (const AssetId& layerInfo : allocations) {
        if (layerInfo.IsNull()) {
            continue;
        }

        const TerrainMergedWeights* found = nullptr;
        for (const TerrainMergedWeights& weights : merged.weights) {
            if (weights.layerInfo == layerInfo) {
                found = &weights;
                break;
            }
        }

        if (found == nullptr) {
            const IntVec2 key = state.edit.ComponentKey(index);
            Log::Error(LogTerrainTools,
                       "Terrain {Terrain} component at grid key ({X}, {Y}) allocates paint layer "
                       "{Layer} but has no merged weights for it",
                       state.info.TerrainGuid(), key.x, key.y, layerInfo);
            return ErrorCode::InvalidArgument;
        }

        (void)layers.TryPushBack(TerrainCollisionLayerWeights{layerInfo, found->weights.View()});
    }

    return ErrorCode::None;
}

// component 하나의 충돌 데이터를 만들어 짝과 다르면 넣는다. heightmap 사슬은 merged로 scratch에
// 만든다(component마다 남겨 두지 않는다 — 4.6절 5).
ErrorCode TerrainWorldCollisionComponent(TerrainWorldMergeState& state, usize index,
                                         ObjectHandle pair, Array<uint8>& scratch,
                                         TerrainCollisionSource& collision) noexcept {
    const TerrainComponentEditData& edit = state.edit.EditData(index);
    const TerrainMergedData& merged = edit.merged;
    if (auto resized = scratch.TryResize(state.texels.MipChainByteSize()); !resized) {
        return resized.Error();
    }

    if (auto built = TerrainRenderData::BuildHeightmapMips(state.texels, merged.heights.View(),
                                                           merged.normalX.View(),
                                                           merged.normalY.View(), scratch.View());
        !built) {
        return built.Error();
    }

    TerrainWorldCollisionFields fields;
    if (auto read = TerrainWorldReadCollisionFields(state, index, fields); !read) {
        return read.Error();
    }

    Array<TerrainCollisionLayerWeights> layers(TerrainAllocator());
    if (const ErrorCode paired =
            TerrainWorldCollisionLayers(state, index, fields.allocations.View(), merged, layers);
        paired != ErrorCode::None) {
        return paired;
    }

    TerrainCollisionBuildInput input;
    input.texels = state.texels;
    input.collisionMipLevel = fields.collisionMipLevel;
    input.simpleCollisionMipLevel = fields.simpleCollisionMipLevel;
    input.heightmapMipChain = scratch.View();
    input.layers = layers.View();
    input.defaultPhysicalMaterial = fields.defaultPhysicalMaterial;
    input.cachedLocalBox = fields.cachedLocalBox;
    // 낡은 그림의 값이어도 쓴다: 다음 그림이 저장되면 다시 만든다(4.7.4절).
    input.map = edit.grass.collision.Get();
    TerrainCollisionData built(TerrainAllocator());
    {
        // 물리 재질 Warning에 component를 붙인다(4.6절 4 — Warning에는 재질 id만 있다).
        const String name = TerrainWorldObjectName(state.world, state.edit.ComponentAt(index));
        LogContextScope context("TerrainComponent", name.View());
        if (auto made = TerrainCollisionBuild::Build(input, collision, built); !made) {
            return made.Error();
        }
    }

    auto set = state.world.With<TerrainCollisionComponent>(
        pair, [&](TerrainCollisionComponent& component) noexcept -> Result<bool> {
            const TerrainCollisionData* current = component.CollisionData();
            if (current != nullptr && built.SameAs(*current)) {
                return Result<bool>::Success(false);
            }

            if (auto stored = component.SetCollisionData(Move(built)); !stored) {
                return Result<bool>::Failure(stored.Error());
            }

            return Result<bool>::Success(true);
        });
    if (!set) {
        return set.Error();
    }

    if (set.Value()) {
        ++state.outcome.collisionComponents;
    }

    return ErrorCode::None;
}

} // namespace

void TerrainWorldMergeCollision(TerrainWorldMergeState& state,
                                TerrainCollisionSource& collision) noexcept {
    Array<uint8> scratch(TerrainAllocator());
    for (usize index = 0; index < state.entries.Size(); ++index) {
        TerrainWorldMergeEntry& entry = state.entries[index];
        if (!TerrainWorldNeedsCollision(entry)) {
            continue;
        }

        if (TerrainWorldCollisionBlocked(entry)) {
            entry.collisionAgain = true;
            continue;
        }

        const IntVec2 key = state.edit.ComponentKey(index);
        const ObjectHandle pair = state.info.FindCollisionComponent(key);
        if (pair.IsNull()) {
            // 병합은 구조를 바꾸지 않는다 — 짝은 만들기·component 추가 도구가 더한다.
            Log::Warning(LogTerrainTools,
                         "Terrain {Terrain} component '{Component}' at grid key ({X}, {Y}) has "
                         "no collision component; its collision was not rebuilt",
                         state.info.TerrainGuid(),
                         TerrainWorldObjectName(state.world, state.edit.ComponentAt(index)).View(),
                         key.x, key.y);
            continue;
        }

        const ErrorCode failure =
            TerrainWorldCollisionComponent(state, index, pair, scratch, collision);
        if (failure != ErrorCode::None) {
            TerrainWorldMergeLogFailure(state, index, "collision", failure);
            state.Fail(failure);
            entry.collisionAgain = true;
        }
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
