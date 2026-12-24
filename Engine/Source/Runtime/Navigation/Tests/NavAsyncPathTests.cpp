// 비동기 경로 찾기 시험이다(Docs/Design/Navigation 6.5절 NV6c): 다음 Tick 요청 차례 전달과 동기
// 결과 같음, 잘못된 인자, filter 사본, abort(넘기기 전·진행 중·delegate 안), delegate 안 새 요청,
// scheduler 작업 중단(끝낸 질의만 전달·나머지 되돌림·첫 질의는 늘 끝남), navmesh를 바꾸는
// Rebuild·EndPlay의 멈춤과 기다림, 진행 중 동기 질의, 이른 return Tick, 넘기기 실패의 게임 스레드
// 대체, agent별 navmesh, navmesh 없음, 자리 키우기 뒤 비동기 문맥(NavMesh 수준).
#include "../Private/NavDebugConfig.h"
#include "../Private/NavMeshAsyncQuery.h"
#include "NavTestGeometry.h"
#include "NavTileJobGate.h"

#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavAgentConfig.generated.h>
#include <Navigation/NavAreaDefinition.generated.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavMeshBuilder.h>
#include <Navigation/NavTileJobTestHooks.h>
#include <Navigation/NavigationModule.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Platform/PlatformMath.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Navigation/NavQueryFilter.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <string.h>

namespace rocks::test::nav_async_path_tests_file {

using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;
using nav_test_geometry::BuildDefault;
using nav_test_geometry::PathQuery;
using nav_tile_job_gate::QueryGate;
using nav_tile_job_gate::QueryHooksScope;
using nav_tile_job_gate::TileWorkers;

namespace {

// 장면: 양쪽 바닥(윗면 z = 0)과 넓은 다리다(NavPathWatchTests와 같은 배치).
constexpr double FloorHalfX = 450.0;      // cm
constexpr double FloorHalfY = 500.0;      // cm
constexpr double FloorCenterX = 600.0;    // cm
constexpr double SlabHalfZ = 10.0;        // cm
constexpr double BridgeHalfX = 200.0;     // cm
constexpr double WideBridge = 150.0;      // cm
constexpr double PathEndX = 800.0;        // cm
const Vec3d VolumeScale(15.0, 10.0, 3.0); // 기본 반 크기 100 → 1500 × 1000 × 300
constexpr double TickSeconds = 1.0 / 60.0;
// worker 하나다(작업 하나가 질의를 차례로 돈다).
constexpr uint32 OneWorker = 1;
// 모든 다각형 flag를 빼는 filter 값이다(시작점 투영이 실패한다).
constexpr uint16 AllFlags = 0xffff;
// 경로 길이 비교 허용치다(cm — 같은 navmesh·같은 질의라 같아야 한다).
constexpr double LengthTolerance = 1.0e-6;
// 작업이 gate에 서기 전에 막힘 없이 끝내는 질의 수다(게임 스레드 동기 질의와 겹친다).
constexpr uint32 OverlapQueries = 8;

constexpr const char* DynamicLayer = R"({ "Navigation": { "runtimeGeneration": "Dynamic" } })";

// 작은·큰 agent 둘이다(agent별 navmesh 시험).
constexpr const char* TwoAgentsLayer = R"({
  "Navigation": {
    "runtimeGeneration": "Dynamic",
    "supportedAgents": [
      { "name": "Small", "agent": { "radius": 20, "height": 100 } },
      { "name": "Large", "agent": { "radius": 60, "height": 200 } }
    ]
  }
})";

bool AsyncLogContains(StringView text, const char* needle) noexcept {
    const usize needleBytes = strlen(needle);
    for (usize start = 0; start + needleBytes <= text.ByteCount(); ++start) {
        if (memcmp(text.Data() + start, needle, needleBytes) == 0) {
            return true;
        }
    }

    return false;
}

