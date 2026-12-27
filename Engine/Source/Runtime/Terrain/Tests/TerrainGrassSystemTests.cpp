// grass 수명 시험(Docs/Design/Terrain 6.8.7절 3).
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Task/WorkerScheduler.h>
#include <Terrain/Grass/TerrainGrassSystem.h>
#include <Terrain/Grass/TerrainGrassTypeTable.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>

#include "TerrainGrassSystemTestSupport.h"

namespace rocks::test::terrain_grass_system_tests_file {

namespace {

using namespace rocks::test::terrain_grass_system;

constexpr IntVec2 OneBase[] = {{0, 0}};
constexpr IntVec2 RowBases[] = {{0, 0}, {SendQuads, 0}, {2 * SendQuads, 0}, {3 * SendQuads, 0}};
// 첫 component의 가운데와, 모든 grass가 유지 거리 밖인 자리다.
constexpr Vec3d NearView{GrassSize * 0.5, GrassSize * 0.5, 0.0};
constexpr Vec3d FarView{-10000.0, 0.0, 0.0};
// 기본 5초를 60 fps로 지나는 프레임 수다.
constexpr int32 KeepFrames = 300;

} // namespace

// 카메라 둘레에 생기고, 멀어져도 정한 시간과 프레임이 지날 때까지 남았다가 하나씩 사라진다.
TEST(Terrain_GrassFollowsTheCamera) {
    GrassRig grass;
    REQUIRE(grass.Start(RowBases));
    REQUIRE(grass.Tick(3));
    // 그린 카메라가 없으면 만들지 않는다.
    CHECK(grass.Stats().components == 4 && grass.Stats().startedJobs == 0);

    // 만드는 거리는 1300 cm다: 끝의 component는 시작이 2100 cm라 350 cm에서 1750 cm 떨어져 있다.
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(6));
    const Array<GrassShown> shown = grass.Shown();
    REQUIRE(shown.Size() == 3);
    CHECK(grass.Stats().sections == 3 && grass.Stats().placedJobs == 3);
    for (usize index = 0; index < shown.Size(); ++index) {
        CHECK(shown[index].count == GrassInstances && shown[index].visible);
        CHECK(shown[index].endCull == static_cast<int32>(GrassCull));
        // 가까운 것부터 놓았다.
        CHECK(shown[index].location == Vec3d(GrassSize * static_cast<double>(index), 0.0, 0.0));
    }

    REQUIRE(grass.LookFrom(FarView));
    REQUIRE(grass.Tick(KeepFrames - 5));
    CHECK(grass.Shown().Size() == 3 && grass.Stats().expiredSections == 0);
    REQUIRE(grass.Tick(10));
    CHECK(grass.Shown().IsEmpty() && grass.Stats().expiredSections == 3);

    // 다시 다가가면 같은 자리에 다시 놓는다.
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(6));
    CHECK(grass.Shown().Size() == 3 && grass.VisibleInstances() == 3 * GrassInstances);
    CHECK(grass.rig.logs.Warnings() == 0 && grass.rig.logs.Errors() == 0);
}

// 만드는 거리와 유지 거리 사이에서는 있는 것을 지우지도 새로 만들지도 않는다. 시간이 지나도
// 프레임이 모자라면 남는다.
TEST(Terrain_GrassKeepsInsideTheDiscardBand) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    // 상자까지 1350 cm다(만들기 1300, 유지 1400).
    constexpr Vec3d BandView{-1350.0, 0.0, 0.0};
    REQUIRE(grass.LookFrom(BandView));
    REQUIRE(grass.Tick(4));
    CHECK(grass.Stats().startedJobs == 0);

    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(2));
    REQUIRE(grass.Shown().Size() == 1);
    REQUIRE(grass.LookFrom(BandView));
    REQUIRE(grass.Tick(KeepFrames + 10));
    CHECK(grass.Shown().Size() == 1);

    REQUIRE(grass.Console("terrain.grass.min_frames_to_keep 600"));
    REQUIRE(grass.LookFrom(FarView));
    REQUIRE(grass.Tick(KeepFrames + 10));
    CHECK(grass.Shown().Size() == 1);
    REQUIRE(grass.Tick(600 - KeepFrames));
    CHECK(grass.Shown().IsEmpty());
}

