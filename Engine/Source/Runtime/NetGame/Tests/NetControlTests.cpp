#include "../Private/NetClientControl.h"
#include "../Private/NetControlStep.h"
#include "../Private/NetServerControl.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <NetReplication/NetPartialReferences.h>
#include <NetReplication/NetServerReplication.h>
#include <ReflectionTestFixtures/NetInputFixture.generated.h>
#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <World/WorldTypes.h>
#include <stdio.h>

// 조종하는 묶음의 구성과, 두 쪽이 그것으로 돌리는 스텝의 시험이다(Docs/Design/GameNetworking
// 9.21절). 연결 없이 구성과 입력을 바로 건넨다.
using namespace rocks;
using namespace rocks::net;
namespace net_control_tests_file {

namespace {

using reflection_fixture::InputFire;
using reflection_fixture::InputMove;

constexpr double StepSeconds = 1.0 / 60.0;
constexpr uint32 MaxLog = 64;
// "<표지><한 일>"이 이어진다: p = ProduceInput, n = NetStep.
char logText[MaxLog * 2 + 1];
uint32 logCount = 0;

void Record(char tag, char what) noexcept {
    if (logCount < MaxLog) {
        logText[logCount * 2] = tag;
        logText[logCount * 2 + 1] = what;
        logText[++logCount * 2] = '\0';
    }
}

bool LogIs(const char* expected) noexcept {
    const bool same = StringView(logText) == StringView(expected);
    if (!same) {
        printf("  log: %s\n", logText);
    }

    logCount = 0;
    logText[0] = '\0';
    return same;
}

void ClearLog() noexcept {
    logCount = 0;
    logText[0] = '\0';
}

class ControlActor final : public Actor, public NetSteppable {
    ROCKS_NATIVE_TYPE(ControlActor, Actor, 0x5d0e7b41c29f4a83ull, 0x96a1f3d84b7c2e05ull)

public:
    explicit ControlActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    void OnStart() noexcept override {
        CHECK(GetWorld().GetSubsystem<NetStepSubsystem>()->Register(*this));
    }

    NetInputType InputType() const noexcept override {
        return !hasInput ? NetInputType{}
               : isPlain ? NetInputType::Of<InputMove>()
                         : NetInputType::Of<InputFire>();
    }

    // 다른 입력 타입으로 다시 등록한다.
    void Change(bool input, bool plain) noexcept {
        auto& steps = *GetWorld().GetSubsystem<NetStepSubsystem>();
        steps.Unregister(Handle());
        hasInput = input;
        isPlain = plain;
        CHECK(steps.Register(*this));
    }

    bool MovesRoot() const noexcept override {
        return movesRoot;
    }

    void ProduceInput(void* input) noexcept override {
        Record(tag, 'p');
        if (isPlain) {
            static_cast<InputMove*>(input)->forward = wanted.forward;
        } else {
            *static_cast<InputFire*>(input) = wanted;
        }

        if (changesWhileProducing) {
            changesWhileProducing = false;
            Change(true, !isPlain);
        }
    }

    void NetStep(const NetStepContext& context) noexcept override {
        Record(tag, 'n');
        last = context;
        used = hasInput && !isPlain ? context.Input<InputFire>() : InputFire{};
        if (hasInput && isPlain) {
            used.forward = context.Input<InputMove>().forward;
        }
    }

    char tag = '?';
    bool hasInput = true;
    bool isPlain = false; // InputFire 대신 InputMove다
    bool changesWhileProducing = false;
    bool movesRoot = false;
    InputFire wanted{};
    InputFire used{};
    NetStepContext last;
};

// 복제하지 않는 Component다.
class ControlPart final : public Component, public NetSteppable {
    ROCKS_NATIVE_TYPE(ControlPart, Component, 0x7be2094f6d51ac38ull, 0xc4f7816a3e0d952bull)

public:
    explicit ControlPart(Allocator& allocator) noexcept : Component(allocator) {
    }

