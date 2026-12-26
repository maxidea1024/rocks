#include "InitStateTestSupport.h"

#include <ModularGameplay/ActorExtensionReceiver.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>

// 상태 순서와 Actor 기능의 시험이다(Docs/Design/ModularGameplay 4.2·4.3절, MG3).
namespace rocks::test::init_state_tests_file {

using namespace init_state;

// 앞·뒤·사이에 넣은 순서와 비교 표, 잘못된 부름이다.
TEST(InitState_OrderAndComparison) {
    ExtensionLogs logs;
    ExtensionGame game;
    REQUIRE(game.Start());
    ActorExtensionSubsystem& extensions = game.Extensions();
    const tags::TagId one = InitTestOne.Id();
    const tags::TagId two = InitTestTwo.Id();
    const tags::TagId three = InitTestThree.Id();
    const tags::TagId four = InitTestFour.Id();
    const tags::TagId stranger = InitTestStranger.Id();
    const auto add = [&](tags::TagId state, InitStatePlacement placement,
                         tags::TagId relativeTo = {}) noexcept {
        auto added = extensions.RegisterInitState(state, placement, relativeTo);
        return added ? ErrorCode::None : added.Error();
    };
    CHECK(add(two, InitStatePlacement::Before, one) == ErrorCode::NotFound);
    CHECK(add(three, InitStatePlacement::Last) == ErrorCode::None);
    CHECK(add(one, InitStatePlacement::First) == ErrorCode::None);
    CHECK(add(four, InitStatePlacement::After, three) == ErrorCode::None);
    CHECK(add(two, InitStatePlacement::Before, three) == ErrorCode::None);
    CHECK(add(two, InitStatePlacement::Last) == ErrorCode::AlreadyExists);
    CHECK(add({}, InitStatePlacement::Last) == ErrorCode::InvalidArgument);
    CHECK(add(stranger, InitStatePlacement::Last, one) == ErrorCode::InvalidArgument);
    CHECK(add(stranger, InitStatePlacement::After) == ErrorCode::InvalidArgument);
    CHECK(add(stranger, InitStatePlacement::After, stranger) == ErrorCode::NotFound);

    const tags::TagId order[] = {one, two, three, four};
    for (uint32 left = 0; left < 4; ++left) {
        for (uint32 right = 0; right < 4; ++right) {
            CHECK(extensions.IsInitStateAtOrAfter(order[left], order[right]) == (left >= right));
        }

        CHECK(extensions.IsInitStateAtOrAfter(order[left], {}));
        CHECK(!extensions.IsInitStateAtOrAfter({}, order[left]));
    }

    CHECK(extensions.IsInitStateAtOrAfter({}, {}));
    CHECK(logs.Took(0));
    // 순서에 없는 태그는 한 번만 알린다.
    CHECK(!extensions.IsInitStateAtOrAfter(stranger, one));
    CHECK(logs.Took(0, 1));
    CHECK(!extensions.IsInitStateAtOrAfter(one, stranger));
    CHECK(!extensions.IsInitStateAtOrAfter(stranger, stranger));
    CHECK(logs.Took(0));
}

// 기능을 만들고 옮기고 되돌리고 묻는다. 수신하지 않는 Actor도 쓴다.
TEST(InitState_FeaturesKeepTheirState) {
    ExtensionLogs logs;
    InitGame game;
    REQUIRE(game.Begin());
    World& world = game.Current();
    ActorExtensionSubsystem& extensions = game.Extensions();
    const ObjectHandle rock = game.Spawn<RockActor>();
    const auto part = world.AddComponent<Part>(rock);
    const auto extra = world.AddComponent<ExtraPart>(rock);
    REQUIRE(part && extra);
    // 기능이 하나도 없다.
    CHECK(!extensions.HaveAllFeaturesReachedInitState(rock, {}));
    CHECK(!extensions.InitStateOf(rock, game.a).IsValid());
    CHECK(!extensions.HasFeatureReachedInitState(rock, game.a, InitTestOne.Id()));

    REQUIRE(extensions.RegisterFeatureImplementer(world, rock, game.a, part.Value()));
    CHECK(!extensions.InitStateOf(rock, game.a).IsValid());
    CHECK(extensions.ImplementerOf(rock, game.a) == part.Value());
    CHECK(extensions.ImplementerOf(rock, game.a, InitTestOne.Id()).IsNull());
    CHECK(extensions.HaveAllFeaturesReachedInitState(rock, {}));
    REQUIRE(
        extensions.ChangeFeatureInitState(world, rock, game.a, part.Value(), InitTestThree.Id()));
    REQUIRE(
        extensions.ChangeFeatureInitState(world, rock, game.b, extra.Value(), InitTestTwo.Id()));
    CHECK(extensions.InitStateOf(rock, game.a) == InitTestThree.Id());
    CHECK(extensions.HasFeatureReachedInitState(rock, game.a, InitTestTwo.Id()));
    CHECK(!extensions.HasFeatureReachedInitState(rock, game.a, InitTestFour.Id()));
    CHECK(extensions.HaveAllFeaturesReachedInitState(rock, InitTestTwo.Id()));
    CHECK(!extensions.HaveAllFeaturesReachedInitState(rock, InitTestThree.Id()));
    CHECK(extensions.HaveAllFeaturesReachedInitState(rock, InitTestThree.Id(), game.b));

    Array<ObjectHandle> found(game.allocator);
    REQUIRE(extensions.FeatureImplementers(rock, {}, {}, found));
    REQUIRE(found.Size() == 2);
    CHECK(found[0] == part.Value() && found[1] == extra.Value());
    found.Clear();
    REQUIRE(extensions.FeatureImplementers(rock, InitTestThree.Id(), {}, found));
    CHECK(found.Size() == 1 && found[0] == part.Value());
    found.Clear();
    REQUIRE(extensions.FeatureImplementers(rock, {}, game.a, found));
    CHECK(found.Size() == 1 && found[0] == extra.Value());

    // 되돌리고, 같은 이름의 구현 객체를 바꾼다.
    REQUIRE(extensions.ChangeFeatureInitState(world, rock, game.a, part.Value(), InitTestOne.Id()));
    CHECK(extensions.InitStateOf(rock, game.a) == InitTestOne.Id());
    REQUIRE(extensions.RegisterFeatureImplementer(world, rock, game.a, extra.Value()));
    CHECK(extensions.InitStateOf(rock, game.a) == InitTestOne.Id());
    CHECK(extensions.ImplementerOf(rock, game.a) == extra.Value());

    // 한 객체가 구현한 기능을 모두 지운다.
    REQUIRE(extensions.RemoveFeatureImplementer(world, rock, extra.Value()));
    CHECK(!extensions.HaveAllFeaturesReachedInitState(rock, {}));
    CHECK(extensions.RemoveFeatureImplementer(world, rock, extra.Value()).IsOk());
    CHECK(logs.Took(0));
}

// 구현 객체가 스스로 지우지 않고 사라지면 상태만 남고, 다음에 지울 때 함께 정리한다.
TEST(InitState_LostImplementersLeaveTheState) {
    ExtensionLogs logs;
    InitGame game;
    REQUIRE(game.Begin());
    World& world = game.Current();
    ActorExtensionSubsystem& extensions = game.Extensions();
    const ObjectHandle rock = game.Spawn<RockActor>();
    const auto part = world.AddComponent<Part>(rock);
    REQUIRE(part);
    REQUIRE(extensions.ChangeFeatureInitState(world, rock, game.a, part.Value(), InitTestTwo.Id()));
    REQUIRE(game.Change(rock, game.b, InitTestOne.Id()));
    REQUIRE(world.DestroyComponent(part.Value()));
    CHECK(extensions.ImplementerOf(rock, game.a).IsNull());
    REQUIRE(game.engine->RunFrame());
    CHECK(extensions.InitStateOf(rock, game.a) == InitTestTwo.Id());
    CHECK(extensions.ImplementerOf(rock, game.a).IsNull());
    CHECK(extensions.ChangeFeatureInitState(world, rock, game.a, part.Value(), InitTestThree.Id())
              .Error() == ErrorCode::StaleHandle);
    CHECK(extensions.InitStateOf(rock, game.a) == InitTestTwo.Id());
    REQUIRE(extensions.RemoveFeatureImplementer(world, rock, rock));
    CHECK(!extensions.InitStateOf(rock, game.a).IsValid());
    // 구현 객체를 정하지 않은 기능은 남는다.
    CHECK(extensions.InitStateOf(rock, game.b) == InitTestOne.Id());
    CHECK(logs.Took(0));
}

// 받지 않는 부름과 그 뒤에도 그대로인 상태다.
TEST(InitState_ReportsBadArguments) {
    ExtensionLogs logs;
    InitGame game;
    REQUIRE(game.Begin());
    World& world = game.Current();
    ActorExtensionSubsystem& extensions = game.Extensions();
    const ObjectHandle rock = game.Spawn<RockActor>();
    const auto change = [&](ObjectHandle actor, Name feature, ObjectHandle implementer,
                            tags::TagId state) noexcept {
        auto changed = extensions.ChangeFeatureInitState(world, actor, feature, implementer, state);
        return changed ? ErrorCode::None : changed.Error();
    };
    CHECK(change(rock, game.a, {}, InitTestStranger.Id()) == ErrorCode::InvalidArgument);
    CHECK(change(rock, game.a, {}, {}) == ErrorCode::InvalidArgument);
    CHECK(change(rock, Name(), {}, InitTestOne.Id()) == ErrorCode::InvalidArgument);
    CHECK(change({}, game.a, {}, InitTestOne.Id()) != ErrorCode::None);
    CHECK(extensions.RegisterFeatureImplementer(world, rock, Name(), rock).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(extensions.RemoveFeatureImplementer(world, rock, {}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(extensions.WatchActorInitState(world, rock, game.a, {}, InitStateHandler{}, false)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(extensions
              .WatchClassInitState({}, game.a, {},
                                   game.Handler([](const InitStateChange&) noexcept {}), false)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(extensions
              .WatchClassInitState(ObjectTypeIdOf<Part>(), game.a, {},
                                   game.Handler([](const InitStateChange&) noexcept {}), false)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(!extensions.HaveAllFeaturesReachedInitState(rock, {}));
    CHECK(game.Describes("actors with features: 0"));

    REQUIRE(world.DestroyActor(rock));
    CHECK(change(rock, game.a, {}, InitTestOne.Id()) == ErrorCode::Destroyed);
    CHECK(extensions
              .WatchActorInitState(world, rock, game.a, {},
                                   game.Handler([](const InitStateChange&) noexcept {}), false)
              .Error() == ErrorCode::Destroyed);
    CHECK(logs.Took(0));
}

// 수신을 그만두면 기능과 감시도 지운다. 맵을 바꾸면 기록은 비고 순서와 클래스 감시는 남는다.
TEST(InitState_RecordsEndWithTheReceiverAndTheWorld) {
    ExtensionLogs logs;
    StateTrace trace;
    InitGame game;
    REQUIRE(game.Begin());
    ActorExtensionSubsystem& extensions = game.Extensions();
    const ObjectHandle hero = game.Spawn<HeroActor>();
    REQUIRE(game.Change(hero, game.a, InitTestOne.Id()));
    InitStateWatchHandle onHero = game.Watch(hero, {}, {}, game.Record('w', trace));
    CHECK(onHero.IsValid());
    REQUIRE(extensions.RemoveReceiver(game.Current(), hero));
    CHECK(!onHero.IsValid() && !extensions.InitStateOf(hero, game.a).IsValid());
    REQUIRE(extensions.AddReceiver(game.Current(), hero));

    const ObjectHandle rock = game.Spawn<RockActor>();
    REQUIRE(game.Change(rock, game.a, InitTestTwo.Id()));
    InitStateWatchHandle onRock = game.Watch(rock, {}, {}, game.Record('w', trace));
    InitStateWatchHandle onClass =
        game.WatchClass(ObjectTypeIdOf<RockActor>(), {}, {}, game.Record('c', trace));
    REQUIRE(game.OpenAnotherWorld());
    REQUIRE(game.engine->RunFrame());
    CHECK(!onRock.IsValid() && onClass.IsValid());
    CHECK(!extensions.InitStateOf(rock, game.a).IsValid());
    CHECK(game.Describes("actors with features: 0"));
    CHECK(extensions.RegisterInitState(InitTestOne.Id(), InitStatePlacement::Last).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(trace.Took(""));
    REQUIRE(game.Change(game.Spawn<RockActor>(), game.b, InitTestOne.Id()));
    CHECK(trace.Took("cB1"));
    onClass.Reset();
    CHECK(!onClass.IsValid() && game.Describes("class watches: 0"));
    CHECK(logs.Took(0));
}

// game.dumpextensions가 보이는 글이다.
TEST(InitState_DescribeListsFeatures) {
    ExtensionLogs logs;
    StateTrace trace;
    InitGame game;
    REQUIRE(game.Begin());
    const ObjectHandle rock = game.Spawn<RockActor>();
    REQUIRE(game.Change(rock, game.a, InitTestTwo.Id()));
    REQUIRE(game.Extensions().RegisterFeatureImplementer(game.Current(), rock, game.b, rock));
    InitStateWatchHandle onRock = game.Watch(rock, {}, {}, game.Record('w', trace));
    InitStateWatchHandle onClass =
        game.WatchClass(ObjectTypeIdOf<Actor>(), {}, {}, game.Record('c', trace));
    CHECK(game.Describes("init state order: Test.InitState.One Test.InitState.Two "
                         "Test.InitState.Three Test.InitState.Four\n"));
    CHECK(game.Describes("class watches: 1\nactors with features: 1\n"));
    CHECK(game.Describes("(1 watches): A=Test.InitState.Two B=(none)\n"));
    CHECK(logs.Took(0));
}

// 할당이 어디서 실패해도 상태는 옮겨지거나 그대로이고, 알리지 못한 것은 로그에 남는다.
TEST(InitState_SurvivesAllocationFailures) {
    // 순번마다 새 게임을 쓴다. 앞에서 확보한 저장소가 실패할 자리를 가리지 않는다.
    bool failed = true;
    for (uint32 number = 1; failed; ++number) {
        REQUIRE(number < 60);
        ExtensionLogs logs;
        StateTrace trace;
        InitGame game;
        REQUIRE(game.Begin());
        ActorExtensionSubsystem& extensions = game.Extensions();
        InitStateWatchHandle onClass =
            game.WatchClass(ObjectTypeIdOf<Actor>(), {}, {}, game.Record('c', trace));
        const ObjectHandle rock = game.Spawn<RockActor>();
        const ObjectHandle other = game.Spawn<RockActor>();
        game.allocator.FailAt(number);
        auto registered =
            extensions.RegisterFeatureImplementer(game.Current(), other, game.b, other);
        auto changed = game.Change(rock, game.a, InitTestOne.Id());
        failed = game.allocator.failed;
        game.allocator.FailAt(0);
        CHECK(registered.IsOk() == (extensions.ImplementerOf(other, game.b) == other));
        CHECK(registered || registered.Error() == ErrorCode::OutOfMemory);
        if (changed) {
            // 상태는 바뀌었고, 알리지 못했으면 로그가 있다.
            const bool heard = trace.length != 0;
            CHECK(extensions.InitStateOf(rock, game.a) == InitTestOne.Id());
            CHECK(trace.Took(heard ? "cA1" : ""));
            CHECK(heard || (failed && registered));
            CHECK(logs.Took(heard ? 0 : 1));
        } else {
            CHECK(failed && registered && changed.Error() == ErrorCode::OutOfMemory);
            CHECK(!extensions.InitStateOf(rock, game.a).IsValid());
            CHECK(trace.Took(""));
            CHECK(logs.Took(0));
        }

        // 실패한 부름은 빈 기록을 남기지 않는다.
        const uint32 kept = (registered ? 1 : 0) + (changed ? 1 : 0);
        CHECK(game.Describes(kept == 2 ? "actors with features: 2" : "actors with features: 1"));
        REQUIRE(game.Change(rock, game.a, InitTestTwo.Id()));
        CHECK(trace.Took("cA2"));
        CHECK(logs.Took(0));
    }

    failed = true;
    for (uint32 number = 1; failed; ++number) {
        REQUIRE(number < 60);
        ExtensionLogs logs;
        StateTrace trace;
        InitGame game;
        REQUIRE(game.Begin());
        const ObjectHandle rock = game.Spawn<RockActor>();
        const ObjectHandle bare = game.Spawn<SquireActor>();
        REQUIRE(game.Change(rock, game.a, InitTestOne.Id()));
        InitStateHandler onBare = game.Record('b', trace);
        InitStateHandler onActor = game.Record('w', trace);
        InitStateHandler onEvery = game.Record('c', trace);
        game.allocator.FailAt(number);
        // 기록이 없던 Actor, 이미 이른 기능이 있는 Actor, 클래스다.
        InitStateWatchHandle bareWatch = game.Watch(bare, {}, {}, Move(onBare));
        InitStateWatchHandle actorWatch = game.Watch(rock, {}, {}, Move(onActor), true);
        InitStateWatchHandle classWatch =
            game.WatchClass(ObjectTypeIdOf<RockActor>(), {}, {}, Move(onEvery), true);
        failed = game.allocator.failed;
        game.allocator.FailAt(0);
        // 감시를 얻고도 듣지 못했으면 로그가 있다.
        const bool actorHeard = StringView(trace.text).Contains("wA1");
        const bool classHeard = StringView(trace.text).Contains("cA1");
        CHECK(trace.Took(actorHeard ? (classHeard ? "wA1cA1" : "wA1") : (classHeard ? "cA1" : "")));
        const uint32 missed = (actorWatch.IsValid() && !actorHeard ? 1 : 0) +
                              (classWatch.IsValid() && !classHeard ? 1 : 0);
        CHECK(logs.Took(missed));
        const uint32 watching = (bareWatch.IsValid() ? 1 : 0) + (actorWatch.IsValid() ? 1 : 0) +
                                (classWatch.IsValid() ? 1 : 0);
        CHECK(watching + missed == (failed ? 2u + 2 * missed : 3u));
        CHECK(game.Describes(bareWatch.IsValid() ? "actors with features: 2"
                                                 : "actors with features: 1"));
        CHECK(game.Describes(classWatch.IsValid() ? "class watches: 1" : "class watches: 0"));
        REQUIRE(game.Change(rock, game.b, InitTestOne.Id()));
        CHECK(trace.Took(actorWatch.IsValid() ? (classWatch.IsValid() ? "wB1cB1" : "wB1")
                                              : (classWatch.IsValid() ? "cB1" : "")));
        CHECK(logs.Took(0));
    }
}

} // namespace rocks::test::init_state_tests_file
