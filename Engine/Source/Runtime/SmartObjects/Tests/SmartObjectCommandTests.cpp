#include "SmartObjectDrawTestSupport.h"

// smart_object 콘솔 명령이다(Docs/Design/SmartObject 8.6절).
namespace rocks::test {

namespace smart_object_command_tests_file {

namespace {

using namespace smart_object_test;

constexpr StringView NoWorld = "no world is running smart objects\n";
constexpr StringView Dump = "smart_object.dump";
constexpr StringView UnregisterAll = "smart_object.unregister_all";
constexpr StringView RegisterAll = "smart_object.register_all";
const Vec3d OtherPlace(-700.0, 0.0, 0.0);

} // namespace

TEST(SmartObjectCommand_DumpsEveryObject) {
    SmartObjectConsole console;
    CHECK(console.Run(Dump) == NoWorld);
    {
        WorldScene scene(3, WorldKind::Game, {}, &console.context);
        REQUIRE(scene.Ready());
        CHECK(console.Run(Dump) == NoWorld);
        REQUIRE(scene.Open());
        CHECK(console.Run(Dump) == "0 smart objects\n");
        ObjectHandle seat;
        REQUIRE(!scene.Seat(Vec3d{}, seat).IsNull());
        const SmartObjectHandle object = scene.ObjectOf(seat);
        const SmartObjectClaimHandle claim = scene.Claim(SlotAt(object, 1));
        REQUIRE(scene.Claim(SlotAt(object, 0)).IsSet() && scene.Occupy(claim));
        const SmartObjectHandle loose = scene.Put();
        REQUIRE(loose.IsSet() && scene.Objects().SetEnabled(loose, false));
        StringView text = console.Run(Dump);
        CHECK(text.Contains(" on "));
        CHECK(text.Contains(", enabled, slots: 1 free, 1 claimed, 1 occupied\n"));
        CHECK(text.Contains("without an actor, disabled, slots: 3 free, 0 claimed, 0 occupied\n"));
        CHECK(text.EndsWith("\n2 smart objects\n"));

        // 끝난 World는 명령을 받지 않는다.
        REQUIRE(scene.world->EndPlay(EndPlayReason::Quit));
        CHECK(console.Run(Dump) == NoWorld);
    }

    CHECK(console.Run(Dump) == NoWorld);
}

// 마지막에 시작한 World가 명령을 받는다. 앞의 World가 끝나도 그대로다.
TEST(SmartObjectCommand_LastStartedWorldAnswers) {
    SmartObjectConsole console;
    WorldScene first(1, WorldKind::Game, {}, &console.context);
    WorldScene second(1, WorldKind::Game, {}, &console.context);
    REQUIRE(first.Open() && second.Open() && first.Put().IsSet());
    CHECK(console.Run(Dump) == "0 smart objects\n");
    REQUIRE(second.Put().IsSet() && second.Put().IsSet());
    REQUIRE(first.world->EndPlay(EndPlayReason::Quit));
    CHECK(console.Run(Dump).EndsWith("\n2 smart objects\n"));
}

// 나중에 시작한 World가 끝나면 아직 도는 앞의 World가 다시 받는다. Tryout이 끝난 뒤의 편집 World가
// 그렇다.
TEST(SmartObjectCommand_ReturnsToTheWorldThatStillRuns) {
    ConditionLogs logs;
    SmartObjectConsole other;
    SmartObjectConsole console;
    WorldScene first(1, WorldKind::Game, {}, &console.context);
    REQUIRE(first.Open() && first.Put().IsSet());
    // 다른 콘솔의 World는 섞이지 않는다.
    WorldScene elsewhere(1, WorldKind::Game, {}, &other.context);
    REQUIRE(elsewhere.Open());
    WorldScene second(1, WorldKind::Game, {}, &console.context);
    WorldScene third(1, WorldKind::Game, {}, &console.context);
    REQUIRE(second.Open() && third.Open() && third.Put().IsSet() && third.Put().IsSet());
    // 가운데 것이 먼저 끝나도 그대로다.
    REQUIRE(second.world->EndPlay(EndPlayReason::Quit));
    CHECK(console.Run(Dump).EndsWith("\n2 smart objects\n"));
    REQUIRE(third.world->EndPlay(EndPlayReason::Quit));
    CHECK(console.Run(Dump).EndsWith("\n1 smart objects\n"));
    CHECK(other.Run(Dump) == "0 smart objects\n");
    REQUIRE(first.world->EndPlay(EndPlayReason::Quit));
    CHECK(console.Run(Dump) == NoWorld && other.Run(Dump) == "0 smart objects\n");
    CHECK(logs.Total() == 0);
}

// 출시 빌드에는 치트 명령이 없으므로 시험할 것도 없다.
TEST(SmartObjectCommand_TakesComponentsOutAndBack) {
    if constexpr (IsReleaseBuild) {
        return;
    }

    ConditionLogs logs;
    SmartObjectConsole console;
    CHECK(console.Run(UnregisterAll) == NoWorld && console.Run(RegisterAll) == NoWorld);
    WorldScene scene(1, WorldKind::Game, {}, &console.context);
    REQUIRE(scene.Open());
    ObjectHandle seats[4];
    ObjectHandle actors[4];
    for (usize index = 0; index < 4; ++index) {
        actors[index] = scene.Seat(OtherPlace, seats[index]);
        REQUIRE(!actors[index].IsNull());
    }

    // 컴포넌트가 없는 객체는 남는다.
    REQUIRE(scene.Put().IsSet());
    CHECK(console.Run(UnregisterAll) == "unregistered 4 smart objects\n");
    CHECK(scene.Objects().ObjectCount() == 1 && !scene.ObjectOf(seats[0]).IsSet());
    CHECK(console.Run(UnregisterAll) == "unregistered 0 smart objects\n");

    // 그사이 없어진 것과 스스로 등록한 것은 세지 않는다.
    REQUIRE(scene.world->DestroyActor(actors[1]) && scene.Frame());
    REQUIRE(scene.On(seats[2], [&](SmartObjectComponent& value) noexcept {
        return scene.Objects().Register(value).IsOk();
    }));
    CHECK(console.Run(RegisterAll) == "registered 2 smart objects\n");
    CHECK(scene.Objects().ObjectCount() == 4);
    Array<SmartObjectHandle> all(scene.allocator);
    REQUIRE(scene.Objects().AppendObjects(all) && all.Size() == 4);
    // 등록했던 순서대로 돌아온다.
    CHECK(all[1] == scene.ObjectOf(seats[2]) && all[2] == scene.ObjectOf(seats[0]) &&
          all[3] == scene.ObjectOf(seats[3]));
    CHECK(console.Run(RegisterAll) == "registered 0 smart objects\n");
    CHECK(logs.Total() == 0);
}

// 푼 채로 편집 World를 멈추고 다시 시작하면 모두 돌아온다.
TEST(SmartObjectCommand_RestartBringsEverythingBack) {
    DrawScene scene;
    REQUIRE(scene.Ready());
    SmartObjectSubsystem& objects = scene.Objects();
    CHECK(objects.UnregisterAllComponents().Error() == ErrorCode::NotReady);
    ObjectHandle seats[2];
    REQUIRE(!scene.Seat(Vec3d{}, seats[0]).IsNull() && !scene.Seat(OtherPlace, seats[1]).IsNull() &&
            objects.StartInEditor());
    const auto taken = objects.UnregisterAllComponents();
    REQUIRE(taken && taken.Value() == 2 && objects.ObjectCount() == 0);
    REQUIRE(objects.StopInEditor() && objects.StartInEditor());
    CHECK(objects.ObjectCount() == 2);
    const auto back = objects.RegisterReleasedComponents();
    CHECK(back && back.Value() == 0);
}

} // namespace smart_object_command_tests_file

} // namespace rocks::test
