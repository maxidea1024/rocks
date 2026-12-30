#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <GameplayTasks/GameplayTasksComponent.generated.h>
#include <GameplayTasks/GameplayTasksComponent.h>
#include <Gameplay/Ai/AiResources.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/BrainComponent.generated.h>
#include <Gameplay/Ai/BrainComponent.h>
#include <Gameplay/Ai/PathFollowingComponent.generated.h>
#include <Gameplay/Ai/PathFollowingComponent.h>
#include <Gameplay/Components/FloatingPawnMovement.generated.h>
#include <Gameplay/Components/FloatingPawnMovement.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Movement/PathFollowingAgentComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// AiController 핵심 시험이다(Docs/Design/EngineRuntime 39.3절, CR39b): focus 우선순위, control
// rotation, Possess·UnPossess의 brain 시작·정리, 경로 추종 연결·끝내기·Tick 간선, 결과 형식.
using namespace rocks;
namespace gameplay_ai_controller_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr double Tolerance = 1.0e-6;
constexpr uint8 HighPriority = 5;

bool Near(double value, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

bool NearVector(const Vec3d& value, const Vec3d& expected, double tolerance = Tolerance) noexcept {
    return Near(value.x, expected.x, tolerance) && Near(value.y, expected.y, tolerance) &&
           Near(value.z, expected.z, tolerance);
}

// brain hook 기록이다.
struct BrainRecord {
    int32 started = 0;
    int32 cleaned = 0;
};

BrainRecord brainRecord;

class CountingBrain final : public BrainComponent {
    ROCKS_NATIVE_TYPE(CountingBrain, BrainComponent, 0x71c4a9e02d5b3f86ull, 0x3a8e5d17c06f2b49ull)

public:
    explicit CountingBrain(Allocator& allocator) noexcept : BrainComponent(allocator) {
    }

    void StartLogic() noexcept override {
        ++brainRecord.started;
    }

    void Cleanup() noexcept override {
        ++brainRecord.cleaned;
    }
};

// OnAwake에서 brain을 더하는 AI Controller다(OnFrameworkPostAwake가 찾는다).
class BrainAi final : public AiController {
    ROCKS_NATIVE_TYPE(BrainAi, AiController, 0x0d6b3e91f7a24c58ull, 0xe5197c3a84b02d6full)

public:
    explicit BrainAi(Allocator& allocator) noexcept : AiController(allocator) {
    }

    Result<void> OnAwake() noexcept override {
        auto brain = GetWorld().AddComponent<CountingBrain>(Handle());
        return brain ? AiController::OnAwake() : Result<void>::Failure(brain.Error());
    }

protected:
    void OnMoveCompleted(AiRequestId requestId,
                         const PathFollowingResult& result) noexcept override {
        ++hookCount;
        lastHookId = requestId;
        lastHookCode = result.code;
        eventBeforeHook = eventCount > 0;
    }

public:
    int32 hookCount = 0;
    int32 eventCount = 0;
    AiRequestId lastHookId;
    PathFollowingResultCode lastHookCode = PathFollowingResultCode::Invalid;
    bool eventBeforeHook = false;
};

// root SceneComponent와 Floating 이동을 가진 Pawn이다(control rotation yaw를 따른다).
class FacingPawn final : public Pawn {
    ROCKS_NATIVE_TYPE(FacingPawn, Pawn, 0xa93e0c56d1b74f28ull, 0x52f8c1e7b03a6d94ull)

public:
    explicit FacingPawn(Allocator& allocator) noexcept : Pawn(allocator) {
        autoPossessAi = AutoPossessAi::Disabled;
        SetUseControllerRotation(false, true, false);
    }

    Result<void> OnAwake() noexcept override {
        auto root = GetWorld().AddComponent<SceneComponent>(Handle());
        if (!root) {
            return Result<void>::Failure(root.Error());
        }

        if (auto set = SetRootComponent(root.Value()); !set) {
            return set;
        }

        auto movement = GetWorld().AddComponent<FloatingPawnMovement>(Handle());
        return movement ? Result<void>::Success() : Result<void>::Failure(movement.Error());
    }
};

template <class T>
Result<void> RegisterOne(TypeRegistry& types) noexcept {
    auto registered = RegisterNativeClass<T>(types);
    return registered ? Result<void>::Success() : Result<void>::Failure(registered.Error());
}

Result<void> RegisterTestTypes(TypeRegistry& types) noexcept {
    Result<void> registered = RegisterOne<CountingBrain>(types);
    if (registered) {
        registered = RegisterOne<BrainAi>(types);
    }

    if (registered) {
        registered = RegisterOne<FacingPawn>(types);
    }

    return registered;
}

struct Fixture {
    Fixture() noexcept {
        brainRecord = BrainRecord();
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "Field";
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
        config.registerTypes = &RegisterTestTypes;
    }

    Result<void> Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        if (!madeClient) {
            return Result<void>::Failure(madeClient.Error());
        }

        client = Move(madeClient.Value());
        config.client = client.Get();
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeEngine) {
            return Result<void>::Failure(madeEngine.Error());
        }

        engine = Move(madeEngine.Value());
        return engine->Initialize(config);
    }

    ~Fixture() {
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    World& Current() noexcept {
        auto world = client->WithInstance([](GameInstance& instance) noexcept {
            return reinterpret_cast<uptr>(instance.CurrentWorld());
        });
        return *reinterpret_cast<World*>(world.Value());
    }

    void Frames(int count) noexcept {
        for (int index = 0; index < count; ++index) {
            CHECK(engine->RunFrame());
        }
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

ObjectHandle SpawnPawnAt(World& world, const Vec3d& at,
                         const Rotator<double>& rotation = Rotator<double>()) noexcept {
    auto spawned = world.SpawnActor<FacingPawn>(
        SpawnParams::At(Transform(rotation.ToQuaternion(), at, Vec3d::One())));
    return spawned ? spawned.Value() : ObjectHandle{};
}

ObjectHandle SpawnMarker(World& world, const Vec3d& at) noexcept {
    auto spawned = world.SpawnActor<Actor>();
    if (!spawned) {
        return {};
    }

    auto root = world.AddComponent<SceneComponent>(spawned.Value());
    if (!root) {
        return {};
    }

    (void)world.With<SceneComponent>(
        root.Value(), [&](SceneComponent& scene) noexcept { (void)scene.SetRelativeLocation(at); });
    (void)world.With<Actor>(spawned.Value(), [&](Actor& actor) noexcept {
        (void)actor.SetRootComponent(root.Value());
    });
    return spawned.Value();
}

bool Possess(World& world, ObjectHandle controller, ObjectHandle pawn) noexcept {
    return world
        .With<Controller>(controller,
                          [&](Controller& value) noexcept { return value.Possess(pawn); })
        .IsOk();
}

ObjectHandle MovementOf(World& world, ObjectHandle pawn) noexcept {
    auto movement = world.With<Pawn>(
        pawn, [](Pawn& value) noexcept { return value.MovementComponentHandle(); });
    return movement ? movement.Value() : ObjectHandle{};
}

ObjectHandle AgentOfMovement(World& world, ObjectHandle movement) noexcept {
    auto agent = world.With<NavMovementComponent>(
        movement, [](NavMovementComponent& value) noexcept { return value.PathFollowingAgent(); });
    return agent ? agent.Value() : ObjectHandle{};
}

ObjectHandle PathFollowingOf(World& world, ObjectHandle controller) noexcept {
    auto handle = world.With<AiController>(
        controller, [](AiController& value) noexcept { return value.PathFollowingHandle(); });
    return handle ? handle.Value() : ObjectHandle{};
}

Rotator<double> PawnRotation(World& world, ObjectHandle pawn) noexcept {
    auto root =
        world.With<Actor>(pawn, [](Actor& actor) noexcept { return actor.RootComponent(); });
    if (!root) {
        return Rotator<double>();
    }

    auto rotation = world.With<SceneComponent>(
        root.Value(), [](SceneComponent& scene) noexcept { return scene.WorldQuaternion(); });
    if (!rotation) {
        return Rotator<double>();
    }

    auto rotator = Rotator<double>::TryFromQuaternion(rotation.Value());
    return rotator ? rotator.Value() : Rotator<double>();
}

} // namespace

// 39.4절: 결과 형식 — 코드 표지 생성·표지에서 코드 고르기·성공·중단 판정, 요청 id 비교.
TEST(AiController_ResultTypes) {
    const PathFollowingResult aborted = PathFollowingResult::FromCode(
        PathFollowingResultCode::Aborted, PathFollowingResultFlags::NewRequest);
    CHECK(aborted.flags ==
          (PathFollowingResultFlags::UserAbort | PathFollowingResultFlags::NewRequest));
    CHECK(aborted.IsFailure() && aborted.IsInterrupted());
    const PathFollowingResult invalid = PathFollowingResult::FromCode(
        PathFollowingResultCode::Invalid, PathFollowingResultFlags::None);
    CHECK(invalid.flags == PathFollowingResultFlags::None && !invalid.IsInterrupted());
    CHECK(PathFollowingResult::FromFlags(PathFollowingResultFlags::Success |
                                         PathFollowingResultFlags::AlreadyAtGoal)
              .code == PathFollowingResultCode::Success);
    CHECK(PathFollowingResult::FromFlags(PathFollowingResultFlags::Blocked).code ==
          PathFollowingResultCode::Blocked);
    CHECK(PathFollowingResult::FromFlags(PathFollowingResultFlags::OffPath).code ==
          PathFollowingResultCode::OffPath);
    CHECK(PathFollowingResult::FromFlags(PathFollowingResultFlags::UserAbort).code ==
          PathFollowingResultCode::Aborted);
    // 코드 표지가 둘이면 Invalid다.
    CHECK(PathFollowingResult::FromFlags(PathFollowingResultFlags::Success |
                                         PathFollowingResultFlags::Blocked)
              .code == PathFollowingResultCode::Invalid);
    CHECK((PathFollowingResultFlags::UserAbortFlagMask & PathFollowingResultFlags::Success) == 0);
    CHECK((PathFollowingResultFlags::UserAbortFlagMask & PathFollowingResultFlags::NewRequest) !=
          0);

    const AiRequestId three = AiRequestId::FromValue(3);
    CHECK(!AiRequestId().IsValid() && AiRequestId::Current().IsValid());
    CHECK(three.IsEquivalent(AiRequestId::Current()) && AiRequestId::Current().IsEquivalent(three));
    CHECK(three.IsEquivalent(AiRequestId::FromValue(3)));
    CHECK(!three.IsEquivalent(AiRequestId::FromValue(4)));
    CHECK(!three.IsEquivalent(AiRequestId::Invalid()));
}

// 39.3절: focus — 높은 칸이 먼저, 위치 칸을 만나면 Actor 찾기를 멈춤, 파괴된 Actor는 없는 것,
// 칸 비우기, 비유한 점 거부.
TEST(AiController_FocusPriority) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    auto ai = world.SpawnActor<AiController>();
    REQUIRE(ai);
    const Vec3d markerAt(100.0, 0.0, 0.0);
    const ObjectHandle marker = SpawnMarker(world, markerAt);
    const ObjectHandle other = SpawnMarker(world, Vec3d(0.0, 300.0, 0.0));
    REQUIRE(!marker.IsNull() && !other.IsNull());
    CHECK(world.With<AiController>(ai.Value(), [&](AiController& value) noexcept {
        CHECK(!value.FocalPoint().HasValue());
        CHECK(value.FocusActor().IsNull());
        CHECK(value.SetFocus(marker, AiFocusPriority::Move));
        CHECK(value.FocusActor() == marker);
        CHECK(NearVector(value.FocalPoint().Value(), markerAt));
        // 높은 칸의 위치가 이긴다. 위치 칸이 먼저라 focus Actor는 없다.
        CHECK(value.SetFocalPoint(Vec3d(0.0, 0.0, 500.0)));
        CHECK(NearVector(value.FocalPoint().Value(), Vec3d(0.0, 0.0, 500.0)));
        CHECK(value.FocusActor().IsNull());
        CHECK(value.FocusActorForPriority(AiFocusPriority::Move) == marker);
        // 더 높은 칸(게임 정의 값)의 Actor가 이긴다.
        CHECK(value.SetFocus(other, HighPriority));
        CHECK(value.FocusActor() == other);
        CHECK(NearVector(value.FocalPointForPriority(AiFocusPriority::Move).Value(), markerAt));
        // 같은 칸에 위치를 두면 Actor가 비워진다.
        CHECK(value.SetFocalPoint(Vec3d(1.0, 2.0, 3.0), HighPriority));
        CHECK(value.FocusActorForPriority(HighPriority).IsNull());
        CHECK(NearVector(value.FocalPoint().Value(), Vec3d(1.0, 2.0, 3.0)));
        // 비유한 점은 거절하고 칸은 그대로다.
        CHECK(value
                  .SetFocalPoint(Vec3d(platform::PlatformMath::QuietNaN<double>(), 0.0, 0.0),
                                 HighPriority)
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(NearVector(value.FocalPoint().Value(), Vec3d(1.0, 2.0, 3.0)));
        value.ClearFocus(HighPriority);
        value.ClearFocus(AiFocusPriority::Gameplay);
        CHECK(value.FocusActor() == marker);
        // 범위 밖 칸 비우기는 아무것도 하지 않는다.
        value.ClearFocus(200);
        CHECK(!value.FocalPointForPriority(200).HasValue());
    }));

    // 파괴된 Actor는 없는 것으로 본다.
    REQUIRE(world.DestroyActor(marker));
    CHECK(world.With<AiController>(ai.Value(), [](AiController& value) noexcept {
        CHECK(value.FocusActor().IsNull());
        CHECK(!value.FocalPoint().HasValue());
    }));
}

// 39.3절: control rotation — focus 점은 Pawn 눈 위치에서 본 회전(pitch는 Pawn을 볼 때만), focus가
// 없으면 Pawn 회전, Pawn이 yaw를 따라 돈다(FaceRotation), 비유한 값은 무시.
TEST(AiController_ControlRotationFollowsFocus) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    auto ai = world.SpawnActor<AiController>();
    REQUIRE(ai);
    const ObjectHandle pawn = SpawnPawnAt(world, Vec3d(), Rotator<double>(0.0, 30.0, 0.0));
    REQUIRE(!pawn.IsNull());
    REQUIRE(Possess(world, ai.Value(), pawn));
    // focus가 없으면 Pawn 회전이다.
    fixture.Frames(1);
    CHECK(world.With<AiController>(ai.Value(), [](AiController& value) noexcept {
        CHECK(Near(value.ControlRotation().yaw, 30.0, 1.0e-6));
    }));

    // 위(눈보다 높은 점)·오른쪽(+Y) 점: yaw 90, pitch는 Pawn이 아니라 0이다. Pawn이 따라 돈다.
    const Vec3d eye(0.0, 0.0, Pawn::DefaultBaseEyeHeight);
    CHECK(world.With<AiController>(ai.Value(), [&](AiController& value) noexcept {
        CHECK(value.SetFocalPoint(eye + Vec3d(0.0, 100.0, 100.0)));
    }));
    fixture.Frames(1);
    CHECK(world.With<AiController>(ai.Value(), [](AiController& value) noexcept {
        CHECK(Near(value.ControlRotation().yaw, 90.0, 1.0e-6));
        CHECK(value.ControlRotation().pitch == 0.0);
    }));
    CHECK(Near(PawnRotation(world, pawn).yaw, 90.0, 1.0e-6));

    // 다른 Pawn을 보면 pitch를 둔다(45°).
    const ObjectHandle target =
        SpawnPawnAt(world, Vec3d(100.0, 0.0, 100.0 + Pawn::DefaultBaseEyeHeight));
    REQUIRE(!target.IsNull());
    CHECK(world.With<AiController>(ai.Value(), [&](AiController& value) noexcept {
        value.ClearFocus(AiFocusPriority::Gameplay);
        CHECK(value.SetFocus(target));
    }));
    fixture.Frames(1);
    CHECK(world.With<AiController>(ai.Value(), [](AiController& value) noexcept {
        CHECK(Near(value.ControlRotation().pitch, 45.0, 1.0e-6));
        CHECK(Near(value.ControlRotation().yaw, 0.0, 1.0e-6));
        // 비유한 control rotation은 무시한다.
        value.SetControlRotation(
            Rotator<double>(platform::PlatformMath::QuietNaN<double>(), 0.0, 0.0));
        CHECK(Near(value.ControlRotation().pitch, 45.0, 1.0e-6));
    }));

    // Pawn 방향을 쓰지 않으면 focus가 없을 때 control rotation을 그대로 둔다(pitch는 0으로).
    CHECK(world.With<AiController>(ai.Value(), [](AiController& value) noexcept {
        value.ClearFocus(AiFocusPriority::Gameplay);
        value.SetControlRotationFromPawnOrientation(false);
        value.SetControlRotation(Rotator<double>(0.0, -60.0, 0.0));
    }));
    fixture.Frames(1);
    CHECK(world.With<AiController>(ai.Value(), [](AiController& value) noexcept {
        CHECK(Near(value.ControlRotation().yaw, -60.0, 1.0e-6));
    }));
    CHECK(Near(PawnRotation(world, pawn).yaw, -60.0, 1.0e-6));
}

