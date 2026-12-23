#include "ActorRegenerationTestSupport.h"
#include "InitStateTestSupport.h"

#include <Base/InitializerList.h>
#include <ModularGameplayTestFixtures/TestInitActor.generated.h>
#include <ModularGameplayTestFixtures/TestInitActor.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <stdio.h>

// 상태 감시와 알림 순서의 시험이다(Docs/Design/ModularGameplay 4.4절, MG3).
namespace rocks::test::init_state_watch_tests_file {

using namespace init_state;
using modular_gameplay_fixture::TestInitActor;

// 기능과 상태로 거르고, callIfReached는 이미 이른 기능만 한 번 알린다. handle을 놓으면 그친다.
TEST(InitState_WatchesFilterFeaturesAndStates) {
    ExtensionLogs logs;
    StateTrace trace;
    InitGame game;
    REQUIRE(game.Begin());
    const ObjectHandle rock = game.Spawn<RockActor>();
    const ObjectHandle other = game.Spawn<RockActor>();
    REQUIRE(game.Extensions().RegisterFeatureImplementer(game.Current(), rock, game.c, {}));
    REQUIRE(game.Change(rock, game.a, InitTestTwo.Id()));
    REQUIRE(game.Change(rock, game.b, InitTestOne.Id()));
    InitStateWatchHandle every = game.Watch(rock, {}, {}, game.Record('e', trace), true);
    CHECK(trace.Took("eC0eA2eB1"));
    InitStateWatchHandle second =
        game.Watch(rock, {}, InitTestTwo.Id(), game.Record('s', trace), true);
    CHECK(trace.Took("sA2"));
    InitStateWatchHandle onlyB =
        game.Watch(rock, game.b, InitTestTwo.Id(), game.Record('b', trace), true);
    InitStateWatchHandle quiet = game.Watch(rock, {}, {}, game.Record('q', trace));
    CHECK(trace.Took(""));

    REQUIRE(game.Change(rock, game.b, InitTestThree.Id()));
    CHECK(trace.Took("eB3sB3bB3qB3"));
    // 되돌린 것과 같은 상태로 다시 옮긴 것도 알린다.
    REQUIRE(game.Change(rock, game.a, InitTestOne.Id()));
    CHECK(trace.Took("eA1qA1"));
    REQUIRE(game.Change(rock, game.a, InitTestOne.Id()));
    CHECK(trace.Took("eA1qA1"));
    REQUIRE(game.Change(other, game.a, InitTestFour.Id()));
    CHECK(trace.Took(""));

    every.Reset();
    CHECK(!every.IsValid() && second.IsValid());
    InitStateWatchHandle moved = Move(second);
    quiet = Move(moved);
    CHECK(!second.IsValid() && !moved.IsValid() && quiet.IsValid());
    REQUIRE(game.Change(rock, game.a, InitTestFour.Id()));
    CHECK(trace.Took("sA4"));
    CHECK(logs.Took(0));
}

// 한 변화는 Actor 감시자, 자기 클래스, 부모 클래스, Actor 순서로 듣는다.
TEST(InitState_ClassWatchesHearDerivedActors) {
    ExtensionLogs logs;
    StateTrace trace;
    InitGame game;
    REQUIRE(game.Begin());
    const ObjectHandle squire = game.Spawn<SquireActor>();
    const ObjectHandle hero = game.Spawn<HeroActor>();
    const ObjectHandle rock = game.Spawn<RockActor>();
    InitStateWatchHandle root =
        game.WatchClass(ObjectTypeIdOf<Actor>(), {}, {}, game.Record('r', trace));
    InitStateWatchHandle onHero =
        game.WatchClass(ObjectTypeIdOf<HeroActor>(), {}, {}, game.Record('h', trace));
    InitStateWatchHandle onHeroToo =
        game.WatchClass(ObjectTypeIdOf<HeroActor>(), {}, {}, game.Record('i', trace));
    InitStateWatchHandle onSquire =
        game.WatchClass(ObjectTypeIdOf<SquireActor>(), {}, {}, game.Record('s', trace));
    InitStateWatchHandle one = game.Watch(squire, {}, {}, game.Record('a', trace));
    REQUIRE(game.Change(squire, game.a, InitTestOne.Id()));
    CHECK(trace.Took("aA1sA1hA1iA1rA1"));
    REQUIRE(game.Change(hero, game.b, InitTestTwo.Id()));
    CHECK(trace.Took("hB2iB2rB2"));
    REQUIRE(game.Change(rock, game.c, InitTestThree.Id()));
    CHECK(trace.Took("rC3"));

    // 이미 이른 것은 기록을 만든 순서로 듣는다.
    InitStateWatchHandle lateHero =
        game.WatchClass(ObjectTypeIdOf<HeroActor>(), {}, {}, game.Record('l', trace), true);
    CHECK(trace.Took("lA1lB2"));
    InitStateWatchHandle lateRoot = game.WatchClass(ObjectTypeIdOf<Actor>(), {}, InitTestTwo.Id(),
                                                    game.Record('z', trace), true);
    CHECK(trace.Took("zB2zC3"));
    CHECK(logs.Took(0));
}

// 처리기 안에서 상태를 또 바꿔도 모든 감시자가 같은 순서로 본다.
TEST(InitState_ChangesInsideHandlersKeepTheOrder) {
    ExtensionLogs logs;
    StateTrace trace;
    InitGame game;
    REQUIRE(game.Begin());
    const ObjectHandle rock = game.Spawn<RockActor>();
    InitStateWatchHandle first =
        game.Watch(rock, {}, {}, game.Handler([&](const InitStateChange& change) noexcept {
            trace.Add('1', game.Letter(change.feature), change.state);
            if (change.feature == game.a && change.state == InitTestOne.Id()) {
                CHECK(game.Change(change.actor, game.a, InitTestTwo.Id()).IsOk());
                CHECK(game.Change(change.actor, game.b, InitTestOne.Id()).IsOk());
            }
        }));
    InitStateWatchHandle second =
        game.Watch(rock, {}, {}, game.Handler([&](const InitStateChange& change) noexcept {
            trace.Add('2', game.Letter(change.feature), change.state);
            // 알림보다 지금 상태가 앞서 있다.
            CHECK(change.state != InitTestOne.Id() || change.feature != game.a ||
                  game.Extensions().InitStateOf(change.actor, game.a) == InitTestTwo.Id());
        }));
    REQUIRE(game.Change(rock, game.a, InitTestOne.Id()));
    CHECK(trace.Took("1A12A11A22A21B12B1"));
    CHECK(logs.Took(0));
}

// 처리기 안에서 감시를 풀거나 새로 건다. 새 감시는 자기가 생기기 전의 변화를 듣지 않는다.
TEST(InitState_HandlersMayChangeTheWatches) {
    ExtensionLogs logs;
    StateTrace trace;
    InitGame game;
    REQUIRE(game.Begin());
    const ObjectHandle rock = game.Spawn<RockActor>();
    InitStateWatchHandle first;
    InitStateWatchHandle second;
    InitStateWatchHandle added;
    InitStateWatchHandle reached;
    first = game.Watch(rock, {}, {}, game.Handler([&](const InitStateChange& change) noexcept {
        trace.Add('1', game.Letter(change.feature), change.state);
        CHECK(game.Change(change.actor, game.a, InitTestTwo.Id()).IsOk());
        added = game.Watch(change.actor, {}, {}, game.Record('n', trace));
        reached = game.Watch(change.actor, {}, {}, game.Record('m', trace), true);
        // callIfReached의 알림도 지금 알림이 끝난 뒤에 온다.
        trace.Add('-', '-', {});
        second.Reset();
        first.Reset();
    }));
    second = game.Watch(rock, {}, {}, game.Record('2', trace));
    InitStateWatchHandle third = game.Watch(rock, {}, {}, game.Record('3', trace));
    REQUIRE(game.Change(rock, game.a, InitTestOne.Id()));
    CHECK(trace.Took("1A1--03A13A2mA2"));
    CHECK(!first.IsValid() && !second.IsValid());
    REQUIRE(game.Change(rock, game.a, InitTestThree.Id()));
    CHECK(trace.Took("3A3nA3mA3"));
    CHECK(logs.Took(0));
}

// 처리기 안에서 Actor를 파괴하거나 기능을 지우면 그 Actor의 남은 변화는 버리고 다른 Actor의 것은
// 알린다. 지운 뒤 같은 Actor가 다시 시작해도 옛 변화는 오지 않는다.
TEST(InitState_LeavingActorsDropTheirChanges) {
    for (const bool destroys : {false, true}) {
        ExtensionLogs logs;
        StateTrace trace;
        InitGame game;
        REQUIRE(game.Begin());
        World& world = game.Current();
        const ObjectHandle rock = game.Spawn<RockActor>();
        const ObjectHandle other = game.Spawn<RockActor>();
        InitStateWatchHandle root = game.WatchClass(
            ObjectTypeIdOf<RockActor>(), {}, {},
            game.Handler([&](const InitStateChange& change) noexcept {
                trace.Add('1', game.Letter(change.feature), change.state);
                if (change.feature != game.a || change.state != InitTestOne.Id()) {
                    return;
                }

                CHECK(game.Change(rock, game.a, InitTestTwo.Id()).IsOk());
                CHECK(game.Change(other, game.b, InitTestOne.Id()).IsOk());
                if (destroys) {
                    CHECK(world.DestroyActor(rock).IsOk());
                } else {
                    CHECK(game.Extensions().RemoveActorFeatures(world, rock).IsOk());
                    CHECK(game.Change(rock, game.c, InitTestThree.Id()).IsOk());
                }
            }));
        InitStateWatchHandle after =
            game.WatchClass(ObjectTypeIdOf<RockActor>(), {}, {}, game.Record('2', trace));
        REQUIRE(game.Change(rock, game.a, InitTestOne.Id()));
        CHECK(trace.Took(destroys ? "1A11B12B1" : "1A11B12B11C32C3"));
        REQUIRE(game.engine->RunFrame());
        CHECK(logs.Took(0));
    }
}

// 지운 기능을 같은 이름으로 다시 만들어도 옛 변화는 오지 않는다. Actor의 다른 기능은 그대로다.
TEST(InitState_RemovedFeaturesDropTheirChanges) {
    ExtensionLogs logs;
    StateTrace trace;
    InitGame game;
    REQUIRE(game.Begin());
    World& world = game.Current();
    ActorExtensionSubsystem& extensions = game.Extensions();
    const ObjectHandle rock = game.Spawn<RockActor>();
    const auto part = world.AddComponent<Part>(rock);
    REQUIRE(part);
    REQUIRE(game.Change(rock, game.b, InitTestOne.Id()));
    InitStateWatchHandle first =
        game.Watch(rock, {}, {}, game.Handler([&](const InitStateChange& change) noexcept {
            trace.Add('1', game.Letter(change.feature), change.state);
            if (change.feature != game.a || change.state != InitTestOne.Id()) {
                return;
            }

            CHECK(extensions
                      .ChangeFeatureInitState(world, rock, game.a, part.Value(), InitTestTwo.Id())
                      .IsOk());
            CHECK(game.Change(rock, game.b, InitTestTwo.Id()).IsOk());
            CHECK(extensions.RemoveFeatureImplementer(world, rock, part.Value()).IsOk());
            CHECK(extensions.RegisterFeatureImplementer(world, rock, game.a, {}).IsOk());
        }));
    InitStateWatchHandle second = game.Watch(rock, {}, {}, game.Record('2', trace));
    REQUIRE(extensions.ChangeFeatureInitState(world, rock, game.a, part.Value(), InitTestOne.Id()));
    CHECK(trace.Took("1A11B22B2"));
    REQUIRE(game.Change(rock, game.a, InitTestThree.Id()));
    CHECK(trace.Took("1A32A3"));
    CHECK(logs.Took(0));
}

// 처리기 안에서 다른 맵을 열면 옛 World의 남은 변화는 없던 일이 되고 새 World에서 다시 쓴다.
TEST(InitState_HandlersMayOpenAnotherWorld) {
    ExtensionLogs logs;
    StateTrace trace;
    InitGame game;
    REQUIRE(game.Begin());
    const ObjectHandle rock = game.Spawn<RockActor>();
    bool opens = true;
    InitStateWatchHandle onClass =
        game.WatchClass(ObjectTypeIdOf<RockActor>(), {}, {},
                        game.Handler([&](const InitStateChange& change) noexcept {
                            trace.Add('1', game.Letter(change.feature), change.state);
                            if (opens) {
                                opens = false;
                                CHECK(game.Change(change.actor, game.b, InitTestOne.Id()).IsOk());
                                CHECK(game.OpenAnotherWorld().IsOk());
                            }
                        }));
    InitStateWatchHandle after =
        game.WatchClass(ObjectTypeIdOf<RockActor>(), {}, {}, game.Record('2', trace));
    REQUIRE(game.Change(rock, game.a, InitTestOne.Id()));
    CHECK(trace.Took("1A1"));
    CHECK(game.Describes("actors with features: 0"));
    REQUIRE(game.Change(game.Spawn<RockActor>(), game.a, InitTestTwo.Id()));
    CHECK(trace.Took("1A22A2"));
    CHECK(logs.Took(0));
}

// 상한은 기능마다 센다. 한 번에 알릴 것이 아무리 많아도 모두 알린다.
TEST(InitState_AnnouncesLargeBatches) {
    constexpr uint32 Actors = 700;
    constexpr uint32 Features = 100;
    ExtensionLogs logs;
    InitGame game;
    REQUIRE(game.Begin());
    Name names[Features];
    for (uint32 index = 0; index < Features; ++index) {
        char text[16];
        (void)snprintf(text, sizeof(text), "Batch%u", index);
        auto name = game.Current().Objects().Names()->TryIntern(text);
        REQUIRE(name);
        names[index] = name.Value();
    }

    for (uint32 count = 0; count < Actors; ++count) {
        const ObjectHandle rock = game.Spawn<RockActor>();
        for (const Name name : names) {
            REQUIRE(game.Change(rock, name, InitTestOne.Id()));
        }
    }

    uint32 heard = 0;
    InitStateWatchHandle late =
        game.WatchClass(ObjectTypeIdOf<RockActor>(), {}, InitTestOne.Id(),
                        game.Handler([&heard](const InitStateChange&) noexcept { ++heard; }), true);
    CHECK(late.IsValid() && heard == Actors * Features);
    CHECK(logs.Took(0));
}

// 상태를 끝없이 오가는 처리기는 상한에서 멈춘다. 다른 기능의 변화와 그 뒤 변화는 알린다.
TEST(InitState_StopsEndlessChanges) {
    ExtensionLogs logs;
    InitGame game;
    REQUIRE(game.Begin());
    const ObjectHandle rock = game.Spawn<RockActor>();
    StateTrace trace;
    InitStateWatchHandle other = game.Watch(rock, game.b, {}, game.Record('o', trace));
    uint32 heard = 0;
    InitStateWatchHandle endless =
        game.Watch(rock, game.a, {}, game.Handler([&](const InitStateChange& change) noexcept {
            ++heard;
            const bool one = change.state == InitTestOne.Id();
            CHECK(game.Change(rock, game.a, one ? InitTestTwo.Id() : InitTestOne.Id()).IsOk());
            if (heard == MaxInitStateChangesPerFeature) {
                CHECK(game.Change(rock, game.b, InitTestThree.Id()).IsOk());
            }
        }));
    REQUIRE(game.Change(rock, game.a, InitTestOne.Id()));
    CHECK(heard == MaxInitStateChangesPerFeature);
    CHECK(trace.Took("oB3"));
    CHECK(logs.Took(1));
    // 다음 묶음에서는 다시 처음부터 센다.
    heard = 0;
    REQUIRE(game.Change(rock, game.a, InitTestOne.Id()));
    CHECK(heard == MaxInitStateChangesPerFeature);
    CHECK(trace.Took("oB3"));
    CHECK(logs.Took(1));
    endless.Reset();
    other.Reset();
    InitStateWatchHandle calm = game.Watch(rock, {}, {}, game.Record('w', trace));
    REQUIRE(game.Change(rock, game.b, InitTestOne.Id()));
    CHECK(trace.Took("wB1"));
    CHECK(logs.Took(0));
}

// 기능을 지웠다 새로 만들기를 되풀이하는 처리기는 이어진 깊이에서 멈춘다.
TEST(InitState_StopsEndlessRecreation) {
    ExtensionLogs logs;
    InitGame game;
    REQUIRE(game.Begin());
    const ObjectHandle rock = game.Spawn<RockActor>();
    uint32 heard = 0;
    InitStateWatchHandle endless =
        game.WatchClass(ObjectTypeIdOf<RockActor>(), {}, {},
                        game.Handler([&](const InitStateChange& change) noexcept {
                            ++heard;
                            CHECK(game.Extensions().RemoveActorFeatures(change.world, rock).IsOk());
                            CHECK(game.Change(rock, game.a, InitTestOne.Id()).IsOk());
                        }));
    REQUIRE(game.Change(rock, game.a, InitTestOne.Id()));
    CHECK(heard == MaxInitStateChangeDepth);
    CHECK(logs.Took(1));
}

// 재생성한 Actor는 남이 건 감시를 이어받고, 새로 만든 객체가 구현하던 기능은 처음부터 나아간다.
TEST(InitState_RegenerationMovesWatches) {
    for (const TypeId type : {ObjectTypeIdOf<RockActor>(), ObjectTypeIdOf<TestInitActor>()}) {
        ExtensionLogs logs;
        StateTrace trace;
        InitGame game;
        REQUIRE(game.Begin());
        World& world = game.Current();
        ActorExtensionSubsystem& extensions = game.Extensions();
        const ObjectHandle old = game.SpawnType(type);
        const auto part = world.AddComponent<Part>(old);
        REQUIRE(part);
        REQUIRE(
            extensions.ChangeFeatureInitState(world, old, game.a, part.Value(), InitTestTwo.Id()));
        REQUIRE(extensions.ChangeFeatureInitState(world, old, game.b, old, InitTestTwo.Id()));
        REQUIRE(game.Change(old, game.c, InitTestThree.Id()));
        InitStateWatchHandle watch = game.Watch(old, {}, {}, game.Record('w', trace));
        REQUIRE(game.engine->RunFrame());
        auto fresh = Regenerate(game, old, part.Value(), []() noexcept {});
        REQUIRE(fresh);
        CHECK(watch.IsValid());
        CHECK(!extensions.InitStateOf(old, game.c).IsValid());
        CHECK(!extensions.InitStateOf(fresh.Value(), game.a).IsValid());
        CHECK(!extensions.InitStateOf(fresh.Value(), game.b).IsValid());
        CHECK(extensions.InitStateOf(fresh.Value(), game.c) == InitTestThree.Id());
        CHECK(trace.Took(""));
        REQUIRE(game.Change(fresh.Value(), game.a, InitTestOne.Id()));
        CHECK(trace.Took("wA1"));

        // 새로 만들지 못한 Actor의 기록은 사라진다.
        const ObjectHandle ended[] = {fresh.Value()};
        REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(ended, 1)));
        const RegenerationSlot slot(world, fresh.Value());
        HandleMoves none{};
        REQUIRE(world.RemapRegeneratedHandles(&RemapMoves, &none));
        CHECK(!watch.IsValid() && game.Describes("actors with features: 0"));
        CHECK(logs.Took(0));
    }
}

