// 경로 관찰 시험이다(Docs/Design/Navigation 6.4절 NV6b): 경로 위 tile 바뀜의 Invalidated와 경로 밖
// 바뀜의 무사건, 다시 찾기(Repathed·RepathFailed)와 시작점 바꾸기, Rebuild 무효화, 이미 죽은 경로,
// 전체 다시 짓기로 이른 return하는 Tick, delegate 안 UnwatchPath·WatchPath, 다시 찾기 상한,
// EndPlay 정리, 거부, 자리 키우기의 자리·salt 보존(NavMesh 수준).
#include "../Private/NavDebugConfig.h"
#include "NavTestGeometry.h"

#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavAgentConfig.generated.h>
#include <Navigation/NavAreaDefinition.generated.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavTileJobTestHooks.h>
#include <Navigation/NavigationModule.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <string.h>

namespace rocks::test::nav_path_watch_tests_file {

using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;
using nav_test_geometry::BuildDefault;
using nav_test_geometry::PathQuery;

namespace {

// 장면: 양쪽 바닥(윗면 z = 0)과 넓은 다리다. 경로와 다리는 y −250 줄(tile 줄 0 — y −988..0)에만
// 있어 통로가 tile 줄 −1을 지나지 않는다.
constexpr double FloorHalfX = 450.0;      // cm
constexpr double FloorHalfY = 500.0;      // cm
constexpr double FloorCenterX = 600.0;    // cm
constexpr double SlabHalfZ = 10.0;        // cm
constexpr double BridgeHalfX = 200.0;     // cm
constexpr double WideBridge = 150.0;      // cm
constexpr double PathEndX = 800.0;        // cm
constexpr double PathY = -250.0;          // cm
const Vec3d VolumeScale(15.0, 10.0, 3.0); // 기본 반 크기 100 → 1500 × 1000 × 300
// 경로 위 장애물(왼쪽 바닥 — 돌아갈 수 있다)과 경로 밖 상자(오른쪽 바닥 tile 줄 −1)다.
const Vec3d ObstacleLocation(-600.0, PathY, 50.0);
const Vec3d ObstacleHalf(60.0, 60.0, 50.0);
// 새 component는 먼저 원점(다리 위)에 등록되어 경로 tile을 더럽히므로 경로 밖 바뀜은 미리 놓은
// 상자를 같은 tile 안에서 옮겨 만든다.
const Vec3d OffPathLocation(600.0, 400.0, 50.0);
const Vec3d OffPathMoved(650.0, 450.0, 50.0);
const Vec3d OffPathHalf(40.0, 40.0, 50.0);
// 다리와 틈을 덮어 길을 막는 상자다(윗면은 오를 수 없는 섬).
const Vec3d BlockLocation(0.0, PathY, 50.0);
const Vec3d BlockHalf(210.0, 200.0, 60.0);
// 왼쪽 바닥 구석 상자다(경로를 막지 않는다).
const Vec3d CornerLocation(-950.0, -420.0, 50.0);
// 다시 찾기 시작점을 옮기는 y다(경로 줄 반대쪽 바닥).
constexpr double MovedStartY = 250.0;
// 없는 agent 번호다.
constexpr uint32 MissingAgent = 5;
constexpr double TickSeconds = 1.0 / 60.0;
// DT_POLYREF64 ref에서 salt(위 16 bit)를 뺀 자리 부분(tile 28 + 다각형 20 bit)이다.
constexpr uint64 PolyRefSlotMask = (uint64{1} << 48) - 1u;

constexpr const char* DynamicLayer = R"({ "Navigation": { "runtimeGeneration": "Dynamic" } })";

// 작은·큰 agent 둘이다(agent 분리 시험).
constexpr const char* TwoAgentsLayer = R"({
  "Navigation": {
    "runtimeGeneration": "Dynamic",
    "supportedAgents": [
      { "name": "Small", "agent": { "radius": 20, "height": 100 } },
      { "name": "Large", "agent": { "radius": 60, "height": 200 } }
    ]
  }
})";