// 39.3절: 절대 회전 뿌리는 control rotation을 따른다. skipRootComponentUpdate면 따르지 않는다.
TEST(AiController_AbsoluteRootFollowsControlRotation) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    for (const bool skip : {false, true}) {
        auto ai = world.SpawnActor<AiController>();
        REQUIRE(ai);
        auto root = world.AddComponent<SceneComponent>(ai.Value());
        REQUIRE(root);
        CHECK(world.With<SceneComponent>(root.Value(), [](SceneComponent& scene) noexcept {
            CHECK(scene.SetAbsolute(false, true, false));
        }));
        CHECK(world.With<AiController>(ai.Value(), [&](AiController& value) noexcept {
            CHECK(value.SetRootComponent(root.Value()));
            value.SetSkipRootComponentUpdate(skip);
            value.SetControlRotation(Rotator<double>(0.0, 45.0, 0.0));
        }));
        auto rotation = world.With<SceneComponent>(
            root.Value(), [](SceneComponent& scene) noexcept { return scene.WorldQuaternion(); });
        REQUIRE(rotation);
        auto rotator = Rotator<double>::TryFromQuaternion(rotation.Value());
        REQUIRE(rotator);
        CHECK(Near(rotator.Value().yaw, skip ? 0.0 : 45.0, 1.0e-6));
    }
}

