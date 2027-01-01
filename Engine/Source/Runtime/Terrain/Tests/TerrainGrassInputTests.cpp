// grass 수명 시험(Docs/Design/Terrain 6.8.7절 3) 가운데 도는 동안 입력이 바뀌는 것: 늦은 결과,
// 움직이는 제외 상자와 지형, 에셋 읽기, Level 내림.
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Tests/ManagerTestSupport.h>
#include <Core/Function.h>
#include <Core/Math/Rotator.h>
#include <Core/ScopeExit.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Platform/Sync.h>
#include <Task/WorkerScheduler.h>
#include <Terrain/Grass/TerrainGrassConsoleValues.h>
#include <Terrain/Grass/TerrainGrassSystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>

#include "TerrainGrassSystemTestSupport.h"

namespace rocks::test::terrain_grass_input_tests_file {

namespace {

using namespace rocks::test::terrain_grass_system;

constexpr IntVec2 OneBase[] = {{0, 0}};
constexpr IntVec2 PairBases[] = {{0, 0}, {SendQuads, 0}};
constexpr IntVec2 RowBases[] = {{0, 0}, {SendQuads, 0}, {2 * SendQuads, 0}, {3 * SendQuads, 0}};
constexpr Vec3d NearView{GrassSize * 0.5, GrassSize * 0.5, 0.0};
constexpr double FrameSeconds = 1.0 / 60.0;

// 첫 component의 x가 end보다 작은 쪽을 덮는 상자다.
Box<double> LeftBox(double end) noexcept {
    Box<double> box;
    box.min = Vec3d(-1.0, -1.0, -1000.0);
    box.max = Vec3d(end, GrassSize + 1.0, 1000.0);
    return box;
}

// 작업 스레드 하나를 붙들어 둔다. 놓을 때까지 뒤의 작업은 시작하지 않는다.
struct HeldWorker {
    HeldWorker() noexcept : workers(allocator) {
    }

    ~HeldWorker() {
        gate.Signal();
        CHECK(workers.Shutdown().IsOk());
    }

    bool Start() noexcept {
        if (!workers.Start({})) {
            return false;
        }

        auto body = Function<void(WorkerTaskContext&)>::TryCreate(
            allocator, [this](WorkerTaskContext&) noexcept { (void)gate.Wait(); });
        return body && workers.Submit(Move(body.Value())).IsOk();
    }

    void Release() noexcept {
        gate.Signal();
        WaitForGrassWorkers(workers);
    }

    SystemAllocator allocator;
    platform::ManualResetEvent gate;
    WorkerScheduler workers;
};

} // namespace

// 도는 작업이 있는 구역은 입력이 바뀌어도 작업을 더 만들지 않는다. 끝난 결과를 먼저 보이고 새
// 입력으로 다시 놓는다. 동시에 도는 작업 수도 지킨다.
TEST(Terrain_GrassFinishesARunningJobFirst) {
    HeldWorker held;
    REQUIRE(held.Start());
    {
        GrassRig grass(&held.workers);
        // 단언이 실패해 먼저 나가도 World가 붙들린 작업을 기다리지 않게 한다.
        ROCKS_ON_SCOPE_EXIT {
            held.gate.Signal();
        };
        REQUIRE(grass.Start(RowBases));
        REQUIRE(grass.Console("terrain.grass.max_create_per_frame 8"));
        REQUIRE(grass.Console("terrain.grass.max_async_tasks 2"));
        REQUIRE(grass.LookFrom(NearView));
        REQUIRE(grass.Tick(3));
        CHECK(grass.Stats().startedJobs == 2 && grass.Stats().jobs == 2);

        REQUIRE(grass.SetMap(grass.components[0], 128));
        REQUIRE(grass.Tick(3));
        CHECK(grass.Stats().startedJobs == 2 && grass.Shown().IsEmpty());

        held.Release();
        REQUIRE(grass.Tick());
        Array<GrassShown> shown = grass.Shown();
        REQUIRE(shown.Size() == 1);
        CHECK(shown[0].count == GrassInstances);
        for (int32 frame = 0; frame < 8; ++frame) {
            WaitForGrassWorkers(held.workers);
            REQUIRE(grass.Tick());
        }

        // 셋째는 자리가 나서 놓았고, 첫째는 바뀐 weight로 다시 놓았다.
        CHECK(grass.Stats().startedJobs == 4 && grass.Stats().placedJobs == 4);
        CHECK(grass.Stats().droppedJobs == 0 && grass.Stats().jobs == 0);
        shown = grass.Shown();
        REQUIRE(shown.Size() == 3);
        CHECK(shown[0].count > 0 && shown[0].count < GrassInstances);
        CHECK(shown[1].count == GrassInstances && shown[2].count == GrassInstances);
    }
}

// 프레임마다 움직이는 제외 상자도 뒤따라간다.
TEST(Terrain_GrassFollowsAMovingBox) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(2));
    REQUIRE(grass.VisibleInstances() == GrassInstances);
    // 격자는 한 변 14칸(50 cm)이고 칸 가운데에 놓았다. 상자가 프레임마다 한 줄씩 더 덮는다.
    constexpr double Cell = GrassSize / 14.0;
    for (int32 column = 1; column <= 6; ++column) {
        REQUIRE(grass.Grass().SetExclusionBox(grass.terrain, LeftBox(Cell * column)));
        REQUIRE(grass.Tick());
        // 앞 프레임의 상자로 계산한 결과가 이번 프레임에 들어왔다.
        CHECK(grass.VisibleInstances() == GrassInstances - 14 * (column - 1));
    }

    REQUIRE(grass.Tick());
    CHECK(grass.VisibleInstances() == GrassInstances - 14 * 6);
}

