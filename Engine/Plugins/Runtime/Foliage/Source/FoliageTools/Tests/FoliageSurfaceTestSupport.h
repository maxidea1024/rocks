#pragma once

// 식생을 놓을 면을 찾는 시험의 공용 틀이다(Docs/Design/Foliage 9.5절): 물리가 있는 편집 World,
// 판(절차 메시), 충돌 상자, 놓은 식생.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../Foliage/Tests/FoliageDisplayTestSupport.h"

#include <AssetRuntime/MemoryBulkSource.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Optional.h>
#include <FoliageTools/Surface/FoliageSurfaceTracer.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>
#include <ProceduralMesh/ProceduralMeshModule.h>
#include <Terrain/TerrainModule.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <WorldIntegration/Physics/BodyMaterialResolverSubsystem.h>

namespace rocks::test::foliage_surface {

using namespace rocks::test::foliage_display;

inline constexpr double TraceReach = 1000.0;
inline constexpr double Tolerance = 0.05;

inline bool IsNear(double left, double right) noexcept {
    return math::Abs(left - right) <= Tolerance;
}

// actor에 z 높이의 정사각형 판을 단다: x, y ∈ [center − half, center + half]. slope는 x가 1 늘 때
// 오르는 높이다. 판의 컴포넌트를 돌려준다.
inline ObjectHandle AddPlateTo(World& world, ObjectHandle actor, double z, double centerX = 0.0,
                               double half = 200.0, float slope = 0.0f) noexcept {
    auto added = world.AddComponent<ProceduralMeshComponent>(actor);
    if (!added) {
        CHECK(added);
        return {};
    }

    const float side = static_cast<float>(half);
    const Vec3 corners[] = {Vec3(-side, -side, -side * slope), Vec3(side, -side, side * slope),
                            Vec3(side, side, side * slope), Vec3(-side, side, -side * slope)};
    constexpr uint32 Triangles[] = {0, 2, 1, 0, 3, 2};
    ProceduralMeshStreams streams;
    streams.positions = Span<const Vec3>(corners);
    CHECK(world.With<ProceduralMeshComponent>(
        added.Value(), [&](ProceduralMeshComponent& plate) noexcept -> Result<void> {
            if (auto made =
                    plate.CreateMeshSection(0, streams, Span<const uint32>(Triangles), true);
                !made) {
                return made;
            }

            return plate.SetRelativeLocation(Vec3d(centerX, 0.0, z));
        }));
    return added.Value();
}

// 식생 타입 둘(풀은 충돌이 없고 나무는 있다)과 편집 World다. grass는 풀의 값을 고친다.
struct SurfaceBench {
    using EditGrass = void (*)(FoliageTypeStaticMesh&) noexcept;

    // 식생이 아닌 메시를 더 넣는다. bulks는 메시마다 하나씩 쓴다.
    using AddMeshes = bool (*)(PlantAssets&, Span<MemoryBulkSource> bulks) noexcept;

    explicit SurfaceBench(
        EditGrass grass = [](FoliageTypeStaticMesh&) noexcept {},
        AddMeshes meshes = [](PlantAssets&,
                              Span<MemoryBulkSource>) noexcept { return true; }) noexcept
        : isPublished(RegisterProceduralMeshTypes(plants.env.modules) &&
                      RegisterTerrainTypes(plants.env.modules) &&
                      meshes(plants, Span<MemoryBulkSource>(bulks)) &&
                      plants.AddType(GrassType, grass) &&
                      plants.AddType(TreeType,
                                     [](FoliageTypeStaticMesh& type) noexcept {
                                         CHECK(type.collisionProfileName.TryAssign(TreeProfile));
                                     }) &&
                      plants.cooked.Publish()),
          subsystems{PhysicsWorldSubsystem::Type(), TerrainWorldSubsystem::Type(),
                     BodyMaterialResolverSubsystem::Type()},
          rig(plants, WorldKind::Editor, Span<const WorldSubsystemType>(subsystems)) {
        REQUIRE(isPublished && rig.isReady);
    }

    World& Current() noexcept {
        return *rig.world;
    }

