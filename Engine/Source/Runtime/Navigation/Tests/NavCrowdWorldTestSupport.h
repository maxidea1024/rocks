#pragma once

// crowd 관리자 World 시험 도우미다(Docs/Design/Navigation 7.6·7.7절 — NavCrowdManagerTests와
// NavCrowdSceneTests가 함께 쓴다). 시험 agent는 받은 속도를 기록하고, moves면 그 속도로 위치를
// 옮긴다.
#include "../Private/NavDebugConfig.h"

#include <Platform/PlatformMath.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavMeshBuilder.h>
#include <Navigation/NavTileJobTestHooks.h>
#include <Navigation/NavigationModule.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Navigation/NavCrowd.h>
#include <World/Navigation/INavCrowdAgent.h>
#include <World/Navigation/NavCrowdFollowerDefaults.h>
#include <World/Navigation/NavFilterArea.h>
#include <World/Navigation/NavPathQuery.h>
#include <World/Navigation/NavPathResult.h>
#include <World/Navigation/NavQueryFilter.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <string.h>

namespace rocks::test::nav_crowd_world_test_support {

inline constexpr double FloorHalf = 1000.0;      // cm(바닥 반 크기 — 윗면 z = 0)
inline constexpr double SlabHalfZ = 10.0;        // cm
inline const Vec3d VolumeScale(12.0, 12.0, 3.0); // 기본 반 크기 100 → 1200 × 1200 × 300
inline constexpr double TickSeconds = 1.0 / 60.0;
// 시험 agent 자리다(y −137.3 — tile 다각형 변을 피한다).
inline constexpr double AgentY = -137.3;
inline constexpr double SpotA = -300.0;
inline constexpr double SpotB = -250.0; // A 옆(충돌 질의 범위 400 안)
inline constexpr double SpotC = 300.0;
inline constexpr float AgentRadius = 34.0f;
inline constexpr float AgentHalfHeight = 88.0f;
inline constexpr float AgentMaxSpeed = 600.0f;
// navmesh 정점은 바닥 위 cellHeight 근처다(Detour 위치 비교 허용 오차).
inline constexpr double HeightTolerance = 30.0;
inline constexpr double PlaneTolerance = 1e-3;
inline constexpr double ZeroSpeed = 1e-3;
// 이동 요청 시험 거리·Tick 상한이다(최대 속력 600이면 1초에 600 cm).
inline constexpr double FarX = 700.0;
inline constexpr uint32 WalkTicks = 300;
// 닿았다고 보는 수평 거리와 멈췄다고 보는 속력이다.
inline constexpr double ArriveTolerance = 2.0 * AgentRadius;
inline constexpr double StopSpeed = 10.0;
// 투영 범위 밖 높이다(바닥 위 50 m).
inline constexpr double HighAboveFloor = 5000.0;
// 방향 걷기 속력 허용 오차다(회피 표본이 속력을 조금 바꾼다).
inline constexpr double DirectionSpeedTolerance = 60.0;
// filter 칸 시험 agent 수다(칸 16 + 모자람 하나).
inline constexpr usize SlotAgentCount = 17;
// crowd 크기 상한·반경 상한을 넘는 반경이다.
inline constexpr float OversizedRadius = 150.0f;

inline constexpr const char* TwoSlotsLayer = R"({ "Navigation": { "crowd": { "maxAgents": 2 } } })";
inline constexpr const char* ThreeSlotsLayer =
    R"({ "Navigation": { "crowd": { "maxAgents": 3 } } })";
inline constexpr const char* FourSlotsLayer =
    R"({ "Navigation": { "crowd": { "maxAgents": 4 } } })";
inline constexpr const char* CheckIntervalLayer =
    R"({ "Navigation": { "crowd": { "maxAgents": 3, "navmeshCheckInterval": 2 } } })";
inline constexpr const char* DisabledLayer =
    R"({ "Navigation": { "crowd": { "enabled": false } } })";
inline constexpr const char* ResolveCollisionsLayer =
    R"({ "Navigation": { "crowd": { "resolveCollisions": true } } })";
inline constexpr const char* NoResolveCollisionsLayer =
    R"({ "Navigation": { "crowd": { "resolveCollisions": false } } })";
// 사용자 패턴 둘이다(회피 설정 setter가 패턴 1을 가리킬 수 있다).
inline constexpr const char* TwoPatternsLayer =
    R"({ "Navigation": { "crowd": { "samplingPatterns": [
    { "angles": [0, 1.5], "radii": [1, 0.5] }, { "angles": [0], "radii": [1] } ] } } })";
