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
#include <TerrainTools/World/TerrainPaintRestriction.h>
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

// 칠 layer의 평면이 없는 component를 restriction이 막는지다. planeCount는 그 edit layer에 이미 있는
// 평면의 수다.
Result<bool> PaintBlockIsBlocked(World& world, ObjectHandle component, usize planeCount,
                                 const AssetId& layerInfo,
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

        return BlockResult::Success(limit.Value() > 0 && planeCount >= limit.Value());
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

        const usize planeCount = layer != nullptr ? layer->weights.Size() : 0;
        auto blocked =
            PaintBlockIsBlocked(world, edit.ComponentAt(index), planeCount, layerInfo, restriction);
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

Result<void> KeepTerrainPaintable(World& world, const Guid& layerGuid, const AssetId& layerInfo,
                                  TerrainPaintingRestriction restriction,
                                  Array<ObjectHandle>& components) noexcept {
    if (restriction == TerrainPaintingRestriction::None) {
        return Result<void>::Success();
    }

    for (usize index = components.Size(); index > 0; --index) {
        const ObjectHandle component = components[index - 1];
        bool hasPlane = false;
        usize planeCount = 0;
        const auto read =
            world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
                const TerrainComponentEditData* data = value.EditData();
                const TerrainEditLayerData* layer =
                    data != nullptr ? data->FindLayer(layerGuid) : nullptr;
                hasPlane = layer != nullptr && layer->FindWeights(layerInfo) != nullptr;
                planeCount = layer != nullptr ? layer->weights.Size() : 0;
            });
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (hasPlane) {
            continue;
        }

        const auto blocked =
            PaintBlockIsBlocked(world, component, planeCount, layerInfo, restriction);
        if (!blocked) {
            return Result<void>::Failure(blocked.Error());
        }

        if (blocked.Value()) {
            (void)components.TryRemoveAt(index - 1); // 있는 자리다
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