// 39.3절: Possess는 startAiLogicOnPossess면 brain StartLogic, UnPossess는 stopAiLogicOnUnpossess면
// Cleanup(표지 네 조합). brain은 OnFrameworkPostAwake가 소유 컴포넌트에서 찾는다.
TEST(AiController_BrainStartAndCleanup) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    for (const bool start : {false, true}) {
        for (const bool stop : {false, true}) {
            brainRecord = BrainRecord();
            auto ai = world.SpawnActor<BrainAi>();
            REQUIRE(ai);
            const ObjectHandle pawn = SpawnPawnAt(world, Vec3d());
            REQUIRE(!pawn.IsNull());
            CHECK(world.With<AiController>(ai.Value(), [&](AiController& value) noexcept {
                CHECK(!value.Brain().IsNull());
                CHECK(!value.StartsAiLogicOnPossess() && value.StopsAiLogicOnUnpossess());
                value.SetStartAiLogicOnPossess(start);
                value.SetStopAiLogicOnUnpossess(stop);
            }));
            REQUIRE(Possess(world, ai.Value(), pawn));
            CHECK(brainRecord.started == (start ? 1 : 0));
            CHECK(world.With<Controller>(ai.Value(),
                                         [](Controller& value) noexcept { value.UnPossess(); }));
            CHECK(brainRecord.cleaned == (stop ? 1 : 0));
        }
    }

    // SetBrain은 이 Controller가 가진 brain만 받는다.
    auto first = world.SpawnActor<BrainAi>();
    auto second = world.SpawnActor<BrainAi>();
    REQUIRE(first && second);
    auto foreign = world.With<AiController>(
        second.Value(), [](AiController& value) noexcept { return value.Brain(); });
    REQUIRE(foreign);
    CHECK(world.With<AiController>(first.Value(), [&](AiController& value) noexcept {
        CHECK(value.SetBrain(foreign.Value()).Error() == ErrorCode::InvalidArgument);
        CHECK(value.SetBrain({}));
        CHECK(value.Brain().IsNull());
    }));
}