// 패턴 하나로 줄인다(구조 칸 — 다시 만들기).
inline constexpr const char* OnePatternLayer = R"({ "Navigation": { "crowd": { "samplingPatterns": [
    { "angles": [0, 1.5], "radii": [1, 0.5] } ] } } })";
// 회피 설정 0번만 바꾼다(바로 반영 칸).
inline constexpr const char* AvoidanceBiasLayer =
    R"({ "Navigation": { "crowd": { "avoidanceConfigs": [
    { "velocityBias": 0.75 } ] } } })";

// crowd 만들기 실패를 시험 접점으로 걸고 Clear나 끝에 푼다.
struct CrowdCreationFailureScope {
    explicit CrowdCreationFailureScope(ErrorCode error) noexcept {
        hooks.failCrowdCreation = error;
        navigation::SetTileJobHooksForTesting(&hooks);
    }

    ~CrowdCreationFailureScope() {
        Clear();
    }

    CrowdCreationFailureScope(const CrowdCreationFailureScope&) = delete;
    CrowdCreationFailureScope& operator=(const CrowdCreationFailureScope&) = delete;

    void Clear() noexcept {
        navigation::SetTileJobHooksForTesting(nullptr);
    }

    navigation::NavTileJobTestHooks hooks;
};

class CrowdTestActor final : public Actor {
    ROCKS_NATIVE_TYPE(CrowdTestActor, Actor, 0x63726f7764746573ull, 0x8b14f27c5a0e93d1ull)

public:
    explicit CrowdTestActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

class TestAgent;

// 시험 agent 콜백 안 동작이다.
using AgentHook = void (*)(TestAgent& agent) noexcept;

class TestAgent final : public INavCrowdAgent {
public:
    explicit TestAgent(const Vec3d& at) noexcept : location(at) {
        params = NavCrowdFollowerDefaults::Params();
    }

    Vec3d CrowdLocation() const noexcept override {
        if (reenterInQuery && crowd != nullptr) {
            reenterInQuery = false;
            queryRegistered = crowd->RegisterAgent(*other);
            queryUnregistered = crowd->UnregisterAgent(otherId);
            queryUpdated = crowd->UpdateAgentParams(otherId);
            queryRebuildError = navigation->Rebuild().Error();
            queryMoved = crowd->SetAgentMoveTarget(otherId, location) ||
                         crowd->SetAgentMoveDirection(otherId, Vec3d(1.0, 0.0, 0.0)) ||
                         crowd->PauseAgent(otherId) || crowd->ResumeAgent(otherId);
        }

        return location;
    }

    Vec3d CrowdVelocity() const noexcept override {
        return velocity;
    }

    void CrowdCollision(float& outRadius, float& outHalfHeight) const noexcept override {
        outRadius = radius;
        outHalfHeight = halfHeight;
    }

    float CrowdMaxSpeed() const noexcept override {
        return maxSpeed;
    }

    NavCrowdAgentParams CrowdParams() const noexcept override {
        return params;
    }

    bool CrowdTrackMovingGoal(Vec3d& out) const noexcept override {
        out = goal;
        return tracksGoal;
    }

    void ApplyCrowdVelocity(const Vec3d& newVelocity, const Vec3d& nextCorner, bool link,
                            bool nearEnd) noexcept override {
        ++applied;
        lastVelocity = newVelocity;
        lastCorner = nextCorner;
        lastLink = link;
        lastNearEnd = nearEnd;
        if (moves) {
            velocity = newVelocity;
            location += newVelocity * TickSeconds;
        }

        if (onApplied != nullptr) {
            onApplied(*this);
        }
    }

