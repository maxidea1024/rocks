#include "../Private/SmartObjectsSettingsRegistration.h"
#include "SmartObjectWorldTestSupport.h"

#include <Base/InitializerList.h>

#include <Config/Tests/ConfigTestSupport.h>
#include <Platform/PlatformMath.h>
#include <SmartObjects/SmartObjectsModule.h>

// Smart Object를 만들고 없애기와, 되부르기, World의 시작과 끝이다(Docs/Design/SmartObject
// 4.2·4.3절).
namespace rocks::test {

namespace smart_object_lifetime_tests_file {

namespace {

using namespace smart_object_test;

using Reason = SmartObjectChangeReason;
using State = SmartObjectSlotState;
using Priority = SmartObjectClaimPriority;

// 되부르기가 저장소를 옮기게 만드는 객체 수다.
constexpr uint32 ManyObjects = 1000;

} // namespace

TEST(SmartObjectLifetime_CreateChecksItsArguments) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    CHECK(objects.Create({}, Transform{}).Error() == ErrorCode::InvalidArgument);
    const double huge = platform::PlatformMath::Infinity<double>();
    CHECK(objects.Create(scene.Shape(), At(Vec3d(huge, 0.0, 0.0))).Error() ==
          ErrorCode::InvalidArgument);

    // 다른 사전으로 만든 사본의 태그 번호는 뜻이 다르다.
    const tags::TagDictionary other(scene.allocator);
    auto foreign = BuildSmartObjectTemplate(scene.definitions.registry, scene.definitions.access,
                                            scene.definitions.definition, other, scene.allocator);
    REQUIRE(foreign);
    CHECK(objects.Create(foreign.Value(), Transform{}).Error() == ErrorCode::InvalidArgument);
    CHECK(objects.ObjectCount() == 0);

    auto made = objects.Create(scene.Shape(), Transform{}, scene.Data(8));
    REQUIRE(made);
    int32 price = 0;
    CHECK(objects.ReadOwnerData<TestSlotData>(
        made.Value(), [&](const TestSlotData& data) noexcept { price = data.price; }));
    CHECK(price == 8 && objects.Definition(made.Value()) == scene.Shape());
    CHECK(objects.ComponentOf(made.Value()).IsNull() && objects.OwnerActor(made.Value()).IsNull());
}

TEST(SmartObjectLifetime_OldHandlesStayStale) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectHandle old = scene.Put();
    REQUIRE(objects.Destroy(old));
    const SmartObjectHandle next = scene.Put();

    // 저장소 자리는 다시 쓰지만 handle은 다르다.
    CHECK(next.index == old.index && next != old);
    const SmartObjectSlotHandle slot = SlotAt(old, 0);
    CHECK(!objects.IsValid(old) && !objects.IsValid(slot) && objects.IsValid(next));
    CHECK(objects.Destroy(old).Error() == ErrorCode::StaleHandle);
    CHECK(objects.SetTransform(old, Transform{}).Error() == ErrorCode::StaleHandle);
    CHECK(objects.ClaimSlot(slot, Priority::Normal).Error() == ErrorCode::StaleHandle);
    CHECK(objects.SetEnabled(old, false).Error() == ErrorCode::StaleHandle);
    CHECK(objects.SetSlotEnabled(slot, false).Error() == ErrorCode::StaleHandle);
    CHECK(objects.AddTag(old, scene.Tag("Sit")).Error() == ErrorCode::StaleHandle);
    CHECK(objects.AddSlotTag(slot, scene.Tag("Sit")).Error() == ErrorCode::StaleHandle);
    CHECK(objects.AddSlotTag({}, scene.Tag("Sit")).Error() == ErrorCode::StaleHandle);
    CHECK(objects.SendSlotEvent(slot, scene.Tag("Sit"), {}).Error() == ErrorCode::StaleHandle);
    CHECK(objects.Subscribe(old, {}).Error() == ErrorCode::StaleHandle);
    CHECK(objects.SlotState(slot).Error() == ErrorCode::StaleHandle);
    CHECK(objects.SlotCount(old).Error() == ErrorCode::StaleHandle);
    CHECK(objects.ObjectTransform(old).Error() == ErrorCode::StaleHandle);
    CHECK(objects.SlotTransform(slot).Error() == ErrorCode::StaleHandle);
    CHECK(!objects.Definition(old) && !objects.IsEnabled(old) && !objects.IsSlotEnabled(slot));