// 지형이 제외 상자 아래에서 조금 움직여도 치운 자리는 world에 그대로 있다.
TEST(Terrain_GrassClearsTheSamePlaceUnderAMovedTerrain) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Grass().SetExclusionBox(grass.terrain, LeftBox(GrassSize * 0.5)));
    REQUIRE(grass.Tick(3));
    CHECK(grass.VisibleInstances() == GrassInstances / 2);

    // 100 cm 옮기면 상자는 앞의 7줄이 아니라 5줄을 덮는다.
    REQUIRE(grass.EditRoot([](SceneComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(100.0, 0.0, 0.0));
    }));
    REQUIRE(grass.Tick(3));
    CHECK(grass.VisibleInstances() == GrassInstances - 14 * 5);
}

// 회전한 지형도 자리와 제외 상자를 world로 본다.
TEST(Terrain_GrassFollowsARotatedTerrain) {
    GrassRig grass;
    grass.place.root = Transform(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d::Zero(),
                                 Vec3d(GrassScale, GrassScale, GrassScale));
    REQUIRE(grass.Start(PairBases));
    // 지형의 (x, y)가 world의 (−y, x)다.
    REQUIRE(grass.LookFrom(Vec3d(-GrassSize * 0.5, GrassSize * 0.5, 0.0)));
    REQUIRE(grass.Tick(4));
    const Array<GrassShown> shown = grass.Shown();
    REQUIRE(shown.Size() == 2);
    CHECK((shown[0].location - Vec3d::Zero()).Length() < 0.01);
    CHECK((shown[1].location - Vec3d(0.0, GrassSize, 0.0)).Length() < 0.01);

    // 첫 component에서 지형의 y가 큰 절반이다.
    Box<double> box;
    box.min = Vec3d(-GrassSize, 0.0, -1000.0);
    box.max = Vec3d(-GrassSize * 0.5, GrassSize - 1.0, 1000.0);
    REQUIRE(grass.Grass().SetExclusionBox(grass.terrain, box));
    REQUIRE(grass.Tick(4));
    CHECK(grass.VisibleInstances() == GrassInstances + GrassInstances / 2);
}

// 게임 중에 움직이는 지형을 따라간다. 이동성이 바뀌면 grass도 그 이동성으로 다시 놓는다.
TEST(Terrain_GrassFollowsAMovableTerrainInPlay) {
    GrassRig grass(nullptr, WorldKind::Game);
    REQUIRE(grass.Start(OneBase));
    World& world = grass.rig.GetWorld();
    REQUIRE(world.BeginPlay());
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(3));
    const auto mobility = [&]() noexcept {
        const Array<GrassShown> shown = grass.Shown();
        if (shown.Size() != 1) {
            return ComponentMobility::Stationary;
        }

        auto read = world.With<GrassInstancedStaticMeshComponent>(
            shown[0].component,
            [](GrassInstancedStaticMeshComponent& value) noexcept { return value.Mobility(); });
        return read ? read.Value() : ComponentMobility::Stationary;
    };
    REQUIRE(grass.VisibleInstances() == GrassInstances);
    CHECK(mobility() == ComponentMobility::Static);
    const ObjectHandle fixed = grass.Actor();

    REQUIRE(grass.EditRoot(
        [](SceneComponent& value) noexcept { value.SetMobility(ComponentMobility::Movable); }));
    REQUIRE(grass.Tick(4));
    REQUIRE(grass.VisibleInstances() == GrassInstances);
    CHECK(mobility() == ComponentMobility::Movable && grass.Actor() != fixed);

    const ObjectHandle moving = grass.Actor();
    for (int32 step = 1; step <= 3; ++step) {
        const Vec3d place(10.0 * step, 0.0, 5.0 * step);
        REQUIRE(grass.EditRoot(
            [&](SceneComponent& value) noexcept { return value.SetRelativeLocation(place); }));
        REQUIRE(grass.Tick());
        const Array<GrassShown> shown = grass.Shown();
        REQUIRE(shown.Size() == 1);
        CHECK(shown[0].location == place && shown[0].count == GrassInstances);
    }

    CHECK(grass.Actor() == moving);
    CHECK(grass.rig.logs.Warnings() == 0 && grass.rig.logs.Errors() == 0);
}

