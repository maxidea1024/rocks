#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldTypes.h>
#include <stdio.h>
#include <string.h>

// Component 보조 Tick 항목 시험이다(Docs/Design/EngineRuntime 15.6절 ERD148 — UE 추가
// FTickFunction, 천 시뮬레이션 CX7a).
using namespace rocks;
namespace world_tick_function_tests_file {

namespace {

// 실행 기록은 "<표지><hook>" 두 글자다(hook: u = OnTick, l = OnLateTick, f = OnFixedTick,
// 0–3 = OnTickFunction 번호).
constexpr uint32 MaxLog = 64;
char logText[MaxLog * 2 + 1] = {};
uint32 logCount = 0;

void Log(char tag, char hook) noexcept {
    if (logCount < MaxLog) {
        logText[logCount * 2] = tag;
        logText[logCount * 2 + 1] = hook;
        ++logCount;
        logText[logCount * 2] = '\0';
    }
}

void ResetLog() noexcept {
    logCount = 0;
    logText[0] = '\0';
}

bool LogIs(const char* expected) noexcept {
    const bool same = strcmp(logText, expected) == 0;
    if (!same) {
        printf("  log = \"%s\", expected \"%s\"\n", logText, expected);
    }

    return same;
}

// 한 프레임 delta다(Fixture 고정 스텝과 같다).
constexpr double FrameSeconds = 1.0 / 60.0;
// 두 프레임마다 도는 간격이다.
constexpr double TwoFrameInterval = 2.0 / 60.0;
// 보조 항목 번호가 없음을 뜻한다.
constexpr uint8 NoFunction = 0xff;
// 누적 delta 비교 허용 오차다(초).
constexpr double DeltaTolerance = 1e-9;

class FunctionActor final : public Actor {
    ROCKS_NATIVE_TYPE(FunctionActor, Actor, 0x6f2d81c4a95e3b07ull, 0xc4a1e95d07b38f26ull)

public:
    explicit FunctionActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryTick().tick = true;
        PrimaryTick().lateTick = true;
    }

    void Configure(char value, TickPhase phase, bool fixed) noexcept {
        tag = value;
        PrimaryTick().phase = phase;
        PrimaryTick().fixedTick = fixed;
    }

    void OnTick(const TickContext&) noexcept override {
        Log(tag, 'u');
    }

    void OnLateTick(const TickContext&) noexcept override {
        Log(tag, 'l');
    }

    void OnFixedTick(const TickContext&) noexcept override {
        Log(tag, 'f');
    }

    char tag = '?';
};

// 보조 항목 0–2를 선언한 Component다(3은 선언하지 않는다).
class FunctionComponent final : public Component {
    ROCKS_NATIVE_TYPE(FunctionComponent, Component, 0x2b97e0d4f1c6a358ull, 0x83f5a0c9d21e6b47ull)

public:
    struct Plan {
        bool wanted = false;
        TickFunctionSettings settings;
    };

    explicit FunctionComponent(Allocator& allocator) noexcept : Component(allocator) {
        PrimaryTick().tick = true;
        PrimaryTick().lateTick = true;
        DeclareTickFunction(0);
        DeclareTickFunction(1);
        DeclareTickFunction(2);
    }

    void OnRegisterTickFunctions() noexcept override {
        ++offered;
        RegisterPlan(startPlan);
    }

    void OnTick(const TickContext&) noexcept override {
        Log(tag, 'u');
        if (registerInTick) {
            registerInTick = false;
            RegisterPlan(tickPlan);
        }
    }

    void OnLateTick(const TickContext&) noexcept override {
        Log(tag, 'l');
    }

    void OnTickFunction(uint8 function, const TickContext& context) noexcept override {
        Log(tag, static_cast<char>('0' + function));
        if (function < ComponentTickFunctionCount) {
            phases[function] = context.phase;
            deltas[function] = context.deltaSeconds;
            pausedSeen[function] = context.paused;
            ++runs[function];
        }

        if (unregisterFrom == function) {
            unregisterFrom = NoFunction;
            unregisterResult = GetWorld().UnregisterTickFunction(Handle(), unregisterTarget);
        }
    }