    // 정의에 없는 자리 번호도 같다.
    const SmartObjectSlotHandle outside = SlotAt(next, 1);
    CHECK(!objects.IsValid(outside));
    CHECK(objects.ClaimSlot(outside, Priority::Normal).Error() == ErrorCode::StaleHandle);
    CHECK(objects.AddSlotTag(outside, scene.Tag("Sit")).Error() == ErrorCode::StaleHandle);
}

// 없애는 동안 알림을 받은 쪽은 같은 객체의 어느 자리도 예약하지 못하지만 값은 읽는다.
TEST(SmartObjectLifetime_DestroyInterruptsEverySlotOnce) {
    ConditionLogs logs;
    WorldScene scene(3);
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectHandle object = scene.Put();
    EventLog log;
    REQUIRE(objects.Subscribe(object, log.Listener()));
    const SmartObjectClaimHandle claim = scene.Claim(SlotAt(object, 1));
    REQUIRE(objects.SetSlotData(claim, scene.Data(6)));
    const SmartObjectClaimHandle last = scene.Claim(SlotAt(object, 2));
    REQUIRE(claim.IsSet() && last.IsSet());
    log.count = 0;
    int32 price = 0;
    ErrorCode errors[2] = {};
    bool nested = false;
    bool released = false;
    REQUIRE(objects.SetSlotInvalidated(
        claim, SmartObjectSubsystem::InvalidatedDelegate::CreateLambda(
                   [&](const SmartObjectClaimHandle& lost, State) noexcept {
                       (void)objects.ReadSlotData<TestSlotData>(
                           lost.slot,
                           [&](const TestSlotData& data) noexcept { price = data.price; });
                       errors[0] = objects.ClaimSlot(SlotAt(object, 0), Priority::High).Error();
                       errors[1] = objects.ClaimSlot(SlotAt(object, 2), Priority::High).Error();
                       nested = objects.Destroy(object).IsOk();
                       released = objects.ReleaseSlot(lost).IsOk();
                   })));
    REQUIRE(objects.Destroy(object));
    CHECK(price == 6 && nested && released);
    CHECK(errors[0] == ErrorCode::StaleHandle && errors[1] == ErrorCode::StaleHandle);

    // 받는 쪽이 이미 풀었어도 해제는 자리마다 한 번이다.
    CHECK(log.Is({Reason::SlotReleased, Reason::SlotReleased, Reason::ObjectDisabled}));
    CHECK(log.seen[0].slot == claim.slot && log.seen[1].slot == last.slot);
    CHECK(objects.ObjectCount() == 0 && logs.Total() == 0);
}

// 알림마다 그 안에서 저장소를 옮기거나 객체를 없앤다.
TEST(SmartObjectLifetime_ListenersCanGrowTheStorage) {
    constexpr Reason Reasons[] = {Reason::SlotClaimed,  Reason::SlotOccupied,
                                  Reason::SlotReleased, Reason::ObjectDisabled,
                                  Reason::SlotDisabled, Reason::TagAdded};
    for (const Reason reason : Reasons) {
        for (const bool destroy : {false, true}) {
            WorldScene scene(2);
            REQUIRE(scene.Open());
            SmartObjectSubsystem& objects = scene.Objects();
            const SmartObjectHandle object = scene.Put();
            bool done = false;
            REQUIRE(objects.Subscribe(object,
                                      SmartObjectSubsystem::EventDelegate::CreateLambda(
                                          [&](const SmartObjectEvent& event) noexcept {
                                              if (event.reason != reason || done) {
                                                  return;
                                              }

                                              done = true;
                                              for (uint32 index = 0; index < ManyObjects; ++index) {
                                                  (void)scene.Put(Vec3d(0.0, 1000.0 + index, 0.0));
                                              }

                                              if (destroy) {
                                                  (void)objects.Destroy(object);
                                              }
                                          })));
            const SmartObjectSlotHandle slot = SlotAt(object, 0);
            (void)objects.AddTag(object, scene.Tag("Sit"));
            const auto claim = objects.ClaimSlot(slot, Priority::Normal);
            if (claim) {
                (void)scene.Occupy(claim.Value());
                (void)objects.ReleaseSlot(claim.Value());
            }

            (void)objects.SetEnabled(object, false);
            CHECK(done && objects.IsValid(object) == !destroy);
            CHECK(objects.IsValid(slot) == !destroy);
            CHECK(!claim || !objects.IsClaimValid(claim.Value()));
            CHECK(!destroy ||
                  (objects.ClaimSlot(slot, Priority::High).Error() == ErrorCode::StaleHandle &&
                   objects.SlotState(slot).Error() == ErrorCode::StaleHandle));
            CHECK(objects.ObjectCount() == ManyObjects + (destroy ? 0u : 1u));
        }
    }
}