    void ApplyCrowdPosition(const Vec3d& position) noexcept override {
        ++positions;
        lastPosition = position;
    }

    void OnCrowdMovingGoalUpdated(const Vec3d& updated) noexcept override {
        ++goalUpdates;
        lastGoal = updated;
    }

    bool OnCrowdCustomLinkStarted(ObjectHandle link, const Vec3d& end) noexcept override {
        ++customLinkStarts;
        lastCustomLink = link;
        lastCustomLinkEnd = end;
        if (onCustomLinkStarted != nullptr) {
            onCustomLinkStarted(*this);
        }

        return handlesCustomLink;
    }

    void OnCrowdPolyChanged(NavPolyRef newPoly, NavPolyRef previous,
                            int32 corridorCount) noexcept override {
        ++polyChanges;
        currentPoly = newPoly;
        previousPoly = previous;
        lastCorridorCount = corridorCount;
        if (onPolyChanged != nullptr) {
            onPolyChanged(*this);
        }
    }

    void OnCrowdReset() noexcept override {
        ++resets;
    }

    void OnCrowdRejected() noexcept override {
        ++rejects;
    }

    Vec3d location;
    Vec3d velocity = Vec3d::Zero();
    float radius = AgentRadius;
    float halfHeight = AgentHalfHeight;
    float maxSpeed = AgentMaxSpeed;
    NavCrowdAgentParams params;
    uint32 applied = 0;
    Vec3d lastVelocity = Vec3d::Zero();
    Vec3d lastCorner = Vec3d::Zero();
    bool lastLink = true;
    bool lastNearEnd = true;
    uint32 polyChanges = 0;
    NavPolyRef currentPoly = 0;
    NavPolyRef previousPoly = 0;
    int32 lastCorridorCount = 0;
    uint32 resets = 0;
    uint32 rejects = 0;
    AgentHook onPolyChanged = nullptr;
    AgentHook onApplied = nullptr;
    // smart link 시작 알림 기록이다(Docs/Design/Navigation 6.11절 ND50).
    uint32 customLinkStarts = 0;
    ObjectHandle lastCustomLink;
    Vec3d lastCustomLinkEnd = Vec3d::Zero();
    AgentHook onCustomLinkStarted = nullptr;
    // smart link 이동을 맡는지다(거짓이면 crowd가 기다리지 않는다).
    bool handlesCustomLink = true;
    // 참이면 받은 속도로 위치를 옮긴다(Tick 길이만큼).
    bool moves = false;
    // 움직이는 목표다(tracksGoal이면 crowd가 매 Tick 읽는다).
    bool tracksGoal = false;
    Vec3d goal = Vec3d::Zero();
    uint32 goalUpdates = 0;
    uint32 positions = 0;
    Vec3d lastPosition = Vec3d::Zero();
    Vec3d lastGoal = Vec3d::Zero();
    // 콜백 안 이동 요청 값과 결과다.
    const NavQueryFilter* requestFilter = nullptr;
    Vec3d requestTarget = Vec3d::Zero();
    bool requestResult = false;
    // 콜백이 쓰는 값이다.
    NavCrowd* crowd = nullptr;
    NavigationWorldSubsystem* navigation = nullptr;
    NavCrowdAgentId selfId = InvalidNavCrowdAgentId;
    TestAgent* other = nullptr;
    NavCrowdAgentId otherId = InvalidNavCrowdAgentId;
    ErrorCode rebuildError = ErrorCode::None;
    // 참이면 다음 CrowdLocation 안에서 한 번 other 등록, otherId 해제·갱신, Rebuild를 불러 본다
    // (결과는 아래).
    mutable bool reenterInQuery = false;
    mutable NavCrowdAgentId queryRegistered = InvalidNavCrowdAgentId;
    mutable bool queryUnregistered = true;
    mutable bool queryUpdated = true;
    mutable ErrorCode queryRebuildError = ErrorCode::None;
    mutable bool queryMoved = true;
};

// PrePhysics Actor Tick이 그 프레임 crowd 속도를 이미 받았는지 본다(엔진 단계 자리).
class CrowdReaderActor final : public Actor {
    ROCKS_NATIVE_TYPE(CrowdReaderActor, Actor, 0x7265616465726372ull, 0x4f0d9b2e6c71a835ull)

public:
    explicit CrowdReaderActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryTick().tick = true;
        PrimaryTick().phase = TickPhase::PrePhysics;
    }