class NavWatchTestActor final : public Actor {
    ROCKS_NATIVE_TYPE(NavWatchTestActor, Actor, 0x6e61767761746368ull, 0x3b8e5a1c7d904f62ull)

public:
    explicit NavWatchTestActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// navigation subsystem을 가진 Dynamic Game World다(layer는 설정 층).
struct WatchFixture {
    explicit WatchFixture(const char* layer = DynamicLayer) noexcept
        : types(allocator), modules(types, allocator) {
        if (RegisterWorldTypes(modules).IsOk() && RegisterNavigationTypes(modules).IsOk()) {
            auto token = RegisterNativeClass<NavWatchTestActor>(types);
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
        desc.name = "NavPathWatch";
        desc.context = {0x4e415657ull, 1};
        desc.timeStep = {TickSeconds, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes);
        desc.settings = &context;
        desc.objects.names = &settings.names;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~WatchFixture() {
        world.Reset();
        if (registered) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    // 바닥·다리·경계를 놓고 BeginPlay한다.
    bool Start() noexcept {
        if (!registered || !world || !world->Initialize()) {
            return false;
        }

        const Vec3d floorHalf(FloorHalfX, FloorHalfY, SlabHalfZ);
        return !AddBox(Vec3d(-FloorCenterX, 0.0, -SlabHalfZ), floorHalf).IsNull() &&
               !AddBox(Vec3d(FloorCenterX, 0.0, -SlabHalfZ), floorHalf).IsNull() &&
               !AddBox(Vec3d(0.0, PathY, -SlabHalfZ), Vec3d(BridgeHalfX, WideBridge, SlabHalfZ))
                    .IsNull() &&
               world
                   ->SpawnActor<NavMeshBoundsVolume>(
                       SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), VolumeScale)))
                   .IsOk() &&
               world->BeginPlay().IsOk();
    }

    NavigationWorldSubsystem& Navigation() noexcept {
        return *world->GetSubsystem<NavigationWorldSubsystem>();
    }

    ObjectHandle AddBox(const Vec3d& location, const Vec3d& half) noexcept {
        auto actor = world->SpawnActor<NavWatchTestActor>();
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

    bool MoveBox(ObjectHandle box, const Vec3d& location) noexcept {
        auto moved = world->With<BoxComponent>(box, [&](BoxComponent& component) noexcept {
            return component.SetRelativeLocation(location).IsOk();
        });
        return moved && moved.Value();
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
    return PathQuery({-PathEndX, PathY, 0.0}, {PathEndX, PathY, 0.0});
}

// 받은 사건이다(결과는 길이·첫 점만 남긴다).
struct WatchEntry {
    NavPathWatchId id = InvalidNavPathWatchId;
    NavPathEvent event = NavPathEvent::Invalidated;
    bool hasResult = false;
    NavQueryResult result = NavQueryResult::Invalid;
    bool partial = false;
    double length = 0.0;
    Vec3d first{};
};

// 사건을 모으고, 정한 때에 delegate 안 접점을 부른다.
class WatchRecorder {
public:
    explicit WatchRecorder(Allocator& allocator) noexcept : entries(allocator) {
    }

    NavPathWatchDelegate Callback() noexcept {
        return NavPathWatchDelegate::CreateRaw(this, &WatchRecorder::OnEvent);
    }

    void OnEvent(NavPathWatchId id, NavPathEvent event, const NavPathResult* result) noexcept {
        WatchEntry entry;
        entry.id = id;
        entry.event = event;
        entry.hasResult = result != nullptr;
        if (result != nullptr) {
            entry.result = result->result;
            entry.partial = result->partial;
            entry.length = result->path.Length();
            entry.first = result->path.points.IsEmpty() ? Vec3d{} : result->path.points[0].location;
        }

        (void)entries.TryPushBack(entry);
        if (event != NavPathEvent::Invalidated || navigation == nullptr) {
            return;
        }

        // 첫 Invalidated에서 다른 관찰을 끝내고 지금 경로를 새로 관찰한다.
        if (unwatchOnInvalidated != InvalidNavPathWatchId) {
            unwatchedInside = navigation->UnwatchPath(unwatchOnInvalidated);
            unwatchOnInvalidated = InvalidNavPathWatchId;
        }

        if (watchOnInvalidated) {
            watchOnInvalidated = false;
            const NavPathResult fresh = navigation->FindPath(AcrossQuery());
            watchedInside = navigation->WatchPath(fresh.path, Callback());
        }
    }

    usize Count(NavPathWatchId id, NavPathEvent event) const noexcept {
        usize count = 0;
        for (const WatchEntry& entry : entries) {
            count += entry.id == id && entry.event == event ? 1u : 0u;
        }

        return count;
    }

    Array<WatchEntry> entries;
    NavigationSystem* navigation = nullptr;
    NavPathWatchId unwatchOnInvalidated = InvalidNavPathWatchId;
    bool unwatchedInside = false;
    bool watchOnInvalidated = false;
    NavPathWatchId watchedInside = InvalidNavPathWatchId;
};

bool Contains(StringView text, const char* needle) noexcept {
    const usize needleBytes = strlen(needle);
    for (usize start = 0; start + needleBytes <= text.ByteCount(); ++start) {
        if (memcmp(text.Data() + start, needle, needleBytes) == 0) {
            return true;
        }
    }

    return false;
}

class RepathLimitCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning && Contains(event.message, "wait for a repath")) {
            ++warnings;
        }