TEST(SmartObjectLifetime_InterruptedListenersCanGrowTheStorage) {
    WorldScene scene(2);
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectHandle object = scene.Put();
    const auto grow = [&](const SmartObjectClaimHandle&, State) noexcept {
        for (uint32 index = 0; index < ManyObjects; ++index) {
            (void)scene.Put();
        }
    };
    for (uint16 slot = 0; slot < 2; ++slot) {
        const SmartObjectClaimHandle claim = scene.Claim(SlotAt(object, slot));
        REQUIRE(objects.SetSlotInvalidated(
            claim, SmartObjectSubsystem::InvalidatedDelegate::CreateLambda(grow)));
    }

    REQUIRE(objects.Destroy(object));
    CHECK(!objects.IsValid(object) && objects.ObjectCount() == 2 * ManyObjects);

    // 빼앗는 예약도 저장소가 옮겨진 뒤에 이어진다.
    const SmartObjectSlotHandle taken = SlotAt(scene.Put(), 0);
    const SmartObjectClaimHandle low = scene.Claim(taken, Priority::Low);
    REQUIRE(objects.SetSlotInvalidated(
        low, SmartObjectSubsystem::InvalidatedDelegate::CreateLambda(grow)));
    const SmartObjectClaimHandle high = scene.Claim(taken, Priority::High);
    CHECK(objects.IsClaimValid(high) && !objects.IsClaimValid(low));
    CHECK(objects.ReleaseSlot(low).Error() == ErrorCode::InvalidArgument);
}

// 읽기 함수와 거름 함수 안에서는 고치는 함수를 부를 수 없다.
TEST(SmartObjectLifetime_ReadersCantChangeAnything) {
    ConditionLogs logs;
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const ObjectHandle slotDefinition = scene.definitions.Definition()->slots[0];
    REQUIRE(scene.definitions.Get<SmartObjectSlotDefinition>(slotDefinition)
                ->definitionData.TryPushBack(scene.Data(3)));
    auto put = objects.Create(scene.Shape(), Transform{}, scene.Data(4));
    REQUIRE(put);
    const SmartObjectSlotHandle slot = SlotAt(put.Value(), 0);
    auto claimed = objects.ClaimSlot(slot, Priority::Normal, scene.Data(5));
    REQUIRE(claimed);
    const SmartObjectClaimHandle claim = claimed.Value();
    REQUIRE(objects.SetSlotData(claim, scene.Data(1)));
    ObjectHandle seat;
    REQUIRE(!scene.Seat(Vec3d{}, seat).IsNull());
    const tags::Tag tag = scene.Tag("Sit");
    uint32 calls = 0;
    uint32 busy = 0;
    const auto count = [&](ErrorCode error) noexcept {
        ++calls;
        busy += error == ErrorCode::Busy ? 1u : 0u;
    };
    auto tryAll = [&]() noexcept {
        count(objects.Create(scene.Shape(), Transform{}).Error());
        count(objects.Destroy(slot.object).Error());
        count(objects.SetTransform(slot.object, Transform{}).Error());
        count(objects.ClaimSlot(slot, Priority::High).Error());
        count(objects.OccupySlot(claim, TypeIdOf<TestSlotBehavior>()).Error());
        count(objects.ReleaseSlot(claim).Error());
        count(objects.SetSlotInvalidated(claim, {}).Error());
        count(objects.SetSlotData(claim, scene.Data(2)).Error());
        count(objects.SetEnabled(slot.object, false).Error());
        count(objects.SetEnabledForReason(slot.object, tag, false).Error());
        count(objects.SetSlotEnabled(slot, false).Error());
        count(objects.AddTag(slot.object, tag).Error());
        count(objects.RemoveTag(slot.object, tag).Error());
        count(objects.AddSlotTag(slot, tag).Error());
        count(objects.SendSlotEvent(slot, tag, {}).Error());
        count(objects.Subscribe(slot.object, {}).Error());
        (void)scene.world->With<SmartObjectComponent>(
            seat, [&](SmartObjectComponent& component) noexcept {
                count(objects.Register(component).Error());
                count(objects.Unregister(component).Error());
            });
    };
    CHECK(
        objects.ReadSlotData<TestSlotData>(slot, [&](const TestSlotData&) noexcept { tryAll(); }));
    CHECK(calls != 0 && busy == calls);
    CHECK(logs.Count(LogLevel::Error, "can't run while a predicate") == calls);
    const uint32 each = calls;
    CHECK(objects.ReadSlotDefinitionData<TestSlotData>(
        slot, [&](const TestSlotData&) noexcept { tryAll(); }));
    CHECK(
        objects.ReadSlotUser<TestSlotData>(slot, [&](const TestSlotData&) noexcept { tryAll(); }));
    CHECK(objects.ReadOwnerData<TestSlotData>(slot.object,
                                              [&](const TestSlotData&) noexcept { tryAll(); }));
    CHECK(calls == 4 * each && busy == calls);

    // 거름 함수의 data로 같은 검사를 한다.
    using TryAll = decltype(tryAll);
    SmartObjectRequestFilter filter(scene.allocator);
    filter.includeClaimedSlots = true;
    filter.predicate = [](void* data, SmartObjectHandle) noexcept {
        (*static_cast<TryAll*>(data))();
        return true;
    };
    filter.predicateData = &tryAll;
    calls = 0;
    busy = 0;
    Array<SmartObjectSlotHandle> found(scene.allocator);
    REQUIRE(objects.FindSlots(slot.object, filter, {}, found));
    CHECK(calls != 0 && busy == calls && found.Size() == 1);

    // 끝나면 다시 된다.
    CHECK(objects.IsClaimValid(claim) && objects.ReleaseSlot(claim));
}