// 39.3절: 경로 추종은 Possess한 Pawn의 이동에 연결되고(기본 도착 반경 = agent 반경 × 0.1), Pawn을
// 바꾸면 옮기며 옛 이동을 풀고, UnPossess는 연결을 푼다. 이동 Tick은 경로 추종 Tick 뒤다.
TEST(AiController_PathFollowingFollowsPawn) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    auto ai = world.SpawnActor<AiController>();
    REQUIRE(ai);
    const ObjectHandle pathFollowing = PathFollowingOf(world, ai.Value());
    REQUIRE(!pathFollowing.IsNull());
    const ObjectHandle first = SpawnPawnAt(world, Vec3d());
    const ObjectHandle second = SpawnPawnAt(world, Vec3d(500.0, 0.0, 0.0));
    REQUIRE(!first.IsNull() && !second.IsNull());
    const ObjectHandle firstMovement = MovementOf(world, first);
    const ObjectHandle secondMovement = MovementOf(world, second);
    CHECK(world.With<NavMovementComponent>(firstMovement, [](NavMovementComponent& value) noexcept {
        NavMovementProperties properties = value.GetNavMovementProperties();
        properties.updateNavAgentWithOwnersCollision = false;
        CHECK(value.SetNavMovementProperties(properties));
        NavAgentProperties agent;
        agent.radius = 40.0f;
        agent.height = 100.0f;
        CHECK(value.SetNavAgentProperties(agent));
    }));

    REQUIRE(Possess(world, ai.Value(), first));
    CHECK(AgentOfMovement(world, firstMovement) == pathFollowing);
    CHECK(world.With<PathFollowingComponent>(
        pathFollowing, [&](PathFollowingComponent& value) noexcept {
            CHECK(value.NavMovement() == firstMovement);
            CHECK(Near(value.DefaultAcceptanceRadius(), 4.0, 1.0e-6));
            CHECK(value.Status() == PathFollowingStatus::Idle);
        }));
    // 이동 Tick은 경로 추종 Tick 뒤다(간선이 있어야 떼어진다).
    CHECK(world.RemoveTickPrerequisite(TickPoint{firstMovement}, TickPoint{pathFollowing},
                                       TickEdgeSource::Framework));
    CHECK(world.AddTickPrerequisite(TickPoint{firstMovement}, TickPoint{pathFollowing},
                                    TickEdgeSource::Framework));

    REQUIRE(Possess(world, ai.Value(), second));
    CHECK(AgentOfMovement(world, firstMovement).IsNull());
    CHECK(AgentOfMovement(world, secondMovement) == pathFollowing);
    CHECK(world
              .RemoveTickPrerequisite(TickPoint{firstMovement}, TickPoint{pathFollowing},
                                      TickEdgeSource::Framework)
              .Error() == ErrorCode::NotFound);

    CHECK(
        world.With<Controller>(ai.Value(), [](Controller& value) noexcept { value.UnPossess(); }));
    CHECK(AgentOfMovement(world, secondMovement).IsNull());
    CHECK(world.With<PathFollowingComponent>(
        pathFollowing,
        [](PathFollowingComponent& value) noexcept { CHECK(value.NavMovement().IsNull()); }));
}