        return Result<void>::Success();
    }

    uint32 warnings = 0;
};

// 시험 접점을 걸고 끝에 푼다.
struct HooksScope {
    explicit HooksScope(const navigation::NavTileJobTestHooks& value) noexcept : hooks(value) {
        navigation::SetTileJobHooksForTesting(&hooks);
    }

    ~HooksScope() {
        navigation::SetTileJobHooksForTesting(nullptr);
    }

    navigation::NavTileJobTestHooks hooks;
};

} // namespace

TEST(NavPathWatch_InvalidatedOnlyOnPathTiles) {
    WatchFixture fixture;
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const ObjectHandle offPath = fixture.AddBox(OffPathLocation, OffPathHalf);
    REQUIRE(!offPath.IsNull());
    REQUIRE(fixture.Tick());
    const NavPathResult found = navigation.FindPath(AcrossQuery());
    REQUIRE(found.result == NavQueryResult::Success);
    CHECK(!found.path.corridor.IsEmpty());
    CHECK(found.path.agentIndex == 0u);
    CHECK(found.path.navMeshBuildSerial == navigation.AgentNavMesh(0).BuildSerial());
    WatchRecorder recorder(fixture.allocator);
    const NavPathWatchId id = navigation.WatchPath(found.path, recorder.Callback());
    REQUIRE(id != InvalidNavPathWatchId);
    CHECK(navigation.WatchedPathCount() == 1u);
    REQUIRE(fixture.Tick());
    CHECK(recorder.entries.IsEmpty());

    // 경로 밖 tile이 바뀌어도 사건이 없다.
    const uint64 version = navigation.AgentNavMesh(0).Version();
    REQUIRE(fixture.MoveBox(offPath, OffPathMoved));
    REQUIRE(fixture.Tick());
    CHECK(navigation.AgentNavMesh(0).Version() > version);
    CHECK(recorder.entries.IsEmpty());

    // 경로 위 tile이 바뀌면 Invalidated이고(결과 없음) 관찰이 끝난다.
    REQUIRE(!fixture.AddBox(ObstacleLocation, ObstacleHalf).IsNull());
    REQUIRE(fixture.Tick());
    REQUIRE(recorder.entries.Size() == 1u);
    CHECK(recorder.entries[0].id == id);
    CHECK(recorder.entries[0].event == NavPathEvent::Invalidated);
    CHECK(!recorder.entries[0].hasResult);
    CHECK(navigation.WatchedPathCount() == 0u);
    CHECK(!navigation.UnwatchPath(id));
}