// 스스로 참여하는 Actor를 재생성하면 새 객체가 깨어나며 다시 등록하고 처음부터 나아간다.
TEST(InitState_RegeneratedParticipantsStartOver) {
    ExtensionLogs logs;
    StateTrace trace;
    InitGame game;
    REQUIRE(game.Begin());
    World& world = game.Current();
    ActorExtensionSubsystem& extensions = game.Extensions();
    modular_gameplay_fixture::SharedInitFeature = game.a;
    const ObjectHandle old = game.Spawn<TestInitActor>();
    const auto part = world.AddComponent<Part>(old);
    REQUIRE(part);
    REQUIRE(game.engine->RunFrame());
    CHECK(extensions.ImplementerOf(old, game.a) == old);
    const auto step = [&world](ObjectHandle actor, tags::TagId desired) noexcept {
        auto changed = world.With<TestInitActor>(actor, [&](TestInitActor& value) noexcept {
            return value.participation.TryChangeState(value, desired);
        });
        return changed && changed.Value();
    };
    CHECK(step(old, InitTestOne.Id()) && step(old, InitTestTwo.Id()));
    InitStateWatchHandle watch = game.Watch(old, {}, {}, game.Record('w', trace));
    auto fresh = Regenerate(game, old, part.Value(), []() noexcept {});
    modular_gameplay_fixture::SharedInitFeature = {};
    REQUIRE(fresh);
    CHECK(watch.IsValid() && trace.Took(""));
    CHECK(extensions.ImplementerOf(old, game.a).IsNull());
    CHECK(extensions.ImplementerOf(fresh.Value(), game.a) == fresh.Value());
    CHECK(!extensions.InitStateOf(fresh.Value(), game.a).IsValid());
    CHECK(step(fresh.Value(), InitTestOne.Id()));
    CHECK(trace.Took("wA1"));
    REQUIRE(world.DestroyActor(fresh.Value()));
    REQUIRE(game.engine->RunFrame());
    CHECK(!watch.IsValid() && game.Describes("actors with features: 0"));
    CHECK(logs.Took(0));
}

// 감시 handle은 게임보다 오래 살아도 된다.
TEST(InitState_WatchHandlesOutliveTheGame) {
    ExtensionLogs logs;
    StateTrace trace;
    InitGame game;
    REQUIRE(game.Begin());
    InitStateWatchHandle onActor =
        game.Watch(game.Spawn<RockActor>(), {}, {}, game.Record('w', trace));
    InitStateWatchHandle onClass =
        game.WatchClass(ObjectTypeIdOf<Actor>(), {}, {}, game.Record('c', trace));
    CHECK(onActor.IsValid() && onClass.IsValid());
    game.End();
    CHECK(!onActor.IsValid() && !onClass.IsValid());
    CHECK(trace.Took("") && logs.Took(0));
}

} // namespace rocks::test::init_state_watch_tests_file