    void OnTickEnabledChanged(bool enabled) noexcept override {
        ++tickEnabledChanges;
        lastTickEnabled = enabled;
    }

    void Want(Plan (&plan)[ComponentTickFunctionCount], uint8 function, TickPhase phase,
              bool whenPaused = false, double interval = 0.0) noexcept {
        plan[function].wanted = true;
        plan[function].settings.phase = phase;
        plan[function].settings.tickWhenPaused = whenPaused;
        plan[function].settings.intervalSeconds = interval;
    }

    // 시작 전 주 Tick 우선순위다.
    void SetPrimaryPriority(int32 priority) noexcept {
        PrimaryTick().priority = priority;
    }

    // 주 Tick tickWhenPaused를 바꾸고 다시 등록을 미룬다(FlushDeferredEditEffects가 주 hook을 새
    // handle로 다시 등록한다).
    void TogglePrimaryWhenPaused() noexcept {
        PrimaryTick().tickWhenPaused = !PrimaryTick().tickWhenPaused;
        DeferEditEffect(EditEffect::Ticks);
    }

    char tag = '?';
    Plan startPlan[ComponentTickFunctionCount];
    Plan tickPlan[ComponentTickFunctionCount];
    bool registerInTick = false;
    bool registeredAll = true;
    uint32 offered = 0;
    TickPhase phases[ComponentTickFunctionCount] = {};
    double deltas[ComponentTickFunctionCount] = {};
    bool pausedSeen[ComponentTickFunctionCount] = {};
    uint32 runs[ComponentTickFunctionCount] = {};
    uint8 unregisterFrom = NoFunction;
    uint8 unregisterTarget = 0;
    Result<void> unregisterResult = Result<void>::Success();
    uint32 tickEnabledChanges = 0;
    bool lastTickEnabled = true;

private:
    void RegisterPlan(Plan (&plan)[ComponentTickFunctionCount]) noexcept {
        for (uint8 function = 0; function < ComponentTickFunctionCount; ++function) {
            if (plan[function].wanted) {
                const bool registered =
                    GetWorld()
                        .RegisterTickFunction(Handle(), function, plan[function].settings)
                        .IsOk();
                registeredAll = registeredAll && registered;
            }
        }
    }
};

// WorldTickDependencyTests.cpp의 Fixture와 같은 수명 순서다.
struct Fixture {
    static constexpr uint32 MaxTokens = 4;

    Fixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && Register<FunctionActor>() &&
                     Register<FunctionComponent>();
        WorldDesc desc;
        desc.name = "Test";
        desc.context = {0x574f524c44ull, 11};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~Fixture() {
        world.Reset();
        while (tokenCount != 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    bool Register() noexcept {
        auto token = RegisterNativeClass<T>(types);
        if (!token || tokenCount == MaxTokens) {
            return false;
        }

        tokens[tokenCount++] = token.Value();
        return true;
    }

    bool Start() noexcept {
        return registered && world && world->Initialize().IsOk() && world->BeginPlay().IsOk();
    }

    // 지연 Spawn한 Actor다(FinishSpawning은 부르는 쪽이).
    ObjectHandle Deferred(char tag, TickPhase phase = TickPhase::PrePhysics,
                          bool fixed = false) noexcept {
        auto actor = world->SpawnActorDeferred<FunctionActor>();
        if (!actor) {
            return {};
        }

        auto configured =
            world->With<FunctionActor>(actor.Value(), [&](FunctionActor& value) noexcept {
                value.Configure(tag, phase, fixed);
            });
        return configured ? actor.Value() : ObjectHandle{};
    }

    ObjectHandle Spawn(char tag, TickPhase phase = TickPhase::PrePhysics,
                       bool fixed = false) noexcept {
        const ObjectHandle actor = Deferred(tag, phase, fixed);
        return !actor.IsNull() && world->FinishSpawning(actor) ? actor : ObjectHandle{};
    }

    ObjectHandle Add(ObjectHandle actor, char tag) noexcept {
        auto component = world->AddComponent<FunctionComponent>(actor);
        if (!component) {
            return {};
        }

        auto configured = world->With<FunctionComponent>(
            component.Value(), [tag](FunctionComponent& value) noexcept { value.tag = tag; });
        return configured ? component.Value() : ObjectHandle{};
    }

    // 시작 때 등록할 보조 항목을 정한다.
    bool WantAtStart(ObjectHandle component, uint8 function, TickPhase phase,
                     bool whenPaused = false, double interval = 0.0) noexcept {
        return world
            ->With<FunctionComponent>(component,
                                      [&](FunctionComponent& value) noexcept {
                                          value.Want(value.startPlan, function, phase, whenPaused,
                                                     interval);
                                      })
            .IsOk();
    }

    template <class Fn>
    void Read(ObjectHandle component, Fn&& function) noexcept {
        auto read = world->With<FunctionComponent>(component, function);
        CHECK(read.IsOk());
    }

    // 한 프레임을 돌리고 기록을 본다.
    bool Frame(const char* expected) noexcept {
        ResetLog();
        const bool ticked = world->Tick(FrameSeconds).IsOk();
        CHECK(ticked);
        return ticked && LogIs(expected);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[MaxTokens];
    uint32 tokenCount = 0;
    bool registered = false;
    UniquePtr<World> world;
};

bool Has(const String& text, const char* needle) noexcept {
    const StringView view = text.View();
    const usize length = strlen(needle);
    for (usize at = 0; at + length <= view.ByteCount(); ++at) {
        if (memcmp(view.Data() + at, needle, length) == 0) {
            return true;
        }
    }

    printf("  missing \"%s\" in:\n%.*s\n", needle, static_cast<int>(view.ByteCount()), view.Data());
    return false;
}

} // namespace

// 시작 처리에서 OnRegisterTickFunctions가 한 번 불리고, 거기서 등록한 항목이 첫 프레임부터 정한
// 단계에서 돈다. 해제한 뒤 다른 단계로 다시 등록할 수 있고, Playing Actor에 나중에 붙인
// Component도 한 번만 불린다.
TEST(WorldTickFunction_RunsInRegisteredPhases) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Deferred('A');
    REQUIRE(!actor.IsNull());
    const ObjectHandle c = fixture.Add(actor, 'c');
    REQUIRE(!c.IsNull());
    REQUIRE(fixture.WantAtStart(c, 0, TickPhase::PrePhysics));
    REQUIRE(fixture.WantAtStart(c, 1, TickPhase::PostPhysics));
    REQUIRE(fixture.WantAtStart(c, 2, TickPhase::LateUpdate));
    REQUIRE(world.FinishSpawning(actor));
    CHECK(fixture.Frame("Aucuc0c1Alclc2"));
    fixture.Read(c, [](FunctionComponent& value) noexcept {
        CHECK(value.offered == 1);
        CHECK(value.registeredAll);
        CHECK(value.phases[0] == TickPhase::PrePhysics);
        CHECK(value.phases[1] == TickPhase::PostPhysics);
        CHECK(value.phases[2] == TickPhase::LateUpdate);
        CHECK(value.deltas[0] == FrameSeconds);
    });
    CHECK(world.IsTickFunctionRegistered(c, 0));
    CHECK(world.IsTickFunctionRegistered(c, 2));
    CHECK(!world.IsTickFunctionRegistered(c, 3));
    CHECK(fixture.Frame("Aucuc0c1Alclc2"));

    // 설정을 바꾸려면 해제한 뒤 다시 등록한다(PreRender).
    REQUIRE(world.UnregisterTickFunction(c, 1));
    TickFunctionSettings preRender;
    preRender.phase = TickPhase::PreRender;
    REQUIRE(world.RegisterTickFunction(c, 1, preRender));
    CHECK(fixture.Frame("Aucuc0Alclc2c1"));
    fixture.Read(c, [](FunctionComponent& value) noexcept {
        CHECK(value.phases[1] == TickPhase::PreRender);
        CHECK(value.offered == 1);
    });

    // Playing Actor에 나중에 붙인 Component(시작 처리의 다른 길).
    const ObjectHandle d = fixture.Add(actor, 'd');
    REQUIRE(!d.IsNull());
    REQUIRE(fixture.WantAtStart(d, 0, TickPhase::PrePhysics));
    CHECK(fixture.Frame("Aucuc0dud0Alclc2dlc1"));
    CHECK(fixture.Frame("Aucuc0dud0Alclc2dlc1"));
    fixture.Read(d, [](FunctionComponent& value) noexcept { CHECK(value.offered == 1); });
    REQUIRE(world.Shutdown());
}

// 15.6절 오류 표: 아닌 대상·파괴 대기·번호·선언·설정·시작 전·중복·해제 오류.
TEST(WorldTickFunction_RegistrationErrors) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Deferred('A');
    REQUIRE(!actor.IsNull());
    const ObjectHandle c = fixture.Add(actor, 'c');
    REQUIRE(!c.IsNull());
    const TickFunctionSettings settings;

