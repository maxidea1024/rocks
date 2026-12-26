#include "SmartObjectWorldTestSupport.h"

#include <SmartObjects/SmartObjectsTags.h>

// Smart Object의 켜기와 끄기, 실행 태그, 게임 event다(Docs/Design/SmartObject 4.6·4.8절).
namespace rocks::test {

namespace smart_object_enable_tests_file {

namespace {

using namespace smart_object_test;

using Reason = SmartObjectChangeReason;

constexpr StringView OtherReasons[] = {"Why.A", "Why.B", "Why.C", "Why.D", "Why.E",
                                       "Why.F", "Why.G", "Why.H", "Why.I", "Why.J",
                                       "Why.K", "Why.L", "Why.M", "Why.N", "Why.O"};
constexpr StringView ExtraReason = "Why.P";

} // namespace

TEST(SmartObjectEnable_ReasonsAddUp) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectHandle object = scene.Put();
    const tags::Tag why = scene.Tag("Why.A");
    EventLog log;
    REQUIRE(objects.Subscribe(object, log.Listener()));

    // 까닭 둘로 꺼도 event는 한 번이고, 둘 다 켜야 켜진다.
    REQUIRE(objects.SetEnabled(object, false) && objects.SetEnabledForReason(object, why, false));
    CHECK(log.Is({Reason::ObjectDisabled, Reason::SlotDisabled}));
    CHECK(!objects.IsEnabled(object) && !objects.IsEnabledForReason(object, why));
    REQUIRE(objects.SetEnabled(object, true) && objects.SetEnabled(object, true));
    CHECK(log.count == 2 && !objects.IsEnabled(object));
    REQUIRE(objects.SetEnabledForReason(object, why, true));
    CHECK(log.Is({Reason::ObjectDisabled, Reason::SlotDisabled, Reason::ObjectEnabled,
                  Reason::SlotEnabled}));
    CHECK(objects.IsEnabled(object) && objects.IsSlotEnabled(SlotAt(object, 0)));