// 화면에 그리지 않는 동안의 변경은 쌓지 않고, 다시 그리면 마지막 값으로 맞춘다.
TEST(Terrain_GrassCatchesUpAfterTheRendererReturns) {
    GrassRig grass;
    REQUIRE(grass.Start(PairBases));
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(4));
    REQUIRE(grass.VisibleInstances() == 2 * GrassInstances);

    grass.rig.scene.Disconnect();
    REQUIRE(grass.Tick());
    for (int32 change = 0; change < 3; ++change) {
        REQUIRE(grass.SetMap(grass.components[0], static_cast<uint8>(100 + change)));
        REQUIRE(grass.Tick());
    }

    CHECK(grass.Stats().pendingComponents == 0);
    REQUIRE(grass.SetTypes(grass.components[1], {}));
    grass.rig.scene.Connect();
    REQUIRE(grass.Tick(3));
    const Array<GrassShown> shown = grass.Shown();
    REQUIRE(shown.Size() == 1);
    CHECK(shown[0].count > 0 && shown[0].count < GrassInstances);
}

// 놓을 것이 남은 동안 편집 World는 프레임이 더 필요하다. 다 놓으면 쉰다.
TEST(Terrain_GrassKeepsTheEditorFramesComing) {
    GrassRig grass;
    REQUIRE(grass.Start(PairBases));
    World& world = grass.rig.GetWorld();
    REQUIRE(grass.LookFrom(NearView));
    int32 frames = 0;
    do {
        REQUIRE(world.UpdateEditorFrame(FrameSeconds));
        ++frames;
    } while (world.HasPendingFrameUpdates() && frames < 32);

    CHECK(frames < 32 && grass.VisibleInstances() == 2 * GrassInstances);
    REQUIRE(grass.SetMap(grass.components[0], 128));
    CHECK(world.HasPendingFrameUpdates());
}

// 같은 종류의 Halton variety 둘은 서로 다른 자리에 놓인다.
TEST(Terrain_GrassVarietiesDoNotShareTheirPlaces) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    REQUIRE(grass.SetType(MeadowId, GrassDensity, GrassCull, false));
    REQUIRE(grass.AddVariety(GrassDensity, GrassCull, false));
    grass.Grass().TypesChanged(Span<const AssetId>(&MeadowId, 1));
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(4));
    const Array<GrassShown> shown = grass.Shown();
    REQUIRE(shown.Size() == 2 && shown[0].count > 0 && shown[1].count > 0);
    const auto place = [&](const GrassShown& item, int32 index) noexcept {
        auto read = grass.rig.GetWorld().With<GrassInstancedStaticMeshComponent>(
            item.component, [index](GrassInstancedStaticMeshComponent& value) noexcept {
                return value.GetInstanceTransform(index);
            });
        CHECK(read);
        return read ? read.Value().translation : Vec3d{};
    };
    int32 same = 0;
    for (int32 left = 0; left < shown[0].count; ++left) {
        for (int32 right = 0; right < shown[1].count; ++right) {
            same += place(shown[0], left) == place(shown[1], right) ? 1 : 0;
        }
    }

    CHECK(same == 0);
}