// 한 프레임에 하나씩 시작하고 하나씩 넣는다. 서두르면 네 배다.
TEST(Terrain_GrassLimitsTheWorkOfAFrame) {
    GrassRig grass;
    REQUIRE(grass.Start(RowBases));
    // 네 component가 모두 만드는 거리 안이다.
    const Vec3d middle(GrassSize * 2.0, GrassSize * 0.5, 0.0);
    REQUIRE(grass.LookFrom(middle));
    for (uint64 frame = 1; frame <= 4; ++frame) {
        REQUIRE(grass.Tick());
        CHECK(grass.Stats().startedJobs == frame && grass.Stats().placedJobs == frame - 1);
    }

    GrassRig quick;
    REQUIRE(quick.Start(RowBases));
    quick.Grass().SetPrioritized(true);
    CHECK(quick.Grass().IsPrioritized());
    REQUIRE(quick.LookFrom(middle));
    REQUIRE(quick.Tick());
    CHECK(quick.Stats().startedJobs == 4 && quick.Stats().placedJobs == 0);
    REQUIRE(quick.Tick());
    CHECK(quick.Stats().placedJobs == 4 && quick.Shown().Size() == 4);
}

// 작업이 도는 동안 넣을 곳이 사라지면 그 결과를 버린다.
TEST(Terrain_GrassDropsLateResults) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick());
    CHECK(grass.Stats().startedJobs == 1);
    // component의 grass가 사라졌다.
    REQUIRE(grass.SetTypes(grass.components[0], {}));
    REQUIRE(grass.Tick(3));
    CHECK(grass.Stats().droppedJobs == 1 && grass.Stats().placedJobs == 0);
    CHECK(grass.Shown().IsEmpty() && grass.Stats().jobs == 0);

    REQUIRE(grass.SetTypes(grass.components[0], MeadowId));
    REQUIRE(grass.Tick());
    // 지형이 사라졌다.
    REQUIRE(grass.rig.GetWorld().DestroyActor(grass.terrain));
    REQUIRE(grass.rig.GetWorld().Settle());
    REQUIRE(grass.Tick(3));
    CHECK(grass.Stats().droppedJobs == 2 && grass.Stats().components == 0);
    CHECK(grass.Actor().IsNull());
}

// weight가 바뀌면 있던 컴포넌트의 인스턴스만 바꾼다. 새것이 올 때까지 앞의 것이 보인다.
TEST(Terrain_GrassReplacesInstancesInPlace) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(2));
    const Array<GrassShown> before = grass.Shown();
    REQUIRE(before.Size() == 1);

    REQUIRE(grass.SetMap(grass.components[0], 128));
    REQUIRE(grass.Tick());
    CHECK(grass.VisibleInstances() == GrassInstances);
    REQUIRE(grass.Tick());
    const Array<GrassShown> after = grass.Shown();
    REQUIRE(after.Size() == 1);
    CHECK(after[0].component == before[0].component && after[0].visible);
    CHECK(after[0].count > 0 && after[0].count < GrassInstances);

    // 놓을 것이 없으면 컴포넌트가 없고, 다시 계산하지도 않는다.
    REQUIRE(grass.SetMap(grass.components[0], 0));
    REQUIRE(grass.Tick(3));
    const uint64 started = grass.Stats().startedJobs;
    CHECK(grass.Shown().IsEmpty());
    REQUIRE(grass.Tick(5));
    CHECK(grass.Stats().startedJobs == started);
}

