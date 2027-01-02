#include "TerrainShowcaseSupport.h"

#include <AssetRuntime/DerivedAsset.h>
#include <Core/Error.h>
#include <Core/Math/Transform.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Render/TerrainCombinationSource.h>
#include <Terrain/Render/TerrainCombinations.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/World/TerrainPackageLayers.h>
#include <TerrainTools/World/TerrainWorldMerge.h>
#include <TerrainTools/World/TerrainWorldRenderData.h>
#include <World/Actor.generated.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/World.h>

namespace sandbox {

using namespace rocks;

namespace {

// component가 그리는 조합 머티리얼을 out에 더한다.
Result<void> AddTerrainCombinations(World& world, ObjectHandle component, Allocator& allocator,
                                    Array<AssetId>& out) noexcept {
    TerrainCombinations combinations(allocator);
    auto built = world.With<TerrainComponent>(
        component, [&](TerrainComponent& value) noexcept -> Result<void> {
            return world.With<TerrainProxy>(
                value.GetOwner(), [&](TerrainProxy& proxy) noexcept -> Result<void> {
                    return combinations.Build(TerrainCombinationSource::Of(value, proxy),
                                              value.subsectionSizeQuads, *world.Objects().Names());
                });
        });
    if (!built) {
        return built;
    }

    for (usize index = 0; index < combinations.Count(); ++index) {
        if (!combinations.HasRecipe(index)) {
            continue;
        }

        auto id = DerivedAssetId(combinations.Recipe(index));
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        if (auto pushed = out.TryPushBack(id.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> SpawnShowcaseSun(World& world, const Rotator<double>& rotation,
                              Optional<ShowcaseSunShadow> shadow) noexcept {
    auto sun = world.SpawnActorDeferred<DirectionalLight>(SpawnParams::At(Transform::Identity()));
    if (!sun) {
        return Result<void>::Failure(sun.Error());
    }

    auto root =
        world.With<Actor>(sun.Value(), [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    // 정적 조명을 굽지 않는 장면이라 Movable이어야 동적 그림자가 진다.
    auto set = world.With<DirectionalLightComponent>(
        root.Value(), [&](DirectionalLightComponent& value) noexcept -> Result<void> {
            value.SetMobility(ComponentMobility::Movable);
            if (shadow) {
                const ShowcaseSunShadow& settings = shadow.Value();
                if (auto applied = value.SetDynamicShadowDistanceMovableLight(settings.distance);
                    !applied) {
                    return applied;
                }

                if (auto applied = value.SetCascadeDistributionExponent(settings.cascadeExponent);
                    !applied) {
                    return applied;
                }

                if (auto applied = value.SetContactShadowLengthInWorldSpace(true); !applied) {
                    return applied;
                }

                if (auto applied = value.SetContactShadowLength(settings.contactLength); !applied) {
                    return applied;
                }
            }

            return value.SetRelativeRotation(rotation.ToQuaternion());
        });
    if (!set) {
        return set;
    }

    return world.FinishSpawning(sun.Value());
}

Result<void> SpawnShowcaseExposure(World& world, float ev100, Optional<float> vignette) noexcept {
    auto actor = world.SpawnActor<Actor>();
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto volume = world.AddComponent<PostProcessComponent>(actor.Value());
    if (!volume) {
        return Result<void>::Failure(volume.Error());
    }

    PostProcessSettings settings;
    settings.overrideAutoExposureMinBrightness = true;
    settings.autoExposureMinBrightness = ev100;
    settings.overrideAutoExposureMaxBrightness = true;
    settings.autoExposureMaxBrightness = ev100;
    if (vignette) {
        settings.overrideVignetteIntensity = true;
        settings.vignetteIntensity = *vignette;
    }

    return world.With<PostProcessComponent>(volume.Value(),
                                            [&settings](PostProcessComponent& value) noexcept {
                                                value.SetUnbound(true);
                                                return value.SetSettings(settings);
                                            });
}

Result<void> ProcessShowcaseTerrain(World& world, const Guid& terrainGuid,
                                    EditorPackageSet& packages) noexcept {
    TerrainPackageLayers layers(packages, *world.Objects().Names());
    auto merged = TerrainWorldMerge::Process(world, terrainGuid, layers, layers, world.Access());
    if (!merged) {
        return Result<void>::Failure(merged.Error());
    }

    auto built = TerrainWorldRenderData::Process(world, terrainGuid);
    return built ? Result<void>::Success() : Result<void>::Failure(built.Error());
}

Result<void> CollectTerrainMaterials(World& world, const Guid& terrainGuid, Allocator& allocator,
                                     Array<AssetId>& out) noexcept {
    const auto* terrains = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* info = terrains != nullptr ? terrains->FindInfo(terrainGuid) : nullptr;
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<ObjectHandle> components(allocator);
    if (auto listed = info->ComponentsInRowMajorOrder(components); !listed) {
        return listed;
    }

    for (const ObjectHandle component : components) {
        if (auto added = AddTerrainCombinations(world, component, allocator, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace sandbox