    // SetEnabled의 까닭은 이 태그다.
    REQUIRE(objects.SetEnabled(object, false));
    tags::Tag gameplay;
    gameplay.id = scene.definitions.tags.dictionary.IdOf(SmartObjectGameplayReason.Id());
    CHECK(!objects.IsEnabledForReason(object, gameplay));
    CHECK(objects.IsEnabledForReason(object, why));
    REQUIRE(objects.SetEnabledForReason(object, gameplay, true));
    CHECK(objects.IsEnabled(object));
    CHECK(objects.SetEnabledForReason(object, {}, false).Error() == ErrorCode::InvalidArgument);
}

// 까닭은 World마다 16개까지다. 넘친 까닭으로는 끄지 못하지만 켜는 것은 할 일이 없어 성공이다.
TEST(SmartObjectEnable_SeventeenthReasonFails) {
    ConditionLogs logs;
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectHandle object = scene.Put();
    for (const StringView name : OtherReasons) {
        REQUIRE(objects.SetEnabledForReason(object, scene.Tag(name), false));
    }

    CHECK(logs.Total() == 0);
    const tags::Tag extra = scene.Tag(ExtraReason);
    CHECK(objects.SetEnabledForReason(object, extra, true));
    CHECK(objects.SetEnabledForReason(object, extra, false).Error() == ErrorCode::CapacityExceeded);
    CHECK(logs.Count(LogLevel::Error, "can't be disabled for another reason") == 1);
    for (const StringView name : OtherReasons) {
        CHECK(!objects.IsEnabled(object));
        REQUIRE(objects.SetEnabledForReason(object, scene.Tag(name), true));
    }

    CHECK(objects.IsEnabled(object));

    // 번호는 World에 남아 다른 객체도 같은 까닭을 쓴다.
    const SmartObjectHandle other = scene.Put();
    REQUIRE(objects.SetEnabledForReason(other, scene.Tag("Why.O"), false));
    CHECK(!objects.IsEnabled(other) && objects.IsEnabled(object));
}

// 객체가 꺼진 동안 바뀐 자리는 다시 켤 때 합친 값으로 알린다.
TEST(SmartObjectEnable_SlotKeepsItsOwnValue) {
    WorldScene scene(3);
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectHandle object = scene.Put();
    const SmartObjectSlotHandle changed = SlotAt(object, 1);
    const SmartObjectSlotHandle returned = SlotAt(object, 2);
    REQUIRE(objects.SetEnabled(object, false));
    EventLog log;
    REQUIRE(objects.Subscribe(object, log.Listener()));
    auto previous = objects.SetSlotEnabled(changed, false);
    REQUIRE(previous);
    CHECK(previous.Value() && log.count == 0);
    previous = objects.SetSlotEnabled(changed, false);
    CHECK(previous && !previous.Value());
    REQUIRE(objects.SetSlotEnabled(returned, false) && objects.SetSlotEnabled(returned, true));
    CHECK(log.count == 0);
    REQUIRE(objects.SetEnabled(object, true));
    CHECK(log.Is({Reason::ObjectEnabled, Reason::SlotEnabled, Reason::SlotEnabled}));
    CHECK(log.seen[1].slot == SlotAt(object, 0) && log.seen[2].slot == returned);
    CHECK(!objects.IsSlotEnabled(changed));
    REQUIRE(objects.SetSlotEnabled(changed, true));
    CHECK(log.count == 4 && log.seen[3].slot == changed && objects.IsSlotEnabled(changed));
}

// 알리는 동안 다시 켜면 켜졌다는 알림이 뒤에 오고, 어긋난 자리가 남지 않는다.
TEST(SmartObjectEnable_ListenerCanEnableAgain) {
    constexpr Reason Reasons[] = {Reason::ObjectDisabled, Reason::SlotDisabled};
    for (const Reason reason : Reasons) {
        WorldScene scene(3);
        REQUIRE(scene.Open());
        SmartObjectSubsystem& objects = scene.Objects();
        const SmartObjectHandle object = scene.Put();
        EventLog log;
        bool done = false;
        REQUIRE(objects.Subscribe(object, SmartObjectSubsystem::EventDelegate::CreateLambda(
                                              [&](const SmartObjectEvent& event) noexcept {
                                                  log.Add(event);
                                                  if (event.reason == reason && !done) {
                                                      done = true;
                                                      (void)objects.SetEnabled(object, true);
                                                  }
                                              })));
        REQUIRE(objects.SetEnabled(object, false));
        CHECK(objects.IsEnabled(object));
        CHECK(log.Count(Reason::ObjectDisabled) == 1 && log.Count(Reason::ObjectEnabled) == 1);

        // 꺼졌다고 들은 자리만 켜졌다고 듣는다.
        const usize told = reason == Reason::SlotDisabled ? 1 : 0;
        CHECK(log.Count(Reason::SlotDisabled) == told && log.Count(Reason::SlotEnabled) == told);
        for (uint16 slot = 0; slot < 3; ++slot) {
            CHECK(objects.IsSlotEnabled(SlotAt(object, slot)));
        }
    }
}

// 끄는 것은 이미 한 예약을 끊지 않는다.
TEST(SmartObjectEnable_KeepsTheClaims) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectSlotHandle slot = SlotAt(scene.Put(), 0);
    const SmartObjectClaimHandle claim = scene.Claim(slot);
    REQUIRE(objects.SetEnabled(slot.object, false) && objects.SetSlotEnabled(slot, false));
    CHECK(objects.IsClaimValid(claim) && objects.ReleaseSlot(claim));
}

TEST(SmartObjectEnable_WholeActor) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    ObjectHandle seat;
    const ObjectHandle actor = scene.Seat(Vec3d{}, seat);
    REQUIRE(!actor.IsNull());
    auto second = scene.world->AddComponentDeferred<SmartObjectComponent>(actor);
    REQUIRE(second && scene.On(second.Value(), [&](SmartObjectComponent& value) noexcept {
        return value.SetDefinition(scene.Shape()).IsOk();
    }));
    REQUIRE(scene.world->FinishAddingComponent(second.Value()));
    const SmartObjectHandle other = scene.Put();
    auto changed = objects.SetActorSmartObjectsEnabled(actor, false);
    REQUIRE(changed);
    CHECK(changed.Value() == 2 && !objects.IsEnabled(scene.ObjectOf(seat)));
    CHECK(!objects.IsEnabled(scene.ObjectOf(second.Value())) && objects.IsEnabled(other));
    changed = objects.SetActorSmartObjectsEnabledForReason(actor, scene.Tag("Why.A"), false);
    REQUIRE(changed && objects.SetActorSmartObjectsEnabled(actor, true));
    CHECK(changed.Value() == 2 && !objects.IsEnabled(scene.ObjectOf(seat)));

    // Smart Object가 없는 Actor는 바꿀 것이 없고, Actor가 아니면 오류다.
    auto plain = scene.world->SpawnActor<Actor>();
    REQUIRE(plain);
    changed = objects.SetActorSmartObjectsEnabled(plain.Value(), false);
    CHECK(changed && changed.Value() == 0);
    CHECK(!objects.SetActorSmartObjectsEnabled(ObjectHandle{}, false));
}

