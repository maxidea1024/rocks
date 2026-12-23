// 칠 제한의 판정(Docs/Design/Terrain 8.10.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainLayerWeights.h"
#include "TerrainPaintBlock.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <TerrainTools/World/TerrainLayerAllowList.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

// 평면을 이만큼 가진 component에는 새 칠 layer를 더하지 못한다. 0이면 상한이 없다.
Result<usize> PaintBlockLayerLimit(World& world, ObjectHandle component) noexcept {
    using LimitResult = Result<usize>;
    auto owner = world.With<TerrainComponent>(
        component, [](TerrainComponent& value) noexcept { return value.GetOwner(); });
    if (!owner) {
        return LimitResult::Failure(owner.Error());
    }

    return world.With<TerrainProxy>(owner.Value(), [](TerrainProxy& proxy) noexcept {
        return static_cast<usize>(math::Max(proxy.maxPaintedLayersPerComponent, 0));
    });
}

// 칠 layer의 평면이 없는 component를 restriction이 막는지다.
Result<bool> PaintBlockIsBlocked(World& world, ObjectHandle component,
                                 const TerrainEditLayerData* layer, const AssetId& layerInfo,
                                 TerrainPaintingRestriction restriction) noexcept {
    using BlockResult = Result<bool>;
    switch (restriction) {
    case TerrainPaintingRestriction::None:
        break;
    case TerrainPaintingRestriction::LayerCount: {
        auto limit = PaintBlockLayerLimit(world, component);
        if (!limit) {
            return BlockResult::Failure(limit.Error());
        }

        return BlockResult::Success(limit.Value() > 0 && layer != nullptr &&
                                    layer->weights.Size() >= limit.Value());
    }
    case TerrainPaintingRestriction::ExistingOnly:
        return BlockResult::Success(true);
    case TerrainPaintingRestriction::AllowList:
        return world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
            return !IsTerrainLayerAllowed(value, layerInfo);
        });
    }

    return BlockResult::Success(false);
}

} // namespace

Result<TerrainPaintBlock> TerrainPaintBlock::Find(World& world, const TerrainWorldEdit& edit,
                                                  const Guid& layerGuid, const AssetId& layerInfo,
                                                  TerrainPaintingRestriction restriction) noexcept {
    using FindResult = Result<TerrainPaintBlock>;
    TerrainPaintBlock out;
    if (restriction == TerrainPaintingRestriction::None) {
        return FindResult::Success(Move(out));
    }

    for (usize index = 0; index < edit.ComponentCount(); ++index) {
        const TerrainEditLayerData* layer = edit.EditData(index).FindLayer(layerGuid);
        if (layer != nullptr && layer->FindWeights(layerInfo) != nullptr) {
            continue;
        }

        auto blocked =
            PaintBlockIsBlocked(world, edit.ComponentAt(index), layer, layerInfo, restriction);
        if (!blocked) {
            return FindResult::Failure(blocked.Error());
        }

        if (!blocked.Value()) {
            continue;
        }

        if (auto added = out.keys_.TryPushBack(edit.ComponentKey(index)); !added) {
            return FindResult::Failure(added.Error());
        }
    }

    return FindResult::Success(Move(out));
}

void TerrainPaintBlock::Restore(const TerrainWorldEdit& edit,
                                TerrainLayerWeights& weights) const noexcept {
    const int32 quads = edit.ComponentSizeQuads();
    const IntRect& bounds = weights.Bounds();
    for (const IntVec2& key : keys_) {
        const IntVec2 low(key.x * quads, key.y * quads);
        const int32 minX = math::Max(low.x, bounds.min.x);
        const int32 minY = math::Max(low.y, bounds.min.y);
        const int32 maxX = math::Min(low.x + quads + 1, bounds.max.x);
        const int32 maxY = math::Min(low.y + quads + 1, bounds.max.y);
        for (int32 y = minY; y < maxY; ++y) {
            for (int32 x = minX; x < maxX; ++x) {
                weights.At(x, y) = weights.Before(x, y);
            }
        }
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
