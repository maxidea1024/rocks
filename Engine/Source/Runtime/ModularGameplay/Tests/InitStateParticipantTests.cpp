#include "InitStateTestSupport.h"

#include <Base/InitializerList.h>
#include <ModularGameplayTestFixtures/TestInitActor.generated.h>
#include <ModularGameplayTestFixtures/TestInitActor.h>
#include <ModularGameplayTestFixtures/TestInitComponent.generated.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>

// 서로를 기다리는 참여자의 시험이다(Docs/Design/ModularGameplay 4.5절, MG3).
namespace rocks::test::init_state_participant_tests_file {

using namespace init_state;
using modular_gameplay_fixture::TestInitActor;

namespace {

// 참여자 하나의 설정이다.
struct Setup {
    Name feature;
    Span<const InitWait> waits;
    bool watches = true;
    bool pushesOthers = false;
    bool forgetsToUnregister = false;
    InitChangingAct act = InitChangingAct::None;
    tags::TagId actAt;
};

struct Counts {
    uint32 changes = 0;
    uint32 heard = 0;
    uint32 checks = 0;
};

// 상태 넷의 줄이다. 참여자보다 오래 살도록 게임보다 먼저 둔다.
struct Chain {
    // 태그 번호는 게임이 시작하며 정해지므로 그 뒤에 부른다.
    void Read() noexcept {
        states[0] = InitTestOne.Id();
        states[1] = InitTestTwo.Id();
        states[2] = InitTestThree.Id();
        states[3] = InitTestFour.Id();
    }