TEST(NavPathWatch_RepathsAndFails) {
    WatchFixture fixture;
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    NavPathQuery query = AcrossQuery();
    query.allowPartialPaths = false;
    const NavPathResult found = navigation.FindPath(query);
    REQUIRE(found.result == NavQueryResult::Success);
    WatchRecorder recorder(fixture.allocator);
    const NavPathWatchId id = navigation.WatchPath(found.path, recorder.Callback(), &query);
    REQUIRE(id != InvalidNavPathWatchId);

    // 장애물: 같은 Tick에 Invalidated 뒤 Repathed(돌아가는 새 경로)이고 관찰이 이어진다.
    REQUIRE(!fixture.AddBox(ObstacleLocation, ObstacleHalf).IsNull());
    REQUIRE(fixture.Tick());
    REQUIRE(recorder.entries.Size() == 2u);
    CHECK(recorder.entries[0].event == NavPathEvent::Invalidated);
    CHECK(recorder.entries[1].event == NavPathEvent::Repathed);
    CHECK(recorder.entries[1].hasResult);
    CHECK(recorder.entries[1].result == NavQueryResult::Success);
    CHECK(recorder.entries[1].length > found.path.Length());
    CHECK(navigation.WatchedPathCount() == 1u);
    REQUIRE(fixture.Tick());
    CHECK(recorder.entries.Size() == 2u);

    // 부분 경로를 받는 관찰을 더한다(지금 통로는 살아 있어 사건이 없다).
    const NavPathQuery loose = AcrossQuery();
    const NavPathResult again = navigation.FindPath(loose);
    REQUIRE(again.result == NavQueryResult::Success);
    const NavPathWatchId partial = navigation.WatchPath(again.path, recorder.Callback(), &loose);
    REQUIRE(partial != InvalidNavPathWatchId);

    // 길을 막으면 Invalidated 뒤 RepathFailed이고 관찰이 끝난다. 부분 경로를 받는 관찰은 부분
    // 경로로 Repathed이고 이어진다(UE IsPartial도 성공).
    REQUIRE(!fixture.AddBox(BlockLocation, BlockHalf).IsNull());
    REQUIRE(fixture.Tick());
    REQUIRE(recorder.entries.Size() == 6u);
    CHECK(recorder.Count(id, NavPathEvent::Invalidated) == 2u);
    REQUIRE(recorder.Count(id, NavPathEvent::RepathFailed) == 1u);
    CHECK(recorder.Count(partial, NavPathEvent::Invalidated) == 1u);
    REQUIRE(recorder.Count(partial, NavPathEvent::Repathed) == 1u);
    for (usize i = 2; i < recorder.entries.Size(); ++i) {
        const WatchEntry& entry = recorder.entries[i];
        if (entry.event == NavPathEvent::RepathFailed) {
            CHECK(entry.hasResult);
            CHECK(entry.result != NavQueryResult::Success);
        } else if (entry.event == NavPathEvent::Repathed) {
            CHECK(entry.result == NavQueryResult::Success);
            CHECK(entry.partial);
        }
    }

    CHECK(navigation.WatchedPathCount() == 1u);
    CHECK(!navigation.UnwatchPath(id));
    CHECK(navigation.UnwatchPath(partial));
}

TEST(NavPathWatch_SetWatchedPathStart) {
    WatchFixture fixture;
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const NavPathQuery query = AcrossQuery();
    const NavPathResult found = navigation.FindPath(query);
    REQUIRE(found.result == NavQueryResult::Success);
    WatchRecorder recorder(fixture.allocator);
    const NavPathWatchId plain = navigation.WatchPath(found.path, recorder.Callback());
    const NavPathWatchId repath = navigation.WatchPath(found.path, recorder.Callback(), &query);
    REQUIRE(plain != InvalidNavPathWatchId);
    REQUIRE(repath != InvalidNavPathWatchId);
    CHECK(!navigation.SetWatchedPathStart(plain, Vec3d(-PathEndX, MovedStartY, 0.0)));
    CHECK(!navigation.SetWatchedPathStart(repath + 1, Vec3d(-PathEndX, MovedStartY, 0.0)));
    CHECK(navigation.SetWatchedPathStart(repath, Vec3d(-PathEndX, MovedStartY, 0.0)));

    REQUIRE(!fixture.AddBox(ObstacleLocation, ObstacleHalf).IsNull());
    REQUIRE(fixture.Tick());
    CHECK(recorder.Count(plain, NavPathEvent::Invalidated) == 1u);
    CHECK(recorder.Count(repath, NavPathEvent::Invalidated) == 1u);
    REQUIRE(recorder.Count(repath, NavPathEvent::Repathed) == 1u);
    const WatchEntry& repathed = recorder.entries[recorder.entries.Size() - 1];
    CHECK(repathed.event == NavPathEvent::Repathed);
    CHECK(repathed.first.y > 0.0);
}

