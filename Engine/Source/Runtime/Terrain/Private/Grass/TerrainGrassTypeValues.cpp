// grass 종류 에셋의 값 사본(Docs/Design/Terrain 6.8.4절).
#include <Core/Move.h>
#include <Terrain/Grass/TerrainGrassType.h>

#include "TerrainGrassTypeValues.h"

namespace rocks {

namespace {

Result<void> CopyGrassQuality(const TerrainPerQualityFloat& from,
                              TerrainPerQualityFloat& to) noexcept {
    to.defaultValue = from.defaultValue;
    return to.levels.TryAppend(from.levels.View());
}

Result<void> CopyGrassVariety(const TerrainGrassVariety& from,
                              TerrainGrassVarietyValues& to) noexcept {
    if (auto assigned = to.mesh.TryAssign(from.grassMesh); !assigned) {
        return assigned;
    }

    for (const SoftObjectRef<MaterialBase>& material : from.overrideMaterials) {
        SoftObjectRef<MaterialBase> copy(TerrainAllocator());
        if (auto assigned = copy.TryAssign(material); !assigned) {
            return assigned;
        }

        if (auto added = to.overrideMaterials.TryPushBack(Move(copy)); !added) {
            return added;
        }
    }

    if (auto copied = CopyGrassQuality(from.grassDensity, to.density); !copied) {
        return copied;
    }

    if (auto copied = CopyGrassQuality(from.startCullDistance, to.startCullDistance); !copied) {
        return copied;
    }

    if (auto copied = CopyGrassQuality(from.endCullDistance, to.endCullDistance); !copied) {
        return copied;
    }

    to.rules = TerrainGrassRules::From(from);
    to.minLod = from.minLod;
    to.worldPositionOffsetDisableDistance = from.worldPositionOffsetDisableDistance;
    to.lightingChannels = from.lightingChannels;
    to.receivesDecals = from.receivesDecals;
    to.affectDistanceFieldLighting = from.affectDistanceFieldLighting;
    to.castDynamicShadow = from.castDynamicShadow;
    to.castContactShadow = from.castContactShadow;
    return Result<void>::Success();
}

} // namespace

Result<SharedPtr<const TerrainGrassTypeValues>>
TerrainGrassTypeValues::TryCopy(const TerrainGrassType& type) noexcept {
    using Copied = Result<SharedPtr<const TerrainGrassTypeValues>>;
    if (auto valid = type.Validate(); !valid) {
        return Copied::Failure(valid.Error());
    }

    auto made = SharedPtr<TerrainGrassTypeValues>::TryMake(TerrainAllocator());
    if (!made) {
        return Copied::Failure(made.Error());
    }

    TerrainGrassTypeValues& values = *made.Value();
    values.state = type.StateHash();
    values.enableDensityScaling = type.enableDensityScaling;
    for (const TerrainGrassVariety& variety : type.varieties) {
        TerrainGrassVarietyValues copy;
        if (auto copied = CopyGrassVariety(variety, copy); !copied) {
            return Copied::Failure(copied.Error());
        }

        if (auto added = values.varieties.TryPushBack(Move(copy)); !added) {
            return Copied::Failure(added.Error());
        }
    }

    return Copied::Success(SharedPtr<const TerrainGrassTypeValues>(Move(made.Value())));
}

} // namespace rocks