    tags::TagId states[4];
};

// 아직 깨어나지 않은 actor에 참여자를 붙인다.
ObjectHandle Attach(InitGame& game, ObjectHandle actor, const Chain& chain,
                    const Setup& setup) noexcept {
    World& world = game.Current();
    auto added = world.AddComponent<TestInitComponent>(actor);
    if (!added) {
        return {};
    }

    auto configured =
        world.With<TestInitComponent>(added.Value(), [&](TestInitComponent& component) noexcept {
            component.feature = setup.feature;
            component.chain = Span<const tags::TagId>(chain.states);
            component.waits = setup.waits;
            component.watches = setup.watches;
            component.pushesOthers = setup.pushesOthers;
            component.forgetsToUnregister = setup.forgetsToUnregister;
            component.act = setup.act;
            component.actAt = setup.actAt;
        });
    return configured ? added.Value() : ObjectHandle{};
}

Counts CountsOf(InitGame& game, ObjectHandle component) noexcept {
    auto counts = game.Current().With<TestInitComponent>(
        component, [](const TestInitComponent& value) noexcept {
            return Counts{value.changes, value.heard, value.checks};
        });
    CHECK(counts.IsOk());
    return counts ? counts.Value() : Counts{};
}

} // namespace

// 셋이 서로를 기다린다. 어떤 순서로 붙여도 모두 끝까지 간다.
TEST(InitState_ParticipantsFinishInEveryOrder) {
    constexpr uint32 Orders[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2},
                                     {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
    for (const auto& order : Orders) {
        ExtensionLogs logs;
        Chain chain;
        InitGame game;
        REQUIRE(game.Begin());
        chain.Read();
        const tags::TagId two = InitTestTwo.Id();
        const tags::TagId three = InitTestThree.Id();
        const tags::TagId four = InitTestFour.Id();
        const InitWait waitsA[] = {{three, game.b, two},
                                   {three, game.c, two},
                                   {four, game.b, three},
                                   {four, game.c, three}};
        const InitWait waitsB[] = {{three, game.a, three}, {four, game.c, three}};
        const InitWait waitsC[] = {{three, game.b, three}, {four, game.a, four}};
        Setup setups[3];
        setups[0].feature = game.a;
        setups[0].waits = waitsA;
        setups[1].feature = game.b;
        setups[1].waits = waitsB;
        setups[2].feature = game.c;
        setups[2].waits = waitsC;

        World& world = game.Current();
        auto actor = world.SpawnActorDeferred(ObjectTypeIdOf<RockActor>());
        REQUIRE(actor);
        ObjectHandle parts[3];
        for (const uint32 which : order) {
            parts[which] = Attach(game, actor.Value(), chain, setups[which]);
            REQUIRE(!parts[which].IsNull());
        }

        REQUIRE(world.FinishSpawning(actor.Value()));
        REQUIRE(game.engine->RunFrame());
        CHECK(game.Extensions().HaveAllFeaturesReachedInitState(actor.Value(), four));
        for (const ObjectHandle part : parts) {
            CHECK(CountsOf(game, part).changes == 4);
        }

        CHECK(logs.Took(0));
    }
}

// 감시하지 않는 참여자는 다른 참여자가 밀어 줄 때 나아간다. 서로 밀어도 끝없이 돌지 않는다.
TEST(InitState_ParticipantsPushEachOther) {
    ExtensionLogs logs;
    Chain chain;
    InitGame game;
    REQUIRE(game.Begin());
    chain.Read();
    const InitWait waits[] = {{InitTestThree.Id(), game.b, InitTestTwo.Id()}};
    Setup waiting;
    waiting.feature = game.a;
    waiting.waits = waits;
    waiting.watches = false;
    waiting.pushesOthers = true;
    Setup leading;
    leading.feature = game.b;
    leading.watches = false;
    leading.pushesOthers = true;
    World& world = game.Current();
    auto actor = world.SpawnActorDeferred(ObjectTypeIdOf<RockActor>());
    REQUIRE(actor);
    const ObjectHandle first = Attach(game, actor.Value(), chain, waiting);
    const ObjectHandle second = Attach(game, actor.Value(), chain, leading);
    REQUIRE(!first.IsNull() && !second.IsNull());
    REQUIRE(world.FinishSpawning(actor.Value()));
    REQUIRE(game.engine->RunFrame());
    CHECK(game.Extensions().HaveAllFeaturesReachedInitState(actor.Value(), InitTestFour.Id()));
    // 스스로 한 번, 상대가 밀어서 한 번, 그 사이 상태가 바뀌어 한 바퀴 더 돌며 한 번이다.
    const Counts one = CountsOf(game, first);
    const Counts two = CountsOf(game, second);
    CHECK(one.checks == 3 && one.changes == 4 && one.heard == 0);
    CHECK(two.checks == 3 && two.changes == 4 && two.heard == 0);

    // interface가 없는 구현 객체는 건너뛴다. 빼 달라는 기능도 부르지 않는다.
    auto part = world.AddComponent<Part>(actor.Value());
    REQUIRE(part);
    REQUIRE(
        game.Extensions().RegisterFeatureImplementer(world, actor.Value(), game.c, part.Value()));
    REQUIRE(game.Extensions().CheckInitStateParticipants(world, actor.Value(), game.a));
    CHECK(CountsOf(game, second).checks == 4);
    // second가 first를 밀려 해도 도는 중이고, 바뀐 상태가 없으므로 다시 돌지도 않는다.
    CHECK(CountsOf(game, first).checks == 3);
    CHECK(logs.Took(0));
}

// 밀어 주기만으로도 줄줄이 기다리는 참여자가 모두 나아간다: C는 A를, B는 C를 기다리고 B를 먼저
// 본다.
TEST(InitState_PushesReachWaitingChains) {
    ExtensionLogs logs;
    Chain chain;
    InitGame game;
    REQUIRE(game.Begin());
    chain.Read();
    const InitWait waitsB[] = {{InitTestTwo.Id(), game.c, InitTestTwo.Id()}};
    const InitWait waitsC[] = {{InitTestTwo.Id(), game.a, InitTestTwo.Id()}};
    Setup setups[3];
    setups[0].feature = game.b;
    setups[0].waits = waitsB;
    setups[1].feature = game.c;
    setups[1].waits = waitsC;
    setups[2].feature = game.a;
    World& world = game.Current();
    auto actor = world.SpawnActorDeferred(ObjectTypeIdOf<RockActor>());
    REQUIRE(actor);
    for (Setup& setup : setups) {
        setup.watches = false;
        setup.pushesOthers = true;
        REQUIRE(!Attach(game, actor.Value(), chain, setup).IsNull());
    }

    REQUIRE(world.FinishSpawning(actor.Value()));
    REQUIRE(game.engine->RunFrame());
    CHECK(game.Extensions().HaveAllFeaturesReachedInitState(actor.Value(), InitTestFour.Id()));
    CHECK(logs.Took(0));
}

// 사라지기로 한 참여자는 기다리던 것이 와도 넘어가는 일을 하지 않는다.
TEST(InitState_LeavingParticipantsStayStill) {
    ExtensionLogs logs;
    Chain chain;
    InitGame game;
    REQUIRE(game.Begin());
    chain.Read();
    const InitWait waits[] = {{InitTestThree.Id(), game.b, InitTestTwo.Id()}};
    Setup setup;
    setup.feature = game.a;
    setup.waits = waits;
    World& world = game.Current();
    auto actor = world.SpawnActorDeferred(ObjectTypeIdOf<RockActor>());
    REQUIRE(actor);
    const ObjectHandle part = Attach(game, actor.Value(), chain, setup);
    REQUIRE(!part.IsNull());
    REQUIRE(world.FinishSpawning(actor.Value()));
    REQUIRE(game.engine->RunFrame());
    const Counts before = CountsOf(game, part);
    CHECK(before.changes == 2);
    REQUIRE(world.DestroyComponent(part));
    REQUIRE(game.Change(actor.Value(), game.b, InitTestTwo.Id()));
    REQUIRE(game.Extensions().CheckInitStateParticipants(world, actor.Value()));
    const Counts after = CountsOf(game, part);
    CHECK(after.changes == before.changes && after.heard == before.heard &&
          after.checks == before.checks);
    CHECK(game.Extensions().InitStateOf(actor.Value(), game.a) == InitTestTwo.Id());
    CHECK(logs.Took(0));
}

// 순서에 없는 상태로는 넘어가는 일을 시작하지도 않는다. 처음 한 번 알린다.
TEST(InitState_UnknownStatesStopBeforeTheWork) {
    ExtensionLogs logs;
    InitGame game;
    REQUIRE(game.Begin());
    Chain chain;
    const tags::TagId states[] = {InitTestOne.Id(), InitTestStranger.Id(), InitTestTwo.Id()};
    World& world = game.Current();
    auto actor = world.SpawnActorDeferred(ObjectTypeIdOf<RockActor>());
    REQUIRE(actor);
    Setup setup;
    setup.feature = game.a;
    const ObjectHandle part = Attach(game, actor.Value(), chain, setup);
    REQUIRE(!part.IsNull());
    REQUIRE(world.With<TestInitComponent>(part, [&states](TestInitComponent& component) noexcept {
        component.chain = Span<const tags::TagId>(states);
    }));
    REQUIRE(world.FinishSpawning(actor.Value()));
    REQUIRE(game.engine->RunFrame());
    CHECK(CountsOf(game, part).changes == 1);
    CHECK(logs.Took(0, 1));
    REQUIRE(game.Extensions().CheckInitStateParticipants(world, actor.Value()));
    CHECK(CountsOf(game, part).changes == 1);
    auto moved = world.With<TestInitComponent>(part, [](TestInitComponent& component) noexcept {
        return component.participation.TryChangeState(component, InitTestStranger.Id());
    });
    CHECK(moved.Error() == ErrorCode::InvalidArgument);
    CHECK(game.Extensions().InitStateOf(actor.Value(), game.a) == InitTestOne.Id());
    CHECK(logs.Took(0));
}

// 감시를 걸자마자 온 알림 안에서 참여를 그만두거나 다시 감시하면 나중 것이 남는다.
TEST(InitState_WatchesChangeInsideTheirFirstCall) {
    for (const bool watchesAgain : {false, true}) {
        ExtensionLogs logs;
        InitGame game;
        REQUIRE(game.Begin());
        chain.Read();
        World& world = game.Current();
        const ObjectHandle rock = game.Spawn<RockActor>();
        REQUIRE(game.Change(rock, game.b, InitTestOne.Id()));
        REQUIRE(game.Change(rock, game.c, InitTestOne.Id()));
        // 이름은 깨어나기 전에 정한다.
        auto added = world.AddComponentDeferred<TestInitComponent>(rock);
        REQUIRE(added);
        const ObjectHandle part = added.Value();
        REQUIRE(world.With<TestInitComponent>(part, [&](TestInitComponent& component) noexcept {
            component.feature = game.a;
            component.watches = false;
            component.heardAct = watchesAgain ? InitHeardAct::Watch : InitHeardAct::Unregister;
            component.watchNext = game.c;
        }));
        REQUIRE(world.FinishAddingComponent(part));
        REQUIRE(world.With<TestInitComponent>(part, [&](TestInitComponent& component) noexcept {
            return component.participation.Watch(component, game.b, {}, true);
        }));
        CHECK(CountsOf(game, part).heard == 1);
        REQUIRE(game.Change(rock, game.b, InitTestTwo.Id()));
        CHECK(CountsOf(game, part).heard == 1);
        REQUIRE(game.Change(rock, game.c, InitTestTwo.Id()));
        CHECK(CountsOf(game, part).heard == (watchesAgain ? 2u : 1u));
        CHECK(logs.Took(0));
    }
}

// 상태를 옮기는 일을 하다가 스스로 빠지거나 파괴를 요청하면 거기서 멈춘다.
TEST(InitState_ParticipantsMayLeaveWhileChanging) {
    struct Case {
        InitChangingAct act;
        const char* heard;
    };
    const Case cases[] = {{InitChangingAct::None, "cA1cA2cA3cA4"},
                          {InitChangingAct::Unregister, "cA1cA2"},
                          {InitChangingAct::DestroySelf, "cA1cA2"},
                          {InitChangingAct::DestroyOwner, "cA1cA2"}};
    for (const Case& item : cases) {
        ExtensionLogs logs;
        StateTrace trace;
        Chain chain;
        InitGame game;
        REQUIRE(game.Begin());
        chain.Read();
        InitStateWatchHandle onClass =
            game.WatchClass(ObjectTypeIdOf<RockActor>(), {}, {}, game.Record('c', trace));
        Setup setup;
        setup.feature = game.a;
        setup.act = item.act;
        setup.actAt = InitTestThree.Id();
        World& world = game.Current();
        auto actor = world.SpawnActorDeferred(ObjectTypeIdOf<RockActor>());
        REQUIRE(actor);
        const ObjectHandle part = Attach(game, actor.Value(), chain, setup);
        REQUIRE(!part.IsNull());
        REQUIRE(world.FinishSpawning(actor.Value()));
        REQUIRE(game.engine->RunFrame());
        CHECK(trace.Took(item.heard));
        const bool stays = item.act == InitChangingAct::None;
        CHECK(game.Extensions().InitStateOf(actor.Value(), game.a).IsValid() == stays);
        CHECK(game.Describes(stays ? "actors with features: 1" : "actors with features: 0"));
        CHECK(world.HasActor(actor.Value()) == (item.act != InitChangingAct::DestroyOwner));
        CHECK(logs.Took(0));
    }
}

// 참여를 풀지 않고 사라진 컴포넌트는 상태를 남기지만 다시 불리지 않는다.
TEST(InitState_ForgottenParticipantsAreNotCalled) {
    ExtensionLogs logs;
    Chain chain;
    InitGame game;
    REQUIRE(game.Begin());
    chain.Read();
    Setup setup;
    setup.feature = game.a;
    setup.forgetsToUnregister = true;
    World& world = game.Current();
    ActorExtensionSubsystem& extensions = game.Extensions();
    auto actor = world.SpawnActorDeferred(ObjectTypeIdOf<RockActor>());
    REQUIRE(actor);
    const ObjectHandle part = Attach(game, actor.Value(), chain, setup);
    REQUIRE(!part.IsNull());
    REQUIRE(world.FinishSpawning(actor.Value()));
    REQUIRE(game.engine->RunFrame());
    CHECK(extensions.ImplementerOf(actor.Value(), game.a) == part);
    REQUIRE(world.DestroyComponent(part));
    REQUIRE(game.engine->RunFrame());
    CHECK(extensions.InitStateOf(actor.Value(), game.a) == InitTestFour.Id());
    CHECK(extensions.ImplementerOf(actor.Value(), game.a).IsNull());
    REQUIRE(game.Change(actor.Value(), game.b, InitTestOne.Id()));
    REQUIRE(extensions.CheckInitStateParticipants(world, actor.Value()));
    REQUIRE(extensions.RemoveActorFeatures(world, actor.Value()));
    CHECK(game.Describes("actors with features: 0"));
    CHECK(logs.Took(0));
}

// Actor 자신도 참여자다. 사라지면 그 Actor의 기능과 감시가 모두 없어진다.
TEST(InitState_ActorsParticipateThemselves) {
    ExtensionLogs logs;
    StateTrace trace;
    Chain chain;
    InitGame game;
    REQUIRE(game.Begin());
    chain.Read();
    World& world = game.Current();
    ActorExtensionSubsystem& extensions = game.Extensions();
    auto spawned = world.SpawnActorDeferred(ObjectTypeIdOf<TestInitActor>());
    REQUIRE(spawned);
    const ObjectHandle actor = spawned.Value();
    REQUIRE(world.With<TestInitActor>(
        actor, [&](TestInitActor& value) noexcept { value.feature = game.a; }));
    Setup setup;
    setup.feature = game.b;
    REQUIRE(!Attach(game, actor, chain, setup).IsNull());
    REQUIRE(world.FinishSpawning(actor));
    REQUIRE(game.engine->RunFrame());
    CHECK(extensions.ImplementerOf(actor, game.a) == actor);
    CHECK(extensions.InitStateOf(actor, game.b) == InitTestFour.Id());
    InitStateWatchHandle watch = game.Watch(actor, {}, {}, game.Record('w', trace));
    const auto step = [&](tags::TagId desired) noexcept {
        return world.With<TestInitActor>(actor, [&](TestInitActor& value) noexcept {
            return value.participation.TryChangeState(value, desired);
        });
    };
    auto changed = step(InitTestOne.Id());
    CHECK(changed && changed.Value());
    // 같은 상태면 옮기지 않고 알리지도 않는다.
    auto again = step(InitTestOne.Id());
    CHECK(again && !again.Value());
    CHECK(trace.Took("wA1"));
    REQUIRE(world.DestroyActor(actor));
    REQUIRE(game.engine->RunFrame());
    CHECK(!watch.IsValid() && game.Describes("actors with features: 0"));
    CHECK(logs.Took(0));
}

// 확장을 받지 않는 World의 참여자는 아무 일도 없이 지낸다.
TEST(InitState_PreviewWorldsDoNotTrackStates) {
    ExtensionLogs logs;
    Chain chain;
    InitGame game;
    REQUIRE(game.Begin());
    chain.Read();
    REQUIRE(game.OpenAnotherWorld(WorldKind::Preview));
    World& preview = game.Current();
    ActorExtensionSubsystem& extensions = game.Extensions();
    Setup setup;
    setup.feature = game.a;
    setup.pushesOthers = true;
    auto actor = preview.SpawnActorDeferred(ObjectTypeIdOf<RockActor>());
    REQUIRE(actor);
    const ObjectHandle part = Attach(game, actor.Value(), chain, setup);
    REQUIRE(!part.IsNull());
    REQUIRE(preview.FinishSpawning(actor.Value()));
    REQUIRE(preview.With<TestInitComponent>(part, [](TestInitComponent& component) noexcept {
        component.OnStart();
        component.participation.Unregister(component);
    }));
    CHECK(CountsOf(game, part).changes == 0);
    CHECK(!extensions.InitStateOf(actor.Value(), game.a).IsValid());
    CHECK(game.Change(actor.Value(), game.a, InitTestOne.Id()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(extensions.CheckInitStateParticipants(preview, actor.Value()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(extensions.RemoveActorFeatures(preview, actor.Value()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Took(0));
}

} // namespace rocks::test::init_state_participant_tests_file