// 구역 수가 바뀌면 필요한 새 구역이 다 놓인 프레임에 앞의 것과 자리를 바꾼다. 그동안 보이는 수가
// 줄거나 겹치지 않는다.
TEST(Terrain_GrassSwapsResplitSectionsAtOnce) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(2));
    REQUIRE(grass.VisibleInstances() == GrassInstances);

    // 0.49 × 400 × 6 = 1176, 한 변 35자리다. 구역당 1024개(32자리)를 넘어 2 × 2로 나뉘고 구역마다
    // 17 × 17자리다.
    REQUIRE(grass.Console("terrain.grass.max_instances_per_component 1024"));
    REQUIRE(grass.Console("terrain.grass.density_scale 6"));
    int32 frames = 0;
    while (grass.VisibleInstances() == GrassInstances && frames < 20) {
        const Array<GrassShown> shown = grass.Shown();
        int32 visible = 0;
        for (const GrassShown& item : shown) {
            visible += item.visible ? 1 : 0;
        }

        CHECK(visible == 1);
        REQUIRE(grass.Tick());
        ++frames;
    }

    const Array<GrassShown> shown = grass.Shown();
    REQUIRE(shown.Size() == 4);
    int32 total = 0;
    for (const GrassShown& item : shown) {
        CHECK(item.visible);
        total += item.count;
    }

    CHECK(total == 4 * 17 * 17);
    CHECK(frames > 4 && grass.Stats().sections == 4);

    // 바꾸는 중에 다시 바뀌면, 보인 적 없는 것을 버리고 맨 앞의 것을 계속 보인다.
    REQUIRE(grass.SetType(MeadowId, GrassDensity, GrassCull, false));
    REQUIRE(grass.Tick(3));
    CHECK(grass.VisibleInstances() == total && grass.Shown().Size() > 4);
    REQUIRE(grass.SetType(MeadowId, GrassDensity, GrassCull));
    REQUIRE(grass.Tick());
    CHECK(grass.VisibleInstances() == total && grass.Shown().Size() == 4);
    REQUIRE(grass.Tick(8));
    CHECK(grass.VisibleInstances() == total && grass.Shown().Size() == 4);
}

// 거리 배율만 바뀌면 배치는 그대로이고 거리만 고친다.
TEST(Terrain_GrassCullScaleKeepsThePlacement) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(2));
    const Array<GrassShown> before = grass.Shown();
    REQUIRE(before.Size() == 1);
    REQUIRE(grass.Console("terrain.grass.cull_distance_scale 2"));
    REQUIRE(grass.Tick(3));
    const Array<GrassShown> after = grass.Shown();
    REQUIRE(after.Size() == 1);
    CHECK(after[0].component == before[0].component);
    CHECK(after[0].endCull == 2 * static_cast<int32>(GrassCull));
    CHECK(grass.Stats().startedJobs == 1);

    // 0이면 그리지 않는 거리가 없으므로 grass도 없다.
    REQUIRE(grass.Console("terrain.grass.cull_distance_scale 0"));
    REQUIRE(grass.Tick());
    CHECK(grass.Shown().IsEmpty());
}

// 풀은 기본으로 광선 추적 장면에 없다. 변수를 바꾸면 다시 놓지 않고 있는 컴포넌트에 적용한다.
TEST(Terrain_GrassRayTracingFollowsTheVariable) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(2));
    const Array<GrassShown> before = grass.Shown();
    REQUIRE(before.Size() == 1);
    CHECK(!before[0].rayTraced);
    REQUIRE(grass.Console("terrain.grass.ray_tracing true"));
    REQUIRE(grass.Tick());
    const Array<GrassShown> after = grass.Shown();
    REQUIRE(after.Size() == 1);
    CHECK(after[0].component == before[0].component && after[0].rayTraced);
    CHECK(grass.Stats().startedJobs == 1);

    // 켜 둔 채로 새로 놓은 것도 보인다.
    grass.Grass().Flush();
    REQUIRE(grass.Tick(3));
    const Array<GrassShown> placed = grass.Shown();
    REQUIRE(placed.Size() == 1);
    CHECK(placed[0].component != before[0].component && placed[0].rayTraced);
    REQUIRE(grass.Console("terrain.grass.ray_tracing false"));
    REQUIRE(grass.Tick());
    const Array<GrassShown> hidden = grass.Shown();
    REQUIRE(hidden.Size() == 1);
    CHECK(!hidden[0].rayTraced);
}

