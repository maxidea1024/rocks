// 지형 내비게이션 시험이다(Docs/Design/Terrain 4.5절 TN13): 충돌 component 넷의 지형 위 경로가
// 구멍을 돌아감, 충돌 데이터를 바꾼 뒤 바뀐 tile만 다시 짓기, usedForNavigation을 편집으로 끄면
// navmesh에서 빠지고 undo하면 돌아옴.
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavigationModule.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Physics/PhysicsSettings.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/Components/TerrainComponent.h>
#include <Terrain/TerrainAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Physics/HeightfieldData.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

#include "TerrainWorldTestSupport.h"

namespace rocks::test::terrain_navigation_tests_file {

namespace {

constexpr int32 NavTerrainQuads = 15;
constexpr double NavTerrainScale = 100.0; // quad 하나 1 m
constexpr double NavTerrainStep = 1.0 / 60.0;
constexpr int NavTerrainSettleTicks = 64;
constexpr Guid NavTerrainGuid{0x5445524e41560000ull, 1};
const IntVec2 NavTerrainBases[] = {{0, 0}, {15, 0}, {0, 15}, {15, 15}};
// 가운데를 막는 구멍 띠의 지형 quad 범위다(x [13, 17), y [0, 22) — 위쪽만 열려 있다).
constexpr int32 NavHoleMinX = 13;
constexpr int32 NavHoleMaxX = 17;
constexpr int32 NavHoleMaxY = 22;

// base component의 평평한 충돌 데이터다. holes면 구멍 띠를 뚫는다.
TerrainCollisionData NavTerrainData(IntVec2 base, bool holes) noexcept {
    TerrainCollisionData data(TerrainAllocator());
    data.collisionSizeQuads = NavTerrainQuads;
    data.collisionScale = 1.0f;
    data.cachedLocalBox =
        Box<double>(Vec3d(0.0, 0.0, -1.0), Vec3d(NavTerrainQuads, NavTerrainQuads, 1.0));
    constexpr usize Vertices = static_cast<usize>(NavTerrainQuads + 1) * (NavTerrainQuads + 1);
    for (usize vertex = 0; vertex < Vertices; ++vertex) {
        (void)data.heights.TryPushBack(static_cast<uint16>(HeightfieldZeroHeight));
    }

    for (int32 y = 0; y < NavTerrainQuads; ++y) {
        for (int32 x = 0; x < NavTerrainQuads; ++x) {
            const bool hole = holes && base.x + x >= NavHoleMinX && base.x + x < NavHoleMaxX &&
                              base.y + y < NavHoleMaxY;
            (void)data.cellMaterials.TryPushBack(hole ? HeightfieldHoleMaterial : uint8{0});
        }
    }

    (void)data.materials.TryPushBack(BodyMaterial{});
    return data;
}

struct NavTerrainScene {
    NavTerrainScene() noexcept
        : navigationType(NavigationWorldSubsystem::Type()),
          fixture(WorldKind::Editor, true, true, nullptr, &navigationType),
          components(TerrainAllocator()) {
        ready = RegisterNavigationTypes(fixture.modules).IsOk() && fixture.Ready() && Spawn() &&
                fixture.world
                    ->SpawnActor<NavMeshBoundsVolume>(SpawnParams::At(Transform(
                        Quatd::Identity(), Vec3d(1500.0, 1500.0, 0.0), Vec3d(20.0, 20.0, 4.0))))
                    .IsOk();
    }

    bool Spawn() noexcept {
        World& world = *fixture.world;
        auto spawned = world.SpawnActorDeferred<Terrain>();
        if (!spawned) {
            return false;
        }

        actor = spawned.Value();
        auto root = world.With<TerrainProxy>(actor, [](TerrainProxy& proxy) noexcept {
            proxy.terrainGuid = NavTerrainGuid;
            proxy.componentSizeQuads = NavTerrainQuads;
            proxy.subsectionSizeQuads = NavTerrainQuads;
            proxy.numSubsections = 1;
            return proxy.SceneRootHandle();
        });
        if (!root || !world.With<SceneComponent>(root.Value(), [](SceneComponent& scene) noexcept {
                return scene.SetRelativeTransform(
                    Transform(Quatd::Identity(), Vec3d::Zero(),
                              Vec3d(NavTerrainScale, NavTerrainScale, NavTerrainScale)));
            })) {
            return false;
        }

        for (const IntVec2 base : NavTerrainBases) {
            auto added = world.AddComponent<TerrainCollisionComponent>(actor);
            if (!added ||
                !world.With<TerrainCollisionComponent>(
                    added.Value(),
                    [&](TerrainCollisionComponent& value) noexcept {
                        value.sectionBase = base;
                        return value.SetRelativeTransform(Transform(
                            Quatd::Identity(),
                            TerrainComponent::ExpectedRelativeLocation(base, IntVec2{0, 0}),
                            Vec3d::One()));
                    }) ||
                !components.TryPushBack(added.Value())) {
                return false;
            }
        }

        return world.FinishSpawning(actor).IsOk() && SetData(false);
    }