// 넘기기 실패 대체 기록을 센다(Warning은 world마다 한 번, 그 뒤는 Debug).
class FallbackLogCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning &&
            AsyncLogContains(event.message, "could not be handed to a worker")) {
            ++warnings;
        } else if (event.level == LogLevel::Debug &&
                   AsyncLogContains(event.message, "ran on the game thread")) {
            ++debugs;
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;
    uint32 debugs = 0;
};

class NavAsyncTestActor final : public Actor {
    ROCKS_NATIVE_TYPE(NavAsyncTestActor, Actor, 0x6e61766173796e63ull, 0x51c7e2a90b3d4f18ull)

public:
    explicit NavAsyncTestActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// navigation subsystem을 가진 Game World다(layer는 설정 층, scheduler가 있으면 World scheduler —
// fixture보다 오래 산다).
struct AsyncFixture {
    explicit AsyncFixture(WorkerScheduler* scheduler = nullptr,
                          const char* layer = DynamicLayer) noexcept
        : types(allocator), modules(types, allocator) {
        if (RegisterWorldTypes(modules).IsOk() && RegisterNavigationTypes(modules).IsOk()) {
            auto token = RegisterNativeClass<NavAsyncTestActor>(types);
            registered = token.IsOk();
            if (token) {
                actorToken = token.Value();
            }
        }

        rocks::config::ConfigContext& context = settings.Context();
        registered = registered && RegisterWorldTypes(settings.registration).IsOk() &&
                     RegisterNavigationTypes(settings.registration).IsOk() &&
                     context.RegisterSettings<NavigationSettings>().IsOk() &&
                     navigation::RegisterNavDebugConfig(context).IsOk() &&
                     context
                         .AddLayerText(rocks::config::ConfigLayer::Engine, "Engine.json5", "Engine",
                                       "<engine>", StringView(layer))
                         .IsOk() &&
                     context.Sync().IsOk();
        subsystemTypes[0] = NavigationWorldSubsystem::Type();
        WorldDesc desc;
        desc.name = "NavAsyncPath";
        desc.context = {0x4e415641ull, 1};
        desc.timeStep = {TickSeconds, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes);
        desc.settings = &context;
        desc.objects.names = &settings.names;
        desc.gcScheduler = scheduler;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~AsyncFixture() {
        world.Reset();
        if (registered) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    // 바닥·다리(withBounds면 경계도)를 놓고 BeginPlay한다.
    bool Start(bool withBounds = true) noexcept {
        if (!registered || !world || !world->Initialize()) {
            return false;
        }

        const Vec3d floorHalf(FloorHalfX, FloorHalfY, SlabHalfZ);
        return !AddBox(Vec3d(-FloorCenterX, 0.0, -SlabHalfZ), floorHalf).IsNull() &&
               !AddBox(Vec3d(FloorCenterX, 0.0, -SlabHalfZ), floorHalf).IsNull() &&
               !AddBox(Vec3d(0.0, 0.0, -SlabHalfZ), Vec3d(BridgeHalfX, WideBridge, SlabHalfZ))
                    .IsNull() &&
               (!withBounds || world
                                   ->SpawnActor<NavMeshBoundsVolume>(SpawnParams::At(
                                       Transform(Quatd::Identity(), Vec3d::Zero(), VolumeScale)))
                                   .IsOk()) &&
               world->BeginPlay().IsOk();
    }

    NavigationWorldSubsystem& Navigation() noexcept {
        return *world->GetSubsystem<NavigationWorldSubsystem>();
    }

    ObjectHandle AddBox(const Vec3d& location, const Vec3d& half) noexcept {
        auto actor = world->SpawnActor<NavAsyncTestActor>();
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<BoxComponent>(actor.Value());
        if (!added) {
            return {};
        }

        auto placed = world->With<BoxComponent>(added.Value(), [&](BoxComponent& box) noexcept {
            return box.SetBoxExtent(half).IsOk() && box.SetRelativeLocation(location).IsOk();
        });
        return placed && placed.Value() ? added.Value() : ObjectHandle{};
    }

    bool Tick() noexcept {
        return world->Tick(TickSeconds).IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken{};
    bool registered = false;
    rocks::test::config::ConfigFixture settings;
    WorldSubsystemType subsystemTypes[1];
    UniquePtr<World> world;
};

NavPathQuery AcrossQuery() noexcept {
    return PathQuery({-PathEndX, 0.0, 0.0}, {PathEndX, 0.0, 0.0});
}

// 받은 결과다(길이·점 수·결과 값·agent).
struct AsyncEntry {
    NavPathRequestId id = InvalidNavPathRequestId;
    NavQueryResult result = NavQueryResult::Invalid;
    usize points = 0;
    double length = 0.0;
    uint32 agent = 0;
};

// 결과를 모으고, 정한 때에 delegate 안 접점을 부른다.
class AsyncRecorder {
public:
    explicit AsyncRecorder(Allocator& allocator) noexcept : entries(allocator) {
    }

    NavPathRequestDelegate Callback() noexcept {
        return NavPathRequestDelegate::CreateRaw(this, &AsyncRecorder::OnDone);
    }

    void OnDone(NavPathRequestId id, NavPathResult& result) noexcept {
        AsyncEntry entry;
        entry.id = id;
        entry.result = result.result;
        entry.points = result.path.points.Size();
        entry.length = result.path.Length();
        entry.agent = result.path.agentIndex;
        (void)entries.TryPushBack(entry);
        if (navigation == nullptr) {
            return;
        }

        // 첫 전달 안에서 다른 요청을 버리고 새 요청을 넣는다.
        if (abortInside != InvalidNavPathRequestId) {
            abortedInside = navigation->AbortFindPathAsync(abortInside);
            abortInside = InvalidNavPathRequestId;
        }

        if (requestInside) {
            requestInside = false;
            requestedInside = navigation->FindPathAsync(AcrossQuery(), Callback());
        }
    }

    Array<AsyncEntry> entries;
    NavigationSystem* navigation = nullptr;
    NavPathRequestId abortInside = InvalidNavPathRequestId;
    bool abortedInside = false;
    bool requestInside = false;
    NavPathRequestId requestedInside = InvalidNavPathRequestId;
};

} // namespace

TEST(NavAsyncPath_DeliversNextTickInOrder) {
    AsyncFixture fixture;
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    AsyncRecorder recorder(fixture.allocator);
    const NavPathResult expected = navigation.FindPath(AcrossQuery());
    REQUIRE(expected.result == NavQueryResult::Success);

    // 잘못된 인자와 모든 flag를 빼는 filter(요청 뒤 원본을 바꿔도 사본을 쓴다)다.
    NavPathQuery invalid = AcrossQuery();
    invalid.start.x = platform::PlatformMath::QuietNaN<double>();
    NavQueryFilter excluding(fixture.allocator);
    excluding.excludeFlags = AllFlags;
    NavPathQuery filtered = AcrossQuery();
    filtered.filter = &excluding;
    const NavPathResult excluded = navigation.FindPath(filtered);
    REQUIRE(excluded.result != NavQueryResult::Success);

    const NavPathRequestId first = navigation.FindPathAsync(AcrossQuery(), recorder.Callback());
    const NavPathRequestId second = navigation.FindPathAsync(invalid, recorder.Callback());
    const NavPathRequestId third = navigation.FindPathAsync(filtered, recorder.Callback());
    REQUIRE(first != InvalidNavPathRequestId);
    REQUIRE(second == first + 1u);
    REQUIRE(third == second + 1u);
    excluding.excludeFlags = 0;
    CHECK(navigation.PendingPathRequestCount() == 3u);

    // 요청 뒤 첫 Tick 끝에 돌고 그다음 Tick 처음에 요청 차례로 전달한다.
    REQUIRE(fixture.Tick());
    CHECK(recorder.entries.IsEmpty());
    CHECK(navigation.PendingPathRequestCount() == 3u);
    REQUIRE(fixture.Tick());
    REQUIRE(recorder.entries.Size() == 3u);
    CHECK(recorder.entries[0].id == first);
    CHECK(recorder.entries[0].result == NavQueryResult::Success);
    CHECK(recorder.entries[0].points == expected.path.points.Size());
    CHECK(math::Abs(recorder.entries[0].length - expected.path.Length()) < LengthTolerance);
    CHECK(recorder.entries[1].id == second);
    CHECK(recorder.entries[1].result == NavQueryResult::Invalid);
    CHECK(recorder.entries[2].id == third);
    CHECK(recorder.entries[2].result == excluded.result);
    CHECK(navigation.PendingPathRequestCount() == 0u);
    REQUIRE(fixture.Tick());
    CHECK(recorder.entries.Size() == 3u);
}

TEST(NavAsyncPath_AbortsAndReenters) {
    AsyncFixture fixture;
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    AsyncRecorder recorder(fixture.allocator);
    recorder.navigation = &navigation;

    // 넘기기 전 abort다.
    const NavPathRequestId dropped = navigation.FindPathAsync(AcrossQuery(), recorder.Callback());
    const NavPathRequestId first = navigation.FindPathAsync(AcrossQuery(), recorder.Callback());
    const NavPathRequestId later = navigation.FindPathAsync(AcrossQuery(), recorder.Callback());
    REQUIRE(later != InvalidNavPathRequestId);
    CHECK(navigation.AbortFindPathAsync(dropped));
    CHECK(!navigation.AbortFindPathAsync(dropped));
    CHECK(!navigation.AbortFindPathAsync(later + 1u));
    CHECK(navigation.PendingPathRequestCount() == 2u);

    // first 전달 안에서 끝난(전달 전) later를 버리고 새 요청을 넣는다.
    recorder.abortInside = later;
    recorder.requestInside = true;
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    REQUIRE(recorder.entries.Size() == 1u);
    CHECK(recorder.entries[0].id == first);
    CHECK(recorder.abortedInside);
    REQUIRE(recorder.requestedInside != InvalidNavPathRequestId);
    CHECK(!navigation.AbortFindPathAsync(first));
    CHECK(navigation.PendingPathRequestCount() == 1u);

    // 전달 안의 새 요청은 그 Tick 끝에 돌아 다음 Tick에 전달된다.
    REQUIRE(fixture.Tick());
    REQUIRE(recorder.entries.Size() == 2u);
    CHECK(recorder.entries[1].id == recorder.requestedInside);
    CHECK(recorder.entries[1].result == NavQueryResult::Success);

    // EndPlay는 남은 요청을 전달하지 않는다.
    REQUIRE(navigation.FindPathAsync(AcrossQuery(), recorder.Callback()) !=
            InvalidNavPathRequestId);
    REQUIRE(fixture.world->EndPlay(EndPlayReason::Quit).IsOk());
    CHECK(navigation.PendingPathRequestCount() == 0u);
    CHECK(recorder.entries.Size() == 2u);
}

TEST(NavAsyncPath_StopReturnsUnfinishedQueries) {
    // 작업이 첫 질의 뒤 멈추면 그 하나만 다음 Tick에 전달하고 나머지는 대기열로 돌아가 다음 작업이
    // 돈다(6.5절 ND31 — 기다림 상한은 질의 하나).
    QueryGate gate;
    TileWorkers workers(OneWorker);
    REQUIRE(workers.started);
    QueryHooksScope hooks(gate);
    AsyncFixture fixture(&workers.scheduler);
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    AsyncRecorder recorder(fixture.allocator);
    NavPathRequestId ids[5] = {};
    for (NavPathRequestId& id : ids) {
        id = navigation.FindPathAsync(AcrossQuery(), recorder.Callback());
        REQUIRE(id != InvalidNavPathRequestId);
    }

    // 작업 1: 질의 0은 지나고 질의 1이 gate에 선다.
    gate.Allow(1);
    REQUIRE(fixture.Tick());
    REQUIRE(gate.WaitEntered(2));
    CHECK(recorder.entries.IsEmpty());

    // 중단이 질의 1을 풀고(질의하지 않고 멈춘다) 질의 0만 전달한다. 작업 2는 질의 1·2를 끝내고
    // 질의 3에서 선다.
    gate.Allow(4);
    REQUIRE(fixture.Tick());
    REQUIRE(recorder.entries.Size() == 1u);
    CHECK(recorder.entries[0].id == ids[0]);
    REQUIRE(gate.WaitEntered(3));

    gate.Allow(6);
    REQUIRE(fixture.Tick());
    REQUIRE(recorder.entries.Size() == 3u);
    CHECK(recorder.entries[1].id == ids[1]);
    CHECK(recorder.entries[2].id == ids[2]);
    REQUIRE(gate.WaitEntered(2));

    // 작업 3은 질의 3을 끝내고 질의 4에서 선다. 결과는 동기 경로와 같다.
    REQUIRE(fixture.Tick());
    REQUIRE(recorder.entries.Size() == 4u);
    CHECK(recorder.entries[3].id == ids[3]);
    const NavPathResult expected = navigation.FindPath(AcrossQuery());
    for (const AsyncEntry& entry : recorder.entries) {
        CHECK(entry.result == NavQueryResult::Success);
        CHECK(entry.points == expected.path.points.Size());
    }

    // 작업 4의 첫 질의(질의 4)는 gate에 선다 — 첫 질의는 중단에도 끝나므로 World 정리가 풀어 끝낸
    // 뒤 전달하지 않는다.
    CHECK(navigation.PendingPathRequestCount() == 1u);
}

TEST(NavAsyncPath_MutationsWaitForRunningQuery) {
    // 진행 중 작업이 있으면 Rebuild·EndPlay가 navmesh를 바꾸기 전에 멈추고 기다린다(중단 hook이 본
    // navmesh는 바뀌기 전이다). 서 있던 첫 질의는 옛 navmesh로 끝나 다음 Tick에 전달된다(UE와 같다
    // — 빌드 번호는 옛 것). 진행 중에도 게임 스레드 동기 질의는 결과를 낸다.
    QueryGate gate;
    TileWorkers workers(OneWorker);
    REQUIRE(workers.started);
    QueryHooksScope hooks(gate);
    AsyncFixture fixture(&workers.scheduler);
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    gate.navigation = &navigation;
    AsyncRecorder recorder(fixture.allocator);
    gate.Allow(0);

    const NavPathRequestId held = navigation.FindPathAsync(AcrossQuery(), recorder.Callback());
    REQUIRE(held != InvalidNavPathRequestId);
    REQUIRE(fixture.Tick());
    REQUIRE(gate.WaitEntered(1));
    const NavPathResult sync = navigation.FindPath(AcrossQuery());
    CHECK(sync.result == NavQueryResult::Success);

    // Rebuild: 중단 hook이 옛 빌드 번호를 보고, 서 있던 첫 질의는 끝나 전달을 기다린다.
    const uint64 serial = navigation.AgentNavMesh(0).BuildSerial();
    REQUIRE(navigation.Rebuild());
    CHECK(gate.stops == 1u);
    CHECK(gate.stopSerial == serial);
    CHECK(navigation.AgentNavMesh(0).BuildSerial() != serial);
    CHECK(navigation.PendingPathRequestCount() == 1u);
    CHECK(recorder.entries.IsEmpty());
    REQUIRE(fixture.Tick());
    REQUIRE(recorder.entries.Size() == 1u);
    CHECK(recorder.entries[0].id == held);
    CHECK(recorder.entries[0].result == NavQueryResult::Success);
    CHECK(navigation.PendingPathRequestCount() == 0u);

    // 진행 중 abort: 서 있는 질의를 버리면 끝나도 전달이 없다.
    gate.Allow(0);
    const NavPathRequestId running = navigation.FindPathAsync(AcrossQuery(), recorder.Callback());
    REQUIRE(running != InvalidNavPathRequestId);
    REQUIRE(fixture.Tick());
    REQUIRE(gate.WaitEntered(1));
    CHECK(navigation.AbortFindPathAsync(running));
    CHECK(!navigation.AbortFindPathAsync(running));
    CHECK(navigation.PendingPathRequestCount() == 0u);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(recorder.entries.Size() == 1u);

    // EndPlay: 서 있는 질의를 멈추고 전달하지 않는다.
    gate.Allow(0);
    const uint32 stops = gate.stops;
    REQUIRE(navigation.FindPathAsync(AcrossQuery(), recorder.Callback()) !=
            InvalidNavPathRequestId);
    REQUIRE(fixture.Tick());
    REQUIRE(gate.WaitEntered(1));
    REQUIRE(fixture.world->EndPlay(EndPlayReason::Quit).IsOk());
    CHECK(gate.stops > stops);
    CHECK(navigation.PendingPathRequestCount() == 0u);
    CHECK(recorder.entries.Size() == 1u);
}

TEST(NavAsyncPath_OverlapsGameThreadQueries) {
    // worker가 비동기 문맥으로 도는 동안 게임 스레드 문맥 동기 질의가 겹쳐도 모두 같은 결과다(끝에
    // 선 질의 하나가 앞 질의들이 끝났음을 시간 없이 알린다).
    QueryGate gate;
    TileWorkers workers(OneWorker);
    REQUIRE(workers.started);
    QueryHooksScope hooks(gate);
    AsyncFixture fixture(&workers.scheduler);
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    AsyncRecorder recorder(fixture.allocator);
    const NavPathResult expected = navigation.FindPath(AcrossQuery());
    REQUIRE(expected.result == NavQueryResult::Success);
    gate.Allow(OverlapQueries);
    for (uint32 i = 0; i <= OverlapQueries; ++i) {
        REQUIRE(navigation.FindPathAsync(AcrossQuery(), recorder.Callback()) !=
                InvalidNavPathRequestId);
    }

    REQUIRE(fixture.Tick());
    for (uint32 i = 0; i < OverlapQueries; ++i) {
        const NavPathResult sync = navigation.FindPath(AcrossQuery());
        CHECK(sync.result == NavQueryResult::Success);
        CHECK(sync.path.points.Size() == expected.path.points.Size());
        CHECK(math::Abs(sync.path.Length() - expected.path.Length()) < LengthTolerance);
    }

    REQUIRE(gate.WaitEntered(OverlapQueries + 1u));
    REQUIRE(fixture.Tick());
    REQUIRE(recorder.entries.Size() == OverlapQueries);
    for (const AsyncEntry& entry : recorder.entries) {
        CHECK(entry.result == NavQueryResult::Success);
        CHECK(entry.points == expected.path.points.Size());
        CHECK(math::Abs(entry.length - expected.path.Length()) < LengthTolerance);
    }

    CHECK(navigation.PendingPathRequestCount() == 1u);
}

TEST(NavAsyncPath_AgentsUseOwnNavMesh) {
    // 요청마다 고른 agent navmesh(와 그 비동기 문맥)로 돈다 — 결과가 그 agent의 동기 결과와 같다.
    QueryGate gate;
    TileWorkers workers(OneWorker);
    REQUIRE(workers.started);
    QueryHooksScope hooks(gate);
    AsyncFixture fixture(&workers.scheduler, TwoAgentsLayer);
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    AsyncRecorder recorder(fixture.allocator);
    NavAgentProperties small;
    small.radius = 20.0f;
    small.height = 100.0f;
    NavAgentProperties large;
    large.radius = 60.0f;
    large.height = 200.0f;
    const NavPathResult smallPath = navigation.FindPath(AcrossQuery(), small);
    const NavPathResult largePath = navigation.FindPath(AcrossQuery(), large);
    REQUIRE(smallPath.result == NavQueryResult::Success);
    REQUIRE(largePath.result == NavQueryResult::Success);

    // 두 질의는 지나고 셋째(끝 표지)가 선다.
    gate.Allow(2);
    const NavPathRequestId large0 =
        navigation.FindPathAsync(AcrossQuery(), recorder.Callback(), large);
    const NavPathRequestId small1 =
        navigation.FindPathAsync(AcrossQuery(), recorder.Callback(), small);
    REQUIRE(navigation.FindPathAsync(AcrossQuery(), recorder.Callback(), small) !=
            InvalidNavPathRequestId);
    REQUIRE(fixture.Tick());
    REQUIRE(gate.WaitEntered(3));
    REQUIRE(fixture.Tick());
    REQUIRE(recorder.entries.Size() == 2u);
    CHECK(recorder.entries[0].id == large0);
    CHECK(recorder.entries[0].agent == 1u);
    CHECK(recorder.entries[0].points == largePath.path.points.Size());
    CHECK(math::Abs(recorder.entries[0].length - largePath.path.Length()) < LengthTolerance);
    CHECK(recorder.entries[1].id == small1);
    CHECK(recorder.entries[1].agent == 0u);
    CHECK(recorder.entries[1].points == smallPath.path.points.Size());
    CHECK(math::Abs(recorder.entries[1].length - smallPath.path.Length()) < LengthTolerance);
}

TEST(NavAsyncPath_MissingNavMeshGivesError) {
    // 경계가 없어 navmesh가 비면 worker 작업도 동기와 같은 Error를 전달한다(작업 하나의 첫 질의는
    // 중단에도 끝나므로 다음 Tick 전달이 정해진다).
    TileWorkers workers(OneWorker);
    REQUIRE(workers.started);
    AsyncFixture fixture(&workers.scheduler);
    REQUIRE(fixture.Start(false));
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    AsyncRecorder recorder(fixture.allocator);
    CHECK(navigation.FindPath(AcrossQuery()).result == NavQueryResult::Error);
    REQUIRE(navigation.FindPathAsync(AcrossQuery(), recorder.Callback()) !=
            InvalidNavPathRequestId);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    REQUIRE(recorder.entries.Size() == 1u);
    CHECK(recorder.entries[0].result == NavQueryResult::Error);
}

TEST(NavAsyncPath_SubmitFailureRunsOnGameThread) {
    // 작업을 넘기지 못하면 그 묶음을 게임 스레드에서 돌고 다음 Tick에 전달한다(Warning은 world마다
    // 한 번, 그 뒤는 Debug). 실패가 풀리면 다시 worker로 넘긴다.
    FallbackLogCounter counter;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(counter));
    LogInstallScope installed(logs);
    QueryGate gate;
    TileWorkers workers(OneWorker);
    REQUIRE(workers.started);
    QueryHooksScope hooks(gate);
    AsyncFixture fixture(&workers.scheduler);
    REQUIRE(fixture.Start());
    REQUIRE(fixture.Tick());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    AsyncRecorder recorder(fixture.allocator);
    hooks.Hooks().failSubmit = ErrorCode::OutOfMemory;

    const NavPathRequestId first = navigation.FindPathAsync(AcrossQuery(), recorder.Callback());
    const NavPathRequestId second = navigation.FindPathAsync(AcrossQuery(), recorder.Callback());
    REQUIRE(second == first + 1u);
    REQUIRE(fixture.Tick());
    CHECK(recorder.entries.IsEmpty());
    REQUIRE(fixture.Tick());
    REQUIRE(recorder.entries.Size() == 2u);
    CHECK(recorder.entries[0].id == first);
    CHECK(recorder.entries[1].id == second);
    CHECK(recorder.entries[1].result == NavQueryResult::Success);
    (void)logs.Pump();
    CHECK(counter.warnings == 1u);
    CHECK(counter.debugs == 0u);

    REQUIRE(navigation.FindPathAsync(AcrossQuery(), recorder.Callback()) !=
            InvalidNavPathRequestId);
    REQUIRE(fixture.Tick());
    (void)logs.Pump();
    CHECK(counter.warnings == 1u);
    CHECK(counter.debugs == 1u);
    REQUIRE(fixture.Tick());
    CHECK(recorder.entries.Size() == 3u);

    // 실패가 풀리면 worker가 돈다(작업 하나의 첫 질의는 늘 끝난다).
    hooks.Hooks().failSubmit = ErrorCode::None;
    REQUIRE(navigation.FindPathAsync(AcrossQuery(), recorder.Callback()) !=
            InvalidNavPathRequestId);
    REQUIRE(fixture.Tick());
    REQUIRE(gate.WaitEntered(1));
    REQUIRE(fixture.Tick());
    REQUIRE(recorder.entries.Size() == 4u);
    CHECK(recorder.entries[3].result == NavQueryResult::Success);
    (void)logs.Pump();
    CHECK(counter.warnings == 1u);
    CHECK(counter.debugs == 1u);
}

TEST(NavAsyncPath_EarlyReturnTickSubmits) {
    // commit 실패가 요청한 전체 다시 짓기로 이른 return하는 Tick에도 넘기고 다음 Tick에 전달한다.
    AsyncFixture fixture;
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    AsyncRecorder recorder(fixture.allocator);
    const uint64 builds = navigation.BuildCount();
    navigation::NavTileJobTestHooks hooks;
    hooks.failCommit = ErrorCode::OutOfMemory;
    navigation::SetTileJobHooksForTesting(&hooks);
    REQUIRE(!fixture.AddBox(Vec3d(FloorCenterX, 0.0, 50.0), Vec3d(40.0, 40.0, 50.0)).IsNull());
    REQUIRE(fixture.Tick());
    navigation::SetTileJobHooksForTesting(nullptr);
    const NavPathRequestId id = navigation.FindPathAsync(AcrossQuery(), recorder.Callback());
    REQUIRE(id != InvalidNavPathRequestId);
    REQUIRE(fixture.Tick());
    CHECK(navigation.BuildCount() == builds + 1u);
    CHECK(recorder.entries.IsEmpty());
    REQUIRE(fixture.Tick());
    REQUIRE(recorder.entries.Size() == 1u);
    CHECK(recorder.entries[0].result == NavQueryResult::Success);
}

TEST(NavAsyncPath_ContextSurvivesPoolResize) {
    // 비동기 문맥이 있는 navmesh의 자리를 키워도 두 문맥이 그대로 같은 결과를 낸다(8.6.2절).
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, -1000.0, -900.0, 1000.0, -100.0, 0.0));
    NavMesh navMesh =
        BuildDefault(geometry, Bounds(-1000.0, -1000.0, -100.0, 1000.0, 1000.0, 100.0));
    REQUIRE(navMesh.IsValid());
    const NavPathQuery query = PathQuery({-PathEndX, -500.0, 0.0}, {PathEndX, -500.0, 0.0});
    CHECK(navigation::FindPathAsyncContext(navMesh, query).result == NavQueryResult::Error);
    REQUIRE(navigation::EnsureAsyncQueryContext(navMesh));
    const NavPathResult before = navigation::FindPathAsyncContext(navMesh, query);
    REQUIRE(before.result == NavQueryResult::Success);
    REQUIRE(NavMeshBuilder::ResizeTilePool(navMesh, navMesh.TilePoolSize() * 2u));
    const NavPathResult async = navigation::FindPathAsyncContext(navMesh, query);
    const NavPathResult sync = navMesh.FindPath(query);
    REQUIRE(async.result == NavQueryResult::Success);
    REQUIRE(sync.result == NavQueryResult::Success);
    CHECK(async.path.points.Size() == before.path.points.Size());
    CHECK(async.path.corridor.Size() == sync.path.corridor.Size());
    CHECK(math::Abs(async.path.Length() - sync.path.Length()) < LengthTolerance);

    // 빈 navmesh는 문맥이 필요 없고 Error다.
    NavMesh empty;
    CHECK(navigation::EnsureAsyncQueryContext(empty));
    CHECK(navigation::FindPathAsyncContext(empty, query).result == NavQueryResult::Error);
}

} // namespace rocks::test::nav_async_path_tests_file