    void OnTick(const TickContext&) noexcept override {
        if (agent != nullptr) {
            seenApplied = agent->applied;
        }
    }

    TestAgent* agent = nullptr;
    uint32 seenApplied = 0;
};

// Warning 문구에 needle이 든 수를 센다(Manual LogSystem — Pump 뒤 읽는다).
class WarningCounter final : public RuntimeLogSink {
public:
    WarningCounter(const char* needle, LogLevel level) noexcept : needle_(needle), level_(level) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == level_ && Contains(event.message, needle_)) {
            ++warnings;
        }

        return Result<void>::Success();
    }

    static bool Contains(StringView text, const char* needle) noexcept {
        const usize length = strlen(needle);
        for (usize start = 0; start + length <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle, length) == 0) {
                return true;
            }
        }

        return false;
    }

    uint32 warnings = 0;

private:
    const char* needle_;
    LogLevel level_;
};

// needle이 든 Warning(또는 level)을 세는 Manual 로그 문맥이다.
struct LogCapture {
    explicit LogCapture(const char* needle, LogLevel level = LogLevel::Warning) noexcept
        : counter(needle, level), logs(allocator, Config()) {
        started = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return counter.warnings;
    }

    WarningCounter counter;
    SystemAllocator allocator;
    LogSystem logs;
    bool started = false;
};

// 넓은 바닥 하나와 경계 volume이 있는 World다(layer가 있으면 NavigationSettings 층).
struct CrowdFixture {
    explicit CrowdFixture(StringView layer = {}, WorldKind kind = WorldKind::Game) noexcept
        : types(allocator), modules(types, allocator) {
        if (RegisterWorldTypes(modules).IsOk() && RegisterNavigationTypes(modules).IsOk()) {
            auto actor = RegisterNativeClass<CrowdTestActor>(types);
            auto reader = RegisterNativeClass<CrowdReaderActor>(types);
            registered = actor.IsOk() && reader.IsOk();
            if (actor) {
                tokens[tokenCount++] = actor.Value();
            }

            if (reader) {
                tokens[tokenCount++] = reader.Value();
            }
        }

        if (!layer.IsEmpty()) {
            rocks::config::ConfigContext& context = settings.Context();
            registered = registered && RegisterWorldTypes(settings.registration).IsOk() &&
                         RegisterNavigationTypes(settings.registration).IsOk() &&
                         context.RegisterSettings<NavigationSettings>().IsOk() &&
                         navigation::RegisterNavDebugConfig(context).IsOk() &&
                         context
                             .AddLayerText(rocks::config::ConfigLayer::Engine, "Engine.json5",
                                           "Engine", "<engine>", layer)
                             .IsOk() &&
                         context.Sync().IsOk();
        }

        subsystemTypes[0] = NavigationWorldSubsystem::Type();
        WorldDesc desc;
        desc.name = "NavCrowdManager";
        desc.context = {0x4e435257ull, 1};
        desc.timeStep = {TickSeconds, 0.25, 8};
        desc.kind = kind;
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes);
        desc.settings = layer.IsEmpty() ? nullptr : &settings.Context();
        desc.objects.names = &settings.names;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~CrowdFixture() {
        world.Reset();
        while (tokenCount != 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    NavigationWorldSubsystem* Navigation() noexcept {
        return world->GetSubsystem<NavigationWorldSubsystem>();
    }

    NavCrowd* Crowd() noexcept {
        NavigationWorldSubsystem* navigation = Navigation();
        return navigation != nullptr ? navigation->Crowd() : nullptr;
    }

    // 바닥과 경계 volume을 둔다(BeginPlay가 짓는다).
    bool AddFloorAndVolume() noexcept {
        return !AddBox(Vec3d(0.0, 0.0, -SlabHalfZ), Vec3d(FloorHalf, FloorHalf, SlabHalfZ))
                    .IsNull() &&
               AddVolume();
    }

    // 새 시험 Actor에 location·반 크기 half인 상자를 더한다(BeginPlay 전이면 처음 빌드에, Dynamic
    // World면 다음 Tick tile 다시 짓기에 든다). 실패하면 빈 handle이다.
    ObjectHandle AddBox(const Vec3d& location, const Vec3d& half) noexcept {
        auto actor = world->SpawnActor<CrowdTestActor>();
        if (!actor) {
            return {};
        }

        auto box = world->AddComponent<BoxComponent>(actor.Value());
        if (!box) {
            return {};
        }

        auto placed = world->With<BoxComponent>(box.Value(), [&](BoxComponent& value) noexcept {
            return value.SetBoxExtent(half).IsOk() && value.SetRelativeLocation(location).IsOk();
        });
        return placed && placed.Value() ? box.Value() : ObjectHandle{};
    }

    // 원점 경계 volume(VolumeScale)을 놓는다.
    bool AddVolume() noexcept {
        auto volume = world->SpawnActor<NavMeshBoundsVolume>(
            SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), VolumeScale)));
        if (volume) {
            volumeActor = volume.Value();
        }

