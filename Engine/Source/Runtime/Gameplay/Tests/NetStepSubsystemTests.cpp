#include <Base/InitializerList.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Gameplay/NetStepSubsystem.h>
#include <ReflectionTestFixtures/NetInputFixture.generated.h>
#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldTypes.h>
#include <stdio.h>

// 네트워크 없이 도는 스텝과, 네트워크가 꽂는 자리의 시험이다(Docs/Design/GameNetworking 9.21절).
using namespace rocks;
namespace net_step_subsystem_tests_file {

namespace {

using reflection_fixture::InputMove;

constexpr double StepSeconds = 1.0 / 60.0;
constexpr uint32 MaxLog = 64;
// "<표지><한 일>"이 이어진다: p = ProduceInput, n = NetStep, c = CaptureState, x = Fixed hook.
char logText[MaxLog * 2 + 1];
uint32 logCount = 0;

void Record(char tag, char what) noexcept {
    if (logCount < MaxLog) {
        logText[logCount * 2] = tag;
        logText[logCount * 2 + 1] = what;
        logText[++logCount * 2] = '\0';
    }
}

void ClearLog() noexcept {
    logCount = 0;
    logText[0] = '\0';
}

// 앞의 기록과 견주고 비운다.
bool LogIs(const char* expected) noexcept {
    const bool same = StringView(logText) == StringView(expected);
    if (!same) {
        printf("  log: %s\n", logText);
    }

    ClearLog();
    return same;
}

struct Steps : public NetSteppable {
    NetInputType InputType() const noexcept override {
        return inputType;
    }

    void ProduceInput(void* input) noexcept override {
        auto& move = *static_cast<InputMove*>(input);
        // 지난 스텝에 채운 것이 남지 않는다.
        CHECK((!move.jump && move.forward == 0.0f && move.throttle == 0.25f));
        Record(tag, 'p');
        move.forward = 1.0f;
        move.jump = jump;
        jump = false;
    }

    void NetStep(const NetStepContext& context) noexcept override {
        Record(tag, 'n');
        last = context;
        if (inputType.id != TypeId{}) {
            forward += context.Input<InputMove>().forward;
            jumps += context.Input<InputMove>().jump ? 1 : 0;
        }

        if (onStep != nullptr) {
            onStep(*this);
        }
    }

    void CaptureState() noexcept override {
        Record(tag, 'c');
    }

    void OnPredictionCancelled(NetEventKey key) noexcept override {
        Record(tag, static_cast<char>(key.kind));
    }

    bool IsSameState(StringView field, Span<const uint8> ours,
                     Span<const uint8> theirs) const noexcept override {
        return field == "state" && ours.Size() == theirs.Size();
    }

    void RestoreState() noexcept override {
        Record(tag, 'r');
        if (onRestore != nullptr) {
            onRestore(*this);
        }
    }

    bool MovesRoot() const noexcept override {
        return movesRoot;
    }

    ObjectHandle ViewRoot() const noexcept override {
        return viewRoot;
    }

    char tag = '?';
    NetInputType inputType = NetInputType::Of<InputMove>();
    bool movesRoot = false;
    ObjectHandle viewRoot;
    bool jump = false;
    uint32 jumps = 0;
    float forward = 0.0f;
    NetStepContext last;
    void (*onStep)(Steps& self) noexcept = nullptr;
    void (*onRestore)(Steps& self) noexcept = nullptr;

protected:
    ~Steps() = default;
};

class StepActor final : public Actor, public Steps {
    ROCKS_NATIVE_TYPE(StepActor, Actor, 0x3c91d7a05be24f68ull, 0x8f16a2c9037de4b5ull)

public:
    explicit StepActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryTick().fixedTick = true;
    }

    void OnStart() noexcept override {
        if (registers) {
            CHECK(GetWorld().GetSubsystem<NetStepSubsystem>()->Register(*this));
        }
    }

    void OnFixedTick(const TickContext&) noexcept override {
        Record(tag, 'x');
    }

    bool registers = true;
};

class StepPart final : public Component, public Steps {
    ROCKS_NATIVE_TYPE(StepPart, Component, 0x71be04c83fa95d26ull, 0xa25d8f61ce30974bull)

public:
    explicit StepPart(Allocator& allocator) noexcept : Component(allocator) {
    }

    void OnStart() noexcept override {
        CHECK(GetWorld().GetSubsystem<NetStepSubsystem>()->Register(*this));
    }
};

// 물리를 돌리지 않고 시뮬레이션한다고 답한다.
class SimulatedBody final : public PrimitiveComponent {
    ROCKS_NATIVE_TYPE(SimulatedBody, PrimitiveComponent, 0x15e8c07bd32f4a96ull,
                      0xbf4702d96c81ea35ull)

public:
    explicit SimulatedBody(Allocator& allocator) noexcept : PrimitiveComponent(allocator) {
    }

    bool IsSimulatingPhysics() const noexcept override {
        return simulates;
    }

