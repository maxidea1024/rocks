#include "SmartObjectDrawTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <World/Tests/ComponentEditTestSupport.h>

#if ROCKS_WITH_EDITOR_DATA

// 편집 World에서 돌리기다(Docs/Design/SmartObject 8.5절).
namespace rocks::test {

namespace smart_object_editor_tests_file {

namespace {

using namespace smart_object_test;

using Reason = SmartObjectChangeReason;

constexpr uint64 MissingDefinition = 0x3f;
const Vec3d BenchPlace(300.0, 0.0, 0.0);
const Vec3d OtherPlace(-700.0, 0.0, 0.0);

} // namespace

TEST(SmartObjectEditor_StartsAndStops) {
    ConditionLogs logs;
    DrawScene scene;
    REQUIRE(scene.Ready() && scene.Shape());
    SmartObjectSubsystem& objects = scene.Objects();
    ObjectHandle seats[2];
    REQUIRE(!scene.Seat(BenchPlace, seats[0]).IsNull() &&
            !scene.Seat(OtherPlace, seats[1]).IsNull());
    REQUIRE(scene.EditFrame());
    CHECK(!objects.IsRunning() && objects.ObjectCount() == 0);
    CHECK(objects.Create(scene.Shape(), Transform{}).Error() == ErrorCode::NotReady);
    CHECK(objects.StopInEditor());

    // 두 번 불러도 한 번 시작한 것과 같다.
    REQUIRE(objects.StartInEditor() && objects.StartInEditor());
    CHECK(objects.IsRunning() && objects.ObjectCount() == 2);
    Array<SmartObjectHandle> all(scene.allocator);
    REQUIRE(objects.AppendObjects(all) && all.Size() == 2);
    CHECK(all[0] == scene.ObjectOf(seats[0]) && all[1] == scene.ObjectOf(seats[1]));
    CHECK(scene.Put().IsSet());

    // 컴포넌트가 없는 객체는 돌아오지 않는다.
    REQUIRE(objects.StopInEditor() && objects.StopInEditor());
    CHECK(!objects.IsRunning() && objects.ObjectCount() == 0);
    CHECK(!scene.ObjectOf(seats[0]).IsSet() && !objects.IsValid(all[0]));
    REQUIRE(objects.StartInEditor());
    CHECK(objects.ObjectCount() == 2 && scene.ObjectOf(seats[1]).IsSet());
    CHECK(logs.Total() == 0);
}

TEST(SmartObjectEditor_GameWorldRefuses) {
    WorldScene scene;
    REQUIRE(scene.Ready());
    SmartObjectSubsystem& objects = scene.Objects();
    CHECK(!objects.IsRunning());
    CHECK(objects.StartInEditor().Error() == ErrorCode::WrongContext);
    REQUIRE(scene.Open() && objects.IsRunning());
    CHECK(objects.StopInEditor().Error() == ErrorCode::WrongContext);
    CHECK(objects.IsRunning());
}

TEST(SmartObjectEditor_CVarRefusesTheStart) {
    SmartObjectConsole console;
    DrawScene scene(1, WorldKind::Editor, &console.context);
    REQUIRE(scene.Ready());
    ObjectHandle seat;
    REQUIRE(!scene.Seat(BenchPlace, seat).IsNull());
    console.Set("smart_object.enabled false");
    CHECK(scene.Objects().StartInEditor().Error() == ErrorCode::NotReady);
    CHECK(!scene.Objects().IsRunning() && scene.Objects().ObjectCount() == 0);
    console.Set("smart_object.enabled true");
    REQUIRE(scene.Objects().StartInEditor());
    CHECK(scene.ObjectOf(seat).IsSet());
}

TEST(SmartObjectEditor_FollowsTheLevelWhileRunning) {
    DrawScene scene;
    REQUIRE(scene.Ready());
    SmartObjectSubsystem& objects = scene.Objects();
    REQUIRE(objects.StartInEditor());
    ObjectHandle seat;
    const ObjectHandle actor = scene.Seat(BenchPlace, seat);
    REQUIRE(!actor.IsNull());
    const SmartObjectHandle object = scene.ObjectOf(seat);
    REQUIRE(object.IsSet());

    // 옮기면 편집 frame이 색인까지 고친다.
    const uint64 before = objects.LayoutSerial();
    REQUIRE(scene.EditFrame());
    CHECK(objects.LayoutSerial() == before);
    REQUIRE(scene.Place(seat, OtherPlace) && scene.EditFrame());
    CHECK(objects.LayoutSerial() != before && scene.IsAt(object, OtherPlace));
    Array<SmartObjectSlotHandle> found(scene.allocator);
    REQUIRE(objects.FindSmartObjects(Cube(500.0), SmartObjectRequestFilter(scene.allocator), {},
                                     found));
    CHECK(found.IsEmpty());

    REQUIRE(scene.world->DestroyActor(actor) && scene.world->Settle());
    CHECK(objects.ObjectCount() == 0 && !objects.IsValid(object));
    REQUIRE(objects.StopInEditor() && objects.StartInEditor());
    CHECK(objects.ObjectCount() == 0);
}

// 등록한 동안에는 정의를 지키고, 멈추면 그사이 다시 저장한 정의를 바로 쓴다.
TEST(SmartObjectEditor_StopUsesTheSavedDefinition) {
    const SeatVersion next(2);
    EditorAssetScene scene;
    REQUIRE(scene.Ready());
    ObjectHandle seat;
    REQUIRE(!scene.Put(1, BenchPlace, seat).IsNull() && scene.Settle());
    REQUIRE(scene.Objects().StartInEditor() && scene.ObjectOf(seat).IsSet());
    CHECK(scene.On(seat, [](SmartObjectComponent& value) noexcept {
        return value.SetDefinition({}).Error() == ErrorCode::Busy;
    }));
    REQUIRE(scene.Refresh(next));
    CHECK(scene.SlotCountOf(seat) == 1);
    REQUIRE(scene.Objects().StopInEditor());
    CHECK(scene.SlotCountOf(seat) == 2);
    CHECK(scene.On(
        seat, [](SmartObjectComponent& value) noexcept { return value.SetDefinition({}).IsOk(); }));
}

// 등록한 동안 되돌린 에셋은 멈출 때 다시 로드한다.
TEST(SmartObjectEditor_StopReloadsAnUndoneAsset) {
    using namespace component_edit_test_support;
    EditorAssetScene scene;
    REQUIRE(scene.Ready());
    ObjectHandle seat;
    REQUIRE(!scene.Put(1, BenchPlace, seat, MissingDefinition).IsNull() && scene.Settle());
    World& world = *scene.world;
    ComponentEditTarget target{&world, &world.Objects().Types(), &scene.allocator, seat,
                               GeneratedType<SmartObjectComponent>::Id()};
    EditRecorder recorder(target);
    REQUIRE(recorder.ready && target.EditAsset("definitionAsset",
                                               asset_test::FixedId(DefinitionScene::DefinitionId)));
    world.FlushDeferredEditEffects();
    REQUIRE(scene.Settle() && scene.Objects().StartInEditor());
    CHECK(scene.ObjectOf(seat).IsSet() && !target.CanEdit("definitionAsset"));
    REQUIRE(recorder.Undo());
    world.FlushDeferredEditEffects();
    CHECK(scene.ObjectOf(seat).IsSet() && scene.SlotCountOf(seat) == 1);
    REQUIRE(scene.Objects().StopInEditor());
    CHECK(scene.SlotCountOf(seat) == 0 && target.CanEdit("definitionAsset"));
    REQUIRE(scene.Settle() && scene.Objects().StartInEditor());
    CHECK(!scene.ObjectOf(seat).IsSet());
}

// 등록하는 동안 event를 받은 쪽이 멈추면 남은 컴포넌트는 다음 시작에 등록한다.
TEST(SmartObjectEditor_ListenerCanStopTheStart) {
    ConditionLogs logs;
    DrawScene scene;
    REQUIRE(scene.Ready());
    SmartObjectSubsystem& objects = scene.Objects();
    ObjectHandle seats[2];
    REQUIRE(!scene.Seat(BenchPlace, seats[0]).IsNull() &&
            !scene.Seat(OtherPlace, seats[1]).IsNull());
    bool stopped = false;
    REQUIRE(scene.On(seats[0], [&](SmartObjectComponent& value) noexcept {
        return value.onSmartObjectEvent
            .TryAddLambda([&](const SmartObjectEvent& event, WeakObjectRef<Actor>) noexcept {
                if (event.reason == Reason::ComponentBound && !stopped) {
                    stopped = objects.StopInEditor().IsOk();
                }
            })
            .IsOk();
    }));
    REQUIRE(objects.StartInEditor());
    CHECK(stopped && !objects.IsRunning() && objects.ObjectCount() == 0);
    CHECK(!scene.ObjectOf(seats[0]).IsSet() && !scene.ObjectOf(seats[1]).IsSet());
    REQUIRE(objects.StartInEditor());
    CHECK(objects.IsRunning() && objects.ObjectCount() == 2);
    CHECK(logs.Total() == 0);
}

// 등록의 거꾸로 순서로 없앤다. 알림을 받은 쪽이 그때 등록한 컴포넌트는 다음 시작에 돈다.
TEST(SmartObjectEditor_StopsInReverseOrder) {
    ConditionLogs logs;
    DrawScene scene;
    REQUIRE(scene.Ready() && scene.Shape());
    SmartObjectSubsystem& objects = scene.Objects();
    ObjectHandle seats[2];
    REQUIRE(!scene.Seat(BenchPlace, seats[0]).IsNull() &&
            !scene.Seat(OtherPlace, seats[1]).IsNull());
    auto late =
        scene.world->AddComponent<SmartObjectComponent>(scene.world->GetOwningActor(seats[1]));
    REQUIRE(late);
    usize gone = 0;
    usize goneAt[2] = {};
    bool given = false;
    for (usize index = 0; index < 2; ++index) {
        REQUIRE(scene.On(seats[index], [&, index](SmartObjectComponent& value) noexcept {
            return value.onSmartObjectEvent
                .TryAddLambda(
                    [&, index](const SmartObjectEvent& event, WeakObjectRef<Actor>) noexcept {
                        if (event.reason != Reason::ComponentUnbound) {
                            return;
                        }

                        goneAt[index] = ++gone;
                        given = given ||
                                scene.On(late.Value(), [&](SmartObjectComponent& other) noexcept {
                                    return other.SetDefinition(scene.Shape()).IsOk();
                                });
                    })
                .IsOk();
        }));
    }

    REQUIRE(objects.StartInEditor() && objects.StopInEditor());
    CHECK(goneAt[1] == 1 && goneAt[0] == 2 && given);
    CHECK(objects.ObjectCount() == 0 && !scene.ObjectOf(late.Value()).IsSet());
    REQUIRE(objects.StartInEditor());
    CHECK(objects.ObjectCount() == 3 && scene.ObjectOf(late.Value()).IsSet());
    CHECK(logs.Total() == 0);
}

// 등록을 푸는 알림 안에서 멈춰도 그 컴포넌트는 풀린 채다.
TEST(SmartObjectEditor_ListenerStopsWhileUnregistering) {
    ConditionLogs logs;
    DrawScene scene;
    REQUIRE(scene.Ready());
    SmartObjectSubsystem& objects = scene.Objects();
    ObjectHandle seats[2];
    REQUIRE(!scene.Seat(BenchPlace, seats[0]).IsNull() &&
            !scene.Seat(OtherPlace, seats[1]).IsNull() && objects.StartInEditor());
    bool stopped = false;
    REQUIRE(scene.On(seats[0], [&](SmartObjectComponent& value) noexcept {
        return value.onSmartObjectEvent
            .TryAddLambda([&](const SmartObjectEvent& event, WeakObjectRef<Actor>) noexcept {
                if (event.reason == Reason::ComponentUnbound && !stopped) {
                    stopped = objects.StopInEditor().IsOk();
                }
            })
            .IsOk();
    }));
    REQUIRE(scene.On(seats[0], [&](SmartObjectComponent& value) noexcept {
        return objects.Unregister(value).IsOk();
    }));
    CHECK(stopped && !objects.IsRunning() && objects.ObjectCount() == 0);
    REQUIRE(objects.StartInEditor());
    CHECK(objects.ObjectCount() == 1 && !scene.ObjectOf(seats[0]).IsSet() &&
          scene.ObjectOf(seats[1]).IsSet());
    CHECK(logs.Total() == 0);
}

// 돌리는 채로 World를 닫아도 객체의 조건이 끝난다.
TEST(SmartObjectEditor_ClosesWhileRunning) {
    ConditionLogs logs;
    SystemAllocator allocator;
    TestConditionProbe probe(allocator);
    {
        DrawScene scene;
        REQUIRE(scene.Ready() && scene.definitions.AddSchema() &&
                scene.definitions.Add(scene.definitions.definition,
                                      &SmartObjectDefinition::preconditions,
                                      scene.definitions.Condition(probe)));
        ObjectHandle seat;
        REQUIRE(!scene.Seat(BenchPlace, seat).IsNull() && scene.Objects().StartInEditor());
        REQUIRE(scene.Put().IsSet());
        CHECK(probe.activations != 0 && probe.deactivations < probe.activations);
        CHECK(scene.world->Shutdown());
        scene.world.Reset();
        CHECK(probe.deactivations == probe.activations);
        // probe는 scene보다 오래 산다. invalidator는 scene의 메모리를 쥐므로 먼저 놓는다.
        probe.invalidator = {};
    }

    CHECK(probe.liveStates == 0 && logs.Total() == 0);
}

// 저장하면 모음이 새 목록과 그 정의로 다시 등록한다.
TEST(SmartObjectEditor_CollectionFollowsTheSave) {
    EditorAssetScene scene;
    REQUIRE(scene.Ready());
    SmartObjectSubsystem& objects = scene.Objects();
    ObjectHandle seats[3];
    ObjectHandle collection;
    const ObjectHandle first = scene.Put(1, BenchPlace, seats[0]);
    REQUIRE(!first.IsNull() && !scene.Put(3, OtherPlace, seats[2]).IsNull() &&
            scene.PutCollection(collection));
    REQUIRE(scene.world->NotifyLevelSaving(scene.level) && scene.Settle() &&
            objects.StartInEditor());
    CHECK(objects.ObjectCount() == 2);
    for (const usize index : {usize{0}, usize{2}}) {
        const SmartObjectHandle object = scene.ObjectOf(seats[index]);
        CHECK(object.IsSet() && objects.IsInCollection(object));
    }

    // 도는 중에 하나를 빼고 하나를 더해 다시 저장한다.
    const SmartObjectHandle kept = scene.ObjectOf(seats[2]);
    const SmartObjectHandle removed = scene.ObjectOf(seats[0]);
    REQUIRE(scene.world->DestroyActor(first) && scene.world->Settle());
    CHECK(objects.ObjectCount() == 1 && !objects.IsValid(removed));
    REQUIRE(!scene.Put(2, BenchPlace, seats[1]).IsNull() && scene.Settle());
    CHECK(objects.ObjectCount() == 2 && !objects.IsInCollection(scene.ObjectOf(seats[1])));
    REQUIRE(scene.world->NotifyLevelSaving(scene.level));
    CHECK(objects.IsValid(kept) && scene.ObjectOf(seats[2]) == kept);
    REQUIRE(scene.Settle());
    CHECK(objects.ObjectCount() == 2 && scene.ObjectOf(seats[2]) == kept);
    CHECK(objects.IsInCollection(kept) && objects.IsInCollection(scene.ObjectOf(seats[1])));

    REQUIRE(objects.StopInEditor() && objects.StartInEditor());
    CHECK(objects.ObjectCount() == 2 && objects.IsInCollection(scene.ObjectOf(seats[2])));
    CHECK(scene.logs.Total() == 0);
}

// 레벨만 내리면 모음의 객체는 모음과 함께 없어지고, 모음이 있는 채로 닫아도 된다.
TEST(SmartObjectEditor_ClosesWithACollection) {
    EditorAssetScene scene;
    REQUIRE(scene.Ready());
    ObjectHandle seat;
    ObjectHandle collection;
    REQUIRE(!scene.Put(1, BenchPlace, seat).IsNull() && scene.PutCollection(collection) &&
            scene.world->NotifyLevelSaving(scene.level) && scene.Settle() &&
            scene.Objects().StartInEditor());
    CHECK(scene.Objects().ObjectCount() == 1 && scene.Objects().IsRunning());
    REQUIRE(scene.world->Shutdown());
    scene.world.Reset();
    CHECK(scene.logs.Total() == 0);
}

} // namespace smart_object_editor_tests_file

} // namespace rocks::test

#endif
