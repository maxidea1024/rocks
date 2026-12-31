// 카메라가 갈 자리에 grass를 미리 심는 핸들의 시험이다(Docs/Design/Terrain 6.8.8절 시험 1–5, 7–10).
// 메시까지 보는 시험은 TerrainGrassHoldRenderTests.cpp다.
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Tests/ManagerTestSupport.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/ScopeExit.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Task/WorkerScheduler.h>
#include <Terrain/Grass/TerrainGrassHold.h>
#include <Terrain/Grass/TerrainGrassSystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>

#include "TerrainGrassSystemTestSupport.h"

namespace rocks::test::terrain_grass_hold_tests_file {

namespace {

using namespace rocks::test::terrain_grass_system;
using terrain_render_send::SendStep;
using State = TerrainGrassHoldState;

constexpr IntVec2 OneBase[] = {{0, 0}};
constexpr IntVec2 RowBases[] = {{0, 0}, {SendQuads, 0}, {2 * SendQuads, 0}, {3 * SendQuads, 0}};
// 첫 component의 가운데와, 모든 grass가 유지 거리 밖인 자리다. NearView에서 끝 거리(1000 cm)
// 안은 component 둘이고 만드는 거리(1300 cm) 안은 셋이다.
constexpr Vec3d NearView{GrassSize * 0.5, GrassSize * 0.5, 0.0};
constexpr Vec3d FarView{-10000.0, 0.0, 0.0};
constexpr int32 KeepFrames = 300;
constexpr int32 LongRow = 24;

// 작업 스레드 둘이다. 쓰는 rig보다 먼저 만든다.
struct GrassWorkers {
    GrassWorkers() noexcept {
        WorkerSchedulerConfig config;
        config.workerCount = 2;
        CHECK(workers.Start(config));
    }

    ~GrassWorkers() {
        CHECK(workers.Shutdown());
    }

    // 한 프레임 돌고 맡긴 작업을 기다린다.
    bool Tick(GrassRig& grass) noexcept {
        const bool ok = grass.Tick();
        WaitForGrassWorkers(workers);
        return ok;
    }

    SystemAllocator allocator;
    WorkerScheduler workers{allocator};
};

// 가로로 나란한 component들이다.
struct LongBases {
    LongBases() noexcept {
        for (int32 index = 0; index < LongRow; ++index) {
            bases[index] = IntVec2(index * SendQuads, 0);
        }
    }