// variety의 WPO 끄기 거리가 그대로 컴포넌트에 들어간다. 에셋을 고치면 새 값으로 다시 놓는다.
TEST(Terrain_GrassPassesTheWpoDisableDistance) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(4));
    const auto distance = [&]() noexcept {
        const Array<GrassShown> shown = grass.Shown();
        if (shown.Size() != 1) {
            return -1;
        }

        auto read = grass.rig.GetWorld().With<GrassInstancedStaticMeshComponent>(
            shown[0].component, [](GrassInstancedStaticMeshComponent& value) noexcept {
                return value.WorldPositionOffsetDisableDistance();
            });
        return read ? read.Value() : -1;
    };
    CHECK(distance() == 0);

    REQUIRE(grass.type != nullptr && grass.type->varieties.Size() == 1);
    grass.type->varieties[0].worldPositionOffsetDisableDistance = 2500;
    grass.Grass().TypesChanged(Span<const AssetId>(&MeadowId, 1));
    REQUIRE(grass.Tick(4));
    CHECK(distance() == 2500 && grass.VisibleInstances() == GrassInstances);
}

// 다른 Level의 지형은 그 Level과 함께 사라진다. 도는 작업의 결과는 버리고 다른 지형은 그대로다.
TEST(Terrain_GrassGoesWithItsLevel) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    World& world = grass.rig.GetWorld();
    auto level = world.CreateLevel("Streamed");
    REQUIRE(level);
    SendTerrain other = grass.place;
    other.guidLow = 2;
    other.level = level.Value();
    Array<ObjectHandle> components(TerrainAllocator());
    const ObjectHandle terrain = grass.rig.Spawn(other, OneBase, components);
    REQUIRE(grass.SetMap(components[0], 255) && grass.SetTypes(components[0], MeadowId));
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(4));
    REQUIRE(grass.Stats().sections == 2);

    // 다시 놓는 동안 그 지형이 내려간다.
    REQUIRE(grass.SetMap(components[0], 128));
    REQUIRE(grass.Tick());
    REQUIRE(world.DestroyLevel(level.Value()));
    REQUIRE(world.Settle());
    CHECK(!world.HasActor(terrain));
    REQUIRE(grass.Tick(3));
    CHECK(grass.Stats().components == 1 && grass.Stats().sections == 1);
    CHECK(grass.Stats().jobs == 0 && grass.Stats().droppedJobs == 1);
    CHECK(grass.VisibleInstances() == GrassInstances);
    CHECK(grass.rig.logs.Warnings() == 0 && grass.rig.logs.Errors() == 0);
}