// 39.3·39.4절: 즉시 끝내기는 요청 id를 1부터 주고 requestFinished → moveCompleted → OnMoveCompleted
// 순으로 알린다. Idle에서 StopMovement·AbortMove는 아무것도 하지 않는다. 성공 끝이면
// DidMoveReachGoal이다.
TEST(AiController_ImmediateFinishNotifies) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    auto ai = world.SpawnActor<BrainAi>();
    REQUIRE(ai);
    const ObjectHandle pawn = SpawnPawnAt(world, Vec3d());
    REQUIRE(!pawn.IsNull());
    REQUIRE(Possess(world, ai.Value(), pawn));
    const ObjectHandle pathFollowing = PathFollowingOf(world, ai.Value());
    CHECK(world.With<BrainAi>(ai.Value(), [](BrainAi& value) noexcept {
        BrainAi* const self = &value;
        CHECK(value.moveCompleted
                  .TryAddLambda(
                      [self](AiRequestId, PathFollowingResultCode) noexcept { ++self->eventCount; })
                  .IsOk());
        CHECK(!value.IsFollowingAPath());
        CHECK(value.MoveStatus() == PathFollowingStatus::Idle);
        CHECK(!value.CurrentMoveRequestId().IsValid());
        value.StopMovement();
        CHECK(value.hookCount == 0);
    }));

    int32 finishedCount = 0;
    AiRequestId finishedId;
    PathFollowingResultCode finishedCode = PathFollowingResultCode::Invalid;
    CHECK(world.With<PathFollowingComponent>(
        pathFollowing, [&](PathFollowingComponent& value) noexcept {
            CHECK(
                value.requestFinished
                    .TryAddLambda([&](AiRequestId id, const PathFollowingResult& result) noexcept {
                        ++finishedCount;
                        finishedId = id;
                        finishedCode = result.code;
                        // 알림 전에 상태를 비운다.
                        CHECK(value.Status() == PathFollowingStatus::Idle);
                    })
                    .IsOk());
            value.AbortMove(ObjectHandle{}, PathFollowingResultFlags::UserAbort);
            CHECK(finishedCount == 0);
            const AiRequestId first =
                value.RequestMoveWithImmediateFinish(PathFollowingResultCode::Success);
            CHECK(first == AiRequestId::FromValue(1));
            CHECK(finishedCount == 1 && finishedId == first);
            CHECK(finishedCode == PathFollowingResultCode::Success);
            CHECK(value.DidMoveReachGoal());
            CHECK(!value.CurrentRequestId().IsValid());
            const AiRequestId second =
                value.RequestMoveWithImmediateFinish(PathFollowingResultCode::Invalid);
            CHECK(second == AiRequestId::FromValue(2));
            CHECK(!value.DidMoveReachGoal());
            // Idle일 때만 마지막 결과를 바꿀 수 있다.
            value.SetLastMoveAtGoal(true);
            CHECK(value.DidMoveReachGoal());
        }));
    CHECK(finishedCount == 2 && finishedCode == PathFollowingResultCode::Invalid);
    CHECK(world.With<BrainAi>(ai.Value(), [](BrainAi& value) noexcept {
        CHECK(value.hookCount == 2 && value.eventCount == 2);
        CHECK(value.eventBeforeHook);
        CHECK(value.lastHookId == AiRequestId::FromValue(2));
        CHECK(value.lastHookCode == PathFollowingResultCode::Invalid);
        // Idle이면 move focus 칸은 비었다.
        CHECK(!value.FocalPointForPriority(AiFocusPriority::Move).HasValue());
    }));
}