TEST(NavPathWatch_RebuildAndDeadPaths) {
    WatchFixture fixture;
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const NavPathResult found = navigation.FindPath(AcrossQuery());
    REQUIRE(found.result == NavQueryResult::Success);
    WatchRecorder recorder(fixture.allocator);

    // Rebuild는 빌드 번호를 바꿔 모든 경로를 죽인다(다음 Tick에 알린다).
    const NavPathWatchId rebuilt = navigation.WatchPath(found.path, recorder.Callback());
    REQUIRE(rebuilt != InvalidNavPathWatchId);
    REQUIRE(navigation.Rebuild());
    CHECK(recorder.entries.IsEmpty());
    REQUIRE(fixture.Tick());
    CHECK(recorder.Count(rebuilt, NavPathEvent::Invalidated) == 1u);

    // navmesh가 바뀌지 않는 동안 올린 죽은 경로도 다음 Tick에 알린다(첫 확인).
    const uint64 version = navigation.AgentNavMesh(0).Version();
    const NavPathWatchId dead = navigation.WatchPath(found.path, recorder.Callback());
    REQUIRE(dead != InvalidNavPathWatchId);
    REQUIRE(fixture.Tick());
    CHECK(navigation.AgentNavMesh(0).Version() == version);
    CHECK(recorder.Count(dead, NavPathEvent::Invalidated) == 1u);

    // 없는 agent의 경로는 거부한다.
    NavPathResult missing = navigation.FindPath(AcrossQuery());
    missing.path.agentIndex = MissingAgent;
    CHECK(navigation.WatchPath(missing.path, recorder.Callback()) == InvalidNavPathWatchId);
    // 통로가 빈 경로(실패한 FindPath 결과)도 거부한다.
    NavPathResult empty = navigation.FindPath(AcrossQuery());
    empty.path.corridor.Clear();
    CHECK(navigation.WatchPath(empty.path, recorder.Callback()) == InvalidNavPathWatchId);

    // EndPlay는 관찰을 사건 없이 지운다.
    const NavPathResult fresh = navigation.FindPath(AcrossQuery());
    REQUIRE(navigation.WatchPath(fresh.path, recorder.Callback()) != InvalidNavPathWatchId);
    const usize events = recorder.entries.Size();
    REQUIRE(fixture.world->EndPlay(EndPlayReason::Quit).IsOk());
    CHECK(navigation.WatchedPathCount() == 0u);
    CHECK(recorder.entries.Size() == events);
}

TEST(NavPathWatch_EarlyReturnTickChecks) {
    // commit 실패가 요청한 전체 다시 짓기는 다음 Tick에 이른 return한다. 그 Tick에도 관찰을 본다.
    WatchFixture fixture;
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const NavPathResult found = navigation.FindPath(AcrossQuery());
    REQUIRE(found.result == NavQueryResult::Success);
    WatchRecorder recorder(fixture.allocator);
    const NavPathWatchId id = navigation.WatchPath(found.path, recorder.Callback());
    REQUIRE(id != InvalidNavPathWatchId);
    const uint64 builds = navigation.BuildCount();
    {
        navigation::NavTileJobTestHooks hooks;
        hooks.failCommit = ErrorCode::OutOfMemory;
        HooksScope scope(hooks);
        REQUIRE(!fixture.AddBox(OffPathLocation, OffPathHalf).IsNull());
        REQUIRE(fixture.Tick());
        CHECK(recorder.entries.IsEmpty());
    }

    REQUIRE(fixture.Tick());
    CHECK(navigation.BuildCount() == builds + 1u);
    CHECK(recorder.Count(id, NavPathEvent::Invalidated) == 1u);
}

TEST(NavPathWatch_DelegateReentry) {
    WatchFixture fixture;
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const NavPathQuery query = AcrossQuery();
    const NavPathResult found = navigation.FindPath(query);
    REQUIRE(found.result == NavQueryResult::Success);
    WatchRecorder recorder(fixture.allocator);
    recorder.navigation = &navigation;
    const NavPathWatchId first = navigation.WatchPath(found.path, recorder.Callback());
    const NavPathWatchId second = navigation.WatchPath(found.path, recorder.Callback(), &query);
    REQUIRE(first != InvalidNavPathWatchId);
    REQUIRE(second != InvalidNavPathWatchId);

    // first의 Invalidated 안에서 second를 끝내고(남은 사건을 부르지 않는다) 새 경로를 관찰한다.
    recorder.unwatchOnInvalidated = second;
    recorder.watchOnInvalidated = true;
    REQUIRE(!fixture.AddBox(ObstacleLocation, ObstacleHalf).IsNull());
    REQUIRE(fixture.Tick());
    REQUIRE(recorder.entries.Size() == 1u);
    CHECK(recorder.entries[0].id == first);
    CHECK(recorder.unwatchedInside);
    CHECK(recorder.watchedInside != InvalidNavPathWatchId);
    CHECK(!navigation.UnwatchPath(second));
    CHECK(navigation.WatchedPathCount() == 1u);

    // 새 관찰은 다음 Tick에 처음 본다(살아 있어 사건이 없다).
    REQUIRE(fixture.Tick());
    CHECK(recorder.entries.Size() == 1u);
    CHECK(navigation.UnwatchPath(recorder.watchedInside));
    CHECK(navigation.WatchedPathCount() == 0u);
}

