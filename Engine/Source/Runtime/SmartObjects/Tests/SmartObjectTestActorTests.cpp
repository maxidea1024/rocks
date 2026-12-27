#include "SmartObjectDrawTestSupport.h"

#include <Base/Compiler.h>
#include <World/Tests/ComponentEditTestSupport.h>

#include <SmartObjects/Testing/SmartObjectQueryTest.generated.h>
#include <SmartObjects/Testing/SmartObjectQueryTest.h>
#include <SmartObjects/Testing/SmartObjectTest.generated.h>
#include <SmartObjects/Testing/SmartObjectTest.h>
#include <SmartObjects/Testing/SmartObjectTestActor.generated.h>
#include <SmartObjects/Testing/SmartObjectTestActor.h>
#include <SmartObjectsTestFixtures/TestRecordingObjectTest.generated.h>
#include <SmartObjectsTestFixtures/TestRecordingObjectTest.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

// 레벨에 놓아 찾기를 시험하는 Actor다(Docs/Design/SmartObject 8.7절).
namespace rocks::test {

namespace smart_object_test_actor_tests_file {

namespace {

using namespace smart_object_test;
using smart_object_fixture::TestRecordingObjectTest;

constexpr Color FoundLineColor(243, 156, 18);
const Vec3d BenchPlace(300.0, 0.0, 0.0);
const Vec3d FarPlace(5000.0, 0.0, 0.0);

struct ActorScene : DrawScene {
    explicit ActorScene(WorldKind kind = WorldKind::Editor,
                        rocks::config::ConfigContext* settings = nullptr) noexcept
        : DrawScene(1, kind, settings) {
    }

    // 시험용 Actor를 원점에 놓는다. 실패하면 빈 값이다.
    ObjectHandle PutActor(bool runsObjects = true) noexcept {
        auto actor = world->SpawnActor<SmartObjectTestActor>();
        const bool set = actor && OnActor(actor.Value(), [&](SmartObjectTestActor& value) noexcept {
                             value.runSmartObjectsInEditor = runsObjects;
                         });
        return set ? actor.Value() : ObjectHandle{};
    }

    template <class Function>
    bool OnActor(ObjectHandle actor, Function&& function) noexcept {
        return world->With<SmartObjectTestActor>(actor, Forward<Function>(function)).IsOk();
    }

    // actor의 목록 끝에 시험 T를 더한다. 실패하면 빈 값이다.
    template <class T = TestRecordingObjectTest>
    ObjectHandle AddTest(ObjectHandle actor, StringView name = "Test") noexcept {
        auto made = world->Objects().NewObject<T>(world->Access(), TypeIdOf<T>(), actor, name);
        if (!made) {
            return {};
        }

        const ObjectHandle test = made.Value().Handle();
        bool added = false;
        (void)OnActor(actor, [&](SmartObjectTestActor& value) noexcept {
            added = world->Objects().AddReference(world->Access(), actor, value.tests, test).IsOk();
        });
        return added ? test : ObjectHandle{};
    }

    bool MoveActor(ObjectHandle actor, const Vec3d& place) noexcept {
        ObjectHandle root;
        (void)OnActor(actor,
                      [&](SmartObjectTestActor& value) noexcept { root = value.RootComponent(); });
        const auto moved = world->With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
            return scene.SetRelativeLocation(place).IsOk();
        });
        return moved && moved.Value();
    }

    uint32 RunsOf(ObjectHandle test) noexcept {
        uint32 runs = 0;
        (void)world->With<TestRecordingObjectTest>(
            test, [&](TestRecordingObjectTest& value) noexcept { runs = value.runs; });
        return runs;
    }

    uint32 ResetsOf(ObjectHandle test) noexcept {
        uint32 resets = 0;
        (void)world->With<TestRecordingObjectTest>(
            test, [&](TestRecordingObjectTest& value) noexcept { resets = value.resets; });
        return resets;
    }