namespace {

ObjectHandle TasksOf(World& world, ObjectHandle controller) noexcept {
    auto tasks = world.With<AiController>(
        controller, [](AiController& value) noexcept { return value.TasksComponent(); });
    return tasks ? tasks.Value() : ObjectHandle{};
}

GameplayResourceSet ClaimedOf(World& world, ObjectHandle tasks) noexcept {
    auto claimed =
        world.With<GameplayTasksComponent>(tasks, [](GameplayTasksComponent& value) noexcept {
            return value.CurrentlyClaimedResources();
        });
    return claimed ? claimed.Value() : GameplayResourceSet::All();
}

usize QueueSizeOf(World& world, ObjectHandle tasks) noexcept {
    auto size = world.With<GameplayTasksComponent>(
        tasks, [](GameplayTasksComponent& value) noexcept { return value.PriorityQueue().Size(); });
    return size ? size.Value() : usize{9999};
}

bool BrainLocked(World& world, ObjectHandle controller) noexcept {
    auto brain = world.With<AiController>(
        controller, [](AiController& value) noexcept { return value.Brain(); });
    if (!brain) {
        return false;
    }

    auto locked = world.With<BrainComponent>(
        brain.Value(), [](BrainComponent& value) noexcept { return value.IsResourceLocked(); });
    return locked && locked.Value();
}

void ClaimResource(World& world, ObjectHandle controller, GameplayTaskResourceId id,
                   bool claim) noexcept {
    CHECK(world.With<AiController>(controller, [&](AiController& value) noexcept {
        if (claim) {
            value.ClaimTaskResource(id);
        } else {
            value.UnclaimTaskResource(id);
        }
    }));
}

} // namespace