    IntVec2 bases[LongRow];
};

// column번째 component의 가운데다.
Vec3d OverColumn(double column) noexcept {
    return Vec3d((column + 0.5) * GrassSize, GrassSize * 0.5, 0.0);
}

Vec3d ColumnOrigin(int32 column) noexcept {
    return Vec3d(GrassSize * column, 0.0, 0.0);
}

// 쥔다. 실패하면 시험이 실패하고 빈 핸들이다.
TerrainGrassHold Hold(GrassRig& grass, const Vec3d& location) noexcept {
    auto held = grass.Grass().HoldAround(location);
    CHECK(held);
    return held ? Move(held.Value()) : TerrainGrassHold();
}

bool Is(const TerrainGrassHold& hold, State state, ErrorCode error = ErrorCode::None) noexcept {
    return hold.State() == state && hold.Error() == error;
}

// 움직이는 제외 상자를 돌려 볼 조건이다.
struct BoxCase {
    bool isThreaded;
    StringView asyncTasks;
};

constexpr BoxCase BoxCases[] = {
    {true, "terrain.grass.max_async_tasks 4"},
    {true, "terrain.grass.max_async_tasks 1"},
    {false, "terrain.grass.max_async_tasks 4"},
};

// owner의 제외 상자를 조금 옮긴다. 상자는 첫 component의 왼쪽 끝에 닿는다.
bool MoveBox(GrassRig& grass, ObjectHandle owner, int32 frame) noexcept {
    Box<double> box;
    box.min = Vec3d(-10.0, 0.0, -1000.0);
    box.max = Vec3d(10.0 + frame, GrassSize, 1000.0);
    return grass.Grass().SetExclusionBox(owner, box).IsOk();
}

} // namespace

// 카메라가 먼 채로 심고, 다 되면 Ready다. 카메라를 옮긴 프레임에 새로 놓을 것이 없다. 쥐지 않으면
// 그때부터 놓는다.
TEST(Terrain_GrassHoldPlantsAhead) {
    GrassRig grass;
    REQUIRE(grass.Start(RowBases));
    REQUIRE(grass.LookFrom(FarView));
    REQUIRE(grass.Tick(3));
    CHECK(grass.Stats().startedJobs == 0);
    const TerrainGrassHold hold = Hold(grass, NearView);
    CHECK(hold.IsValid() && Is(hold, State::Loading) && !hold.IsSettled());

    // 프레임마다 하나 시작하고 다음 프레임에 넣는다.
    REQUIRE(grass.Tick(2));
    CHECK(Is(hold, State::Loading));
    REQUIRE(grass.Tick());
    CHECK(Is(hold, State::Ready) && hold.IsSettled());
    CHECK(grass.ShowsAt(ColumnOrigin(0)) && grass.ShowsAt(ColumnOrigin(1)));

    const uint64 started = grass.Stats().startedJobs;
    REQUIRE(grass.LookFrom(NearView));
    REQUIRE(grass.Tick());
    CHECK(grass.Stats().startedJobs == started);
    CHECK(grass.VisibleInstances() == 3 * GrassInstances);

    GrassRig plain;
    REQUIRE(plain.Start(RowBases));
    REQUIRE(plain.LookFrom(FarView));
    REQUIRE(plain.Tick(3));
    REQUIRE(plain.LookFrom(NearView));
    REQUIRE(plain.Tick());
    CHECK(plain.Stats().startedJobs == 1 && plain.VisibleInstances() == 0);
}

// 쥔 자리가 어디에 몇이든 카메라 둘레는 쥐지 않았을 때보다 늦지 않고, 프레임에 더 시작하는 것은
// 하나다. 쥔 자리도 끝난다.
TEST(Terrain_GrassHoldLeavesTheCameraShare) {
    const LongBases row;
    const Vec3d camera = OverColumn(4.0);
    const Vec3d apart[] = {OverColumn(15.0), OverColumn(20.0)};
    const Vec3d ahead[] = {OverColumn(6.0)};
    const Span<const Vec3d> places[] = {Span<const Vec3d>(apart, 1), Span<const Vec3d>(apart),
                                        Span<const Vec3d>(ahead)};
    for (const bool isThreaded : {false, true}) {
        GrassWorkers threads;
        WorkerScheduler* const scheduler = isThreaded ? &threads.workers : nullptr;
        for (const Span<const Vec3d> held : places) {
            GrassRig plain(scheduler);
            GrassRig grass(scheduler);
            REQUIRE(plain.Start(row.bases) && grass.Start(row.bases));
            REQUIRE(plain.LookFrom(camera) && grass.LookFrom(camera));
            TerrainGrassHold holds[2];
            for (usize index = 0; index < held.Size(); ++index) {
                holds[index] = Hold(grass, held[index]);
            }

            uint64 before = 0;
            for (int32 frame = 0; frame < 16; ++frame) {
                REQUIRE(threads.Tick(plain) && threads.Tick(grass));
                const uint64 started = grass.Stats().startedJobs;
                CHECK(started - before <= 2);
                before = started;
                for (const GrassShown& item : plain.Shown()) {
                    CHECK(grass.ShowsAt(item.location));
                }
            }

            CHECK(plain.Shown().Size() == 5);
            CHECK(Is(holds[0], State::Ready));
            CHECK(holds[1].IsValid() == (held.Size() == 2) && holds[1].IsSettled());
        }
    }
}

// 카메라가 늘 새 자리로 가서 쉬지 않아도 쥔 자리는 끝난다.
TEST(Terrain_GrassHoldIsNotStarvedByAMovingCamera) {
    const LongBases row;
    GrassRig grass;
    REQUIRE(grass.Start(row.bases));
    REQUIRE(grass.LookFrom(OverColumn(0.0)));
    REQUIRE(grass.Tick());
    const TerrainGrassHold hold = Hold(grass, OverColumn(20.0));
    int32 frames = 0;
    while (!hold.IsSettled() && frames < 12) {
        ++frames;
        REQUIRE(grass.LookFrom(OverColumn(frames)));
        REQUIRE(grass.Tick());
        CHECK(grass.rig.fixture.Subsystem()->WantsEditorFrame());
    }

    // 끝 거리 안이 셋이다.
    CHECK(Is(hold, State::Ready) && frames <= 5);
}

// 쥔 동안에는 지우지 않는다. 겹친 핸들은 마지막 것을 놓은 때부터 센다. 살피는 간격이 길어도 같다.
TEST(Terrain_GrassHoldKeepsUntilReleased) {
    for (const bool isSparse : {false, true}) {
        GrassRig grass;
        REQUIRE(grass.Start(RowBases));
        REQUIRE(!isSparse || grass.Console("terrain.grass.tick_interval 10"));
        REQUIRE(grass.LookFrom(FarView));
        TerrainGrassHold first = Hold(grass, NearView);
        TerrainGrassHold second = Hold(grass, NearView);
        CHECK(grass.TicksUntilSettled(first) == 3 && second.IsSettled());
        REQUIRE(grass.Tick(KeepFrames + 50));
        CHECK(grass.Shown().Size() == 3 && grass.Stats().expiredSections == 0);

        first.Reset();
        CHECK(!first.IsValid() && Is(first, State::Empty) && first.IsSettled());
        REQUIRE(grass.Tick(KeepFrames + 50));
        CHECK(grass.Shown().Size() == 3 && Is(second, State::Ready));

        second.Reset();
        REQUIRE(grass.Tick(KeepFrames - 5));
        CHECK(grass.Shown().Size() == 3 && grass.Stats().expiredSections == 0);
        // 한 번 살필 때 하나씩 지운다.
        REQUIRE(grass.Tick(isSparse ? 50 : 10));
        CHECK(grass.Shown().IsEmpty() && grass.Stats().expiredSections == 3);
    }
}

// 놓으면 프레임에 하나 더 쓰던 몫이 없어지고, 심은 것의 메모리도 돌아온다. 되풀이해도 쌓이지
// 않는다.
TEST(Terrain_GrassHoldGivesBackItsBudgetAndMemory) {
    const LongBases row;
    GrassRig grass;
    REQUIRE(grass.Start(row.bases));
    REQUIRE(grass.LookFrom(FarView));
    World& world = grass.rig.GetWorld();
    // 심은 것이 쓰는 메모리 전체다.
    const auto live = [&]() noexcept {
        CHECK(TerrainTestCollect(world));
        return TerrainAllocatorStats().liveBytes + grass.rig.fixture.allocator.Stats().liveBytes;
    };
    uint64 settled = 0;
    for (int32 round = 0; round < 4; ++round) {
        TerrainGrassHold hold = Hold(grass, OverColumn(4.0));
        CHECK(grass.TicksUntilSettled(hold) < 16 && Is(hold, State::Ready));
        REQUIRE(grass.Tick(4));
        const usize planted = grass.Shown().Size();
        CHECK(planted > 0);
        const uint64 held = live();

        hold.Reset();
        REQUIRE(grass.Tick(KeepFrames + 20));
        CHECK(grass.Shown().IsEmpty() && grass.Stats().sections == 0);
        CHECK(grass.Stats().expiredSections == (round + 1) * planted);
        CHECK(live() < held);
        // 첫 두 번은 시스템의 목록이 자란다. 그 뒤로는 놓을 때마다 같은 크기로 돌아온다.
        const uint64 after = TerrainAllocatorStats().liveBytes;
        CHECK(round < 2 || after == settled);
        settled = after;
    }

    // 카메라 앞에 빈 곳이 있어도 프레임에 하나만 시작한다.
    TerrainGrassHold hold = Hold(grass, OverColumn(20.0));
    REQUIRE(grass.LookFrom(OverColumn(4.0)));
    uint64 before = grass.Stats().startedJobs;
    REQUIRE(grass.Tick());
    CHECK(grass.Stats().startedJobs == before + 2);
    hold.Reset();
    for (int32 frame = 0; frame < 3; ++frame) {
        before = grass.Stats().startedJobs;
        REQUIRE(grass.Tick());
        CHECK(grass.Stats().startedJobs == before + 1);
    }
}

// 매 프레임 움직이는 제외 상자가 닿아도 한 번 놓은 구역은 보이므로 끝난다. 작업을 한 번에 하나만
// 돌려도, 상자가 닿는 가까운 구역이 먼 빈 구역의 차례를 빼앗지 않는다.
TEST(Terrain_GrassHoldSettlesUnderAMovingBox) {
    for (const BoxCase& run : BoxCases) {
        GrassWorkers threads;
        GrassRig grass(run.isThreaded ? &threads.workers : nullptr);
        REQUIRE(grass.Start(RowBases) && grass.Console(run.asyncTasks));
        REQUIRE(grass.LookFrom(FarView));
        auto owner = grass.rig.GetWorld().SpawnActor<rocks::Actor>();
        REQUIRE(owner);
        const TerrainGrassHold hold = Hold(grass, NearView);
        for (int32 frame = 0; frame < 12; ++frame) {
            REQUIRE(MoveBox(grass, owner.Value(), frame));
            REQUIRE(threads.Tick(grass));
            // 상자가 닿는 구역은 늘 다시 놓는 중이지만 앞의 것이 보인다.
            CHECK(frame < 6 || hold.IsSettled());
        }

        CHECK(Is(hold, State::Ready));
        // 빈 구역이 없어지면 상자도 뒤따라간다.
        CHECK(grass.Stats().startedJobs > 6);
    }
}

// 구역을 다시 나눈 grass는 매 프레임 움직이는 제외 상자가 닿아도 바뀐다.
TEST(Terrain_GrassSwapsUnderAMovingBox) {
    for (const BoxCase& run : BoxCases) {
        GrassWorkers threads;
        GrassRig grass(run.isThreaded ? &threads.workers : nullptr);
        REQUIRE(grass.Start(OneBase) && grass.Console(run.asyncTasks));
        REQUIRE(grass.LookFrom(NearView));
        REQUIRE(threads.Tick(grass) && threads.Tick(grass));
        const Array<GrassShown> before = grass.Shown();
        REQUIRE(before.Size() == 1);
        auto owner = grass.rig.GetWorld().SpawnActor<rocks::Actor>();
        REQUIRE(owner);
        // 한 변 35자리를 2 × 2 구역으로 나눈다.
        REQUIRE(grass.Console("terrain.grass.max_instances_per_component 1024"));
        REQUIRE(grass.Console("terrain.grass.density_scale 6"));
        for (int32 frame = 0; frame < 24; ++frame) {
            REQUIRE(MoveBox(grass, owner.Value(), frame));
            REQUIRE(threads.Tick(grass));
        }

        const Array<GrassShown> after = grass.Shown();
        REQUIRE(after.Size() == 4);
        for (const GrassShown& item : after) {
            CHECK(item.visible && item.component != before[0].component);
        }
    }
}

// 쥔 자리에만 필요한 구역은 카메라 앞의 교체를 늦추지 않는다. 교체가 끝나야 쥔 자리도 끝난다.
TEST(Terrain_GrassHoldDoesNotDelayTheSwap) {
    int32 frames[2] = {};
    for (const bool isHeld : {false, true}) {
        GrassRig grass;
        REQUIRE(grass.Start(OneBase));
        // 카메라는 2 × 2 가운데 한 구역만, 쥔 자리는 맞은편 구역만 필요하다.
        REQUIRE(grass.SetType(MeadowId, GrassDensity, 100.0f));
        REQUIRE(grass.LookFrom(Vec3d(100.0, 100.0, 0.0)));
        REQUIRE(grass.Tick(2));
        const Array<GrassShown> before = grass.Shown();
        REQUIRE(before.Size() == 1 && before[0].visible);
        TerrainGrassHold hold = isHeld ? Hold(grass, Vec3d(600.0, 600.0, 0.0)) : TerrainGrassHold();
        REQUIRE(grass.TicksUntilSettled(hold) <= 1);

        REQUIRE(grass.Console("terrain.grass.max_instances_per_component 1024"));
        REQUIRE(grass.Console("terrain.grass.density_scale 6"));
        int32& count = frames[isHeld ? 1 : 0];
        bool isSwapped = false;
        while (!isSwapped && count < 16) {
            REQUIRE(grass.Tick());
            ++count;
            isSwapped = true;
            for (const GrassShown& item : grass.Shown()) {
                isSwapped = isSwapped && item.component != before[0].component;
            }
        }

        CHECK(isSwapped);
        CHECK(grass.TicksUntilSettled(hold) <= 2);
        CHECK(!isHeld || Is(hold, State::Ready));
        CHECK(grass.Shown().Size() == (isHeld ? 2u : 1u));
        CHECK(grass.VisibleInstances() == (isHeld ? 2 : 1) * 17 * 17);
    }

    CHECK(frames[0] == frames[1] && frames[0] > 0);
}

// 읽지 못한 종류는 기다리지 않고 알린다. 고치면 오류가 없어지고 심는다.
TEST(Terrain_GrassHoldReportsAMissingType) {
    GrassRig grass;
    REQUIRE(grass.Start(OneBase));
    REQUIRE(grass.LookFrom(FarView));
    REQUIRE(grass.SetTypes(grass.components[0], CloverId));
    const TerrainGrassHold hold = Hold(grass, NearView);
    REQUIRE(grass.Tick());
    CHECK(Is(hold, State::Ready, ErrorCode::DependencyFailed) && hold.IsSettled());

    REQUIRE(grass.SetType(CloverId, GrassDensity, GrassCull));
    REQUIRE(grass.Tick());
    CHECK(Is(hold, State::Loading));
    CHECK(grass.TicksUntilSettled(hold) <= 2);
    CHECK(Is(hold, State::Ready) && grass.VisibleInstances() == GrassInstances);
}

// 놓다가 메모리가 모자라면 기다리지 않고 알린다. 다음 Tick에 다시 놓고, 되면 오류가 없어진다.
TEST(Terrain_GrassHoldReportsAFailedPlacement) {
    int32 failures = 0;
    bool isPast = false;
    for (uint64 attempt = 1; !isPast && attempt < 2000; ++attempt) {
        GrassRig grass;
        REQUIRE(grass.Start(OneBase));
        REQUIRE(grass.LookFrom(FarView));
        const TerrainGrassHold hold = Hold(grass, NearView);
        REQUIRE(grass.Tick());
        NFailAllocator& gate = grass.rig.fixture.worldGate;
        gate.FailOnAttempt(attempt);
        (void)grass.Tick();
        isPast = gate.Attempts() < attempt;
        gate.DisableFailure();
        if (hold.Error() != ErrorCode::None) {
            ++failures;
            CHECK(hold.Error() == ErrorCode::OutOfMemory && hold.IsSettled());
        }

        REQUIRE(grass.Tick(4));
        CHECK(Is(hold, State::Ready) && grass.VisibleInstances() == GrassInstances);
    }

    CHECK(isPast && failures > 0);
}

// 놓지 못한 채 떠났던 자리를 다시 쥐면 옛 실패가 아니라 지금의 답이다. 그린 카메라가 없어 그동안
// 살피지 않은 자리도 같다.
TEST(Terrain_GrassHoldForgetsAnOldFailure) {
    int32 abandoned = 0;
    bool isPast = false;
    for (uint64 attempt = 1; !isPast && attempt < 2000; ++attempt) {
        GrassRig grass;
        REQUIRE(grass.Start(OneBase));
        TerrainGrassHold hold = Hold(grass, NearView);
        REQUIRE(grass.Tick());
        NFailAllocator& gate = grass.rig.fixture.worldGate;
        gate.FailOnAttempt(attempt);
        (void)grass.Tick();
        isPast = gate.Attempts() < attempt;
        // 실패한 구역은 바로 다시 시작했다. 놓은 뒤에 그 결과도 넣지 못한다.
        hold.Reset();
        gate.FailOnAttempt(attempt);
        (void)grass.Tick();
        gate.DisableFailure();
        REQUIRE(grass.Tick(2));
        const bool isEmpty = grass.Shown().IsEmpty();
        abandoned += isEmpty ? 1 : 0;

        hold = Hold(grass, NearView);
        REQUIRE(grass.Tick());
        CHECK(Is(hold, isEmpty ? State::Loading : State::Ready));
        REQUIRE(grass.Tick(4));
        CHECK(Is(hold, State::Ready) && grass.VisibleInstances() == GrassInstances);
    }

    CHECK(isPast && abandoned > 0);
}

// 저장된 종류를 읽는 동안에는 거리를 모르므로 멀리 쥔 자리도 기다린다.
TEST(Terrain_GrassHoldWaitsForTheTypeAsset) {
    // 안에 grass 종류가 없는 package다.
    constexpr uint64 EmptyPackage = 0x7b21;
    const WorldSubsystemType loaderType = ComponentAssetLoader::Type();
    GrassRig grass(nullptr, WorldKind::Editor, &loaderType);
    REQUIRE(grass.Start(OneBase));
    asset_test::ManagerRig manager(grass.env);
    manager.scene.Add(EmptyPackage);
    REQUIRE(manager.Cook());
    REQUIRE(manager.Start());
    // World가 관리자보다 먼저 닫혀야 한다.
    ROCKS_ON_SCOPE_EXIT {
        CHECK(grass.rig.GetWorld().Shutdown().IsOk());
    };
    auto* loader = grass.rig.GetWorld().GetSubsystem<ComponentAssetLoader>();
    REQUIRE(loader != nullptr);
    REQUIRE(loader->BindManager(*manager.manager));
    REQUIRE(grass.LookFrom(FarView));
    REQUIRE(grass.SetTypes(grass.components[0], asset_test::FixedId(EmptyPackage)));
    const TerrainGrassHold near = Hold(grass, NearView);
    const TerrainGrassHold away = Hold(grass, Vec3d(50000.0, 0.0, 0.0));
    manager.io.hold = true;
    for (int32 frame = 0; frame < 4; ++frame) {
        REQUIRE(grass.Tick());
        REQUIRE(manager.Pump());
        CHECK(Is(near, State::Loading) && Is(away, State::Loading));
    }

    manager.io.hold = false;
    REQUIRE(manager.Settle());
    REQUIRE(grass.Tick());
    CHECK(Is(near, State::Ready, ErrorCode::DependencyFailed) && away.IsSettled());

    // 닫힌 채 바뀌었다고 하면 저장된 것을 다시 읽는다. 읽는 동안은 앞의 실패가 아니라 기다림이다.
    const AssetId id = asset_test::FixedId(EmptyPackage);
    grass.Grass().TypesChanged(Span<const AssetId>(&id, 1));
    REQUIRE(grass.Tick());
    CHECK(Is(near, State::Loading) && Is(away, State::Loading));
    REQUIRE(manager.Settle());
    REQUIRE(grass.Tick());
    CHECK(Is(near, State::Ready, ErrorCode::DependencyFailed) && away.IsSettled());
}

// 풀이 없는 자리와 끈 grass는 바로 Ready다. 모두 지우고 다시 만들면 다시 기다린다.
TEST(Terrain_GrassHoldWithNothingToPlant) {
    GrassRig grass;
    REQUIRE(grass.Start(RowBases));
    REQUIRE(grass.LookFrom(FarView));
    const TerrainGrassHold away = Hold(grass, Vec3d(50000.0, 0.0, 0.0));
    const TerrainGrassHold near = Hold(grass, NearView);
    REQUIRE(grass.Tick());
    CHECK(Is(away, State::Ready) && Is(near, State::Loading));
    CHECK(grass.TicksUntilSettled(near) == 2);

    grass.Grass().Flush();
    REQUIRE(grass.Tick());
    CHECK(Is(near, State::Loading) && Is(away, State::Ready));
    CHECK(grass.TicksUntilSettled(near) == 2);

    REQUIRE(grass.Console("terrain.grass.enable false"));
    REQUIRE(grass.Tick());
    CHECK(Is(near, State::Ready) && grass.Shown().IsEmpty());
    REQUIRE(grass.Console("terrain.grass.enable true"));
    REQUIRE(grass.Tick());
    CHECK(Is(near, State::Loading));
    CHECK(grass.TicksUntilSettled(near) == 2);
}

// 쥔 자리는 world에 있다. 돌리고 늘인 지형에서도 맞고, 지형이 움직이면 새로 가까워진 구역을 심는다.
TEST(Terrain_GrassHoldFollowsTheTerrainFrame) {
    GrassRig grass;
    const double quarter = 0.70710678118654752;
    grass.place.root = Transform(Quatd(0.0, 0.0, quarter, quarter), Vec3d(5000.0, -3000.0, 200.0),
                                 Vec3d(GrassScale * 2.0, GrassScale, GrassScale));
    REQUIRE(grass.Start(RowBases));
    REQUIRE(grass.LookFrom(FarView * 5.0));
    // 정점 좌표로 첫 component의 가운데다. component는 X로 1400 cm다.
    const Vec3d middle = grass.place.root.TransformPoint(Vec3d(3.5, 3.5, 0.0));
    const TerrainGrassHold hold = Hold(grass, middle);
    CHECK(grass.TicksUntilSettled(hold) == 3);
    CHECK(Is(hold, State::Ready) && grass.Shown().Size() == 2);

    // 세 component만큼 반대로 옮기면 마지막 component가 쥔 자리에 온다.
    const Vec3d last = grass.place.root.TransformPoint(Vec3d(3.5 + 3.0 * SendQuads, 3.5, 0.0));
    REQUIRE(grass.EditRoot([&](SceneComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Movable);
        return value.SetRelativeLocation(grass.place.root.translation + (middle - last));
    }));
    REQUIRE(grass.Tick());
    CHECK(Is(hold, State::Loading));
    CHECK(grass.TicksUntilSettled(hold) < 8 && Is(hold, State::Ready));
}