// 저장된 종류를 읽는 동안 앞의 grass를 그대로 두고, 읽으면 바꾼다. 읽지 못하면 한 번 알리고 지운다.
TEST(Terrain_GrassWaitsForTheTypeAsset) {
    constexpr uint64 StoredType = 0x7b10;
    constexpr uint64 MissingType = 0x7b11;
    const WorldSubsystemType loaderType = ComponentAssetLoader::Type();
    GrassRig grass(nullptr, WorldKind::Editor, &loaderType);
    REQUIRE(grass.Start(OneBase));

    // 네 배로 성긴 종류를 쿠킹한다(칸 100 cm).
    ObjectRegistry& source = *grass.env.source;
    Array<uint8> bytes(grass.env.allocator);
    {
        auto made = NewPackage(source, source.OwnerAccess(), asset_test::FixedId(StoredType),
                               PackageKind::Cooked);
        REQUIRE(made);
        TerrainGrassType* stored = asset_test::Pointer<TerrainGrassType>(
            source, asset_test::Make<TerrainGrassType>(
                        source, GeneratedType<TerrainGrassType>::Id(), made.Value().Handle(), ""));
        REQUIRE(stored != nullptr);
        TerrainGrassVariety variety(grass.env.allocator);
        REQUIRE(variety.grassMesh.TryAssign(GrassMeshId, StringView()));
        variety.grassDensity.defaultValue = GrassDensity * 0.25f;
        variety.endCullDistance.defaultValue = GrassCull;
        variety.placementJitter = 0.0f;
        REQUIRE(stored->varieties.TryPushBack(Move(variety)));
        bytes = asset_test::Write(grass.env.allocator, source, made.Value().Handle(),
                                  asset_test::CookedOptions());
        REQUIRE(!bytes.IsEmpty());
    }

    asset_test::ManagerRig manager(grass.env);
    manager.scene.Add(StoredType).cookedPackage = bytes.View();
    REQUIRE(manager.Cook());
    REQUIRE(manager.Start());
    // World가 관리자보다 먼저 닫혀야 한다.
    ROCKS_ON_SCOPE_EXIT {
        CHECK(grass.rig.GetWorld().Shutdown().IsOk());
    };
    auto* loader = grass.rig.GetWorld().GetSubsystem<ComponentAssetLoader>();
    REQUIRE(loader != nullptr);
    REQUIRE(loader->BindManager(*manager.manager));
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(3));
    REQUIRE(grass.VisibleInstances() == GrassInstances);

    manager.io.hold = true;
    REQUIRE(grass.SetTypes(grass.components[0], asset_test::FixedId(StoredType)));
    for (int32 frame = 0; frame < 4; ++frame) {
        REQUIRE(grass.Tick());
        REQUIRE(manager.Pump());
        CHECK(grass.VisibleInstances() == GrassInstances);
    }

    manager.io.hold = false;
    REQUIRE(manager.Settle());
    REQUIRE(grass.Tick(4));
    CHECK(grass.VisibleInstances() == GrassInstances / 4);
    CHECK(grass.rig.logs.Warnings() == 0);

    // 에디터에서 연 종류는 저장하지 않은 값을 쓰고, 지운 뒤 다시 놓을 때도 그렇다.
    const AssetId storedId = asset_test::FixedId(StoredType);
    REQUIRE(grass.SetType(storedId, GrassDensity, GrassCull));
    REQUIRE(grass.Tick(4));
    CHECK(grass.VisibleInstances() == GrassInstances);
    grass.Grass().Flush();
    REQUIRE(grass.Tick(4));
    CHECK(grass.VisibleInstances() == GrassInstances);

    // 저장하지 않고 닫으면 저장된 값으로 돌아간다. 읽는 동안에는 앞의 grass를 둔다.
    grass.types.Close(storedId);
    grass.Grass().TypesChanged(Span<const AssetId>(&storedId, 1));
    REQUIRE(grass.Tick());
    CHECK(grass.VisibleInstances() == GrassInstances);
    REQUIRE(manager.Settle());
    REQUIRE(grass.Tick(4));
    CHECK(grass.VisibleInstances() == GrassInstances / 4);
    CHECK(grass.rig.logs.Warnings() == 0);

    REQUIRE(grass.SetTypes(grass.components[0], asset_test::FixedId(MissingType)));
    for (int32 frame = 0; frame < 4; ++frame) {
        REQUIRE(grass.Tick());
        REQUIRE(manager.Settle());
    }

    CHECK(grass.Shown().IsEmpty() && grass.rig.logs.Warnings() == 1);

    // 닫힌 종류의 통지는 저장된 것을 다시 읽는다. 내용이 같으면 놓은 grass를 그대로 둔다.
    REQUIRE(grass.SetTypes(grass.components[0], storedId));
    REQUIRE(grass.Tick(4));
    const Array<GrassShown> before = grass.Shown();
    REQUIRE(before.Size() == 1 && before[0].count == GrassInstances / 4);
    grass.Grass().TypesChanged(Span<const AssetId>(&storedId, 1));
    REQUIRE(grass.Tick());
    REQUIRE(manager.Settle());
    CHECK(grass.Stats().jobs == 0);
    REQUIRE(grass.Tick(4));
    const Array<GrassShown> after = grass.Shown();
    REQUIRE(after.Size() == 1);
    CHECK(after[0].component == before[0].component && after[0].count == before[0].count);
    CHECK(grass.rig.logs.Warnings() == 1);

    // 열려 있던 종류를 지우면 닫히고 저장된 것도 없다. grass가 없어진다.
    const AssetId missingId = asset_test::FixedId(MissingType);
    REQUIRE(grass.SetType(missingId, GrassDensity, GrassCull));
    REQUIRE(grass.SetTypes(grass.components[0], missingId));
    REQUIRE(grass.Tick(4));
    REQUIRE(grass.VisibleInstances() == GrassInstances);
    grass.types.Close(missingId);
    grass.Grass().TypesChanged(Span<const AssetId>(&missingId, 1));
    for (int32 frame = 0; frame < 4; ++frame) {
        REQUIRE(grass.Tick());
        REQUIRE(manager.Settle());
    }

    CHECK(grass.Shown().IsEmpty() && grass.rig.logs.Warnings() == 2);
}

// 컴포넌트 하나의 최대 수는 장면이 담는 수의 1/4 아래다(6.8.3절 장치 상한). 넉넉한 장치에서는
// 콘솔 값 그대로다.
TEST(Terrain_GrassInstancesFitTheDevice) {
    TerrainGrassConsoleValues console;
    CHECK(console.LimitedTo(2097152) == console);
    CHECK(console.LimitedTo(5461).maxInstancesPerComponent == 1365);
    CHECK(console.LimitedTo(0).maxInstancesPerComponent == 1);
    console.maxInstancesPerComponent = 1000;
    CHECK(console.LimitedTo(5461) == console);
}

} // namespace rocks::test::terrain_grass_input_tests_file