    bool simulates = true;
};

struct Fixture {
    explicit Fixture(bool hasAuthority = true) noexcept
        : types(allocator), modules(types, allocator) {
        ClearLog();
        CHECK(RegisterWorldTypes(modules));
        Keep(GeneratedType<reflection_fixture::ReplicatedStance>::Register(types));
        Keep(GeneratedType<InputMove>::Register(types));
        Keep(GeneratedType<reflection_fixture::InputPress>::Register(types));
        Keep(RegisterNativeClass<StepActor>(types));
        Keep(RegisterNativeClass<StepPart>(types));
        Keep(RegisterNativeClass<SimulatedBody>(types));
        subsystems[0] = NetStepSubsystem::Type();
        WorldDesc desc;
        desc.name = "Steps";
        desc.hasAuthority = hasAuthority;
        desc.context = {0x53544550ull, 3};
        desc.timeStep = {StepSeconds, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        ROCKS_ASSERT(created);
        world = Move(created.Value());
        ROCKS_ASSERT(world->Initialize() && world->BeginPlay());
        steps = world->GetSubsystem<NetStepSubsystem>();
        ROCKS_ASSERT(steps != nullptr);
    }

    ~Fixture() {
        CHECK(world->Shutdown());
        world.Reset();
        while (tokenCount != 0) {
            CHECK(types.Unregister(tokens[--tokenCount]));
        }

        CHECK(modules.Unregister());
    }

    void Keep(Result<TypeRegistrationToken> token) noexcept {
        ROCKS_ASSERT(token);
        tokens[tokenCount++] = token.Value();
    }

    ObjectHandle Spawn(char tag, bool registers = true) noexcept {
        auto actor = world->SpawnActorDeferred<StepActor>();
        ROCKS_ASSERT(actor);
        CHECK(world->With<StepActor>(actor.Value(), [&](StepActor& value) noexcept {
            value.tag = tag;
            value.registers = registers;
        }));
        CHECK(world->FinishSpawning(actor.Value()));
        return actor.Value();
    }

    ObjectHandle AddPart(ObjectHandle actor, char tag) noexcept {
        auto part = world->AddComponent<StepPart>(actor);
        ROCKS_ASSERT(part);
        CHECK(world->With<StepPart>(part.Value(),
                                    [&](StepPart& value) noexcept { value.tag = tag; }));
        return part.Value();
    }

    void Tick(double count = 1.0) noexcept {
        CHECK(world->Tick(count * StepSeconds));
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[6];
    uint32 tokenCount = 0;
    WorldSubsystemType subsystems[1];
    UniquePtr<World> world;
    NetStepSubsystem* steps = nullptr;
};

// 세션이 맡는 자리다. group만 스스로 돌리고 나머지를 맡긴다.
struct Driver final : public NetStepDriver {
    void RunStep(NetStepSubsystem& steps, const TickContext& context) noexcept override {
        ++calls;
        const NetStepContext step{.tick = 1'000 + context.fixedStepIndex,
                                  .flags = NetStepFlags::Authority,
                                  .randomSeed = 7};
        if (!group.IsNull()) {
            auto* input =
                static_cast<InputMove*>(steps.ResetInput(group, GeneratedType<InputMove>::Id()));
            if (input != nullptr) {
                input->forward = 10.0f;
            }

            ran = steps.Step(group, step);
            CHECK(!steps.Step(group, step)); // 한 스텝에 한 번이다
        }

        if (runsRest) {
            steps.StepRest(step);
        }
    }

    void EndStep(NetStepSubsystem&, const TickContext&) noexcept override {
        ++ends;
        if (recordsEnd) {
            Record('.', 'e');
        }
    }

    ObjectHandle group;
    uint32 calls = 0;
    uint32 ends = 0;
    bool recordsEnd = false;
    bool ran = false;
    bool runsRest = true;
};

} // namespace

// 입력을 모두 만든 뒤 등록한 차례로 돈다. Fixed hook보다 앞이고 CaptureState는 맨 뒤다.
TEST(NetStep_RunsEveryStepInTheRegisteredOrder) {
    Fixture fixture;
    const ObjectHandle first = fixture.Spawn('A');
    const ObjectHandle part = fixture.AddPart(first, 'b');
    const ObjectHandle second = fixture.Spawn('C');
    fixture.Tick();
    const uint64 begun = fixture.world->Clock().FixedStepCount();
    ClearLog();

    CHECK(fixture.world->With<StepActor>(first, [](StepActor& actor) noexcept {
        actor.jump = true;
        actor.forward = 0.0f;
    }));
    fixture.Tick(2.0);
    const bool partFirst = logText[0] == 'b'; // 시작하는 차례는 World가 정한다
    CHECK(LogIs(partFirst ? "bpApCpbnAnCnAxCxbcAcCcbpApCpbnAnCnAxCxbcAcCc"
                          : "ApbpCpAnbnCnAxCxAcbcCcApbpCpAnbnCnAxCxAcbcCc"));

    uint64 seeds[2]{};
    CHECK(fixture.world->With<StepActor>(first, [&](StepActor& actor) noexcept {
        CHECK((actor.jumps == 1 && actor.forward == 2.0f)); // 스텝 둘에서 눌림은 한 번
        const NetStepContext& last = actor.last;
        CHECK((last.tick == begun + 2 && last.deltaSeconds == static_cast<float>(StepSeconds)));
        CHECK(last.stepTimeSeconds == static_cast<double>(begun + 2) * StepSeconds);
        CHECK((last.Has(NetStepFlags::Authority) && last.Has(NetStepFlags::FirstRun)));
        CHECK((last.Has(NetStepFlags::InputReal) && last.Has(NetStepFlags::Standalone)));
        CHECK(!last.Has(NetStepFlags::Resimulating));
        CHECK(last.Random(1) == last.Random(1));
        CHECK(last.Random(1) != last.Random(2));
        seeds[0] = last.randomSeed;
    }));
    CHECK(fixture.world->With<StepActor>(
        second, [&](StepActor& actor) noexcept { seeds[1] = actor.last.randomSeed; }));
    CHECK(seeds[0] != seeds[1]);

    // 스텝이 없는 frame과 멈춘 동안에는 돌지 않는다.
    fixture.Tick(0.25);
    CHECK(LogIs(""));
    fixture.world->SetPaused(true);
    fixture.Tick();
    CHECK(LogIs(""));
    fixture.world->SetPaused(false);

    uint32 members = 0;
    fixture.steps->ForEachOf(first, [&](ObjectHandle object, TypeId input) noexcept {
        CHECK(((object == first || object == part) && input == GeneratedType<InputMove>::Id()));
        ++members;
    });
    CHECK(members == 2);
    fixture.steps->ForEachOf(part, [&](ObjectHandle, TypeId) noexcept { ++members; });
    CHECK(members == 2);
}

// 꺼졌거나 파괴됐거나 풀린 것은 돌지 않고, 다시 켜면 이어 돈다.
TEST(NetStep_LeavesOutWhatIsOffOrGone) {
    Fixture fixture;
    const ObjectHandle first = fixture.Spawn('A');
    const ObjectHandle part = fixture.AddPart(first, 'b');
    const ObjectHandle second = fixture.Spawn('C');
    const ObjectHandle third = fixture.Spawn('D');
    fixture.Tick();
    CHECK(fixture.world->With<StepPart>(
        part, [](StepPart& value) noexcept { return value.SetEnabled(false); }));
    CHECK(fixture.world->With<StepActor>(
        second, [](StepActor& value) noexcept { return value.SetEnabled(false); }));
    ClearLog();
    fixture.Tick();
    CHECK(LogIs("ApDpAnDnAxDxAcDc"));

    // Actor가 꺼지면 그 Component도 돌지 않는다.
    CHECK(fixture.world->With<StepPart>(
        part, [](StepPart& value) noexcept { return value.SetEnabled(true); }));
    CHECK(fixture.world->With<StepActor>(
        first, [](StepActor& value) noexcept { return value.SetEnabled(false); }));
    CHECK(fixture.world->With<StepActor>(
        second, [](StepActor& value) noexcept { return value.SetEnabled(true); }));
    ClearLog();
    fixture.Tick();
    CHECK(LogIs("CpDpCnDnCxDxCcDc"));
    CHECK(fixture.world->With<StepActor>(
        first, [](StepActor& value) noexcept { return value.SetEnabled(true); }));

    fixture.steps->Unregister(third);
    fixture.steps->Unregister(third);
    CHECK(!fixture.steps->IsRegistered(third));
    fixture.steps->ForEachOf(third, [](ObjectHandle, TypeId) noexcept { CHECK(false); });
    CHECK(fixture.world->DestroyComponent(part));
    CHECK(fixture.world->DestroyActor(second));
    ClearLog();
    fixture.Tick();
    CHECK(LogIs("ApAnAxDxAc"));
    fixture.Tick();
    CHECK(LogIs("ApAnAxDxAc"));
    CHECK((fixture.steps->IsRegistered(first) && !fixture.steps->IsRegistered(part)));
    CHECK(!fixture.steps->IsRegistered(second));
    fixture.steps->ForEachOf(second, [](ObjectHandle, TypeId) noexcept { CHECK(false); });

    // 풀린 것은 다시 등록할 수 있다.
    CHECK(fixture.world->With<StepActor>(
        third, [&](StepActor& value) noexcept { return fixture.steps->Register(value); }));
    fixture.Tick();
    CHECK(LogIs("ApDpAnDnAxDxAcDc"));
}

// 스텝 안에서 등록을 바꿔도 그 스텝의 차례가 흔들리지 않는다.
TEST(NetStep_AllowsChangesWhileStepping) {
    Fixture fixture;
    const ObjectHandle first = fixture.Spawn('A');
    static ObjectHandle other;
    static ObjectHandle late[20];
    other = fixture.Spawn('B');
    for (ObjectHandle& actor : late) {
        actor = fixture.Spawn('l', false);
    }

    fixture.Tick();
    CHECK(fixture.world->With<StepActor>(first, [](StepActor& actor) noexcept {
        actor.onStep = [](Steps& self) noexcept {
            self.onStep = nullptr;
            auto& owner = static_cast<StepActor&>(self);
            auto& steps = *owner.GetWorld().GetSubsystem<NetStepSubsystem>();
            steps.Unregister(other);
            steps.Unregister(owner.Handle());
            CHECK(steps.Register(owner)); // 이미 돌았다. 다음 스텝부터 맨 뒤다
            for (ObjectHandle actor : late) {
                CHECK(owner.GetWorld().With<StepActor>(actor, [&](StepActor& value) noexcept {
                    value.inputType = {};
                    return steps.Register(value);
                }));
            }
        };
    }));
    ClearLog();
    fixture.Tick();
    CHECK((logCount > 3 && logText[4] == 'A' && logText[5] == 'n' && logText[7] == 'x'));
    CHECK(fixture.steps->IsRegistered(first));
    ClearLog();
    CHECK(fixture.world->With<StepActor>(
        late[19], [](StepActor& value) noexcept { CHECK(value.last.tick == 0); }));
    fixture.Tick();
    CHECK((logText[0] == 'A' && logText[1] == 'p' && logText[3] == 'n' && logText[2] == 'A'));
    CHECK(fixture.world->With<StepActor>(late[19], [](StepActor& value) noexcept {
        CHECK((value.last.tick != 0 && value.last.input == nullptr));
    }));
    ClearLog();
}

// 세션이 맡은 것이 스텝에서 등록한 것은 나머지를 돌릴 때에도 다음 스텝을 기다린다.
TEST(NetStep_StartsWhatTheSessionRegistersInTheNextStep) {
    Fixture fixture;
    const ObjectHandle mine = fixture.Spawn('A');
    static ObjectHandle late;
    late = fixture.Spawn('B', false);
    fixture.Tick();
    Driver driver;
    driver.group = mine;
    fixture.steps->SetDriver(&driver);
    CHECK(fixture.world->With<StepActor>(mine, [](StepActor& actor) noexcept {
        actor.onStep = [](Steps& self) noexcept {
            self.onStep = nullptr;
            auto& owner = static_cast<StepActor&>(self);
            auto& steps = *owner.GetWorld().GetSubsystem<NetStepSubsystem>();
            steps.Unregister(owner.Handle());
            CHECK(steps.Register(owner));
            CHECK(owner.GetWorld().With<StepActor>(
                late, [&](StepActor& value) noexcept { return steps.Register(value); }));
        };
    }));
    ClearLog();
    fixture.Tick();
    CHECK(LogIs("AnAxBx"));
    fixture.Tick();
    CHECK(LogIs("AnBpBnAxBxAcBc"));
    fixture.steps->SetDriver(nullptr);
}

// 어긋난 예측을 고치는 세션은 이미 돈 객체를 다시 돌리고 상태를 담고 놓는다.
TEST(NetStep_RunsAgainForTheSession) {
    Fixture fixture;
    const ObjectHandle mine = fixture.Spawn('A');
    const ObjectHandle other = fixture.Spawn('B');
    fixture.Tick();
    Driver driver;
    driver.group = mine;
    driver.recordsEnd = true;
    fixture.steps->SetDriver(&driver);
    ClearLog();
    fixture.Tick(2.0);
    // 모두의 상태를 담은 뒤에 끝을 알린다.
    CHECK(LogIs("AnBpBnAxBxAcBc.eAnBpBnAxBxAcBc.e"));
    CHECK((driver.calls == 2 && driver.ends == 2));

    const NetStepContext again{.tick = 7, .flags = NetStepFlags::Resimulating};
    CHECK(!fixture.steps->Step(mine, again));
    for (uint32 tick = 0; tick < 2; ++tick) {
        fixture.steps->BeginRerun();
        CHECK(fixture.steps->ResetInput(mine, GeneratedType<InputMove>::Id()) != nullptr);
        CHECK(fixture.steps->Step(mine, again));
        CHECK(!fixture.steps->Step(mine, again));
        CHECK((fixture.steps->Capture(mine) && fixture.steps->Restore(mine)));
    }

    CHECK(LogIs("AnAcArAnAcAr"));
    CHECK(fixture.world->With<StepActor>(
        mine, [](StepActor& actor) noexcept { CHECK(actor.last.tick == 7); }));

    CHECK(fixture.world->With<StepActor>(
        other, [](StepActor& value) noexcept { return value.SetEnabled(false); }));
    fixture.steps->BeginRerun();
    CHECK((!fixture.steps->Capture(other) && !fixture.steps->Restore(other)));
    fixture.steps->Unregister(mine);
    CHECK((!fixture.steps->Capture(mine) && !fixture.steps->Restore(mine)));
    CHECK(LogIs(""));
    fixture.steps->SetDriver(nullptr);
}

// 미룬 함수와 거둘 일은 모두 다시 돈 뒤에 온다. 그만둔 재실행에서는 아무것도 오지 않고, 다음
// 재실행이 다시 알린다.
TEST(NetStep_TellsWhatARerunUndidOnlyWhenItIsOver) {
    Fixture fixture;
    const ObjectHandle mine = fixture.Spawn('A');
    const ObjectHandle other = fixture.Spawn('B');
    static bool happens = true;
    happens = true;
    for (const ObjectHandle actor : {mine, other}) {
        CHECK(fixture.world->With<StepActor>(actor, [](StepActor& value) noexcept {
            value.onStep = [](Steps& self) noexcept {
                // 첫 실행에는 '1', 다시 돌 때는 '2'의 일이 난다.
                if (self.last.Once({static_cast<uint32>(happens ? '1' : '2')})) {
                    self.last.Defer([&self]() noexcept { Record(self.tag, 'd'); });
                }
            };
        }));
    }

    fixture.Tick(4.0);
    const uint64 newest = fixture.world->Clock().FixedStepCount();
    CHECK(
        LogIs("ApBpAnAdBnBdAxBxAcBcApBpAnAdBnBdAxBxAcBcApBpAnAdBnBdAxBxAcBcApBpAnAdBnBdAxBxAcBc"));
    const auto rerun = [&](bool isOver) noexcept {
        fixture.steps->BeginRepair(newest - 3);
        CHECK(!fixture.steps->IsStepping());
        for (uint64 tick = newest - 2; tick <= newest; ++tick) {
            fixture.steps->BeginRerun();
            CHECK(fixture.steps->Step(mine, {.tick = tick, .flags = NetStepFlags::Resimulating}));
        }

        fixture.steps->EndRepair(isOver);
    };
    rerun(true); // 같은 일이 다시 났다
    CHECK(LogIs("AnAnAn"));
    happens = false;
    rerun(false);
    CHECK(LogIs("AnAnAn"));
    // 상태의 바로 뒤 tick은 확인된 것으로 치고, 가장 새 것은 다음 스텝을 기다린다.
    rerun(true);
    CHECK(LogIs("AnAnAnA1AdAdAd"));
    fixture.Tick();
    CHECK(LogIs("ApBpAnAdBnBdAxBxAcBcA1"));

    // 맡긴 사이에 꺼지거나 풀린 것은 돌지 않는다.
    happens = true;
    fixture.steps->BeginRepair(newest);
    fixture.steps->BeginRerun();
    CHECK(fixture.steps->Step(mine, {.tick = newest + 1, .flags = NetStepFlags::Resimulating}));
    fixture.steps->Unregister(mine);
    fixture.steps->EndRepair(true);
    CHECK(LogIs("An"));
    CHECK((!fixture.steps->IsSameState(mine, "state", {}, {})));
    CHECK((fixture.steps->IsSameState(other, "state", {}, {})));
    CHECK((!fixture.steps->IsSameState(other, "other", {}, {})));
}

// 루트를 옮기는 것은 등록할 때 정하고, 물리가 옮기는 루트는 받지 않는다.
TEST(NetStep_KnowsWhoMovesTheRoot) {
    Fixture fixture;
    const ObjectHandle actor = fixture.Spawn('A', false);
    const ObjectHandle part = fixture.AddPart(actor, 'b');
    fixture.Tick(); // part가 시작해 스스로 등록한다
    const auto add = [&]() noexcept {
        auto added = fixture.world->With<StepActor>(actor, [&](StepActor& value) noexcept {
            value.movesRoot = true;
            return fixture.steps->Register(value);
        });
        return added ? ErrorCode::None : added.Error();
    };
    auto body = fixture.world->AddComponent<SimulatedBody>(actor);
    REQUIRE(body);
    CHECK(fixture.world->With<StepActor>(
        actor, [&](StepActor& value) noexcept { return value.SetRootComponent(body.Value()); }));
    CHECK(add() == ErrorCode::Unsupported);
    CHECK(!fixture.steps->IsRegistered(actor));
    CHECK(fixture.world->With<SimulatedBody>(
        body.Value(), [](SimulatedBody& value) noexcept { value.simulates = false; }));
    CHECK(add() == ErrorCode::None);
    CHECK(fixture.steps->FindMovedRoot(actor) == actor);
    CHECK((fixture.steps->IsRegistered(part) && fixture.steps->FindMovedRoot(part).IsNull()));
    fixture.steps->Unregister(actor);
    CHECK(fixture.steps->FindMovedRoot(actor).IsNull());
}

// 스텝 안에서 파괴된 것은 그 뒤로 돌지 않는다.
TEST(NetStep_StopsWhatIsDestroyedWhileStepping) {
    Fixture fixture;
    const ObjectHandle first = fixture.Spawn('A');
    static ObjectHandle target;
    target = fixture.Spawn('B');
    fixture.Tick();
    CHECK(fixture.world->With<StepActor>(first, [](StepActor& actor) noexcept {
        actor.onStep = [](Steps& self) noexcept {
            self.onStep = nullptr;
            CHECK(static_cast<StepActor&>(self).GetWorld().DestroyActor(target));
        };
    }));
    ClearLog();
    fixture.Tick();
    CHECK(LogIs("ApBpAnAxAc"));
}

// 클라이언트에서는 세션이 맡지 않은 복제 객체를 돌리지 않는다.
TEST(NetStep_LeavesReplicatedObjectsToTheSession) {
    Fixture fixture(false);
    const ObjectHandle local = fixture.Spawn('A');
    const ObjectHandle received = fixture.Spawn('B');
    CHECK(fixture.world->MarkActorReceived(received));
    fixture.Tick();
    ClearLog();
    fixture.Tick();
    CHECK(LogIs("ApAnAxBxAc"));
    Driver driver;
    driver.group = received;
    fixture.steps->SetDriver(&driver);
    fixture.Tick();
    CHECK(LogIs("BnApAnAxBxAcBc"));
    fixture.steps->SetDriver(nullptr);
    CHECK(fixture.world->With<StepActor>(
        local, [](StepActor& actor) noexcept { CHECK(actor.jumps == 0); }));
}

TEST(NetStep_RefusesWhatCannotBeStepped) {
    Fixture fixture;
    const ObjectHandle actor = fixture.Spawn('A', false);
    fixture.Tick();
    const auto registerWith = [&](NetInputType input) noexcept {
        return fixture.world->With<StepActor>(actor, [&](StepActor& value) noexcept {
            value.inputType = input;
            return fixture.steps->Register(value);
        });
    };
    CHECK(registerWith({TypeId{1, 2}}).Error() == ErrorCode::NotFound);
    CHECK(registerWith(NetInputType::Of<reflection_fixture::InputPress>()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!fixture.steps->IsRegistered(actor));
    CHECK(fixture.steps->FindInputType(actor) == nullptr);
    CHECK(registerWith(NetInputType::Of<InputMove>()));
    CHECK(registerWith(NetInputType::Of<InputMove>()).Error() == ErrorCode::AlreadyExists);
    REQUIRE(fixture.steps->FindInputType(actor) != nullptr);
    CHECK(*fixture.steps->FindInputType(actor) == NetInputType::Of<InputMove>().id);
    fixture.steps->Unregister({});
    CHECK(fixture.steps->IsRegistered(actor));
}

// 세션이 있으면 맡은 것만 스스로 돌리고, 상태를 이쪽이 정하는 나머지를 맡긴다.
TEST(NetStep_LetsTheSessionDriveItsOwn) {
    Fixture fixture;
    const ObjectHandle mine = fixture.Spawn('A');
    const ObjectHandle rest = fixture.Spawn('B');
    fixture.Tick();
    ClearLog();
    Driver driver;
    driver.group = mine;
    fixture.steps->SetDriver(&driver);
    fixture.Tick(2.0);
    CHECK(LogIs("AnBpBnAxBxAcBcAnBpBnAxBxAcBc"));
    CHECK((driver.calls == 2 && driver.ran));
    CHECK(fixture.world->With<StepActor>(mine, [](StepActor& value) noexcept {
        CHECK((value.forward == 21.0f && value.last.tick > 1'000 && value.last.randomSeed == 7));
        CHECK(!value.last.Has(NetStepFlags::Standalone));
    }));

    // 맡은 것이 꺼졌으면 돌지 않았다고 답한다.
    CHECK(fixture.world->With<StepActor>(
        mine, [](StepActor& value) noexcept { return value.SetEnabled(false); }));
    driver.runsRest = false;
    ClearLog();
    fixture.Tick();
    CHECK((LogIs("Bx") && !driver.ran));
    const TypeId move = GeneratedType<InputMove>::Id();
    CHECK(fixture.steps->ProduceInput(mine, move) == nullptr);
    CHECK(fixture.steps->ProduceInput(rest, move) != nullptr);
    CHECK(fixture.steps->ProduceInput(rest, {}) == nullptr); // 등록한 타입이 아니다
    CHECK(fixture.steps->ResetInput(rest, {}) == nullptr);
    CHECK((fixture.steps->ResetInput({}, move) == nullptr && !fixture.steps->Step({}, {})));

    // 떼면 단독 실행으로 돌아온다.
    fixture.steps->SetDriver(nullptr);
    ClearLog();
    fixture.Tick();
    CHECK(LogIs("BpBnBxBc"));
}

// 메모리가 모자라 등록에 실패하면 아무것도 남지 않는다.
TEST(NetStep_RegistersAllOrNothing) {
    Fixture fixture;
    const ObjectHandle actor = fixture.Spawn('A', false);
    fixture.Tick();
    rocks::test::NFailAllocator failing(fixture.allocator);
    NetStepSubsystem steps(failing);
    bool registered = false;
    for (uint32 attempt = 1; attempt < 30 && !registered; ++attempt) {
        fixture.world->ClearEngineStage(EngineStage::StepSimulate);
        fixture.world->ClearEngineStage(EngineStage::NetStepEnd);
        fixture.world->ClearEngineStage(EngineStage::StepView);
        NetStepSubsystem fresh(failing);
        REQUIRE(fresh.Initialize(*fixture.world));
        failing.FailOnAttempt(attempt);
        registered =
            fixture.world
                ->With<StepActor>(actor,
                                  [&](StepActor& value) noexcept { return fresh.Register(value); })
                .IsOk();
        failing.DisableFailure();
        uint32 members = 0;
        fresh.ForEachOf(actor, [&](ObjectHandle, TypeId) noexcept { ++members; });
        CHECK((fresh.IsRegistered(actor) == registered && members == (registered ? 1u : 0u)));
        CHECK(fixture.world->With<StepActor>(actor, [&](StepActor& value) noexcept {
            return registered ? Result<void>::Success() : fresh.Register(value);
        }));
        ClearLog();
        fixture.Tick();
        CHECK(LogIs("ApAnAxAc")); // 실패한 등록이 따로 돌지 않는다
        fresh.Deinitialize(*fixture.world);
    }

    CHECK(registered);
}

namespace {

// 스텝마다 루트를 pace만큼 옮기고, 그리는 것을 루트 아래에 둔 Actor다.
struct ViewFixture : public Fixture {
    explicit ViewFixture(bool isServer = false) noexcept {
        world->SetDedicatedServer(isServer);
        pace = Vec3d(10.0, 0.0, 0.0);
        auto spawned = world->SpawnActorDeferred<StepActor>();
        ROCKS_ASSERT(spawned);
        actor = spawned.Value();
        root = Add();
        CHECK(world->With<StepActor>(
            actor, [&](StepActor& value) noexcept { CHECK(value.SetRootComponent(root)); }));
        body = Add();
        CHECK(world->With<SceneComponent>(body, [&](SceneComponent& value) noexcept {
            CHECK(value.AttachTo(root));
            CHECK(value.SetRelativeLocation(Vec3d(0.0, 3.0, 0.0)));
        }));
        CHECK(world->With<StepActor>(actor, [&](StepActor& value) noexcept {
            value.movesRoot = true;
            value.viewRoot = body;
            value.onStep = [](Steps& self) noexcept {
                auto& mover = static_cast<StepActor&>(self);
                Move(mover.GetWorld(), mover.RootComponent(), pace, TeleportMode::None);
            };
        }));
        CHECK(world->FinishSpawning(actor));
        Tick();
    }

    ObjectHandle Add() noexcept {
        auto added = world->AddComponent<SceneComponent>(actor);
        ROCKS_ASSERT(added);
        return added.Value();
    }

    static void Move(World& world, ObjectHandle component, const Vec3d& by,
                     TeleportMode teleport) noexcept {
        CHECK(world.With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
            Transform moved = value.RelativeTransform();
            moved.translation = moved.translation + by;
            CHECK(value.SetRelativeTransform(moved, teleport));
        }));
    }

    Vec3d Where(ObjectHandle component) noexcept {
        const auto found = world->With<SceneComponent>(
            component, [](const SceneComponent& value) noexcept { return value.WorldLocation(); });
        CHECK(found);
        return found ? found.Value() : Vec3d{};
    }

    Transform RelativeOfBody() noexcept {
        const auto found = world->With<SceneComponent>(
            body, [](const SceneComponent& value) noexcept { return value.RelativeTransform(); });
        CHECK(found);
        return found ? found.Value() : Transform::Identity();
    }

    // 그린 것이 루트보다 뒤처진 만큼이다.
    double Lag() noexcept {
        return Where(root).x - Where(body).x;
    }

    static inline Vec3d pace{};
    ObjectHandle actor;
    ObjectHandle root;
    ObjectHandle body;
};

bool IsAbout(double left, double right) noexcept {
    return left - right < 1.0e-4 && right - left < 1.0e-4;
}

} // namespace

// 144 Hz와 30 Hz의 화면에서 그린 것은 frame마다 같은 거리를 간다. 루트는 그렇지 않다.
TEST(NetStep_DrawsAnEvenMotionAtAnyFrameRate) {
    for (const double rate : {144.0, 30.0}) {
        ViewFixture fixture;
        fixture.Tick(2.0);
        double last = fixture.Where(fixture.body).x;
        for (uint32 frame = 0; frame < 40; ++frame) {
            CHECK(fixture.world->Tick(1.0 / rate));
            const double now = fixture.Where(fixture.body).x;
            CHECK(IsAbout(now - last, 600.0 / rate));
            last = now;
        }

        CHECK(IsAbout(fixture.Where(fixture.body).y, 3.0));
    }
}

TEST(NetStep_LeavesTheViewAloneOnADedicatedServer) {
    ViewFixture fixture(true);
    fixture.Tick(0.5);
    fixture.Tick(0.75);
    CHECK(fixture.Lag() == 0.0);
}

// 순간이동, 스텝 밖의 이동, 돌지 않은 스텝, 붙어 있는 동안에는 잇지 않는다.
TEST(NetStep_DrawsTheRootWhereThereIsNothingToBlend) {
    ViewFixture fixture;
    World& world = *fixture.world;
    fixture.Tick(1.5);
    CHECK(IsAbout(fixture.Lag(), 5.0));

    fixture.Move(world, fixture.root, Vec3d(50.0, 0.0, 0.0), TeleportMode::None);
    fixture.Tick(0.1);
    CHECK(IsAbout(fixture.Lag(), 0.0));

    CHECK(world.With<StepActor>(fixture.actor, [](StepActor& actor) noexcept {
        actor.onStep = [](Steps& self) noexcept {
            auto& mover = static_cast<StepActor&>(self);
            ViewFixture::Move(mover.GetWorld(), mover.RootComponent(), ViewFixture::pace,
                              TeleportMode::TeleportPhysics);
        };
    }));
    fixture.Tick(1.0);
    CHECK(IsAbout(fixture.Lag(), 0.0));

    Driver idle;
    idle.runsRest = false;
    fixture.steps->SetDriver(&idle);
    fixture.Tick(1.0);
    CHECK(IsAbout(fixture.Lag(), 0.0));
    fixture.steps->SetDriver(nullptr);

    const ObjectHandle carrier = fixture.Spawn('P', false);
    auto part = world.AddComponent<SceneComponent>(carrier);
    REQUIRE(part);
    CHECK(world.With<SceneComponent>(fixture.root, [&](SceneComponent& value) noexcept {
        CHECK(value.AttachTo(part.Value()));
    }));
    fixture.Tick(1.0);
    CHECK(IsAbout(fixture.Lag(), 0.0));
}

// 끄거나 등록을 풀면 게임이 정한 상대 변환으로 돌아간다. 그사이 바꾼 것도 지킨다.
TEST(NetStep_ReturnsTheViewToItsBase) {
    ViewFixture fixture;
    fixture.Tick(1.5);
    CHECK(IsAbout(fixture.Lag(), 5.0));
    Transform base = Transform::Identity();
    base.translation = Vec3d(0.0, 0.0, 40.0);
    CHECK(fixture.steps->SetViewBase(fixture.actor, base));
    CHECK(fixture.steps->SetViewBase({}, base).Error() == ErrorCode::NotFound);
    Transform broken = base;
    broken.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    CHECK(fixture.steps->SetViewBase(fixture.actor, broken).Error() == ErrorCode::InvalidArgument);
    fixture.Tick(1.0);
    CHECK(IsAbout(fixture.Lag(), 5.0));
    CHECK(IsAbout(fixture.Where(fixture.body).z, 40.0));

    CHECK(fixture.world->With<StepActor>(
        fixture.actor, [](StepActor& actor) noexcept { CHECK(actor.SetEnabled(false)); }));
    fixture.Tick(1.0);
    CHECK(fixture.RelativeOfBody().translation == base.translation);
    CHECK(fixture.world->With<StepActor>(
        fixture.actor, [](StepActor& actor) noexcept { CHECK(actor.SetEnabled(true)); }));
    fixture.Tick(1.0);
    fixture.Tick(1.0);
    CHECK(IsAbout(fixture.Lag(), 5.0));
    fixture.steps->Unregister(fixture.actor);
    CHECK(fixture.RelativeOfBody().translation == base.translation);
}

// 회전하고 크기가 있는 루트 아래에서도 그린 자리가 맞다.
TEST(NetStep_DrawsBelowATurnedAndScaledRoot) {
    ViewFixture fixture;
    CHECK(fixture.world->With<SceneComponent>(fixture.root, [](SceneComponent& value) noexcept {
        Transform turned = value.RelativeTransform();
        turned.rotation = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
        turned.scale = Vec3d(2.0, 2.0, 2.0);
        CHECK(value.SetRelativeTransform(turned));
    }));
    fixture.Tick(1.0);
    fixture.Tick(1.5);
    // 쉬는 자리 (0, 3, 0)은 90도 돌고 두 배가 되어 x로 -6이다.
    CHECK(IsAbout(fixture.Lag(), 5.0 + 6.0));
}

// 루트의 바로 아래가 아니면 그대로 둔다.
TEST(NetStep_RefusesAViewThatIsNotRightBelowTheRoot) {
    ViewFixture fixture;
    const ObjectHandle deep = fixture.Add();
    CHECK(fixture.world->With<SceneComponent>(
        deep, [&](SceneComponent& value) noexcept { CHECK(value.AttachTo(fixture.body)); }));
    CHECK(fixture.world->With<StepActor>(
        fixture.actor, [&](StepActor& actor) noexcept { actor.viewRoot = deep; }));
    fixture.Tick(1.5);
    fixture.Tick(1.0);
    CHECK(fixture.Lag() == 0.0);
    CHECK(IsAbout(fixture.Where(deep).x, fixture.Where(fixture.root).x));
}

// 서버가 100 cm 앞으로 민 것을 바로잡는다. 놓는 것은 RestoreState가 순간이동으로 한다.
void CorrectBy100(ViewFixture& fixture) noexcept {
    CHECK(fixture.world->With<StepActor>(fixture.actor, [](StepActor& actor) noexcept {
        actor.onRestore = [](Steps& self) noexcept {
            auto& mover = static_cast<StepActor&>(self);
            ViewFixture::Move(mover.GetWorld(), mover.RootComponent(), Vec3d(90.0, 0.0, 0.0),
                              TeleportMode::TeleportPhysics);
        };
    }));
    const double before = fixture.Where(fixture.root).x;
    fixture.steps->BeginRepair(1);
    CHECK(fixture.steps->Restore(fixture.actor));
    fixture.steps->BeginRerun();
    CHECK(fixture.steps->Step(fixture.actor, {.tick = 2, .flags = NetStepFlags::Resimulating}));
    fixture.steps->EndRepair(true);
    CHECK(fixture.Where(fixture.root).x == before + 100.0);
}

// 바로잡은 자리로 바로 뛰지 않는다. RestoreState가 순간이동으로 놓아도 같다.
TEST(NetStep_GlidesAfterACorrection) {
    ViewFixture fixture;
    fixture.Tick(1.5);
    const double drawn = fixture.Where(fixture.body).x;
    CorrectBy100(fixture);
    CHECK(fixture.world->Tick(0.0));
    // 시계는 한 frame에 적어도 0.5 ms를 가고, 그동안 0.3 cm를 간다.
    CHECK(IsAbout(fixture.Where(fixture.body).x, drawn + 0.3));
    CHECK(fixture.world->With<StepActor>(
        fixture.actor, [](StepActor& actor) noexcept { actor.onStep = nullptr; }));
    for (uint32 frame = 0; frame < 60; ++frame) {
        fixture.Tick();
    }

    CHECK(IsAbout(fixture.Lag(), 0.0));
}

// 따라가는 도중에 순간이동하면 도착한 자리를 바로 그린다. 그 frame에 스텝이 돌아도 같다.
TEST(NetStep_TeleportsDropTheRestOfACorrection) {
    for (const bool isInsideTheStep : {false, true}) {
        ViewFixture fixture;
        fixture.Tick(1.5);
        CorrectBy100(fixture);
        fixture.Tick(0.1);
        CHECK(fixture.Lag() > 50.0);
        if (isInsideTheStep) {
            CHECK(fixture.world->With<StepActor>(fixture.actor, [](StepActor& actor) noexcept {
                actor.onStep = [](Steps& self) noexcept {
                    auto& mover = static_cast<StepActor&>(self);
                    ViewFixture::Move(mover.GetWorld(), mover.RootComponent(), ViewFixture::pace,
                                      TeleportMode::TeleportPhysics);
                };
            }));
        } else {
            fixture.Move(*fixture.world, fixture.root, Vec3d(5'000.0, 0.0, 0.0),
                         TeleportMode::TeleportPhysics);
        }

        fixture.Tick(1.0);
        CHECK(fixture.Lag() >= 0.0);
        CHECK(fixture.Lag() < 10.0); // 한 스텝의 거리 안이다
    }
}

// 먼저 돈 다른 객체가 같은 스텝에서 민 것도 매끄럽다.
TEST(NetStep_BlendsWhatAnotherObjectPushed) {
    ViewFixture fixture;
    static ObjectHandle pushed;
    pushed = fixture.root;
    const ObjectHandle first = fixture.Spawn('E');
    CHECK(fixture.world->With<StepActor>(first, [](StepActor& actor) noexcept {
        actor.onStep = [](Steps& self) noexcept {
            auto& pusher = static_cast<StepActor&>(self);
            ViewFixture::Move(pusher.GetWorld(), pushed, Vec3d(10.0, 0.0, 0.0), TeleportMode::None);
        };
    }));
    fixture.Tick(); // 여기서 시작하고 등록한다
    // 미는 것이 먼저 돌게 다시 등록한다.
    fixture.steps->Unregister(fixture.actor);
    fixture.Tick();
    CHECK(fixture.world->With<StepActor>(
        fixture.actor, [&](StepActor& actor) noexcept { CHECK(fixture.steps->Register(actor)); }));
    fixture.Tick(1.0);
    fixture.Tick(1.5);
    CHECK(IsAbout(fixture.Lag(), 10.0)); // 한 스텝의 20 cm의 반이다
}

// 콜백 안에서 등록을 풀어도 된다. 그린 것은 쉬는 자리로 돌아간다.
TEST(NetStep_LetsACallbackUnregister) {
    ViewFixture fixture;
    fixture.Tick(1.5);
    CHECK(fixture.world->With<StepActor>(fixture.actor, [](StepActor& actor) noexcept {
        actor.onRestore = [](Steps& self) noexcept {
            auto& mover = static_cast<StepActor&>(self);
            mover.GetWorld().GetSubsystem<NetStepSubsystem>()->Unregister(mover.Handle());
        };
    }));
    fixture.steps->BeginRepair(1);
    CHECK(fixture.steps->Restore(fixture.actor));
    fixture.steps->EndRepair(false);
    CHECK(fixture.RelativeOfBody().translation == Vec3d(0.0, 3.0, 0.0));
    fixture.Tick(1.0);
    CHECK(fixture.RelativeOfBody().translation == Vec3d(0.0, 3.0, 0.0));
}

// 잠깐 쓸 수 없게 되거나 옮기던 component만 없어져도 쉬는 자리를 잃지 않는다.
TEST(NetStep_KeepsTheBaseThroughInterruptions) {
    ViewFixture fixture;
    World& world = *fixture.world;
    const Vec3d base(0.0, 3.0, 0.0);
    fixture.Tick(1.5);
    const auto scaleRoot = [&](double scale) noexcept {
        CHECK(world.With<SceneComponent>(fixture.root, [&](SceneComponent& value) noexcept {
            CHECK(value.SetRelativeScale(Vec3d(scale, scale, scale)));
        }));
    };
    scaleRoot(0.0);
    fixture.Tick(1.0);
    scaleRoot(1.0);
    fixture.Tick(1.0);
    CHECK(IsAbout(fixture.Lag(), 5.0));

    const auto setAbsolute = [&](bool isAbsolute) noexcept {
        CHECK(world.With<SceneComponent>(fixture.body, [&](SceneComponent& value) noexcept {
            CHECK(value.SetAbsolute(false, isAbsolute, false));
        }));
    };
    setAbsolute(true);
    fixture.Tick(1.0);
    CHECK(fixture.RelativeOfBody().translation == base);
    setAbsolute(false);
    fixture.Tick(1.0);
    fixture.Tick(1.0);
    CHECK(IsAbout(fixture.Lag(), 5.0));

    // 옮기는 일을 component에 맡긴다.
    fixture.steps->Unregister(fixture.actor);
    const ObjectHandle part = fixture.AddPart(fixture.actor, 'm');
    CHECK(world.With<StepPart>(part, [&](StepPart& value) noexcept {
        value.movesRoot = true;
        value.viewRoot = fixture.body;
        value.onStep = [](Steps& self) noexcept {
            auto& mover = static_cast<StepPart&>(self);
            const auto root =
                mover.GetWorld().With<Actor>(mover.GetOwner(), [](const Actor& actor) noexcept {
                    return actor.RootComponent();
                });
            REQUIRE(root);
            ViewFixture::Move(mover.GetWorld(), root.Value(), ViewFixture::pace,
                              TeleportMode::None);
        };
    }));
    fixture.Tick(1.0); // 여기서 시작하고 등록한다
    fixture.Tick(1.0);
    fixture.Tick(1.0);
    CHECK(IsAbout(fixture.Lag(), 5.0));
    CHECK(world.DestroyComponent(part));
    fixture.Tick(1.0);
    fixture.Tick(1.0);
    CHECK(fixture.RelativeOfBody().translation == base);
}

// 뒤집힌 루트 아래에서도 그린 회전이 앞 스텝과 지금 스텝의 사이에 있다.
TEST(NetStep_TurnsBelowAMirroredRoot) {
    ViewFixture fixture;
    World& world = *fixture.world;
    CHECK(world.With<SceneComponent>(fixture.root, [](SceneComponent& value) noexcept {
        CHECK(value.SetRelativeScale(Vec3d(-1.0, 1.0, 1.0)));
    }));
    CHECK(world.With<StepActor>(fixture.actor, [](StepActor& actor) noexcept {
        actor.onStep = [](Steps& self) noexcept {
            auto& mover = static_cast<StepActor&>(self);
            CHECK(mover.GetWorld().With<SceneComponent>(
                mover.RootComponent(), [](SceneComponent& value) noexcept {
                    CHECK(value.SetRelativeRotator(Rotator<double>(0.0, 40.0, 0.0)));
                }));
        };
    }));
    fixture.Tick(1.25); // 0도에서 40도로 가는 스텝의 1/4이다
    const auto axis = [&](ObjectHandle component) noexcept {
        const auto matrix = world.With<SceneComponent>(
            component, [](const SceneComponent& value) noexcept { return value.WorldMatrix(); });
        CHECK(matrix);
        return matrix ? matrix.Value().GetScaledAxis(1) : Vec3d{};
    };
    const Vec3d expected =
        Rotator<double>(0.0, 10.0, 0.0).ToQuaternion().RotateVector(Vec3d::UnitY());
    CHECK((axis(fixture.body) - expected).Length() < 1.0e-6);
}

} // namespace net_step_subsystem_tests_file