TEST(SmartObjectEnable_TagsTellOnlyChanges) {
    WorldScene scene;
    REQUIRE(scene.Ready());
    REQUIRE(scene.definitions.AddTag(
        scene.definitions.Get<SmartObjectSlotDefinition>(scene.definitions.Definition()->slots[0])
            ->runtimeTags,
        "Sleep"));
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectHandle object = scene.Put();
    const SmartObjectSlotHandle slot = SlotAt(object, 0);
    const tags::Tag bench = scene.Tag("Sit.Bench");
    EventLog log;
    REQUIRE(objects.Subscribe(object, log.Listener()));

    // 정의의 실행 태그에서 시작한다.
    CHECK(objects.HasSlotTag(slot, scene.Tag("Sleep")));
    auto changed = objects.AddTag(object, bench);
    CHECK(changed && changed.Value());
    changed = objects.AddTag(object, bench);
    CHECK(changed && !changed.Value());
    CHECK(objects.HasTag(object, bench) && objects.HasTag(object, scene.Tag("Sit")));
    CHECK(!objects.HasSlotTag(slot, bench));
    changed = objects.RemoveSlotTag(slot, scene.Tag("Sleep"));
    CHECK(changed && changed.Value());
    changed = objects.RemoveSlotTag(slot, scene.Tag("Sleep"));
    CHECK(changed && !changed.Value());
    CHECK(log.Is({Reason::TagAdded, Reason::TagRemoved}));
    CHECK(log.seen[0].tag == bench && !log.seen[0].slot.IsSet());
    CHECK(log.seen[1].tag == scene.Tag("Sleep") && log.seen[1].slot == slot);
    CHECK(objects.AddTag(object, {}).Error() == ErrorCode::InvalidArgument);
    CHECK(!objects.HasTag(object, {}));

    // 자리 태그는 객체마다다.
    CHECK(objects.HasSlotTag(SlotAt(scene.Put(), 0), scene.Tag("Sleep")));
}

TEST(SmartObjectEnable_EventsReachOnlyTheObject) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectSlotHandle slot = SlotAt(scene.Put(), 0);
    const SmartObjectSlotHandle other = SlotAt(scene.Put(), 0);
    EventLog log;
    EventLog otherLog;
    const auto subscription = objects.Subscribe(slot.object, log.Listener());
    REQUIRE(subscription && objects.Subscribe(other.object, otherLog.Listener()));
    REQUIRE(objects.SendSlotEvent(slot, scene.Tag("Sit"), scene.Data(1)));
    REQUIRE(objects.SendSlotEvent(slot, {}, {}));
    CHECK(log.Is({Reason::Event, Reason::Event}) && otherLog.count == 0);
    CHECK(log.seen[0].slot == slot && log.seen[0].tag == scene.Tag("Sit") && log.seen[0].payload);
    CHECK(!log.seen[1].payload);
    CHECK(objects.Unsubscribe(slot.object, subscription.Value()));
    CHECK(!objects.Unsubscribe(slot.object, subscription.Value()));
    REQUIRE(objects.SendSlotEvent(slot, {}, {}));
    CHECK(log.count == 2);

    // 구독은 객체와 함께 없어진다. 같은 자리에 새로 만든 객체의 event는 오지 않는다.
    const auto last = objects.Subscribe(slot.object, log.Listener());
    REQUIRE(last && objects.Destroy(slot.object));
    const usize heard = log.count;
    const SmartObjectSlotHandle reused = SlotAt(scene.Put(), 0);
    REQUIRE(reused.object.index == slot.object.index && !(reused == slot));
    REQUIRE(objects.SendSlotEvent(reused, {}, {}));
    CHECK(log.count == heard && !objects.Unsubscribe(slot.object, last.Value()));
}

} // namespace smart_object_enable_tests_file

} // namespace rocks::test