    void OnStart() noexcept override {
        CHECK(GetWorld().GetSubsystem<NetStepSubsystem>()->Register(*this));
    }

    void NetStep(const NetStepContext& context) noexcept override {
        Record('+', 'n');
        seed = context.randomSeed;
    }

    uint64 seed = 0;
};

// 번호가 객체의 자리 + 1이다. hidden은 아직 번호가 없거나 이쪽에 없는 것이다.
class Numbers final : public NetPartialReferences {
public:
    Numbers() noexcept : NetPartialReferences(nullptr) {
    }

    static NetObjectReference Of(ObjectHandle object) noexcept {
        return {.object = NetObjectId(object.slot + 1, 3)};
    }

    void Know(ObjectHandle object) noexcept {
        known[count++] = object;
    }

    Result<NetObjectReference> FindObject(ObjectHandle object, bool) noexcept override {
        return Result<NetObjectReference>::Success(
            object.IsNull() || object == hidden ? NetObjectReference{} : Of(object));
    }

    Result<ObjectHandle> ObjectOf(const NetObjectReference& reference,
                                  TypeId expected) noexcept override {
        // 구성원을 찾을 때에는 타입을 묻지 않는다.
        if (fails && expected != TypeId{} && !reference.IsNull()) {
            partial->forward = 9.0f; // 앞의 필드는 이미 채웠다
            return Result<ObjectHandle>::Failure(ErrorCode::Busy);
        }

        for (uint32 index = 0; index < count; ++index) {
            if (Of(known[index]) == reference && !(known[index] == hidden)) {
                return Result<ObjectHandle>::Success(known[index]);
            }
        }

        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    void WriteObject(NetBitWriter& writer, const NetObjectReference& reference) noexcept override {
        WriteObjectReference(writer, reference, NetObjectId::IndexBits);
    }

    Result<NetObjectReference> ReadObject(NetBitReader& reader) noexcept override {
        return Result<NetObjectReference>::Success(
            ReadObjectReference(reader, NetObjectId::IndexBits, NetObjectId::MaxIndex));
    }

    ObjectHandle known[24];
    uint32 count = 0;
    ObjectHandle hidden;
    bool fails = false;
    InputFire* partial = nullptr;
};

// 표와 입력이 타입을 쥐므로 그것들보다 나중에 등록을 푼다.
struct Types {
    Types() noexcept : types(allocator), modules(types, allocator) {
    }

    ~Types() {
        while (tokenCount != 0) {
            CHECK(types.Unregister(tokens[--tokenCount]));
        }

        CHECK(modules.Unregister());
    }

