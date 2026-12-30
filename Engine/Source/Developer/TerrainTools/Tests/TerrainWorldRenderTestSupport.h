#pragma once

// World 렌더 자료 처리 시험의 공용 틀이다(Docs/Design/Terrain 3.10.5절·14.7.2절): 칸마다 높이가
// 다른 네 component 지형.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/World.h>

#include "../../../Runtime/Terrain/Tests/TerrainWorldTestSupport.h"

namespace rocks::test::terrain_world_render {

inline constexpr int32 DataQuads = 7;
inline constexpr int32 DataSide = DataQuads + 1;
inline constexpr int32 DataTexels = DataQuads + 1;
inline constexpr int32 DataMips = 4;
inline constexpr usize DataDeltas = 3;
inline constexpr Guid DataGuid{0x72656e6465726461ull, 1};
// 2 × 2 칸이고 칸 (0, 0)이 묶음 격자의 원점이 아니게 옮긴다.
inline constexpr IntVec2 DataBases[] = {IntVec2{-7, 7}, IntVec2{0, 7}, IntVec2{-7, 14},
                                        IntVec2{0, 14}};
inline constexpr usize DataComponents = 4;
inline constexpr uint16 DataRaise = 900;
inline constexpr double DataStep = 1.0 / 60.0;

// 칸마다 다른 병합 높이다.
inline TerrainComponentEditData DataEditData(IntVec2 base) noexcept {
    auto created = TerrainComponentEditData::TryCreate(DataQuads);
    if (!created) {
        platform::Fatal("Terrain render data test edit data could not be created");
    }

    TerrainComponentEditData data = Move(created.Value());
    for (int32 y = 0; y < DataSide; ++y) {
        for (int32 x = 0; x < DataSide; ++x) {
            const int32 value = TerrainHeightCodec::DefaultHeight + (base.x + x) * 11 +
                                (base.y + y) * 23 + (x * y) % 5;
            data.merged.heights[static_cast<usize>(y * DataSide + x)] = static_cast<uint16>(value);
        }
    }

    return data;
}

struct DataScene {
    DataScene() noexcept : components(TerrainAllocator()) {
        ready = fixture.Ready() && Spawn().IsOk();
    }

    Result<void> Spawn() noexcept {
        World& world = GetWorld();
        auto spawned = world.SpawnActorDeferred<Terrain>();
        if (!spawned) {
            return Result<void>::Failure(spawned.Error());
        }

        owner = spawned.Value();
        if (auto set = world.With<TerrainProxy>(owner,
                                                [](TerrainProxy& proxy) noexcept {
                                                    proxy.terrainGuid = DataGuid;
                                                    proxy.componentSizeQuads = DataQuads;
                                                    proxy.subsectionSizeQuads = DataQuads;
                                                    proxy.numSubsections = 1;
                                                });
            !set) {
            return set;
        }

        for (const IntVec2 base : DataBases) {
            auto added = world.AddComponent<TerrainComponent>(owner);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            auto set = world.With<TerrainComponent>(
                added.Value(), [&](TerrainComponent& value) noexcept -> Result<void> {
                    value.sectionBase = base;
                    value.componentSizeQuads = DataQuads;
                    value.subsectionSizeQuads = DataQuads;
                    value.numSubsections = 1;
                    if (auto placed = value.SetRelativeTransform(Transform(
                            Quatd::Identity(), TerrainComponent::ExpectedRelativeLocation(base, {}),
                            Vec3d::One()));
                        !placed) {
                        return placed;
                    }

                    return value.SetEditData(DataEditData(base));
                });
            if (!set) {
                return set;
            }

            if (auto pushed = components.TryPushBack(added.Value()); !pushed) {
                return pushed;
            }
        }

        return world.FinishSpawning(owner);
    }

    World& GetWorld() noexcept {
        return *fixture.world;
    }

    TerrainWorldSubsystem& Subsystem() noexcept {
        return *fixture.Subsystem();
    }

    // component의 heightmap이다(없으면 null).
    SharedPtr<TerrainRenderTexture> HeightmapOf(usize index) noexcept {
        SharedPtr<TerrainRenderTexture> found;
        CHECK(GetWorld().With<TerrainComponent>(
            components[index],
            [&](TerrainComponent& value) noexcept { found = value.HeightmapSlot().heightmap; }));
        return found;
    }

    // component의 병합 높이를 모두 올린다(통지는 부르는 쪽 몫).
    void Raise(usize index) noexcept {
        CHECK(GetWorld().With<TerrainComponent>(
            components[index], [](TerrainComponent& value) noexcept {
                for (uint16& height : value.EditData()->merged.heights) {
                    height = static_cast<uint16>(height + DataRaise);
                }
            }));
    }

    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    Array<ObjectHandle> components;
    ObjectHandle owner{};
    bool ready = false;
};

inline bool DataSameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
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

} // namespace rocks::test::terrain_world_render

#endif // ROCKS_WITH_EDITOR_DATA