// 제외 상자가 닿는 구역만 다시 놓고, 주인이 사라지면 되돌린다.
TEST(Terrain_GrassStaysOutOfExclusionBoxes) {
    GrassRig grass;
    REQUIRE(grass.Start(RowBases));
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(6));
    REQUIRE(grass.VisibleInstances() == 3 * GrassInstances);
    World& world = grass.rig.GetWorld();
    auto owner = world.SpawnActor<rocks::Actor>();
    REQUIRE(owner);

    // 첫 component의 왼쪽 절반이다. 격자는 한 변 14칸이고 칸 가운데에 놓았다.
    Box<double> box;
    box.min = Vec3d(0.0, 0.0, -1000.0);
    box.max = Vec3d(GrassSize * 0.5, GrassSize, 1000.0);
    const uint64 started = grass.Stats().startedJobs;
    REQUIRE(grass.Grass().SetExclusionBox(owner.Value(), box));
    REQUIRE(grass.Tick(3));
    CHECK(grass.Stats().startedJobs == started + 1);
    CHECK(grass.VisibleInstances() == 3 * GrassInstances - GrassInstances / 2);
    CHECK(grass.Shown().Size() == 3);

    REQUIRE(grass.Console("terrain.grass.ignore_exclude_boxes true"));
    REQUIRE(grass.Tick(3));
    CHECK(grass.VisibleInstances() == 3 * GrassInstances);
    REQUIRE(grass.Console("terrain.grass.ignore_exclude_boxes false"));
    REQUIRE(grass.Tick(3));
    CHECK(grass.VisibleInstances() == 3 * GrassInstances - GrassInstances / 2);

    REQUIRE(world.DestroyActor(owner.Value()));
    REQUIRE(grass.Tick(4));
    CHECK(grass.VisibleInstances() == 3 * GrassInstances);

    // 뒤집힌 상자와 주인 없는 상자는 받지 않는다.
    CHECK(grass.Grass().SetExclusionBox({}, box).Error() == ErrorCode::InvalidArgument);
    box.max.x = -1.0;
    CHECK(grass.Grass().SetExclusionBox(grass.terrain, box).Error() == ErrorCode::InvalidArgument);
}

// 제외 상자는 world 자리로 본다. 지형이 옮겨 가면 상자에서 벗어난다.
TEST(Terrain_GrassExclusionFollowsAMovedTerrain) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    REQUIRE(grass.LookFrom(NearView));
    Box<double> box;
    box.min = Vec3d(-10.0, -10.0, -1000.0);
    box.max = Vec3d(GrassSize + 10.0, GrassSize + 10.0, 1000.0);
    REQUIRE(grass.Grass().SetExclusionBox(grass.terrain, box));
    REQUIRE(grass.Tick(3));
    // 놓을 것이 없다는 결과도 결과다. 다시 계산하지 않는다.
    CHECK(grass.VisibleInstances() == 0 && grass.Stats().startedJobs == 1);

    World& world = grass.rig.GetWorld();
    auto root = world.With<TerrainProxy>(
        grass.terrain, [](TerrainProxy& proxy) noexcept { return proxy.SceneRootHandle(); });
    REQUIRE(root);
    const Vec3d moved(0.0, 2.0 * GrassSize, 50.0);
    REQUIRE(world.With<SceneComponent>(root.Value(), [&](SceneComponent& value) noexcept {
        return value.SetRelativeLocation(moved);
    }));
    REQUIRE(grass.Tick(3));
    const Array<GrassShown> shown = grass.Shown();
    REQUIRE(shown.Size() == 1);
    CHECK(shown[0].count == GrassInstances && shown[0].location == moved);

    // 컴포넌트가 있을 때 옮기면 함께 간다.
    REQUIRE(world.With<SceneComponent>(root.Value(), [&](SceneComponent& value) noexcept {
        return value.SetRelativeLocation(moved + Vec3d(100.0, 0.0, 0.0));
    }));
    REQUIRE(grass.Tick());
    CHECK(grass.Shown()[0].location == moved + Vec3d(100.0, 0.0, 0.0));
    grass.Grass().ClearExclusionBoxes();
    CHECK(grass.rig.logs.Warnings() == 0 && grass.rig.logs.Errors() == 0);
}