    // 찾기 시험이 찾은 자리의 수다. first에 첫 자리의 위치를 둔다.
    usize FoundBy(ObjectHandle test, Vec3d* first = nullptr) noexcept {
        usize count = 0;
        (void)world->With<SmartObjectQueryTest>(test, [&](SmartObjectQueryTest& value) noexcept {
            count = value.Results().Size();
            if (count != 0 && first != nullptr) {
                *first = value.Results()[0].location;
            }
        });
        return count;
    }
};

} // namespace

TEST(SmartObjectTestActor_FindsSlotsInTheEditor) {
    ConditionLogs logs;
    ActorScene scene;
    REQUIRE(scene.Ready());
    ObjectHandle seats[2];
    REQUIRE(!scene.Seat(BenchPlace, seats[0]).IsNull() && !scene.Seat(FarPlace, seats[1]).IsNull());
    const ObjectHandle actor = scene.PutActor();
    const ObjectHandle test = scene.AddTest<SmartObjectQueryTest>(actor);
    REQUIRE(!test.IsNull() && scene.EditFrame());
    CHECK(scene.Objects().IsRunning());
    Vec3d place;
    CHECK(scene.FoundBy(test, &place) == 1 && Near(place, BenchPlace));
#if ROCKS_DEBUG_DRAWING
    // 찾는 상자와 자리의 상자, 자리까지의 선이다. 고르지 않아도 그린다.
    CHECK(scene.Lines(Color::Yellow()).count == 2 * LinesPerBox);
    CHECK(Near(scene.Lines(Color::Yellow()).max, Vec3d(500.0, 500.0, 500.0)));
    const DrawnLines line = scene.Lines(FoundLineColor);
    CHECK(line.count == 1 && Near(line.min, Vec3d{}) && Near(line.max, BenchPlace));
#endif

    // 상자는 Actor를 따라간다.
    REQUIRE(scene.MoveActor(actor, FarPlace) && scene.EditFrame());
    CHECK(scene.FoundBy(test, &place) == 1 && Near(place, FarPlace));

    // 끄면 멈추고 결과를 버린다.
    REQUIRE(scene.OnActor(actor, [](SmartObjectTestActor& value) noexcept {
        value.runSmartObjectsInEditor = false;
    }));
    REQUIRE(scene.EditFrame());
    CHECK(!scene.Objects().IsRunning() && scene.FoundBy(test) == 0);
#if ROCKS_DEBUG_DRAWING
    CHECK(scene.Count() == 0);
#endif
    CHECK(logs.Total() == 0);
}

TEST(SmartObjectTestActor_RunsAgainWhenSomethingChanges) {
    ActorScene scene;
    REQUIRE(scene.Ready());
    ObjectHandle seat;
    REQUIRE(!scene.Seat(BenchPlace, seat).IsNull());
    const ObjectHandle actor = scene.PutActor();
    const ObjectHandle test = scene.AddTest(actor);
    REQUIRE(!test.IsNull() && scene.EditFrame() && scene.EditFrame());
    CHECK(scene.RunsOf(test) == 1 && scene.ResetsOf(test) == 0);

    // Actor와 객체의 이동, 객체의 등록과 해제다.
    REQUIRE(scene.MoveActor(actor, BenchPlace) && scene.EditFrame());
    CHECK(scene.RunsOf(test) == 2 && scene.ResetsOf(test) == 1);
    REQUIRE(scene.Place(seat, FarPlace) && scene.EditFrame());
    CHECK(scene.RunsOf(test) == 3);
    ObjectHandle other;
    const ObjectHandle second = scene.Seat(BenchPlace, other);
    REQUIRE(!second.IsNull() && scene.EditFrame());
    CHECK(scene.RunsOf(test) == 4);
    REQUIRE(scene.world->DestroyActor(second) && scene.world->Settle() && scene.EditFrame());
    CHECK(scene.RunsOf(test) == 5);

    // 코드가 부탁한 것이다.
    REQUIRE(scene.world->With<SmartObjectTest>(
        test, [](SmartObjectTest& value) noexcept { value.RequestRun(); }));
    REQUIRE(scene.EditFrame() && scene.EditFrame());
    CHECK(scene.RunsOf(test) == 6);

    // 다른 시험을 더하면 모두 다시 돈다.
    const ObjectHandle added = scene.AddTest(actor, "Added");
    REQUIRE(!added.IsNull() && scene.EditFrame());
    CHECK(scene.RunsOf(test) == 7 && scene.RunsOf(added) == 1);

    REQUIRE(scene.OnActor(
        actor, [](SmartObjectTestActor& value) noexcept { value.runEveryFrame = true; }));
    REQUIRE(scene.EditFrame() && scene.EditFrame());
    CHECK(scene.RunsOf(test) == 9 && scene.RunsOf(added) == 3);
}

