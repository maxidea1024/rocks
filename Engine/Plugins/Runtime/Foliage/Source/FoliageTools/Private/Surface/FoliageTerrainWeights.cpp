#include <FoliageTools/Surface/FoliageTerrainWeights.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/MathUtility.h>
#include <Foliage/FoliageAllocator.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/World.h>

namespace rocks {

FoliageTerrainWeights::FoliageTerrainWeights(World& world) noexcept
    : world_(&world), unreadable_(FoliageAllocator()) {
}

Result<Optional<float>> FoliageTerrainWeights::Largest(const FoliageSurfaceHit& hit,
                                                       Span<const AssetId> layers) noexcept {
    using Out = Result<Optional<float>>;
    if (hit.kind != FoliageSurfaceKind::Terrain) {
        return Out::Success(NullOpt);
    }

    const Optional<float> none(0.0f);
    if (layers.IsEmpty() || unreadable_.Contains(hit.surface.component)) {
        return Out::Success(none);
    }

    auto* terrains = world_->GetSubsystem<TerrainWorldSubsystem>();
    auto guid = world_->With<TerrainProxy>(
        hit.actor, [](const TerrainProxy& proxy) noexcept { return proxy.terrainGuid; });
    const Optional<Transform> frame =
        terrains != nullptr && guid ? terrains->TerrainToWorld(guid.Value()) : NullOpt;
    auto local = frame ? frame->TryInverseTransformPoint(hit.position)
                       : Result<Vec3d>::Failure(ErrorCode::NotFound);
    float largest = 0.0f;
    bool readable = local.IsOk();
    for (usize index = 0; readable && index < layers.Size(); ++index) {
        if (layers[index].IsNull()) {
            continue;
        }

        const Optional<float> weight = terrains->GetLayerWeightAt(guid.Value(), layers[index],
                                                                  local.Value().x, local.Value().y);
        readable = weight.HasValue();
        largest = readable ? math::Max(largest, *weight) : 0.0f;
    }

    if (!readable) {
        if (auto added = unreadable_.Add(hit.surface.component); !added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(Optional<float>(largest));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