TEST(SmartObjectLifetime_NothingRunsBeforeTheStart) {
    WorldScene scene;
    REQUIRE(scene.Ready());
    SmartObjectSubsystem& objects = scene.Objects();
    CHECK(objects.Create(scene.Shape(), Transform{}).Error() == ErrorCode::NotReady);
    CHECK(objects.ClaimSlot({}, Priority::Normal).Error() == ErrorCode::NotReady);
    Array<SmartObjectSlotHandle> found(scene.allocator);
    CHECK(
        objects.FindSmartObjects(Cube(1.0), SmartObjectRequestFilter(scene.allocator), {}, found));
    CHECK(found.IsEmpty());

    // 시작 전의 등록은 등록한 순서로 시작할 때 된다.
    ObjectHandle seats[2];
    REQUIRE(!scene.Seat(Vec3d(0.0, 1.0, 0.0), seats[1]).IsNull());
    REQUIRE(!scene.Seat(Vec3d(0.0, 2.0, 0.0), seats[0]).IsNull());
    CHECK(!scene.ObjectOf(seats[0]).IsSet() && objects.ObjectCount() == 0);
    REQUIRE(scene.world->BeginPlay());
    REQUIRE(
        objects.FindSmartObjects(Cube(10.0), SmartObjectRequestFilter(scene.allocator), {}, found));
    REQUIRE(found.Size() == 2);
    CHECK(found[0].object == scene.ObjectOf(seats[1]) &&
          found[1].object == scene.ObjectOf(seats[0]));
}

// 시작 전에 등록했다가 없애거나 푼 컴포넌트는 시작할 때 만들지 않는다.
TEST(SmartObjectLifetime_PendingSeatCanLeave) {
    WorldScene scene;
    REQUIRE(scene.Ready());
    ObjectHandle seats[2];
    const ObjectHandle first = scene.Seat(Vec3d{}, seats[0]);
    REQUIRE(!first.IsNull() && !scene.Seat(Vec3d{}, seats[1]).IsNull());
    REQUIRE(scene.world->DestroyActor(first) && scene.Frame());
    ObjectHandle unregistered;
    REQUIRE(!scene.Seat(Vec3d{}, unregistered).IsNull());
    REQUIRE(scene.On(unregistered, [&](SmartObjectComponent& value) noexcept {
        return scene.Objects().Unregister(value).IsOk();
    }));
    REQUIRE(scene.world->BeginPlay());
    CHECK(scene.Objects().ObjectCount() == 1 && scene.ObjectOf(seats[1]).IsSet());
    CHECK(!scene.ObjectOf(unregistered).IsSet());

    // 풀었던 것도 다시 등록할 수 있다.
    CHECK(scene.On(unregistered, [&](SmartObjectComponent& value) noexcept {
        return scene.Objects().Register(value).IsOk() && value.SmartObject().IsSet() &&
               scene.Objects().Register(value).Error() == ErrorCode::AlreadyExists;
    }));
}