// 한 번도 그리지 않은 World에서도 심는다. 지우는 것은 그린 카메라가 생긴 뒤다.
TEST(Terrain_GrassHoldPlantsBeforeTheFirstView) {
    GrassRig grass;
    REQUIRE(grass.Start(RowBases));
    TerrainGrassHold hold = Hold(grass, NearView);
    CHECK(Is(hold, State::Loading));
    CHECK(grass.TicksUntilSettled(hold) == 3);
    REQUIRE(grass.Tick(2));
    CHECK(Is(hold, State::Ready) && grass.VisibleInstances() == 3 * GrassInstances);
    // 다른 자리를 쥐고 있어도 지우지 않는다.
    const TerrainGrassHold away = Hold(grass, Vec3d(50000.0, 0.0, 0.0));
    hold.Reset();
    REQUIRE(grass.Tick(KeepFrames + 10));
    CHECK(grass.Shown().Size() == 3 && grass.Stats().expiredSections == 0);
}

// 화면에 그리지 않는 World에서는 Tick 전에도 기다리지 않는다. 연결이 붙으면 이어서 심는다.
TEST(Terrain_GrassHoldWithoutARenderer) {
    GrassRig grass;
    REQUIRE(grass.Start(RowBases));
    grass.rig.scene.Disconnect();
    const TerrainGrassHold hold = Hold(grass, NearView);
    CHECK(Is(hold, State::NoRenderer) && hold.IsValid() && hold.IsSettled());
    REQUIRE(grass.Tick(2));
    CHECK(Is(hold, State::NoRenderer) && grass.Stats().startedJobs == 0);

    grass.rig.scene.Connect();
    REQUIRE(grass.Tick());
    CHECK(Is(hold, State::Loading));
    CHECK(grass.TicksUntilSettled(hold) == 2 && Is(hold, State::Ready));
    grass.rig.scene.Disconnect();
    REQUIRE(grass.Tick());
    // 놓은 것은 그대로 둔다.
    CHECK(Is(hold, State::NoRenderer) && grass.Shown().Size() == 2);
}