// 지형마다, 그리고 콘솔로 끄면 있는 것도 사라진다. 켜면 다시 놓는다.
TEST(Terrain_GrassTurnsOffAndOn) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(2));
    REQUIRE(grass.VisibleInstances() == GrassInstances);
    const auto setEnabled = [&](bool enabled) noexcept {
        return grass.rig.GetWorld()
            .With<Terrain>(grass.terrain,
                           [&](Terrain& value) noexcept { value.SetGrassEnabled(enabled); })
            .IsOk();
    };

    REQUIRE(setEnabled(false));
    REQUIRE(grass.Tick());
    CHECK(grass.Shown().IsEmpty() && grass.Actor().IsNull());
    REQUIRE(setEnabled(true));
    REQUIRE(grass.Tick(3));
    CHECK(grass.VisibleInstances() == GrassInstances);

    REQUIRE(grass.Console("terrain.grass.enable false"));
    REQUIRE(grass.Tick());
    CHECK(grass.Shown().IsEmpty() && grass.Actor().IsNull());
    REQUIRE(grass.Console("terrain.grass.enable true"));
    REQUIRE(grass.Tick(3));
    CHECK(grass.VisibleInstances() == GrassInstances);
}

// 지형 Actor의 재정의가 머티리얼의 종류보다 먼저다. 빈 재정의는 그 이름을 없앤다.
TEST(Terrain_GrassUsesTheOverrides) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    REQUIRE(grass.SetType(CloverId, GrassDensity / 4.0f, GrassCull));
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(2));
    REQUIRE(grass.VisibleInstances() == GrassInstances);
    const Name meadow = grass.rig.fixture.Intern("Meadow");
    const auto setOverride = [&](const AssetId& id) noexcept {
        return grass.rig.GetWorld()
            .With<TerrainProxy>(grass.terrain,
                                [&](TerrainProxy& proxy) noexcept -> Result<void> {
                                    proxy.grassTypeOverrides.Clear();
                                    TerrainGrassTypeOverride item(TerrainAllocator());
                                    item.name = meadow;
                                    if (auto assigned = item.grassType.TryAssign(id, StringView());
                                        !assigned) {
                                        return assigned;
                                    }

                                    return proxy.grassTypeOverrides.TryPushBack(Move(item));
                                })
            .IsOk();
    };

    REQUIRE(setOverride(CloverId));
    REQUIRE(grass.Tick());
    // 새 종류가 다 놓일 때까지 앞의 종류를 보인다.
    CHECK(grass.VisibleInstances() == GrassInstances);
    REQUIRE(grass.Tick(3));
    CHECK(grass.VisibleInstances() == GrassInstances / 4);

    REQUIRE(setOverride({}));
    REQUIRE(grass.Tick(2));
    CHECK(grass.Shown().IsEmpty());
}