// 시작할 때 앞 컴포넌트의 event 안에서 뒤 컴포넌트를 먼저 등록해도 한 번만 등록한다.
TEST(SmartObjectLifetime_RegisterInsideTheStart) {
    ConditionLogs logs;
    WorldScene scene;
    REQUIRE(scene.Ready());
    ObjectHandle seats[2];
    REQUIRE(!scene.Seat(Vec3d{}, seats[0]).IsNull() && !scene.Seat(Vec3d{}, seats[1]).IsNull());
    bool registered = false;
    REQUIRE(scene.On(seats[0], [&](SmartObjectComponent& value) noexcept {
        return value.onSmartObjectEvent
            .TryAddLambda([&](const SmartObjectEvent& event, WeakObjectRef<Actor>) noexcept {
                if (event.reason == Reason::ComponentBound) {
                    registered = scene.On(seats[1], [&](SmartObjectComponent& other) noexcept {
                        return scene.Objects().Register(other).IsOk();
                    });
                }
            })
            .IsOk();
    }));
    REQUIRE(scene.world->BeginPlay());
    CHECK(registered && scene.Objects().ObjectCount() == 2 && logs.Total() == 0);
}

// 등록하는 event 안에서 정의를 바꿔도 새 정의로 등록한다.
TEST(SmartObjectLifetime_DefinitionChangesInsideTheRegister) {
    WorldScene scene;
    REQUIRE(scene.Open());
    const SharedPtr<const SmartObjectTemplate> first = scene.Shape();
    scene.shape.Reset();
    const SharedPtr<const SmartObjectTemplate> second = scene.Shape();
    REQUIRE(first && second && first != second);
    auto actor = scene.world->SpawnActor<Actor>();
    REQUIRE(actor);
    auto added = scene.world->AddComponentDeferred<SmartObjectComponent>(actor.Value());
    REQUIRE(added);
    const ObjectHandle seat = added.Value();
    bool changed = false;
    REQUIRE(scene.On(seat, [&](SmartObjectComponent& value) noexcept {
        return value.SetDefinition(first).IsOk() &&
               value.onSmartObjectEvent
                   .TryAddLambda([&](const SmartObjectEvent& event, WeakObjectRef<Actor>) noexcept {
                       if (event.reason != Reason::ComponentBound || changed) {
                           return;
                       }

                       // 정의를 두면 그 안에서 다시 등록하고 같은 event가 온다.
                       changed = true;
                       CHECK(scene.On(seat, [&](SmartObjectComponent& self) noexcept {
                           return scene.Objects().Unregister(self).IsOk() &&
                                  self.SetDefinition(second).IsOk();
                       }));
                   })
                   .IsOk();
    }));
    REQUIRE(scene.world->FinishAddingComponent(seat));
    CHECK(changed && scene.Objects().ObjectCount() == 1);
    CHECK(scene.Objects().Definition(scene.ObjectOf(seat)) == second);
}

// 없어지는 컴포넌트는 그 event 안에서 다시 등록하지 못한다.
TEST(SmartObjectLifetime_LeavingSeatCantReturn) {
    WorldScene scene;
    REQUIRE(scene.Open());
    ObjectHandle seat;
    const ObjectHandle actor = scene.Seat(Vec3d{}, seat);
    REQUIRE(!actor.IsNull());
    ErrorCode again = ErrorCode::None;
    REQUIRE(scene.Objects().Subscribe(
        scene.ObjectOf(seat), SmartObjectSubsystem::EventDelegate::CreateLambda(
                                  [&](const SmartObjectEvent& event) noexcept {
                                      if (event.reason == Reason::ObjectDisabled) {
                                          (void)scene.On(
                                              seat, [&](SmartObjectComponent& value) noexcept {
                                                  again = scene.Objects().Register(value).Error();
                                                  return true;
                                              });
                                      }
                                  })));
    REQUIRE(scene.world->DestroyActor(actor) && scene.Frame());
    CHECK(again == ErrorCode::NotReady && scene.Objects().ObjectCount() == 0);
}