// AiRuntime 7.6절: Possess가 Pawn에 GameplayTasksComponent를 붙이고(있으면 그것), UnPossess가
// controller 소유 task를 끝내고 캐시를 비운다(component는 Pawn에 남는다). 다른 Pawn을 Possess하면
// 그 Pawn의 component다. owner hook 값.
TEST(AiController_GameplayTasksComponent) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    auto ai = world.SpawnActor<AiController>();
    REQUIRE(ai);
    const ObjectHandle pawn = SpawnPawnAt(world, Vec3d());
    const ObjectHandle other = SpawnPawnAt(world, Vec3d(500.0, 0.0, 0.0));
    REQUIRE(!pawn.IsNull() && !other.IsNull());
    auto existing = world.AddComponent<GameplayTasksComponent>(other);
    REQUIRE(existing);
    CHECK(TasksOf(world, ai.Value()).IsNull());

    REQUIRE(Possess(world, ai.Value(), pawn));
    const ObjectHandle tasks = TasksOf(world, ai.Value());
    REQUIRE(!tasks.IsNull());
    CHECK(world.FindComponent<GameplayTasksComponent>(pawn) == tasks);
    CHECK(world.With<AiController>(ai.Value(), [&](AiController& value) noexcept {
        CHECK(value.GameplayTaskOwnerActor(nullptr) == ai.Value());
        CHECK(value.GameplayTaskAvatarActor(nullptr) == pawn);
        CHECK(value.GameplayTaskDefaultPriority() == GameplayTaskPriority::Default - 1);
        CHECK(GameplayTask::ConvertToTaskOwner(world, ai.Value()) == ai.Value());
    }));

    // controller 소유 주장 task는 UnPossess가 끝낸다.
    ClaimResource(world, ai.Value(), AiResourceMovement, true);
    CHECK(ClaimedOf(world, tasks) == GameplayResourceSet::Of(AiResourceMovement));
    CHECK(
        world.With<Controller>(ai.Value(), [](Controller& value) noexcept { value.UnPossess(); }));
    CHECK(TasksOf(world, ai.Value()).IsNull());
    CHECK(ClaimedOf(world, tasks).IsEmpty());
    CHECK(QueueSizeOf(world, tasks) == 0);
    CHECK(world.FindComponent<GameplayTasksComponent>(pawn) == tasks);

    // 다시 Possess는 남은 component, 다른 Pawn은 그 Pawn의 component다.
    REQUIRE(Possess(world, ai.Value(), pawn));
    CHECK(TasksOf(world, ai.Value()) == tasks);
    REQUIRE(Possess(world, ai.Value(), other));
    CHECK(TasksOf(world, ai.Value()) == existing.Value());
}