    // 시작 전: 선언·번호 검사가 먼저이고, 그다음 NotReady다.
    CHECK(world.RegisterTickFunction(c, 0, settings).Error() == ErrorCode::NotReady);
    CHECK(world.RegisterTickFunction(c, 3, settings).Error() == ErrorCode::InvalidArgument);
    CHECK(world.RegisterTickFunction(c, ComponentTickFunctionCount, settings).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(world.FinishSpawning(actor));
    CHECK(world.RegisterTickFunction(c, 0, settings).Error() == ErrorCode::NotReady);
    CHECK(fixture.Frame("AucuAlcl"));

    TickFunctionSettings physics;
    physics.phase = TickPhase::Physics;
    CHECK(world.RegisterTickFunction(c, 0, physics).Error() == ErrorCode::InvalidArgument);
    TickFunctionSettings outOfRange;
    outOfRange.phase = static_cast<TickPhase>(TickPhaseCount);
    CHECK(world.RegisterTickFunction(c, 0, outOfRange).Error() == ErrorCode::InvalidArgument);
    TickFunctionSettings negative;
    negative.intervalSeconds = -1.0;
    CHECK(world.RegisterTickFunction(c, 0, negative).Error() == ErrorCode::InvalidArgument);
    const double largest = NumericLimits<double>::Max();
    TickFunctionSettings infinite;
    infinite.intervalSeconds = largest * largest;
    CHECK(world.RegisterTickFunction(c, 0, infinite).Error() == ErrorCode::InvalidArgument);
    CHECK(!world.IsTickFunctionRegistered(c, 0));

    REQUIRE(world.RegisterTickFunction(c, 0, settings));
    CHECK(world.RegisterTickFunction(c, 0, settings).Error() == ErrorCode::AlreadyExists);
    CHECK(world.RegisterTickFunction(actor, 0, settings).Error() == ErrorCode::StaleHandle);
    CHECK(world.RegisterTickFunction(ObjectHandle{}, 0, settings).Error() ==
          ErrorCode::StaleHandle);
    CHECK(world.UnregisterTickFunction(ObjectHandle{}, 0).Error() == ErrorCode::StaleHandle);
    CHECK(world.UnregisterTickFunction(c, 1).Error() == ErrorCode::NotFound);
    CHECK(world.UnregisterTickFunction(c, ComponentTickFunctionCount).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!world.IsTickFunctionRegistered(ObjectHandle{}, 0));
    CHECK(!world.IsTickFunctionRegistered(c, ComponentTickFunctionCount));
    CHECK(fixture.Frame("Aucuc0Alcl"));
    REQUIRE(world.UnregisterTickFunction(c, 0));
    CHECK(world.UnregisterTickFunction(c, 0).Error() == ErrorCode::NotFound);
    CHECK(fixture.Frame("AucuAlcl"));

    // 파괴 대기: Component 자신과 소유 Actor.
    const ObjectHandle other = fixture.Spawn('B');
    REQUIRE(!other.IsNull());
    const ObjectHandle e = fixture.Add(other, 'e');
    REQUIRE(!e.IsNull());
    CHECK(fixture.Frame("AucuBueuAlclBlel"));
    REQUIRE(world.DestroyComponent(c));
    CHECK(world.RegisterTickFunction(c, 0, settings).Error() == ErrorCode::Destroyed);
    REQUIRE(world.DestroyActor(other));
    CHECK(world.RegisterTickFunction(e, 0, settings).Error() == ErrorCode::Destroyed);
    REQUIRE(world.Shutdown());
}

// 의존: 시작 전 선언, 보조 항목끼리·주 hook과, 순환 거부, 늦춤, 받지 않는 지점 거부, 덤프.
TEST(WorldTickFunction_Prerequisites) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Deferred('A');
    REQUIRE(!actor.IsNull());
    const ObjectHandle c = fixture.Add(actor, 'c');
    const ObjectHandle d = fixture.Add(actor, 'd');
    REQUIRE(!c.IsNull() && !d.IsNull());
    REQUIRE(fixture.WantAtStart(c, 0, TickPhase::PrePhysics));
    REQUIRE(fixture.WantAtStart(c, 1, TickPhase::PrePhysics));
    // 시작 전 선언: c0은 d의 OnTick 뒤, c1 뒤.
    REQUIRE(world.AddTickPrerequisite({c, TickFunctionHook(0)}, {d}));
    REQUIRE(world.AddTickPrerequisite({c, TickFunctionHook(0)}, {c, TickFunctionHook(1)}));
    CHECK(world.AddTickPrerequisite({d}, {c, TickFunctionHook(0)}).Error() ==
          ErrorCode::CycleDetected);
    REQUIRE(world.FinishSpawning(actor));
    CHECK(fixture.Frame("Aucuc1duc0Alcldl"));