// 없애는 동안 읽는 위치는 마지막으로 움직인 곳이다.
TEST(SmartObjectLifetime_InterruptedUserReadsTheLastPlace) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    ObjectHandle seat;
    REQUIRE(!scene.Seat(Vec3d{}, seat).IsNull());
    const SmartObjectSlotHandle slot = SlotAt(scene.ObjectOf(seat), 0);
    const SmartObjectClaimHandle claim = scene.Claim(slot);
    REQUIRE(claim.IsSet());
    Vec3d read[2];
    REQUIRE(objects.SetSlotInvalidated(
        claim, SmartObjectSubsystem::InvalidatedDelegate::CreateLambda(
                   [&](const SmartObjectClaimHandle& lost, SmartObjectSlotState) noexcept {
                       const auto place = objects.SlotTransform(lost.slot);
                       const auto root = objects.ObjectTransform(lost.slot.object);
                       read[0] = place ? place.Value().translation : Vec3d{};
                       read[1] = root ? root.Value().translation : Vec3d{};
                   })));
    const Vec3d last(0.0, 700.0, 0.0);
    REQUIRE(scene.On(seat, [&](SmartObjectComponent& value) noexcept {
        return value.SetRelativeLocation(last).IsOk();
    }));
    REQUIRE(objects.Destroy(slot.object));
    CHECK(read[0] == last && read[1] == last);
}

TEST(SmartObjectLifetime_FailedStartKeepsTheSeats) {
    FailingStart start(1);
    WorldScene scene;
    REQUIRE(scene.Ready() && scene.world->SetBeginPlayDispatcher(&start));
    ObjectHandle seats[2];
    REQUIRE(!scene.Seat(Vec3d{}, seats[0]).IsNull() && !scene.Seat(Vec3d{}, seats[1]).IsNull());
    CHECK(!scene.world->BeginPlay());
    SmartObjectSubsystem& objects = scene.Objects();
    CHECK(objects.ObjectCount() == 0 && !scene.ObjectOf(seats[0]).IsSet());
    CHECK(objects.Create(scene.Shape(), Transform{}).Error() == ErrorCode::NotReady);
    REQUIRE(scene.world->BeginPlay());
    CHECK(objects.ObjectCount() == 2);
    Array<SmartObjectSlotHandle> found(scene.allocator);
    REQUIRE(
        objects.FindSmartObjects(Cube(1.0), SmartObjectRequestFilter(scene.allocator), {}, found));
    REQUIRE(found.Size() == 2);
    CHECK(found[0].object == scene.ObjectOf(seats[0]) &&
          found[1].object == scene.ObjectOf(seats[1]));
}

// 끝날 때는 컴포넌트의 객체가 먼저, 남은 객체가 만든 순서의 거꾸로 없어진다. 그동안 새로 만들거나
// 예약하지 못한다.
TEST(SmartObjectLifetime_EndDestroysTheRest) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    ObjectHandle seat;
    const SmartObjectHandle first = scene.Put();
    REQUIRE(!scene.Seat(Vec3d{}, seat).IsNull());
    const SmartObjectHandle handles[] = {first, scene.ObjectOf(seat), scene.Put()};
    SmartObjectHandle ended[3];
    usize count = 0;
    uint32 refused = 0;
    ErrorCode registered = ErrorCode::None;
    const auto onEvent = [&](const SmartObjectEvent& event) noexcept {
        if (event.reason != Reason::ObjectDisabled || count == 3) {
            return;
        }

        ended[count++] = event.object;
        const ErrorCode made = objects.Create(scene.Shape(), Transform{}).Error();
        const ErrorCode claimed = objects.ClaimSlot(SlotAt(first, 0), Priority::High).Error();
        refused += made == ErrorCode::ShuttingDown && claimed == ErrorCode::ShuttingDown ? 1u : 0u;
        if (event.object == handles[1]) {
            (void)scene.On(seat, [&](SmartObjectComponent& value) noexcept {
                registered = objects.Register(value).Error();
                return true;
            });
        }
    };
    for (const SmartObjectHandle handle : handles) {
        REQUIRE(objects.Subscribe(
            handle, SmartObjectSubsystem::EventDelegate::CreateLambda(
                        [&onEvent](const SmartObjectEvent& event) noexcept { onEvent(event); })));
    }

    REQUIRE(scene.world->EndPlay(EndPlayReason::Quit));
    CHECK(count == 3 && refused == 3 && objects.ObjectCount() == 0);
    CHECK(registered == ErrorCode::NotReady);
    CHECK(ended[0] == handles[1] && ended[1] == handles[2] && ended[2] == handles[0]);
    CHECK(objects.Create(scene.Shape(), Transform{}).Error() == ErrorCode::ShuttingDown);
}