// 모두 지우고 처음부터 다시 만든다. 열린 종류는 편집하던 값으로 다시 놓는다. 닫은 종류는 저장된
// 에셋을 읽는다: 이 World에는 에셋 관리자가 없으므로 읽지 못했다고 한 번 알린다.
TEST(Terrain_GrassFlushStartsOver) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(2));
    REQUIRE(grass.VisibleInstances() == GrassInstances);
    CHECK(grass.rig.logs.Warnings() == 0);
    REQUIRE(grass.Console("terrain.grass.flush"));
    REQUIRE(grass.Tick(4));
    CHECK(grass.VisibleInstances() == GrassInstances && grass.rig.logs.Warnings() == 0);

    grass.types.Close(MeadowId);
    REQUIRE(grass.Console("terrain.grass.flush"));
    REQUIRE(grass.Tick(4));
    CHECK(grass.Shown().IsEmpty() && grass.rig.logs.Warnings() == 1);

    REQUIRE(grass.SetType(MeadowId, GrassDensity, GrassCull));
    REQUIRE(grass.Tick(3));
    CHECK(grass.VisibleInstances() == GrassInstances);
}

// grass Actor는 지형과 함께 사라지고, 밖에서 지워도 다시 생긴다. Outliner에 나오지 않는다.
TEST(Terrain_GrassActorBelongsToTheSystem) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick(2));
    World& world = grass.rig.GetWorld();
    const ObjectHandle first = grass.Actor();
    REQUIRE(!first.IsNull());
    auto level = world.GetActorLevel(first);
    auto terrainLevel = world.GetActorLevel(grass.terrain);
    REQUIRE(level && terrainLevel);
    CHECK(level.Value() == terrainLevel.Value());
#if ROCKS_WITH_EDITOR_DATA
    CHECK(world.With<TerrainGrassActor>(
        first, [](TerrainGrassActor& actor) noexcept { CHECK(!actor.IsListedInOutliner()); }));
#endif

    REQUIRE(world.DestroyActor(first));
    REQUIRE(grass.Tick(4));
    CHECK(!grass.Actor().IsNull() && grass.Actor() != first);
    CHECK(grass.VisibleInstances() == GrassInstances);

    REQUIRE(world.DestroyActor(grass.terrain));
    REQUIRE(grass.Tick(2));
    CHECK(grass.Actor().IsNull() && grass.Stats().sections == 0);
}

// Tick하지 않는 편집 World에서는 프레임 갱신이 grass를 맞춘다.
TEST(Terrain_GrassRunsInTheEditorFrame) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    REQUIRE(grass.LookFrom(NearView));
    for (int32 frame = 0; frame < 3; ++frame) {
        REQUIRE(grass.rig.GetWorld().UpdateEditorFrame(1.0 / 60.0));
    }

    CHECK(grass.VisibleInstances() == GrassInstances);
    // 렌더 연결이 끊기면 더 만들지 않는다.
    grass.rig.scene.Disconnect();
    REQUIRE(grass.SetMap(grass.components[0], 128));
    REQUIRE(grass.rig.GetWorld().UpdateEditorFrame(1.0 / 60.0));
    CHECK(grass.Stats().startedJobs == 1);
}