#if ROCKS_WITH_EDITOR_DATA
// 상세 창에서 시험의 필드를 고치면 다시 돈다.
TEST(SmartObjectTestActor_RunsAgainAfterAnEdit) {
    using namespace component_edit_test_support;
    ActorScene scene;
    REQUIRE(scene.Ready());
    ObjectHandle seat;
    REQUIRE(!scene.Seat(FarPlace, seat).IsNull());
    const ObjectHandle test = scene.AddTest<SmartObjectQueryTest>(scene.PutActor());
    REQUIRE(!test.IsNull() && scene.EditFrame() && scene.FoundBy(test) == 0);
    World& world = *scene.world;
    ComponentEditTarget target{&world, &world.Objects().Types(), &scene.allocator, test,
                               GeneratedType<SmartObjectQueryTest>::Id()};
    REQUIRE(target.Edit("queryBox.max.x", FarPlace.x * 2.0));
    REQUIRE(scene.EditFrame());
    CHECK(scene.FoundBy(test) == 1);
}
#endif

// 뜻이 하나라도 있으면 돌고, 모두 없으면 멈춘다. 남이 돌린 것은 멈추지 않는다.
TEST(SmartObjectTestActor_ActorsShareTheEditorWorld) {
    ActorScene scene;
    REQUIRE(scene.Ready());
    SmartObjectSubsystem& objects = scene.Objects();
    const ObjectHandle first = scene.PutActor();
    const ObjectHandle second = scene.PutActor();
    // 이 값을 켜지 않은 Actor의 시험도 돈다.
    const ObjectHandle watcher = scene.PutActor(false);
    const ObjectHandle test = scene.AddTest(watcher);
    REQUIRE(!test.IsNull() && !first.IsNull() && !second.IsNull() && scene.EditFrame());
    CHECK(objects.IsRunning() && scene.RunsOf(test) == 1);
    const auto turnOff = [](SmartObjectTestActor& value) noexcept {
        value.runSmartObjectsInEditor = false;
    };
    REQUIRE(scene.OnActor(first, turnOff) && scene.EditFrame());
    CHECK(objects.IsRunning());
    REQUIRE(scene.world->DestroyActor(second) && scene.world->Settle() && scene.EditFrame());
    CHECK(!objects.IsRunning() && scene.ResetsOf(test) == 1);

    REQUIRE(objects.StartInEditor() && scene.EditFrame());
    CHECK(objects.IsRunning() && scene.RunsOf(test) == 2);
    REQUIRE(scene.OnActor(
        first, [](SmartObjectTestActor& value) noexcept { value.runSmartObjectsInEditor = true; }));
    REQUIRE(scene.EditFrame() && scene.OnActor(first, turnOff) && scene.EditFrame());
    CHECK(objects.IsRunning());
}