// AiRuntime 7.6절: Logic 주장이 brain을 잠그고 해제가 푼다. 두 번 주장은 task 하나, 주장하지 않은
// 해제는 아무것도 하지 않고, 이미 끝난 주장 task의 해제는 Warning 뒤 집합에서만 뺀다.
TEST(AiController_ClaimTaskResourceLocksBrain) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    auto ai = world.SpawnActor<BrainAi>();
    REQUIRE(ai);
    const ObjectHandle pawn = SpawnPawnAt(world, Vec3d());
    REQUIRE(!pawn.IsNull());

    // Possess 전(component 없음)에는 무시한다.
    ClaimResource(world, ai.Value(), AiResourceLogic, true);
    auto before = world.With<AiController>(
        ai.Value(), [](AiController& value) noexcept { return value.ScriptClaimedResources(); });
    REQUIRE(before);
    CHECK(before.Value().IsEmpty());

    REQUIRE(Possess(world, ai.Value(), pawn));
    const ObjectHandle tasks = TasksOf(world, ai.Value());
    REQUIRE(!tasks.IsNull());
    CHECK(!BrainLocked(world, ai.Value()));
    ClaimResource(world, ai.Value(), AiResourceLogic, true);
    ClaimResource(world, ai.Value(), AiResourceLogic, true);
    CHECK(QueueSizeOf(world, tasks) == 1);
    CHECK(ClaimedOf(world, tasks) == GameplayResourceSet::Of(AiResourceLogic));
    CHECK(BrainLocked(world, ai.Value()));

    ClaimResource(world, ai.Value(), AiResourceMovement, false);
    CHECK(QueueSizeOf(world, tasks) == 1);
    ClaimResource(world, ai.Value(), AiResourceLogic, false);
    CHECK(QueueSizeOf(world, tasks) == 0);
    CHECK(ClaimedOf(world, tasks).IsEmpty());
    CHECK(!BrainLocked(world, ai.Value()));

    // 주장 task를 다른 길로 끝낸 뒤의 해제.
    ClaimResource(world, ai.Value(), AiResourceLogic, true);
    CHECK(BrainLocked(world, ai.Value()));
    CHECK(world.With<GameplayTasksComponent>(tasks, [&](GameplayTasksComponent& value) noexcept {
        value.EndAllResourceConsumingTasksOwnedBy(ai.Value());
    }));
    CHECK(!BrainLocked(world, ai.Value()));
    ClaimResource(world, ai.Value(), AiResourceLogic, false);
    auto after = world.With<AiController>(
        ai.Value(), [](AiController& value) noexcept { return value.ScriptClaimedResources(); });
    REQUIRE(after);
    CHECK(after.Value().IsEmpty());
}

} // namespace gameplay_ai_controller_tests_file