TEST(NavPathWatch_RepathLimitDefersToNextTick) {
    RepathLimitCounter counter;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(counter));
    LogInstallScope installed(logs);
    WatchFixture fixture;
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    const NavPathQuery query = AcrossQuery();
    const NavPathResult found = navigation.FindPath(query);
    REQUIRE(found.result == NavQueryResult::Success);
    WatchRecorder recorder(fixture.allocator);
    const NavPathWatchId first = navigation.WatchPath(found.path, recorder.Callback(), &query);
    const NavPathWatchId second = navigation.WatchPath(found.path, recorder.Callback(), &query);
    REQUIRE(first != InvalidNavPathWatchId);
    REQUIRE(second != InvalidNavPathWatchId);

    // 둘 다 그 Tick에 Invalidated이고 다시 찾기는 대기 줄 앞(first)만이다.
    navigation::NavTileJobTestHooks hooks;
    hooks.maxRepathsPerTick = 1;
    HooksScope scope(hooks);
    REQUIRE(!fixture.AddBox(ObstacleLocation, ObstacleHalf).IsNull());
    REQUIRE(fixture.Tick());
    (void)logs.Pump();
    CHECK(counter.warnings == 1u);
    CHECK(recorder.Count(first, NavPathEvent::Invalidated) == 1u);
    CHECK(recorder.Count(first, NavPathEvent::Repathed) == 1u);
    CHECK(recorder.Count(second, NavPathEvent::Invalidated) == 1u);
    CHECK(recorder.Count(second, NavPathEvent::Repathed) == 0u);
    CHECK(navigation.SetWatchedPathStart(second, Vec3d(-PathEndX, MovedStartY, 0.0)));

    // 새 상자는 원점(다리 위)에 먼저 등록되어 first의 새 통로를 죽인다. 밀린 second가 이번 Tick에
    // 새로 죽은 first보다 먼저다(FIFO). second의 무효화는 다시 알리지 않는다.
    REQUIRE(!fixture.AddBox(CornerLocation, ObstacleHalf).IsNull());
    REQUIRE(fixture.Tick());
    (void)logs.Pump();
    CHECK(counter.warnings == 2u);
    CHECK(recorder.Count(first, NavPathEvent::Invalidated) == 2u);
    CHECK(recorder.Count(first, NavPathEvent::Repathed) == 1u);
    CHECK(recorder.Count(second, NavPathEvent::Invalidated) == 1u);
    REQUIRE(recorder.Count(second, NavPathEvent::Repathed) == 1u);
    const WatchEntry& last = recorder.entries[recorder.entries.Size() - 1];
    CHECK(last.event == NavPathEvent::Repathed);
    CHECK(last.id == second);
    CHECK(last.first.y > 0.0);

    // 다음 Tick에 first를 다시 찾고 대기 줄이 비면 Warning이 없다.
    REQUIRE(fixture.Tick());
    (void)logs.Pump();
    CHECK(counter.warnings == 2u);
    CHECK(recorder.Count(first, NavPathEvent::Repathed) == 2u);
    CHECK(navigation.WatchedPathCount() == 2u);
}