    ObjectHandle AddActor(const SpawnParams& params = {}) noexcept {
        auto actor = Current().SpawnActor<Actor>(params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    // AddPlateTo와 같다. actor가 null이면 새로 만든다.
    ObjectHandle AddPlate(double z, double centerX = 0.0, double half = 200.0,
                          ObjectHandle actor = {}, float slope = 0.0f) noexcept {
        return AddPlateTo(Current(), actor.IsNull() ? AddActor() : actor, z, centerX, half, slope);
    }

    // 모두 막는 충돌 상자다.
    ObjectHandle AddBox(const Vec3d& center, const Vec3d& half, ObjectHandle actor = {}) noexcept {
        auto added = Current().AddComponent<BoxComponent>(actor.IsNull() ? AddActor() : actor);
        if (!added) {
            CHECK(added);
            return {};
        }

        CHECK(Current().With<BoxComponent>(
            added.Value(), [&](BoxComponent& box) noexcept -> Result<void> {
                if (auto sized = box.SetBoxExtent(half); !sized) {
                    return sized;
                }

                if (auto set = box.SetCollisionProfileName("BlockAll"); !set) {
                    return set;
                }

                return box.SetRelativeLocation(center);
            }));
        return added.Value();
    }

    // place에 나무 하나를 놓고 화면과 충돌까지 만든다. ground가 null이면 바닥이 없다. 나무의
    // 충돌은 바닥 가운데가 원점인 20 cm 상자다. 칸 컴포넌트를 돌려준다.
    ObjectHandle AddTree(const Vec3d& place, ObjectHandle ground = {}, int32 cell = 0) noexcept {
        const ObjectHandle component = rig.AddCell(IntVec2(cell, 0), place);
        World& world = Current();
        SoftObjectRef<FoliageType> type(FoliageAllocator());
        FoliageBaseRef base(FoliageAllocator());
        CHECK(type.TryAssign(asset_test::FixedId(TreeType), StringView()));
        if (!ground.IsNull()) {
            FoliageSurfaceBase surface;
            surface.component = ground;
            surface.worldTransform.translation = StoredBase;
            auto made = MakeFoliageBaseRef(world, surface, world.PersistentLevel());
            CHECK(made);
            base = made ? Move(made.Value()) : Move(base);
        }

        CHECK(world.With<FoliageCellComponent>(
            component, [&](FoliageCellComponent& value) noexcept -> Result<void> {
                FoliageInstance instance;
                if (!ground.IsNull()) {
                    auto number = value.FindOrAddBase(base);
                    if (!number) {
                        return Result<void>::Failure(number.Error());
                    }

                    instance.base = number.Value();
                }

                auto block = value.FindOrAddType(type);
                if (!block) {
                    return Result<void>::Failure(block.Error());
                }

                Array<uint32> ids(FoliageAllocator());
                return value.AddInstances(block.Value(), Span<const FoliageInstance>(&instance, 1),
                                          ids);
            }));
        CHECK(rig.Settle() && rig.Tick());
        return component;
    }

    static FoliageSurfaceQuery Down(double x, double y) noexcept {
        FoliageSurfaceQuery query;
        query.segment.start = Vec3d(x, y, TraceReach);
        query.segment.end = Vec3d(x, y, -TraceReach);
        return query;
    }

    // 새 tracer로 (x, y)에서 아래로 찾는다.
    Optional<FoliageSurfaceHit> Look(double x, double y,
                                     const FoliageSurfaceFilter* filter = nullptr) noexcept {
        FoliageSurfaceTracer tracer(Current());
        FoliageSurfaceQuery query = Down(x, y);
        query.filter = filter;
        auto found = tracer.Trace(query);
        CHECK(found);
        return found ? found.Value() : NullOpt;
    }

    // (x, y)에서 처음 맞는 면이 component의 z인지다.
    bool Finds(ObjectHandle component, double z, double x = 0.0,
               const FoliageSurfaceFilter* filter = nullptr) noexcept {
        const Optional<FoliageSurfaceHit> hit = Look(x, 0.0, filter);
        return hit && hit->surface.component == component && IsNear(hit->position.z, z);
    }

    // AddTree가 적는 바닥의 옛 자리다. 지금 자리와 다르다.
    static constexpr Vec3d StoredBase{7.0, 8.0, 9.0};

    SystemAllocator allocator;
    MemoryBulkSource bulks[2] = {MemoryBulkSource(allocator), MemoryBulkSource(allocator)};
    PlantAssets plants{0x464f4c35ull};
    bool isPublished = false;
    WorldSubsystemType subsystems[3];
    FoliageWorldRig rig;
};

} // namespace rocks::test::foliage_surface
#endif
