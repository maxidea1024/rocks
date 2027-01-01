#pragma once

// 식생을 칠할 작은 지형이다: component 하나, 평평한 충돌, layer 둘의 가중치.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../Foliage/Tests/FoliageDisplayTestSupport.h"

#include <Base/InitializerList.h>
#include <Collision/BodyMaterial.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <World/Physics/HeightfieldData.h>

namespace rocks::test::foliage_terrain {

// 지형 component 한 변의 quad 수와 배율이다. quad 하나가 1 m다.
inline constexpr int32 TerrainQuads = 7;
inline constexpr double TerrainScale = 100.0;
inline constexpr Guid TerrainId{0x464f4c5445525241ull, 1};
inline constexpr AssetId GrassLayer{Guid{0x464f4c4c41594552ull, 1}};
inline constexpr AssetId RockLayer{Guid{0x464f4c4c41594552ull, 2}};

inline usize TerrainVertex(int32 x, int32 y) noexcept {
    return static_cast<usize>(y * (TerrainQuads + 1) + x);
}

// 원점에서 시작하는 평평한 지형이다. 풀 layer는 정점 (2, 1)이 1이고 바위 layer는 정점 (2, 1)이
// 0.2이다. 나머지 정점은 풀이 grassElsewhere이고 바위가 0이다. weighted가 거짓이면 편집 데이터가
// 없어 가중치를 읽지 못한다.
inline ObjectHandle SpawnTerrain(World& world, bool weighted, uint8 grassElsewhere = 0) noexcept {
    auto spawned = world.SpawnActorDeferred<Terrain>();
    if (!spawned) {
        return {};
    }

    const ObjectHandle actor = spawned.Value();
    auto root = world.With<TerrainProxy>(actor, [](TerrainProxy& proxy) noexcept {
        proxy.terrainGuid = TerrainId;
        proxy.componentSizeQuads = TerrainQuads;
        proxy.subsectionSizeQuads = TerrainQuads;
        proxy.numSubsections = 1;
        return proxy.SceneRootHandle();
    });
    const Transform place(Quatd::Identity(), Vec3d::Zero(),
                          Vec3d(TerrainScale, TerrainScale, TerrainScale));
    if (!root || !world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
            return scene.SetRelativeTransform(place);
        })) {
        return {};
    }

    const Transform local(Quatd::Identity(),
                          TerrainComponent::ExpectedRelativeLocation(IntVec2{0, 0}, IntVec2{0, 0}),
                          Vec3d::One());
    auto shown = world.AddComponent<TerrainComponent>(actor);
    auto solid = world.AddComponent<TerrainCollisionComponent>(actor);
    if (!shown || !solid) {
        return {};
    }

    const bool filled =
        world
            .With<TerrainComponent>(
                shown.Value(),
                [&](TerrainComponent& component) noexcept -> Result<void> {
                    component.componentSizeQuads = TerrainQuads;
                    component.subsectionSizeQuads = TerrainQuads;
                    component.numSubsections = 1;
                    if (auto placed = component.SetRelativeTransform(local); !placed || !weighted) {
                        return placed;
                    }

                    auto data = TerrainComponentEditData::TryCreate(TerrainQuads);
                    if (!data) {
                        return Result<void>::Failure(data.Error());
                    }

                    for (const AssetId& layer : {GrassLayer, RockLayer}) {
                        TerrainMergedWeights weights;
                        weights.layerInfo = layer;
                        if (auto sized =
                                weights.weights.TryResize(TerrainVertex(0, TerrainQuads + 1));
                            !sized) {
                            return sized;
                        }

                        for (uint8& weight : weights.weights) {
                            weight = layer == GrassLayer ? grassElsewhere : uint8{0};
                        }

                        weights.weights[TerrainVertex(2, 1)] =
                            static_cast<uint8>(layer == GrassLayer ? 255 : 51);
                        if (auto pushed = data.Value().merged.weights.TryPushBack(Move(weights));
                            !pushed) {
                            return pushed;
                        }
                    }

                    return component.SetEditData(Move(data.Value()));
                })
            .IsOk() &&
        world.With<TerrainCollisionComponent>(solid.Value(),
                                              [&](TerrainCollisionComponent& value) noexcept {
                                                  return value.SetRelativeTransform(local);
                                              }) &&
        world.FinishSpawning(actor);
    if (!filled) {
        return {};
    }

    TerrainCollisionData data(FoliageAllocator());
    data.collisionSizeQuads = TerrainQuads;
    data.collisionScale = 1.0f;
    data.cachedLocalBox =
        Box<double>(Vec3d(0.0, 0.0, -1.0), Vec3d(TerrainQuads, TerrainQuads, 1.0));
    CHECK(data.heights.TryResize(TerrainVertex(0, TerrainQuads + 1)) &&
          data.cellMaterials.TryResize(static_cast<usize>(TerrainQuads) * TerrainQuads) &&
          data.materials.TryPushBack(BodyMaterial{}));
    for (uint16& height : data.heights) {
        height = static_cast<uint16>(HeightfieldZeroHeight);
    }

    const bool set =
        world
            .With<TerrainCollisionComponent>(solid.Value(),
                                             [&](TerrainCollisionComponent& value) noexcept {
                                                 return value.SetCollisionData(Move(data));
                                             })
            .IsOk();
    return set ? solid.Value() : ObjectHandle{};
}

} // namespace rocks::test::foliage_terrain
#endif