    REQUIRE(world.RemoveTickPrerequisite({c, TickFunctionHook(0)}, {d}));
    CHECK(fixture.Frame("Aucuc1c0duAlcldl"));

    // 늦춤: PostPhysics Actor B 뒤에 두면 다음 프레임부터 PostPhysics에서 B 뒤.
    const ObjectHandle b = fixture.Spawn('B', TickPhase::PostPhysics, true);
    REQUIRE(!b.IsNull());
    CHECK(fixture.Frame("Aucuc1c0duBfBuAlcldlBl"));
    REQUIRE(world.AddTickPrerequisite({c, TickFunctionHook(0)}, {b}));
    CHECK(fixture.Frame("Aucuc1duBfBuc0AlcldlBl"));
    auto phase = world.GetTickEffectivePhase({c, TickFunctionHook(0)});
    REQUIRE(phase);
    CHECK(phase.Value() == TickPhase::PostPhysics);

    SystemAllocator allocator;
    String text(allocator);
    REQUIRE(world.DumpTickGraph(text));
    CHECK(Has(text, "OnTickFunction0 priority=0 interval=0 demotedFrom=PrePhysics"));
    CHECK(Has(text, "OnTickFunction1"));

    // 받지 않는 지점: Fixed와의 의존, Actor 보조 지점, 선언하지 않은 번호, 같은 지점.
    CHECK(world.AddTickPrerequisite({c, TickFunctionHook(0)}, {b, TickHook::Fixed}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(world.AddTickPrerequisite({actor, TickFunctionHook(0)}, {c}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(world.AddTickPrerequisite({c, TickFunctionHook(3)}, {d}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(world.AddTickPrerequisite({c, TickFunctionHook(0)}, {c, TickFunctionHook(0)}).Error() ==
          ErrorCode::InvalidArgument);

    REQUIRE(world.RemoveTickPrerequisite({c, TickFunctionHook(0)}, {b}));
    CHECK(fixture.Frame("Aucuc1c0duBfBuAlcldlBl"));
    REQUIRE(world.Shutdown());
}

// Tick·hook 안 등록은 다음 단계 경계부터(PrePhysics에서 등록한 PrePhysics 항목은 다음 프레임),
// 실행 중 해제는 같은 단계의 남은 실행에서 바로 빠진다.
TEST(WorldTickFunction_ChangesDuringTick) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Deferred('A');
    REQUIRE(!actor.IsNull());
    const ObjectHandle c = fixture.Add(actor, 'c');
    REQUIRE(!c.IsNull());
    REQUIRE(world.FinishSpawning(actor));
    CHECK(fixture.Frame("AucuAlcl"));

    fixture.Read(c, [](FunctionComponent& value) noexcept {
        value.Want(value.tickPlan, 0, TickPhase::PrePhysics);
        value.Want(value.tickPlan, 1, TickPhase::PostPhysics);
        value.registerInTick = true;
    });
    CHECK(fixture.Frame("Aucuc1Alcl"));
    CHECK(fixture.Frame("Aucuc0c1Alcl"));

    // c0과 c1을 같은 단계에 두고 c0이 c1을 해제한다.
    REQUIRE(world.UnregisterTickFunction(c, 1));
    REQUIRE(world.RegisterTickFunction(c, 1, TickFunctionSettings{}));
    CHECK(fixture.Frame("Aucuc0c1Alcl"));
    fixture.Read(c, [](FunctionComponent& value) noexcept {
        value.unregisterFrom = 0;
        value.unregisterTarget = 1;
    });
    CHECK(fixture.Frame("Aucuc0Alcl"));
    fixture.Read(c, [](FunctionComponent& value) noexcept {
        CHECK(value.unregisterResult.IsOk());
        CHECK(value.registeredAll);
    });
    CHECK(!world.IsTickFunctionRegistered(c, 1));
    REQUIRE(world.Shutdown());
}

// 켜짐은 Component 활성(자신·소유 Actor)을 따르고 주 Tick 켜짐과는 따로다. 주 Tick 켜짐이 바뀌면
// OnTickEnabledChanged가 한 번 불린다(같은 값은 부르지 않는다).
TEST(WorldTickFunction_FollowsComponentActivation) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Deferred('A');
    REQUIRE(!actor.IsNull());
    const ObjectHandle c = fixture.Add(actor, 'c');
    REQUIRE(!c.IsNull());
    REQUIRE(fixture.WantAtStart(c, 0, TickPhase::PrePhysics));
    REQUIRE(fixture.WantAtStart(c, 1, TickPhase::LateUpdate));
    REQUIRE(world.FinishSpawning(actor));
    CHECK(fixture.Frame("Aucuc0Alclc1"));

    auto setComponentEnabled = [&](bool enabled) noexcept {
        auto changed = world.With<Component>(
            c, [enabled](Component& value) noexcept { return value.SetEnabled(enabled); });
        CHECK(changed.IsOk());
    };
    auto setActorEnabled = [&](bool enabled) noexcept {
        auto changed = world.With<Actor>(
            actor, [enabled](Actor& value) noexcept { return value.SetEnabled(enabled); });
        CHECK(changed.IsOk());
    };
    setComponentEnabled(false);
    CHECK(fixture.Frame("AuAl"));
    setComponentEnabled(true);
    CHECK(fixture.Frame("Aucuc0Alclc1"));
    setActorEnabled(false);
    CHECK(fixture.Frame(""));
    setActorEnabled(true);
    CHECK(fixture.Frame("Aucuc0Alclc1"));

    auto setTick = [&](bool enabled) noexcept {
        auto changed = world.With<Component>(
            c, [enabled](Component& value) noexcept { return value.SetTickEnabled(enabled); });
        CHECK(changed.IsOk());
    };
    setTick(false);
    CHECK(fixture.Frame("Auc0Alc1"));
    fixture.Read(c, [](FunctionComponent& value) noexcept {
        CHECK(value.tickEnabledChanges == 1);
        CHECK(!value.lastTickEnabled);
    });
    setTick(false);
    fixture.Read(c,
                 [](FunctionComponent& value) noexcept { CHECK(value.tickEnabledChanges == 1); });
    setTick(true);
    fixture.Read(c, [](FunctionComponent& value) noexcept {
        CHECK(value.tickEnabledChanges == 2);
        CHECK(value.lastTickEnabled);
    });
    CHECK(fixture.Frame("Aucuc0Alclc1"));
    REQUIRE(world.Shutdown());
}

// pause 중에는 tickWhenPaused인 항목만 unscaled delta로 돌고, interval은 누적 delta로 돈다.
TEST(WorldTickFunction_PauseAndInterval) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Deferred('A');
    REQUIRE(!actor.IsNull());
    const ObjectHandle c = fixture.Add(actor, 'c');
    REQUIRE(!c.IsNull());
    REQUIRE(fixture.WantAtStart(c, 0, TickPhase::PrePhysics));
    REQUIRE(fixture.WantAtStart(c, 1, TickPhase::PostPhysics, true));
    REQUIRE(fixture.WantAtStart(c, 2, TickPhase::PreRender, false, TwoFrameInterval));
    REQUIRE(world.FinishSpawning(actor));
    CHECK(fixture.Frame("Aucuc0c1Alcl"));
    CHECK(fixture.Frame("Aucuc0c1Alclc2"));
    fixture.Read(c, [](FunctionComponent& value) noexcept {
        CHECK(value.deltas[2] > TwoFrameInterval - DeltaTolerance &&
              value.deltas[2] < TwoFrameInterval + DeltaTolerance);
    });
    CHECK(fixture.Frame("Aucuc0c1Alcl"));
    CHECK(fixture.Frame("Aucuc0c1Alclc2"));

    world.SetPaused(true);
    CHECK(fixture.Frame("c1"));
    fixture.Read(c, [](FunctionComponent& value) noexcept {
        CHECK(value.pausedSeen[1]);
        CHECK(value.deltas[1] == FrameSeconds);
        CHECK(value.runs[0] == 4);
    });
    world.SetPaused(false);
    CHECK(fixture.Frame("Aucuc0c1Alcl"));
    fixture.Read(c, [](FunctionComponent& value) noexcept { CHECK(!value.pausedSeen[1]); });
    REQUIRE(world.Shutdown());
}

// Component가 Tick에서 빠지는 경로(파괴·소유 Actor 파괴)가 보조 항목도 함께 푼다. 파괴된 지점의
// 의존 선언은 거부된다.
TEST(WorldTickFunction_LifetimeEndsWithComponent) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Deferred('A');
    REQUIRE(!actor.IsNull());
    const ObjectHandle c = fixture.Add(actor, 'c');
    const ObjectHandle d = fixture.Add(actor, 'd');
    REQUIRE(!c.IsNull() && !d.IsNull());
    REQUIRE(fixture.WantAtStart(c, 0, TickPhase::PrePhysics));
    REQUIRE(fixture.WantAtStart(c, 2, TickPhase::PreRender));
    REQUIRE(world.AddTickPrerequisite({c, TickFunctionHook(0)}, {d}));
    REQUIRE(world.FinishSpawning(actor));
    CHECK(fixture.Frame("Aucuduc0Alcldlc2"));
    // A 둘 + c 둘 + 보조 둘 + d 둘.
    CHECK(world.Stats().ticks.registered == 8);

    REQUIRE(world.DestroyComponent(c));
    // 파괴 표시 때 바로 푼다(프레임 끝 정리를 기다리지 않는다).
    CHECK(!world.IsTickFunctionRegistered(c, 0));
    CHECK(!world.IsTickFunctionRegistered(c, 2));
    CHECK(fixture.Frame("AuduAldl"));
    CHECK(world.Stats().ticks.registered == 4);
    CHECK(!world.IsTickFunctionRegistered(c, 0));
    CHECK(!world.AddTickPrerequisite({c, TickFunctionHook(0)}, {d}).IsOk());

    // 소유 Actor 파괴.
    const ObjectHandle other = fixture.Deferred('B');
    REQUIRE(!other.IsNull());
    const ObjectHandle e = fixture.Add(other, 'e');
    REQUIRE(!e.IsNull());
    REQUIRE(fixture.WantAtStart(e, 1, TickPhase::PostPhysics));
    REQUIRE(world.FinishSpawning(other));
    CHECK(fixture.Frame("AuduBueue1AldlBlel"));
    CHECK(world.Stats().ticks.registered == 9);
    REQUIRE(world.DestroyActor(other));
    CHECK(!world.IsTickFunctionRegistered(e, 1));
    CHECK(fixture.Frame("AuduAldl"));
    CHECK(world.Stats().ticks.registered == 4);

    // World API를 거치지 않은 파괴(우회 파괴)는 다음 Tick 정리가 보조 항목도 푼다.
    const ObjectHandle f = fixture.Add(actor, 'f');
    REQUIRE(!f.IsNull());
    REQUIRE(fixture.WantAtStart(f, 0, TickPhase::PrePhysics));
    CHECK(fixture.Frame("Audufuf0Aldlfl"));
    CHECK(world.Stats().ticks.registered == 7);
    REQUIRE(world.Objects().RequestDestroy(world.Access(), f));
    REQUIRE(world.Tick(FrameSeconds));
    CHECK(fixture.Frame("AuduAldl"));
    CHECK(world.Stats().ticks.registered == 4);
    CHECK(!world.IsTickFunctionRegistered(f, 0));

    // World 종료 뒤 등록이 남지 않는다.
    REQUIRE(world.Shutdown());
    CHECK(world.Stats().ticks.registered == 0);
}

// 같은 Component 주 Tick과 보조 항목, 다른 Component 주 Tick 사이 의존(천 시작 항목 형태). 주
// hook이 새 handle로 다시 등록돼도, 보조 항목을 해제했다가 다시 등록해도 간선이 남는다.
TEST(WorldTickFunction_PrimaryHookDependencies) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Deferred('A');
    REQUIRE(!actor.IsNull());
    const ObjectHandle c = fixture.Add(actor, 'c');
    const ObjectHandle d = fixture.Add(actor, 'd');
    REQUIRE(!c.IsNull() && !d.IsNull());
    // c0은 우선순위 −1, d 주 Tick은 −2라 의존이 없으면 맨 앞이다(d Late도 −2라 Late 맨 앞이다).
    TickFunctionSettings early;
    early.priority = -1;
    fixture.Read(c, [&](FunctionComponent& value) noexcept {
        value.startPlan[0].wanted = true;
        value.startPlan[0].settings = early;
    });
    fixture.Read(d, [](FunctionComponent& value) noexcept { value.SetPrimaryPriority(-2); });
    REQUIRE(world.AddTickPrerequisite({c, TickFunctionHook(0)}, {c, TickHook::Update}));
    REQUIRE(world.AddTickPrerequisite({d, TickHook::Update}, {c, TickFunctionHook(0)}));
    REQUIRE(world.FinishSpawning(actor));
    CHECK(fixture.Frame("Aucuc0dudlAlcl"));

    // c 주 hook을 새 handle로 다시 등록한다. 간선이 없으면 c0·du가 cu 앞에 온다.
    fixture.Read(c, [](FunctionComponent& value) noexcept { value.TogglePrimaryWhenPaused(); });
    world.FlushDeferredEditEffects();
    CHECK(fixture.Frame("Aucuc0dudlAlcl"));

    // 보조 항목을 다시 등록하면 새 주 hook handle에 다시 건다.
    REQUIRE(world.UnregisterTickFunction(c, 0));
    REQUIRE(world.RegisterTickFunction(c, 0, early));
    CHECK(fixture.Frame("Aucuc0dudlAlcl"));
    REQUIRE(world.Shutdown());
}

} // namespace world_tick_function_tests_file