TEST(SmartObjectLifetime_PreviewWorldHasNone) {
    WorldScene scene(1, WorldKind::Preview);
    REQUIRE(scene.Ready());
    CHECK(scene.world->GetSubsystem<SmartObjectSubsystem>() == nullptr);
    ObjectHandle seat;
    REQUIRE(!scene.Seat(Vec3d{}, seat).IsNull());
    CHECK(!scene.ObjectOf(seat).IsSet());
}

TEST(SmartObjectLifetime_CVarTurnsTheWorldOff) {
    rocks::test::config::ConfigFixture settings;
    rocks::config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterSmartObjectsTypes(settings.registration));
    REQUIRE(RegisterSmartObjectSettings(context));
    REQUIRE(context.AddAssignment(rocks::config::ConfigLayer::Session, "test",
                                  "smart_object.enabled", "false"));
    REQUIRE(context.Sync() && context.CompleteStartup());
    ConditionLogs logs;
    WorldScene scene;
    ObjectHandle seats[2];
    REQUIRE(scene.Ready() && !scene.Seat(Vec3d{}, seats[0]).IsNull() && scene.Open());
    REQUIRE(!scene.Seat(Vec3d{}, seats[1]).IsNull());
    SmartObjectSubsystem& objects = scene.Objects();
    CHECK(objects.Create(scene.Shape(), Transform{}).Error() == ErrorCode::NotReady);
    CHECK(objects.ObjectCount() == 0);
    Array<SmartObjectSlotHandle> found(scene.allocator);
    CHECK(
        objects.FindSmartObjects(Cube(1.0), SmartObjectRequestFilter(scene.allocator), {}, found));
    CHECK(found.IsEmpty() && scene.Frame());

    // 끈 것은 잘못이 아니다. 끈 World도 끝난 뒤에는 끝난 것이다.
    CHECK(logs.Total() == 0);
    REQUIRE(scene.world->EndPlay(EndPlayReason::Quit));
    CHECK(objects.Create(scene.Shape(), Transform{}).Error() == ErrorCode::ShuttingDown);
}

namespace {

// 만들다 할당에 실패하면 아무것도 남지 않는다. warm이면 저장소를 미리 키워, 실패한 뒤의 할당 크기가
// 처음과 똑같은지도 본다.
void CheckFailedCreate(bool warm) noexcept {
    WorldScene scene(3);
    REQUIRE(scene.Open() && scene.Shape());
    SmartObjectSubsystem& objects = scene.Objects();
    REQUIRE(!warm || objects.Destroy(scene.Put()));
    bool made = false;
    for (uint64 attempt = 1; !made && attempt < ManyObjects; ++attempt) {
        const int64 before = scene.Memory().live;
        scene.Memory().FailFrom(attempt);
        const auto created = objects.Create(scene.Shape(), Transform{});
        scene.Memory().FailFrom(0);
        made = created.IsOk();
        CHECK(made || (created.Error() == ErrorCode::OutOfMemory && objects.ObjectCount() == 0));
        CHECK(made || !warm || scene.Memory().live == before);
    }

    REQUIRE(made && objects.ObjectCount() == 1);
    Array<SmartObjectSlotHandle> found(scene.allocator);
    REQUIRE(
        objects.FindSmartObjects(Cube(1.0), SmartObjectRequestFilter(scene.allocator), {}, found));
    CHECK(found.Size() == 3);
}

} // namespace

TEST(SmartObjectLifetime_CreateFailsWhole) {
    CheckFailedCreate(false);
    CheckFailedCreate(true);
}

} // namespace smart_object_lifetime_tests_file

} // namespace rocks::test