    bool SetData(bool holes) noexcept {
        for (usize i = 0; i < components.Size(); ++i) {
            if (!fixture.world->With<TerrainCollisionComponent>(
                    components[i], [&](TerrainCollisionComponent& value) noexcept {
                        return value.SetCollisionData(NavTerrainData(NavTerrainBases[i], holes));
                    })) {
                return false;
            }
        }

        return true;
    }

    NavigationWorldSubsystem& Navigation() noexcept {
        return *fixture.world->GetSubsystem<NavigationWorldSubsystem>();
    }

    bool SettleTiles() noexcept {
        for (int tick = 0; tick < NavTerrainSettleTicks; ++tick) {
            if (!fixture.world->Tick(NavTerrainStep)) {
                return false;
            }

            if (Navigation().PendingTileCount() == 0) {
                return true;
            }
        }

        return false;
    }

    // 지형 왼쪽 아래에서 오른쪽 아래로 가는 경로가 지나는 가장 먼 y(cm)다. 닿지 못하면 음수다.
    double CrossingY() noexcept {
        NavPathQuery query;
        query.start = Vec3d(500.0, 500.0, 0.0);
        query.end = Vec3d(2500.0, 500.0, 0.0);
        const NavPathResult found = Navigation().FindPath(query);
        if (found.result != NavQueryResult::Success || found.partial) {
            return -1.0;
        }

        double farthest = 0.0;
        for (const auto& point : found.path.points) {
            farthest = point.location.y > farthest ? point.location.y : farthest;
        }

        return farthest;
    }

    WorldSubsystemType navigationType;
    TerrainTestWorld fixture;
    Array<ObjectHandle> components;
    ObjectHandle actor;
    bool ready = false;
};

} // namespace

TEST(Terrain_NavigationWalksAroundHoles) {
    TerrainTestLogs logs;
    NavTerrainScene scene;
    REQUIRE(scene.ready);
    NavGeometry geometry;
    REQUIRE(CollectNavGeometry(*scene.fixture.world, PhysicsSettings{}, NavAreaTable(), geometry));
    CHECK(geometry.heightfields.Size() == 4u);
    CHECK(geometry.TriangleCount() == 0u);

    NavigationWorldSubsystem& navigation = scene.Navigation();
    REQUIRE(navigation.Rebuild());
    const double straight = scene.CrossingY();
    CHECK(straight >= 0.0 && straight < 700.0);

    // 구멍을 뚫으면(칸 재질만 바뀜) 다시 지은 tile에서 위쪽으로 돌아간다.
    REQUIRE(scene.SetData(true));
    REQUIRE(scene.SettleTiles());
    CHECK(navigation.BuildCount() == 1u);
    CHECK(navigation.TileRebuildCount() > 0u);
    CHECK(scene.CrossingY() > NavHoleMaxY * NavTerrainScale);
    CHECK(logs.Errors() == 0 && logs.Warnings() == 0);
}

#if ROCKS_WITH_EDITOR_DATA
TEST(Terrain_NavigationProperties) {
    // usedForNavigation을 편집으로 끄면(AfterEdit) 지형이 navmesh에서 빠지고, undo하면(AfterUndo)
    // 돌아온다.
    NavTerrainScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Navigation().Rebuild());
    CHECK(scene.CrossingY() >= 0.0);
    World& world = *scene.fixture.world;
    auto type = scene.fixture.types.Acquire(ObjectTypeIdOf<Terrain>());
    REQUIRE(type);
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(type.Value(), StringView("usedForNavigation"), path));
    const Guid field = path.View().steps[0].fieldId;
    DetachedValue before(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), scene.actor, field, before));
    FieldValue off(scene.fixture.allocator);
    off.kind = ValueKind::Bool;
    off.boolean = false;
    const ObjectHandle targets[] = {scene.actor};
    auto edited = EditField(world.Objects(), world.Access(), targets, path.View(), off,
                            EditChangeKind::Committed, EditOrigin::User);
    REQUIRE(edited);
    CHECK(edited.Value().written == 1);
    REQUIRE(scene.SettleTiles());
    CHECK(scene.CrossingY() < 0.0);

    const Guid fields[] = {field};
    DetachedValue* const boxes[] = {&before};
    const UndoTarget undo[] = {
        {scene.actor, Span<const Guid>(fields, 1), Span<DetachedValue* const>(boxes, 1)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(undo, 1)));
    REQUIRE(scene.SettleTiles());
    CHECK(scene.CrossingY() >= 0.0);
    CHECK(scene.Navigation().BuildCount() == 1u);
}
#endif

} // namespace rocks::test::terrain_navigation_tests_file