TEST(SmartObjectTestActor_WaitsForTheCVar) {
    SmartObjectConsole console;
    ActorScene scene(WorldKind::Editor, &console.context);
    REQUIRE(scene.Ready());
    console.Set("smart_object.enabled false");
    const ObjectHandle test = scene.AddTest(scene.PutActor());
    REQUIRE(!test.IsNull() && scene.EditFrame() && scene.EditFrame());
    CHECK(!scene.Objects().IsRunning() && scene.RunsOf(test) == 0);
    console.Set("smart_object.enabled true");
    REQUIRE(scene.EditFrame());
    CHECK(scene.Objects().IsRunning() && scene.RunsOf(test) == 1);
}

TEST(SmartObjectTestActor_GameNeedsTheField) {
    ActorScene scene(WorldKind::Game);
    REQUIRE(scene.Open());
    const ObjectHandle actor = scene.PutActor(false);
    const ObjectHandle test = scene.AddTest(actor);
    REQUIRE(!test.IsNull() && scene.Put().IsSet() && scene.Frame());
    CHECK(scene.RunsOf(test) == 0);
    REQUIRE(
        scene.OnActor(actor, [](SmartObjectTestActor& value) noexcept { value.runInGame = true; }));
    REQUIRE(scene.Frame());
    CHECK(scene.RunsOf(test) == 1);
    REQUIRE(scene.world->With<TestRecordingObjectTest>(
        test, [&](TestRecordingObjectTest& value) noexcept { CHECK(value.objectCount == 1); }));
    REQUIRE(scene.OnActor(actor,
                          [](SmartObjectTestActor& value) noexcept { value.runInGame = false; }));
    REQUIRE(scene.Frame());
    CHECK(scene.RunsOf(test) == 1 && scene.ResetsOf(test) == 1);
}

TEST(SmartObjectTestActor_NothingToRun) {
    ConditionLogs logs;
    ActorScene scene;
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.PutActor();
    REQUIRE(!actor.IsNull() && scene.EditFrame());
    CHECK(scene.Objects().IsRunning());
    // 빈 칸은 건너뛴다.
    bool added = false;
    REQUIRE(scene.OnActor(actor, [&](SmartObjectTestActor& value) noexcept {
        added = scene.world->Objects()
                    .AddReference(scene.world->Access(), actor, value.tests, ObjectHandle{})
                    .IsOk();
    }));
    const ObjectHandle test = scene.AddTest(actor);
    REQUIRE(added && !test.IsNull() && scene.EditFrame());
    CHECK(scene.RunsOf(test) == 1 && logs.Total() == 0);
}

// 시험이 자기 Actor를 없애거나 Smart Object를 멈추면 남은 시험은 돌지 않는다.
TEST(SmartObjectTestActor_TestsCanEndTheRun) {
    using Flag = bool TestRecordingObjectTest::*;
    constexpr Flag Flags[] = {&TestRecordingObjectTest::destroysActor,
                              &TestRecordingObjectTest::stopsObjects};
    for (const Flag flag : Flags) {
        ConditionLogs logs;
        ActorScene scene;
        REQUIRE(scene.Ready());
        const ObjectHandle actor = scene.PutActor();
        const ObjectHandle first = scene.AddTest(actor, "First");
        const ObjectHandle second = scene.AddTest(actor, "Second");
        const ObjectHandle other = scene.AddTest(scene.PutActor());
        REQUIRE(!first.IsNull() && !second.IsNull() && !other.IsNull());
        REQUIRE(scene.world->With<TestRecordingObjectTest>(
            first, [&](TestRecordingObjectTest& value) noexcept { value.*flag = true; }));
        REQUIRE(scene.EditFrame());
        CHECK(scene.RunsOf(second) == 0);
        // Actor만 없어졌으면 다른 Actor의 시험은 그대로 돈다.
        const bool stopped = flag == &TestRecordingObjectTest::stopsObjects;
        CHECK(scene.RunsOf(other) == (stopped ? 0u : 1u));
        CHECK(scene.Objects().IsRunning() == !stopped);
        REQUIRE(scene.world->Settle() && scene.EditFrame());
        CHECK(logs.Total() == 0);
    }
}

} // namespace smart_object_test_actor_tests_file

} // namespace rocks::test