// 쉬는 편집 World도 쥐면 프레임을 이어 가서 끝내고 다시 쉰다.
TEST(Terrain_GrassHoldFinishesInAnIdleEditorWorld) {
    GrassRig grass;
    REQUIRE(grass.Start(RowBases));
    World& world = grass.rig.GetWorld();
    const auto rest = [&]() noexcept {
        int32 frames = 0;
        while (world.HasPendingFrameUpdates() && frames < 32) {
            CHECK(world.UpdateEditorFrame(SendStep));
            ++frames;
        }

        return frames;
    };
    REQUIRE(grass.LookFrom(FarView));
    REQUIRE(world.UpdateEditorFrame(SendStep));
    CHECK(rest() < 32);
    const TerrainGrassHold hold = Hold(grass, NearView);
    CHECK(world.HasPendingFrameUpdates());
    CHECK(rest() < 32);
    CHECK(Is(hold, State::Ready) && grass.Shown().Size() == 3);
}

// 핸들은 이동만 되고, 어느 순서로 놓아도 다른 핸들은 그대로다. World가 먼저 끝나면 비어 있다.
TEST(Terrain_GrassHoldHandles) {
    TerrainGrassHold empty;
    CHECK(!empty.IsValid() && Is(empty, State::Empty) && empty.IsSettled());
    empty.Reset();
    TerrainGrassSystem unattached;
    CHECK(unattached.HoldAround(NearView).Error() == ErrorCode::NotReady);

    GrassWorkers threads;
    TerrainGrassHold outliving;
    {
        GrassRig grass(&threads.workers);
        REQUIRE(grass.Start(RowBases));
        REQUIRE(grass.LookFrom(FarView));
        const double huge = NumericLimits<double>::Max() * 2.0;
        CHECK(grass.Grass().HoldAround(Vec3d(huge, 0.0, 0.0)).Error() ==
              ErrorCode::InvalidArgument);

        TerrainGrassHold first = Hold(grass, NearView);
        TerrainGrassHold second = Hold(grass, Vec3d(50000.0, 0.0, 0.0));
        TerrainGrassHold third = Hold(grass, NearView);
        REQUIRE(threads.Tick(grass));
        CHECK(first.State() == State::Loading && second.State() == State::Ready);

        // 앞의 것을 지워도 뒤의 번호가 밀리지 않는다.
        first.Reset();
        CHECK(second.State() == State::Ready && third.State() == State::Loading);
        TerrainGrassHold moved(Move(third));
        CHECK(!third.IsValid() && moved.State() == State::Loading);
        TerrainGrassHold& same = moved;
        moved = Move(same);
        CHECK(moved.State() == State::Loading);
        // 쥔 핸들에 덮어쓰면 쥐고 있던 것을 놓는다.
        moved = Move(second);
        CHECK(moved.State() == State::Ready && !second.IsValid());
        REQUIRE(grass.Tick(KeepFrames + 10));
        CHECK(grass.Shown().IsEmpty());

        // 작업이 도는 동안 World가 끝난다.
        outliving = Hold(grass, NearView);
        REQUIRE(grass.Tick());
        CHECK(outliving.State() == State::Loading);
    }

    CHECK(Is(outliving, State::Empty) && outliving.IsSettled());
    outliving.Reset();
}

} // namespace rocks::test::terrain_grass_hold_tests_file