        return volume.IsOk();
    }

    // Initialize·바닥·BeginPlay(빌드)까지다.
    bool Start() noexcept {
        return world->Initialize().IsOk() && AddFloorAndVolume() && world->BeginPlay().IsOk();
    }

    bool Tick() noexcept {
        return world->Tick(TickSeconds).IsOk();
    }

    // Project 층 입력 하나를 더 얹는다(실행 중 바뀜 — tag마다 따로 쌓이고 뒤 입력이 이긴다).
    bool AddProjectLayer(StringView tag, StringView text) noexcept {
        rocks::config::ConfigContext& context = settings.Context();
        return context
                   .AddLayerText(rocks::config::ConfigLayer::Project, tag, "Engine", "<project>",
                                 text)
                   .IsOk() &&
               context.Sync().IsOk();
    }

    static constexpr uint32 MaxTokens = 2;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[MaxTokens];
    uint32 tokenCount = 0;
    bool registered = false;
    rocks::test::config::ConfigFixture settings;
    WorldSubsystemType subsystemTypes[1];
    UniquePtr<World> world;
    ObjectHandle volumeActor;
};

inline Vec3d At(double x) noexcept {
    return Vec3d(x, AgentY, 0.0);
}

inline bool SamePlane(const Vec3d& left, const Vec3d& right) noexcept {
    return math::Abs(left.x - right.x) <= PlaneTolerance &&
           math::Abs(left.y - right.y) <= PlaneTolerance;
}

// 수평 거리다.
inline double PlaneDistance(const Vec3d& left, const Vec3d& right) noexcept {
    const double dx = left.x - right.x;
    const double dy = left.y - right.y;
    return math::Sqrt(dx * dx + dy * dy);
}

inline double PlaneSpeed(const Vec3d& velocity) noexcept {
    return math::Sqrt(velocity.x * velocity.x + velocity.y * velocity.y);
}

// agent가 point 근처에 멈출 때까지 Tick한다(상한 WalkTicks). 닿았으면 참이다.
inline bool TickUntilArrived(CrowdFixture& fixture, const TestAgent& agent,
                             const Vec3d& point) noexcept {
    for (uint32 i = 0; i < WalkTicks; ++i) {
        if (!fixture.Tick()) {
            return false;
        }

        if (PlaneDistance(agent.location, point) < ArriveTolerance &&
            PlaneSpeed(agent.lastVelocity) < StopSpeed) {
            return true;
        }
    }

    return false;
}

inline bool TickTimes(CrowdFixture& fixture, uint32 count) noexcept {
    for (uint32 i = 0; i < count; ++i) {
        if (!fixture.Tick()) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::test::nav_crowd_world_test_support