// 작업 스레드가 놓은 결과는 게임 스레드가 놓은 것과 같다.
TEST(Terrain_GrassWorkersPlaceTheSameInstances) {
    GrassRig direct;
    REQUIRE(direct.Start(RowBases));
    REQUIRE(direct.LookFrom(NearView));
    REQUIRE(direct.Tick(6));

    SystemAllocator allocator;
    WorkerScheduler workers(allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 2;
    REQUIRE(workers.Start(config));
    {
        GrassRig threaded(&workers);
        REQUIRE(threaded.Start(RowBases));
        REQUIRE(threaded.LookFrom(NearView));
        for (int32 frame = 0; frame < 6; ++frame) {
            REQUIRE(threaded.Tick());
            WaitForGrassWorkers(workers);
        }

        const Array<GrassShown> left = direct.Shown();
        const Array<GrassShown> right = threaded.Shown();
        REQUIRE(left.Size() == 3 && right.Size() == 3);
        for (const GrassShown& expected : left) {
            usize matches = 0;
            for (const GrassShown& item : right) {
                if (item.location != expected.location) {
                    continue;
                }

                ++matches;
                REQUIRE(item.count == expected.count);
                for (int32 index = 0; index < item.count; ++index) {
                    const auto read = [index](GrassInstancedStaticMeshComponent& value) noexcept {
                        return value.GetInstanceTransform(index);
                    };
                    auto a = direct.rig.GetWorld().With<GrassInstancedStaticMeshComponent>(
                        expected.component, read);
                    auto b = threaded.rig.GetWorld().With<GrassInstancedStaticMeshComponent>(
                        item.component, read);
                    REQUIRE(a && b);
                    CHECK(a.Value().translation == b.Value().translation);
                    CHECK(a.Value().rotation == b.Value().rotation);
                    CHECK(a.Value().scale == b.Value().scale);
                }
            }

            CHECK(matches == 1);
        }

        // 도는 작업이 있어도 World를 닫을 수 있다.
        REQUIRE(threaded.SetMap(threaded.components[0], 200));
        REQUIRE(threaded.Tick());
    }

    REQUIRE(workers.Shutdown());
}

// 이름 순서로 놓고, 겹치는 이름과 None을 거부한다.
TEST(Terrain_GrassTypeTableChecksNames) {
    Array<TerrainGrassTypeBinding> bindings(TerrainAllocator());
    REQUIRE(bindings.TryPushBack(TerrainGrassTypeBinding{GrassKey("Meadow"), MeadowId}));
    REQUIRE(bindings.TryPushBack(TerrainGrassTypeBinding{GrassKey("Clover"), CloverId}));
    REQUIRE(bindings.TryPushBack(TerrainGrassTypeBinding{GrassKey("Reed"), {}}));
    auto table = TerrainGrassTypeTable::TryCreate(Move(bindings));
    REQUIRE(table && table.Value()->Bindings().Size() == 3);
    const Span<const TerrainGrassTypeBinding> sorted = table.Value()->Bindings();
    CHECK(TerrainGrassKeyLess(sorted[0].grass, sorted[1].grass));
    CHECK(TerrainGrassKeyLess(sorted[1].grass, sorted[2].grass));

    Array<TerrainGrassTypeBinding> twice(TerrainAllocator());
    REQUIRE(twice.TryPushBack(TerrainGrassTypeBinding{GrassKey("Meadow"), MeadowId}));
    REQUIRE(twice.TryPushBack(TerrainGrassTypeBinding{GrassKey("Meadow"), CloverId}));
    CHECK(TerrainGrassTypeTable::TryCreate(Move(twice)).Error() == ErrorCode::AlreadyExists);

    Array<TerrainGrassTypeBinding> unnamed(TerrainAllocator());
    REQUIRE(unnamed.TryPushBack(TerrainGrassTypeBinding{NameKey{}, MeadowId}));
    CHECK(TerrainGrassTypeTable::TryCreate(Move(unnamed)).Error() == ErrorCode::InvalidArgument);
}

// component는 자기 크기의 map만 받는다.
TEST(Terrain_GrassMapMustFitTheComponent) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    GrassMapInput input(SendQuads * 2 + 1);
    REQUIRE(input.ok && input.Add("Meadow", 255));
    auto made = input.Make();
    REQUIRE(made);
    auto set = grass.rig.On(grass.components[0], [&](TerrainComponent& value) noexcept {
        return value.SetGrassMap(made.Value());
    });
    CHECK(set.Error() == ErrorCode::InvalidArgument);
#if ROCKS_WITH_EDITOR_DATA
    // 편집 소스가 없는 component에는 저장할 자리가 없다.
    auto stored = grass.rig.On(grass.components[0], [](TerrainComponent& value) noexcept {
        return value.StoreGrassMap(TerrainStoredGrassMap{},
                                   Array<TerrainNamedGrassType>(TerrainAllocator()));
    });
    CHECK(stored.Error() == ErrorCode::NotFound);
#endif
}