TEST(NavPathWatch_TilePoolResizeKeepsRefs) {
    // 6.4절 ND30: 자리 키우기는 tile 자리와 salt를 그대로 둔다(빈 자리 salt 포함 — 떼었던 자리에
    // 새 tile이 붙어도 옛 ref가 되살아나지 않는다).
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, -1000.0, -900.0, 1000.0, -100.0, 0.0));
    const Box<double> bounds = Bounds(-1000.0, -1000.0, -100.0, 1000.0, 1000.0, 100.0);
    NavMesh navMesh = BuildDefault(geometry, bounds);
    REQUIRE(navMesh.IsValid());
    const NavPathResult found =
        navMesh.FindPath(PathQuery({-PathEndX, -500.0, 0.0}, {PathEndX, -500.0, 0.0}));
    REQUIRE(found.result == NavQueryResult::Success);
    REQUIRE(found.path.corridor.Size() >= 2u);
    const NavPolyRef startRef = found.path.corridor[0];
    const NavPolyRef endRef = found.path.corridor[found.path.corridor.Size() - 1];

    // 시작 tile(원점 0 — Recast x = −X라 왼쪽이 tile 0)을 떼고 자리를 키운다.
    const NavTileCoord startTile{0, 0};
    REQUIRE(NavMeshBuilder::RemoveTile(navMesh, startTile));
    CHECK(!navMesh.IsValidPolyRef(startRef));
    CHECK(navMesh.IsValidPolyRef(endRef));
    // 자리는 키우기만 한다(줄이면 옛 자리가 없어진다 — 개정 57).
    REQUIRE(navMesh.TilePoolSize() - 1u >= navMesh.TileCount());
    CHECK(NavMeshBuilder::ResizeTilePool(navMesh, navMesh.TilePoolSize() - 1u).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(NavMeshBuilder::ResizeTilePool(navMesh, navMesh.TilePoolSize() * 2u));
    CHECK(navMesh.IsValidPolyRef(endRef));
    CHECK(!navMesh.IsValidPolyRef(startRef));

    // 같은 형상으로 그 tile을 다시 붙여도 옛 ref는 죽은 채다(빈 자리 salt가 남았다).
    Result<NavTileData> tile = NavMeshBuilder::BuildTile(navMesh, startTile, geometry);
    REQUIRE(tile);
    REQUIRE(NavMeshBuilder::CommitTiles(navMesh, Span<NavTileData>(&tile.Value(), 1)));
    CHECK(!navMesh.IsValidPolyRef(startRef));
    CHECK(navMesh.IsValidPolyRef(endRef));
    // 새 tile은 같은 자리에 붙었고(salt만 다르다) 그 ref는 산다 — 시험이 salt를 본다는 확인이다.
    const NavPathResult again =
        navMesh.FindPath(PathQuery({-PathEndX, -500.0, 0.0}, {PathEndX, -500.0, 0.0}));
    REQUIRE(again.result == NavQueryResult::Success);
    const NavPolyRef reborn = again.path.corridor[0];
    CHECK(navMesh.IsValidPolyRef(reborn));
    CHECK((reborn & PolyRefSlotMask) == (startRef & PolyRefSlotMask));
    CHECK(reborn != startRef);
}

TEST(NavPathWatch_AgentsAreSeparate) {
    // 관찰은 경로를 찾은 agent의 navmesh만 본다(다른 agent navmesh가 바뀌어도 사건이 없다).
    WatchFixture fixture(TwoAgentsLayer);
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    NavAgentProperties small;
    small.radius = 20.0f;
    small.height = 100.0f;
    NavAgentProperties large;
    large.radius = 60.0f;
    large.height = 200.0f;
    // 왼쪽 바닥 안의 경로다(시작 tile {0, 0} — Recast x = −X, z = −Y).
    const NavPathQuery query = PathQuery({-PathEndX, PathY, 0.0}, {-300.0, PathY, 0.0});
    const NavPathResult smallPath = navigation.FindPath(query, small);
    const NavPathResult largePath = navigation.FindPath(query, large);
    REQUIRE(smallPath.result == NavQueryResult::Success);
    REQUIRE(largePath.result == NavQueryResult::Success);
    REQUIRE(smallPath.path.agentIndex == 0u);
    REQUIRE(largePath.path.agentIndex == 1u);
    WatchRecorder recorder(fixture.allocator);
    const NavPathWatchId smallId = navigation.WatchPath(smallPath.path, recorder.Callback());
    const NavPathWatchId largeId = navigation.WatchPath(largePath.path, recorder.Callback());
    REQUIRE(smallId != InvalidNavPathWatchId);
    REQUIRE(largeId != InvalidNavPathWatchId);
    REQUIRE(fixture.Tick());
    CHECK(recorder.entries.IsEmpty());

    // agent 0 navmesh에서만 시작 tile을 뗀다.
    REQUIRE(NavMeshBuilder::RemoveTile(navigation.AgentNavMesh(0), NavTileCoord{0, 0}));
    REQUIRE(fixture.Tick());
    CHECK(recorder.Count(smallId, NavPathEvent::Invalidated) == 1u);
    CHECK(recorder.Count(largeId, NavPathEvent::Invalidated) == 0u);
    CHECK(navigation.WatchedPathCount() == 1u);
    CHECK(navigation.UnwatchPath(largeId));
}

} // namespace rocks::test::nav_path_watch_tests_file