    void Keep(Result<TypeRegistrationToken> token) noexcept {
        ROCKS_ASSERT(token);
        tokens[tokenCount++] = token.Value();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[8];
    uint32 tokenCount = 0;
};

struct Fixture final : public Types, public NetStepDriver {
    Fixture() noexcept {
        logCount = 0;
        logText[0] = '\0';
        CHECK(RegisterWorldTypes(modules));
        Keep(GeneratedType<reflection_fixture::ReplicatedStance>::Register(types));
        Keep(GeneratedType<reflection_fixture::InputPress>::Register(types));
        Keep(GeneratedType<reflection_fixture::ReplicatedHit>::Register(types));
        Keep(GeneratedType<reflection_fixture::ReplicatedModel>::Register(types));
        Keep(GeneratedType<reflection_fixture::InputMove>::Register(types));
        Keep(GeneratedType<InputFire>::Register(types));
        Keep(RegisterNativeClass<ControlActor>(types));
        Keep(RegisterNativeClass<ControlPart>(types));
        auto lease = types.AcquireValueType(GeneratedType<InputFire>::Id(), TypeKind::Struct);
        ROCKS_ASSERT(lease);
        auto schema = NetInputSchema::TryMake(lease.Value());
        ROCKS_ASSERT(schema);
        auto plainLease = types.AcquireValueType(GeneratedType<InputMove>::Id(), TypeKind::Struct);
        ROCKS_ASSERT(plainLease);
        auto plain = NetInputSchema::TryMake(plainLease.Value());
        ROCKS_ASSERT(plain);
        const SharedPtr<const NetInputSchema> inputs[] = {Move(schema.Value()),
                                                          Move(plain.Value())};
        auto table =
            NetSchemaTable::TryMake({}, Span<const SharedPtr<const NetInputSchema>>(inputs));
        ROCKS_ASSERT(table);
        schemas = Move(table.Value());
        subsystems[0] = NetStepSubsystem::Type();
        WorldDesc desc;
        desc.name = "Control";
        desc.context = {0x434F4E54ull, 3};
        desc.timeStep = {StepSeconds, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        ROCKS_ASSERT(created);
        world = Move(created.Value());
        ROCKS_ASSERT(world->Initialize() && world->BeginPlay());
        steps = world->GetSubsystem<NetStepSubsystem>();
        steps->SetDriver(this);
    }

    ~Fixture() {
        steps->SetDriver(nullptr);
        CHECK(world->Shutdown());
        world.Reset();
    }

    ObjectHandle Spawn(char tag, bool hasInput = true) noexcept {
        auto actor = world->SpawnActorDeferred<ControlActor>();
        ROCKS_ASSERT(actor);
        CHECK(world->With<ControlActor>(actor.Value(), [&](ControlActor& value) noexcept {
            value.tag = tag;
            value.hasInput = hasInput;
        }));
        CHECK(world->FinishSpawning(actor.Value()));
        numbers.Know(actor.Value());
        return actor.Value();
    }

    void Want(ObjectHandle actor, float forward, bool jump = false,
              ObjectHandle target = {}) noexcept {
        CHECK(world->With<ControlActor>(actor, [&](ControlActor& value) noexcept {
            value.wanted.forward = forward;
            value.wanted.jump = jump;
            value.wanted.target = WeakObjectRef<reflection_fixture::ReplicatedModel>(target);
        }));
    }

    void Change(ObjectHandle actor, bool hasInput, bool isPlain) noexcept {
        CHECK(world->With<ControlActor>(
            actor, [&](ControlActor& value) noexcept { value.Change(hasInput, isPlain); }));
    }

    // 마지막 스텝이 쓴 것이다.
    InputFire Used(ObjectHandle actor) noexcept {
        InputFire used;
        CHECK(world->With<ControlActor>(actor,
                                        [&](ControlActor& value) noexcept { used = value.used; }));
        return used;
    }

    NetStepContext Last(ObjectHandle actor) noexcept {
        NetStepContext last;
        CHECK(world->With<ControlActor>(actor,
                                        [&](ControlActor& value) noexcept { last = value.last; }));
        return last;
    }

    // 서버나 클라이언트의 스텝 하나를 돌린다.
    void StepServer(Span<const ObjectHandle> actors, const NetInputPieces* pieces) noexcept {
        serverActors = actors;
        ++tick;
        if (pieces != nullptr) {
            NetBitWriter writer{Span<uint8>(bytes)};
            pieces->Write(writer);
            NetBitReader reader(writer.View());
            queue.Receive(NetTick(tick), NetInputArrival::Waiting, NetTick(tick), reader,
                          {.references = &numbers});
        }

        isServer = true;
        CHECK(world->Tick(StepSeconds));
    }

    void StepClient(const NetControlLayout& told) noexcept {
        layout = told;
        ++tick;
        isServer = false;
        CHECK(world->Tick(StepSeconds));
    }

    NetControlLayout Describe() noexcept {
        NetControlLayout told;
        const auto members = server.Describe(numbers, told.members);
        CHECK((members.Data() == told.members && members.Size() <= NetMaxInputMembers));
        told.count = static_cast<uint8>(members.Size());
        return told;
    }

    void RunStep(NetStepSubsystem& stepping, const TickContext&) noexcept override {
        const NetStepContext step{.tick = tick, .deltaSeconds = 0.5f};
        if (isServer) {
            server.Sync(stepping, serverActors, schemas, queue);
            if (!changesAfterSync.IsNull()) {
                Change(changesAfterSync, true, true);
                changesAfterSync = {};
            }

            queue.Run(NetTick(tick), {.references = &numbers});
            server.Run(stepping, queue.Group(), step, numbers);
        } else {
            client.Run(stepping, layout, schemas, step, numbers, sent);
        }
    }

    void EndStep(NetStepSubsystem&, const TickContext&) noexcept override {
    }

    WorldSubsystemType subsystems[1];
    UniquePtr<World> world;
    NetStepSubsystem* steps = nullptr;
    Numbers numbers;
    NetSchemaTable schemas;
    NetInputQueue queue;
    NetServerControl server;
    NetClientControl client;
    NetControlLayout layout;
    NetInputPieces sent;
    Span<const ObjectHandle> serverActors;
    uint64 tick = 100;
    uint8 bytes[2'048]{};
    bool isServer = false;
    ObjectHandle changesAfterSync;
};

} // namespace

// 클라이언트는 서버가 알린 차례로 입력을 모두 만든 뒤 줄인 값으로 돌고, 서버는 그 입력으로 같은
// 차례, 같은 난수로 돈다.
TEST(NetControl_BothSidesRunTheSameInputsInTheSameOrder) {
    Fixture fixture;
    const ObjectHandle first = fixture.Spawn('A');
    const ObjectHandle silent = fixture.Spawn('B', false);
    const ObjectHandle second = fixture.Spawn('C');
    const ObjectHandle other = fixture.Spawn('D');
    const ObjectHandle actors[] = {second, silent, first};
    fixture.StepServer(Span<const ObjectHandle>(actors), nullptr); // 아직 시작하는 중이다
    logCount = 0;
    fixture.StepServer(Span<const ObjectHandle>(actors), nullptr);
    CHECK(LogIs("CnBnAn")); // 서버는 입력을 만들지 않고 맡지 않은 것을 돌리지 않는다
    CHECK((fixture.Used(first).forward == 0.0f && fixture.Used(first).throttle == 0.25f));
    CHECK(!fixture.Last(first).Has(NetStepFlags::InputReal));
    CHECK(fixture.Last(silent).Has(NetStepFlags::InputReal));

    NetControlLayout layout = fixture.Describe();
    REQUIRE(layout.count == 3);
    CHECK(layout.members[0].object == Numbers::Of(second));
    CHECK(layout.members[2].object == Numbers::Of(first));
    // 차례는 서버가 알린 대로다.
    const NetControlMember swapped = layout.members[0];
    layout.members[0] = layout.members[2];
    layout.members[2] = swapped;
    fixture.Want(first, 0.123456f, true, other);
    fixture.Want(second, -1.0f);
    fixture.StepClient(layout);
    CHECK(LogIs("ApCpAnBnCn"));
    CHECK((fixture.client.Count() == 3 && fixture.sent.View().Size() == 2));
    const InputFire predicted = fixture.Used(first);
    CHECK((predicted.forward != 0.123456f && math::Abs(predicted.forward - 0.123456f) < 0.02f));
    CHECK((predicted.jump && predicted.target.Handle() == other));
    const NetStepContext ours = fixture.Last(first);
    CHECK((ours.Has(NetStepFlags::FirstRun) && ours.Has(NetStepFlags::InputReal)));
    CHECK((!ours.Has(NetStepFlags::Authority) && !ours.Has(NetStepFlags::Standalone)));
    CHECK((ours.tick == fixture.tick && ours.deltaSeconds == 0.5f));

    fixture.StepServer(Span<const ObjectHandle>(actors), &fixture.sent);
    CHECK(LogIs("CnBnAn"));
    const InputFire received = fixture.Used(first);
    CHECK((received.forward == predicted.forward && received.jump));
    CHECK((received.target.Handle() == other && fixture.Used(second).forward == -1.0f));
    const NetStepContext theirs = fixture.Last(first);
    CHECK((theirs.Has(NetStepFlags::Authority) && theirs.Has(NetStepFlags::FirstRun)));
    CHECK(theirs.Has(NetStepFlags::InputReal));
    CHECK((theirs.randomSeed == ours.randomSeed && ours.randomSeed != 0));
    CHECK(theirs.randomSeed != fixture.Last(second).randomSeed);

    // 오지 않은 입력은 앞의 것이다. 눌림은 없고 그 tick의 것이라고 하지 않는다.
    fixture.StepServer(Span<const ObjectHandle>(actors), nullptr);
    CHECK((fixture.Used(first).forward == predicted.forward && !fixture.Used(first).jump));
    CHECK(!fixture.Last(first).Has(NetStepFlags::InputReal));
}

// 그쪽에 알릴 수 없는 구성원이 옮기는 루트는 서버의 자리를 계속 보내야 한다.
TEST(NetControl_OnlyAToldMemberMovesItsRoot) {
    Fixture fixture;
    const ObjectHandle mover = fixture.Spawn('A');
    const ObjectHandle still = fixture.Spawn('B');
    const ObjectHandle actors[] = {mover, still};
    fixture.StepServer(Span<const ObjectHandle>(actors), nullptr);
    CHECK(fixture.world->With<ControlActor>(
        mover, [](ControlActor& value) noexcept { value.movesRoot = true; }));
    fixture.Change(mover, true, false);
    const auto moves = [&](ObjectHandle actor) noexcept {
        return fixture.server.MovesRootOf(*fixture.steps, actor, fixture.numbers);
    };
    CHECK(!moves(mover)); // 아직 구성원이 아니다
    fixture.StepServer(Span<const ObjectHandle>(actors), nullptr);
    CHECK((moves(mover) && !moves(still)));
    fixture.numbers.hidden = mover;
    CHECK(!moves(mover));
    fixture.numbers.hidden = {};
    CHECK(moves(mover));
}

// 구성원이 바뀌어도 남은 것의 차례와 입력 자리는 그대로다.
TEST(NetControl_KeepsTheOrderWhenTheServerChangesTheGroup) {
    Fixture fixture;
    ObjectHandle all[4];
    for (uint32 index = 0; index < 4; ++index) {
        all[index] = fixture.Spawn(static_cast<char>('A' + index));
    }

    fixture.StepServer({}, nullptr);
    fixture.StepServer({}, nullptr);
    CHECK((LogIs("") && fixture.Describe().count == 0));
    fixture.StepServer(Span<const ObjectHandle>(all, 3), nullptr);
    CHECK(LogIs("AnBnCn"));
    const NetControlLayout before = fixture.Describe();

    const ObjectHandle next[] = {all[3], all[2], all[0], all[2]};
    fixture.StepServer(Span<const ObjectHandle>(next), nullptr);
    CHECK(LogIs("AnCnDn"));
    const NetControlLayout after = fixture.Describe();
    REQUIRE((before.count == 3 && after.count == 3));
    CHECK((after.members[0] == before.members[0] && after.members[1] == before.members[2]));
    CHECK(after.members[2].object == Numbers::Of(all[3]));
    CHECK(after.members[2].slot != before.members[1].slot); // 뺀 자리를 바로 다시 쓰지 않는다

    // 번호가 없는 것은 알리지 않지만 돈다.
    fixture.numbers.hidden = all[2];
    CHECK(fixture.Describe().count == 2);
    fixture.StepServer(Span<const ObjectHandle>(next), nullptr);
    CHECK(LogIs("AnCnDn"));
    fixture.numbers.hidden = {};

    // 없어진 것은 저절로 빠진다.
    CHECK(fixture.world->DestroyActor(all[0]));
    fixture.StepServer(Span<const ObjectHandle>(next), nullptr);
    logCount = 0;
    fixture.StepServer(Span<const ObjectHandle>(next), nullptr);
    CHECK((LogIs("CnDn") && fixture.Describe().count == 2));
}

// 클라이언트에 아직 없는 구성원은 빼고 나머지를 돌리고, 생기면 그 자리에 든다.
TEST(NetControl_SkipsWhatTheClientDoesNotHaveYet) {
    Fixture fixture;
    const ObjectHandle first = fixture.Spawn('A');
    const ObjectHandle second = fixture.Spawn('B');
    const ObjectHandle third = fixture.Spawn('C');
    fixture.StepClient({});
    fixture.StepClient({});
    CHECK((LogIs("") && fixture.sent.View().Size() == 0));

    NetControlLayout layout;
    for (const ObjectHandle actor : {first, second, third}) {
        layout.members[layout.count] = {
            .slot = static_cast<uint8>(layout.count * 7),
            .input = static_cast<uint16>(
                fixture.schemas.FindInputNumber(GeneratedType<InputFire>::Id()) + 1),
            .object = Numbers::Of(actor)};
        ++layout.count;
    }

    fixture.numbers.hidden = second;
    fixture.StepClient(layout);
    CHECK((LogIs("ApCpAnCn") && fixture.sent.View().Size() == 2));
    fixture.StepClient(layout);
    CHECK(LogIs("ApCpAnCn"));
    fixture.numbers.hidden = {};
    fixture.StepClient(layout);
    CHECK((LogIs("ApBpCpAnBnCn") && fixture.sent.View().Size() == 3));

    // 꺼진 것은 돌지 않고 중립을 보낸다.
    fixture.Want(second, 1.0f);
    fixture.StepClient(layout);
    CHECK(LogIs("ApBpCpAnBnCn"));
    CHECK(fixture.world->With<ControlActor>(
        second, [](ControlActor& value) noexcept { return value.SetEnabled(false); }));
    fixture.StepClient(layout);
    CHECK((LogIs("ApCpAnCn") && fixture.sent.View().Size() == 3));
    NetInputGroup group;
    REQUIRE(group.TryAdd(7, fixture.schemas.FindInput(GeneratedType<InputFire>::Id())));
    const NetValueContext values{.references = &fixture.numbers};
    group.Advance(NetTick(1), &fixture.sent, values);
    InputFire sent;
    CHECK(group.At(0).source == NetInputSource::Received);
    CHECK(group.At(0).schema->Store(group.StateOf(0), &sent, values));
    CHECK((sent.forward == 0.0f && sent.throttle == 0.25f));

    // 대상만 바뀐 구성도 따른다.
    layout.count = 2;
    layout.members[1].object = Numbers::Of(third);
    fixture.StepClient(layout);
    CHECK((LogIs("ApCpAnCn") && fixture.client.Count() == 2));
    layout.members[1].object = Numbers::Of(first);
    layout.members[0].object = Numbers::Of(third);
    fixture.StepClient(layout);
    CHECK(LogIs("CpApCnAn"));
    fixture.StepClient({});
    CHECK((LogIs("") && fixture.client.Count() == 0 && fixture.sent.View().Size() == 0));
}

// 자리를 얻지 못한 것은 중립으로 돌고 알리지 않는다. 자리가 나면 든다.
TEST(NetControl_RunsTheOnesThatDoNotFitIdle) {
    Fixture fixture;
    ObjectHandle all[NetMaxInputMembers + 1];
    for (uint32 index = 0; index <= NetMaxInputMembers; ++index) {
        // 수의 상한에 닿게 입력이 없는 것을 섞는다.
        all[index] = fixture.Spawn(static_cast<char>('A' + index), index % 4 == 0);
    }

    const ObjectHandle last = all[NetMaxInputMembers];
    fixture.StepServer({}, nullptr);
    fixture.StepServer({}, nullptr);
    fixture.Want(last, 1.0f);
    fixture.StepServer(Span<const ObjectHandle>(all), nullptr);
    CHECK(LogIs("AnBnCnDnEnFnGnHnInJnKnLnMnNnOnPnQn"));
    CHECK((fixture.Describe().count == NetMaxInputMembers && fixture.Used(last).forward == 0.0f));
    CHECK(!fixture.Last(last).Has(NetStepFlags::InputReal));
    fixture.StepServer(Span<const ObjectHandle>(all + 1, NetMaxInputMembers), nullptr);
    const NetControlLayout layout = fixture.Describe();
    REQUIRE(layout.count == NetMaxInputMembers);
    CHECK(layout.members[NetMaxInputMembers - 1].object == Numbers::Of(last));
}

// 입력을 다 풀지 못하면 일부만 채운 값으로 돌지 않는다.
TEST(NetControl_RunsIdleWhenAnInputCannotBeRead) {
    Fixture fixture;
    const ObjectHandle actor = fixture.Spawn('A');
    const ObjectHandle actors[] = {actor};
    fixture.StepServer(Span<const ObjectHandle>(actors), nullptr);
    fixture.StepServer(Span<const ObjectHandle>(actors), nullptr);
    const NetControlLayout layout = fixture.Describe();
    fixture.Want(actor, 1.0f, true, actor);
    CHECK(fixture.world->With<ControlActor>(
        actor, [](ControlActor& value) noexcept { value.wanted.fire.number = 5; }));
    fixture.StepClient(layout);
    REQUIRE(fixture.sent.View().Size() == 1);
    CHECK(fixture.Used(actor).fire.number == 5);
    fixture.numbers.partial =
        static_cast<InputFire*>(fixture.steps->ResetInput(actor, GeneratedType<InputFire>::Id()));
    REQUIRE(fixture.numbers.partial != nullptr);
    fixture.numbers.fails = true;
    fixture.StepServer(Span<const ObjectHandle>(actors), &fixture.sent);
    CHECK((fixture.Used(actor).forward == 0.0f && !fixture.Used(actor).jump));
    CHECK((fixture.Used(actor).fire.number == -1 &&
           !fixture.Last(actor).Has(NetStepFlags::InputReal)));
    fixture.StepClient(layout);
    CHECK((fixture.Used(actor).fire.number == -1 && fixture.Used(actor).forward == 0.0f));
}

// 클라이언트가 찾을 수 없는 Component는 알리지 않고 서버에서만 돈다.
TEST(NetControl_DoesNotTellAPartWithoutANumber) {
    Fixture fixture;
    const ObjectHandle actor = fixture.Spawn('A');
    auto part = fixture.world->AddComponent<ControlPart>(actor);
    REQUIRE(part);
    fixture.numbers.hidden = part.Value();
    const ObjectHandle actors[] = {actor};
    fixture.StepServer(Span<const ObjectHandle>(actors), nullptr);
    ClearLog();
    fixture.StepServer(Span<const ObjectHandle>(actors), nullptr);
    CHECK((logCount == 2 && fixture.Describe().count == 1 && fixture.Describe().count == 1));
    const auto seed = fixture.world->With<ControlPart>(
        part.Value(), [](ControlPart& value) noexcept { return value.seed; });
    REQUIRE(seed);
    CHECK((seed.Value() != 0 && seed.Value() != fixture.Last(actor).randomSeed));
}

// 입력 타입을 바꿔 다시 등록하면 자리를 새로 받는다. 한쪽만 바꾼 동안에는 그 입력을 싣지 않는다.
TEST(NetControl_GivesANewSlotWhenTheInputTypeChanges) {
    Fixture fixture;
    const ObjectHandle actor = fixture.Spawn('A');
    const ObjectHandle other = fixture.Spawn('B');
    const ObjectHandle actors[] = {actor, other};
    const Span<const ObjectHandle> all(actors);
    fixture.StepServer(all, nullptr);
    fixture.StepServer(all, nullptr);
    fixture.Want(actor, 1.0f, true);
    fixture.Want(other, -1.0f);
    const NetControlLayout before = fixture.Describe();
    REQUIRE(before.count == 2);
    fixture.StepClient(before);
    CHECK((fixture.sent.View().Size() == 2 && fixture.Used(actor).jump));

    // 서버가 알린 구성과 다른 동안에는 돌지 않는다.
    fixture.Change(actor, true, true);
    ClearLog();
    fixture.StepClient(before);
    CHECK((LogIs("BpBn") && fixture.sent.View().Size() == 1));
    fixture.StepServer(all, &fixture.sent);
    CHECK(LogIs("AnBn"));
    CHECK((fixture.Used(actor).forward == 0.0f && fixture.Used(other).forward == -1.0f));
    const NetControlLayout plain = fixture.Describe();
    REQUIRE(plain.count == 2);
    CHECK((plain.members[0].slot != before.members[0].slot &&
           plain.members[0].input != before.members[0].input &&
           plain.members[0].object == before.members[0].object));
    CHECK(plain.members[1] == before.members[1]);
    CHECK(fixture.queue.Group().Count() == 2); // 옛 자리는 비웠다
    fixture.StepClient(plain);
    CHECK((LogIs("ApBpAnBn") && fixture.sent.View().Size() == 2));
    fixture.StepServer(all, &fixture.sent);
    CHECK(
        (fixture.Used(actor).forward == 1.0f && fixture.Last(actor).Has(NetStepFlags::InputReal)));

    // 입력이 없던 것이 입력을 갖게 돼도 같다.
    fixture.Change(actor, false, false);
    fixture.StepServer(all, nullptr);
    const NetControlLayout silent = fixture.Describe();
    REQUIRE(silent.count == 2);
    CHECK((silent.members[0].input == 0 && silent.members[0].slot != plain.members[0].slot));
    fixture.Change(actor, true, false);
    fixture.StepServer(all, nullptr);
    const NetControlLayout again = fixture.Describe();
    REQUIRE(again.count == 2);
    CHECK(again.members[0].input == before.members[0].input);
    CHECK(!fixture.Last(actor).Has(NetStepFlags::InputReal));
}

// 구성을 맞춘 뒤에 게임 코드가 타입을 바꿔도 옛 모양으로 쓰지 않는다.
TEST(NetControl_RunsIdleWhenTheInputTypeChangesAfterTheSync) {
    Fixture fixture;
    const ObjectHandle actor = fixture.Spawn('A');
    const ObjectHandle actors[] = {actor};
    const Span<const ObjectHandle> all(actors);
    fixture.StepServer(all, nullptr);
    fixture.StepServer(all, nullptr);
    fixture.Want(actor, 1.0f);
    fixture.StepClient(fixture.Describe());
    fixture.changesAfterSync = actor;
    ClearLog();
    fixture.StepServer(all, &fixture.sent);
    CHECK(LogIs("")); // 이 스텝에 등록한 것은 다음 스텝부터 돈다
    fixture.StepServer(all, nullptr);
    CHECK((LogIs("An") && fixture.Used(actor).forward == 0.0f));

    CHECK(fixture.world->With<ControlActor>(
        actor, [](ControlActor& value) noexcept { value.changesWhileProducing = true; }));
    const NetControlLayout layout = fixture.Describe();
    fixture.StepClient(layout);
    CHECK(LogIs("Ap"));
    fixture.StepClient(layout);
    CHECK(LogIs(""));
    fixture.StepServer(all, nullptr);
    fixture.StepClient(fixture.Describe());
    CHECK(LogIs("AnApAn"));
}

} // namespace net_control_tests_file