// 종류 목록은 필드에 남고 테이블은 거기서 나온다. 거부한 목록은 아무것도 바꾸지 않는다.
TEST(Terrain_GrassTypesMakeTheTable) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    const ObjectHandle component = grass.components[0];
    const auto set = [&](Array<TerrainNamedGrassType>&& types) noexcept {
        return grass.rig.On(component, [&](TerrainComponent& value) noexcept {
            return value.SetGrassTypes(Move(types));
        });
    };
    const auto shows = [&](usize count) noexcept {
        auto same = grass.rig.On(component, [&](TerrainComponent& value) noexcept {
            const usize bindings = value.GrassTypes() ? value.GrassTypes()->Bindings().Size() : 0;
            return value.grassTypes.Size() == count && bindings == count;
        });
        return same && same.Value();
    };
    CHECK(shows(1));

    Array<TerrainNamedGrassType> two(TerrainAllocator());
    REQUIRE(grass.NameType(two, "Reed", {}) && grass.NameType(two, "Meadow", MeadowId));
    REQUIRE(set(Move(two)));
    CHECK(shows(2));

    // 이름은 대소문자를 가리지 않는다.
    Array<TerrainNamedGrassType> twice(TerrainAllocator());
    REQUIRE(grass.NameType(twice, "Reed", {}) && grass.NameType(twice, "REED", MeadowId));
    CHECK(set(Move(twice)).Error() == ErrorCode::AlreadyExists);
    Array<TerrainNamedGrassType> unnamed(TerrainAllocator());
    REQUIRE(unnamed.TryPushBack(TerrainNamedGrassType(TerrainAllocator())));
    CHECK(set(Move(unnamed)).Error() == ErrorCode::InvalidArgument);
    CHECK(shows(2));

    REQUIRE(set(Array<TerrainNamedGrassType>(TerrainAllocator())));
    CHECK(shows(0));
}

#if ROCKS_WITH_EDITOR_DATA

// 새 grass map과 종류는 함께 들어간다. 하나라도 거부하면 둘 다 그대로다.
TEST(Terrain_GrassMapAndTypesAreStoredTogether) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    const ObjectHandle component = grass.components[0];
    auto source = grass.rig.On(component, [](TerrainComponent& value) noexcept {
        auto created = TerrainComponentEditData::TryCreate(SendQuads);
        return created ? value.SetEditData(Move(created.Value()))
                       : Result<void>::Failure(created.Error());
    });
    REQUIRE(source);
    const auto store = [&](int32 quads, Array<TerrainNamedGrassType>&& types) noexcept {
        TerrainStoredGrassMap stored;
        stored.key.bytes[0] = 9;
        if (auto empty = TerrainGrassMap::TryCreateEmpty(quads); empty) {
            stored.map = Move(empty.Value());
        }

        return grass.rig.On(component, [&](TerrainComponent& value) noexcept {
            return value.StoreGrassMap(Move(stored), Move(types));
        });
    };
    const auto shows = [&](uint8 key, usize count) noexcept {
        auto same = grass.rig.On(component, [&](TerrainComponent& value) noexcept {
            return value.EditData()->grass.key.bytes[0] == key && value.grassTypes.Size() == count;
        });
        return same && same.Value();
    };
    CHECK(shows(0, 1));

    Array<TerrainNamedGrassType> other(TerrainAllocator());
    REQUIRE(grass.NameType(other, "Reed", {}) && grass.NameType(other, "Meadow", MeadowId));
    CHECK(store(SendQuads * 2 + 1, Move(other)).Error() == ErrorCode::InvalidArgument);
    Array<TerrainNamedGrassType> unnamed(TerrainAllocator());
    REQUIRE(unnamed.TryPushBack(TerrainNamedGrassType(TerrainAllocator())));
    CHECK(store(SendQuads, Move(unnamed)).Error() == ErrorCode::InvalidArgument);
    CHECK(shows(0, 1));

    Array<TerrainNamedGrassType> both(TerrainAllocator());
    REQUIRE(grass.NameType(both, "Reed", {}) && grass.NameType(both, "Meadow", MeadowId));
    REQUIRE(store(SendQuads, Move(both)));
    CHECK(shows(9, 2));
}

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks::test::terrain_grass_system_tests_file
