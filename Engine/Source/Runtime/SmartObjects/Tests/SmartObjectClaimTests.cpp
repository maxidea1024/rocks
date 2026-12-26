#include "SmartObjectWorldTestSupport.h"

#include <Base/InitializerList.h>

// 예약·점유·해제·중단이다(Docs/Design/SmartObject 4.4·4.5절).
namespace rocks::test {

namespace smart_object_claim_tests_file {

namespace {

using namespace smart_object_test;

using Reason = SmartObjectChangeReason;
using State = SmartObjectSlotState;
using Priority = SmartObjectClaimPriority;

// 예약이 끊길 때 불린 횟수와 그때 본 것이다.
struct Interruption {
    SmartObjectSubsystem::InvalidatedDelegate Listener() noexcept {
        return SmartObjectSubsystem::InvalidatedDelegate::CreateLambda(
            [this](const SmartObjectClaimHandle& claim, State state) noexcept {
                ++count;
                last = claim;
                before = state;
            });
    }

    SmartObjectClaimHandle last;
    State before = State::Free;
    uint32 count = 0;
};

} // namespace

// 상태 셋 × 켜짐 × 우선순위 비교 셋의 모든 조합이다.
TEST(SmartObjectClaim_EveryStateAndPriority) {
    constexpr State States[] = {State::Free, State::Claimed, State::Occupied};
    constexpr Priority Requests[] = {Priority::Low, Priority::Normal, Priority::High};
    for (const State state : States) {
        for (const bool enabled : {true, false}) {
            for (const Priority request : Requests) {
                WorldScene scene;
                REQUIRE(scene.Open());
                const SmartObjectSlotHandle slot = SlotAt(scene.Put(), 0);
                SmartObjectClaimHandle first;
                if (state != State::Free) {
                    first = scene.Claim(slot, Priority::Normal);
                    REQUIRE(first.IsSet());
                    REQUIRE(state != State::Occupied || scene.Occupy(first));
                }

                REQUIRE(scene.Objects().SetSlotEnabled(slot, enabled));
                const bool takes = enabled && (state == State::Free || (state == State::Claimed &&
                                                                        request == Priority::High));
                CHECK(scene.Objects().CanClaim(slot, request) == takes);
                const auto claim = scene.Objects().ClaimSlot(slot, request);
                REQUIRE(claim.IsOk() == takes);
                CHECK(takes || claim.Error() == (enabled ? ErrorCode::Busy : ErrorCode::NotReady));
                CHECK(scene.StateOf(slot) == (takes ? State::Claimed : state));
                CHECK(scene.Objects().IsClaimValid(first) == (first.IsSet() && !takes));
            }
        }
    }
}

// 자리는 켜졌고 객체만 꺼졌다.
TEST(SmartObjectClaim_DisabledObjectRefuses) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectSlotHandle slot = SlotAt(scene.Put(), 0);
    REQUIRE(objects.SetEnabled(slot.object, false));
    CHECK(!objects.CanClaim(slot, Priority::High));
    CHECK(objects.ClaimSlot(slot, Priority::High).Error() == ErrorCode::NotReady);
    REQUIRE(objects.SetEnabled(slot.object, true));
    CHECK(scene.Claim(slot).IsSet());
}

// 자리의 알림 안에서 같은 자리를 예약한다.
TEST(SmartObjectClaim_ClaimInsideEvents) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectSlotHandle slot = SlotAt(scene.Put(), 0);
    ErrorCode inside[3] = {ErrorCode::Overflow, ErrorCode::Overflow, ErrorCode::Overflow};
    SmartObjectClaimHandle taken;
    REQUIRE(objects.Subscribe(
        slot.object, SmartObjectSubsystem::EventDelegate::CreateLambda(
                         [&](const SmartObjectEvent& event) noexcept {
                             if (event.reason == SmartObjectChangeReason::SlotReleased) {
                                 auto again = objects.ClaimSlot(slot, Priority::Low);
                                 inside[1] = again ? ErrorCode::None : again.Error();
                                 taken = again ? again.Value() : SmartObjectClaimHandle{};
                             } else if (event.reason == SmartObjectChangeReason::SlotClaimed &&
                                        inside[0] == ErrorCode::Overflow) {
                                 inside[0] = objects.ClaimSlot(slot, Priority::Low).Error();
                             } else if (event.reason == SmartObjectChangeReason::SlotDisabled) {
                                 inside[2] = objects.ClaimSlot(slot, Priority::High).Error();
                             }
                         })));
    const SmartObjectClaimHandle first = scene.Claim(slot, Priority::Low);
    REQUIRE(first.IsSet());
    CHECK(inside[0] == ErrorCode::Busy);
    REQUIRE(objects.ReleaseSlot(first));
    CHECK(inside[1] == ErrorCode::None && objects.IsClaimValid(taken));

    // 빼앗는 중에 받은 쪽이 먼저 예약하면 빼앗으려던 쪽이 물러난다.
    const SmartObjectClaimHandle second = taken;
    CHECK(objects.ClaimSlot(slot, Priority::High).Error() == ErrorCode::Busy);
    CHECK(!objects.IsClaimValid(second) && objects.IsClaimValid(taken));
    REQUIRE(objects.SetSlotEnabled(slot, false));
    CHECK(inside[2] == ErrorCode::NotReady && objects.IsClaimValid(taken));
}

TEST(SmartObjectClaim_PreemptionTellsTheLoserFirst) {
    WorldScene scene;
    REQUIRE(scene.Open());
    const SmartObjectSlotHandle slot = SlotAt(scene.Put(), 0);
    const SmartObjectClaimHandle first = scene.Claim(slot, Priority::Low);
    EventLog log;
    REQUIRE(scene.Objects().Subscribe(slot.object, log.Listener()));

    // 알림은 해제 event보다 먼저 오고, 그동안 앞 예약은 아직 유효하다.
    bool validInside = false;
    usize eventsBefore = EventLog::Capacity;
    REQUIRE(scene.Objects().SetSlotInvalidated(
        first, SmartObjectSubsystem::InvalidatedDelegate::CreateLambda(
                   [&](const SmartObjectClaimHandle& claim, State state) noexcept {
                       validInside = scene.Objects().IsClaimValid(claim) && claim == first &&
                                     state == State::Claimed;
                       eventsBefore = log.count;
                   })));
    const SmartObjectClaimHandle second = scene.Claim(slot, Priority::High);
    REQUIRE(second.IsSet());
    CHECK(validInside && eventsBefore == 0);
    CHECK(log.Is({Reason::SlotReleased, Reason::SlotClaimed}));
    CHECK(second.user != first.user);
    CHECK(!scene.Objects().IsClaimValid(first) && scene.Objects().IsClaimValid(second));
}

TEST(SmartObjectClaim_PreemptionLosesToTheListener) {
    ConditionLogs logs;
    WorldScene scene;
    REQUIRE(scene.Open());
    const SmartObjectSlotHandle slot = SlotAt(scene.Put(), 0);
    SmartObjectSubsystem& objects = scene.Objects();

    // 알림 안에서 같은 자리를 다시 예약했다. 우선순위가 더 낮아도 이미 쥔 쪽을 두 번 빼앗지 않는다.
    SmartObjectClaimHandle first = scene.Claim(slot, Priority::Low);
    SmartObjectClaimHandle inside;
    REQUIRE(objects.SetSlotInvalidated(
        first, SmartObjectSubsystem::InvalidatedDelegate::CreateLambda(
                   [&](const SmartObjectClaimHandle& claim, State) noexcept {
                       (void)objects.ReleaseSlot(claim);
                       inside = scene.Claim(slot, Priority::Low);
                   })));
    CHECK(objects.ClaimSlot(slot, Priority::High).Error() == ErrorCode::Busy);
    CHECK(inside.IsSet() && objects.IsClaimValid(inside));

    // 알림 안에서 자리를 껐다.
    REQUIRE(
        objects.SetSlotInvalidated(inside, SmartObjectSubsystem::InvalidatedDelegate::CreateLambda(
                                               [&](const SmartObjectClaimHandle&, State) noexcept {
                                                   (void)objects.SetSlotEnabled(slot, false);
                                               })));
    CHECK(objects.ClaimSlot(slot, Priority::High).Error() == ErrorCode::NotReady);
    CHECK(scene.StateOf(slot) == State::Free);
    REQUIRE(objects.SetSlotEnabled(slot, true));

    // 알림 안에서 객체를 없앴다.
    first = scene.Claim(slot, Priority::Low);
    REQUIRE(
        objects.SetSlotInvalidated(first, SmartObjectSubsystem::InvalidatedDelegate::CreateLambda(
                                              [&](const SmartObjectClaimHandle&, State) noexcept {
                                                  (void)objects.Destroy(slot.object);
                                              })));
    CHECK(objects.ClaimSlot(slot, Priority::High).Error() == ErrorCode::StaleHandle);
    CHECK(logs.Total() == 0);
}

TEST(SmartObjectClaim_ReleaseNeedsTheRightUser) {
    ConditionLogs logs;
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectSlotHandle slot = SlotAt(scene.Put(), 0);
    const SmartObjectClaimHandle old = scene.Claim(slot);
    REQUIRE(objects.ReleaseSlot(old));

    // 이미 풀린 예약이다. 듣는 쪽이 먼저 푸는 일이 흔하므로 로그는 없다.
    CHECK(objects.ReleaseSlot(old).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Total() == 0);
    const SmartObjectClaimHandle current = scene.Claim(slot);
    CHECK(objects.ReleaseSlot(old).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, "can't release slot") == 1);
    CHECK(objects.IsClaimValid(current));
    CHECK(objects.ReleaseSlot({}).Error() == ErrorCode::StaleHandle);
    REQUIRE(objects.Destroy(slot.object));
    CHECK(objects.ReleaseSlot(current).Error() == ErrorCode::StaleHandle);
    CHECK(logs.Total() == 1);
}

TEST(SmartObjectClaim_OccupyGivesTheBehavior) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectSlotHandle slot = SlotAt(scene.Put(), 0);
    const SmartObjectClaimHandle claim = scene.Claim(slot);
    EventLog log;
    REQUIRE(objects.Subscribe(slot.object, log.Listener()));

    // 없는 행동이면 예약 그대로다.
    CHECK(objects.OccupySlot(claim, TypeIdOf<TestOtherBehavior>()).Error() == ErrorCode::NotFound);
    CHECK(scene.StateOf(slot) == State::Claimed && log.count == 0);
    auto occupied = objects.OccupySlot(claim, TypeIdOf<TestSlotBehavior>());
    REQUIRE(occupied);
    CHECK(MarkerOf(occupied.Value().behavior) == WorldScene::BehaviorMarker);
    CHECK(scene.StateOf(slot) == State::Occupied && log.Is({Reason::SlotOccupied}));
    CHECK(!scene.Occupy(claim));

    // 객체가 없어진 뒤에도 행동을 읽는다.
    const SmartObjectOccupancy kept = Move(occupied.Value());
    REQUIRE(objects.Destroy(slot.object));
    CHECK(MarkerOf(kept.behavior) == WorldScene::BehaviorMarker);
    CHECK(!scene.Occupy(claim));
}

TEST(SmartObjectClaim_OccupyNeedsAnEnabledObjectAndAClaim) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectSlotHandle slot = SlotAt(scene.Put(), 0);
    const TypeId behavior = TypeIdOf<TestSlotBehavior>();
    const SmartObjectClaimHandle claim = scene.Claim(slot);
    SmartObjectClaimHandle stranger = claim;
    stranger.user.value += 1;
    CHECK(objects.OccupySlot(stranger, behavior).Error() == ErrorCode::InvalidArgument);

    // 객체가 꺼졌으면 못 쓰지만, 예약 뒤에 꺼진 자리는 쓸 수 있다(UE와 같다).
    REQUIRE(objects.SetEnabled(slot.object, false));
    CHECK(objects.OccupySlot(claim, behavior).Error() == ErrorCode::NotReady);
    REQUIRE(objects.SetEnabled(slot.object, true) && objects.SetSlotEnabled(slot, false));
    CHECK(objects.OccupySlot(claim, behavior));
    CHECK(objects.OccupySlot(claim, behavior).Error() == ErrorCode::InvalidArgument);
}

TEST(SmartObjectClaim_ListenersCanUndoTheCall) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectSlotHandle slot = SlotAt(scene.Put(), 0);

    // stopAt을 받으면 그 자리에서 객체를 없앤다.
    Reason stopAt = Reason::SlotClaimed;
    const auto listener = [&](const SmartObjectEvent& event) noexcept {
        if (event.reason == stopAt) {
            (void)objects.Destroy(event.object);
        }
    };
    REQUIRE(objects.Subscribe(slot.object,
                              SmartObjectSubsystem::EventDelegate::CreateLambda(listener)));
    CHECK(objects.ClaimSlot(slot, Priority::Normal).Error() == ErrorCode::StaleHandle);
    CHECK(!objects.IsValid(slot.object) && objects.ObjectCount() == 0);

    stopAt = Reason::SlotOccupied;
    const SmartObjectSlotHandle next = SlotAt(scene.Put(), 0);
    REQUIRE(objects.Subscribe(next.object,
                              SmartObjectSubsystem::EventDelegate::CreateLambda(listener)));
    const SmartObjectClaimHandle claim = scene.Claim(next);
    REQUIRE(claim.IsSet());
    CHECK(objects.OccupySlot(claim, TypeIdOf<TestSlotBehavior>()).Error() ==
          ErrorCode::StaleHandle);
    CHECK(objects.ObjectCount() == 0);
}

TEST(SmartObjectClaim_InvalidatedRunsOnceAndOnlyFromOutside) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectSlotHandle slot = SlotAt(scene.Put(), 0);
    Interruption released;
    const SmartObjectClaimHandle first = scene.Claim(slot);
    REQUIRE(objects.SetSlotInvalidated(first, released.Listener()));
    REQUIRE(objects.ReleaseSlot(first));
    CHECK(released.count == 0);
    CHECK(objects.SetSlotInvalidated(first, released.Listener()).Error() ==
          ErrorCode::InvalidArgument);

    // 다음 예약은 앞 예약의 알림을 물려받지 않는다.
    const SmartObjectClaimHandle second = scene.Claim(slot);
    REQUIRE(scene.Occupy(second));
    Interruption replaced;
    Interruption used;
    REQUIRE(objects.SetSlotInvalidated(second, replaced.Listener()));
    REQUIRE(objects.SetSlotInvalidated(second, used.Listener()));
    REQUIRE(objects.Destroy(slot.object));
    CHECK(released.count == 0 && replaced.count == 0);
    CHECK(used.count == 1 && used.last == second && used.before == State::Occupied);

    const SmartObjectSlotHandle other = SlotAt(scene.Put(), 0);
    Interruption cleared;
    const SmartObjectClaimHandle third = scene.Claim(other);
    REQUIRE(objects.SetSlotInvalidated(third, cleared.Listener()));
    REQUIRE(objects.ClearSlotInvalidated(third) && objects.Destroy(other.object));
    CHECK(cleared.count == 0);
}

// 사용자 값은 event의 payload로 가고, 예약이 풀리면 자리 값과 함께 사라진다.
TEST(SmartObjectClaim_SlotKeepsTheDataWhileClaimed) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectSlotHandle slot = SlotAt(scene.Put(), 0);
    EventLog log;
    REQUIRE(objects.Subscribe(slot.object, log.Listener()));
    auto actor = scene.world->SpawnActor<Actor>();
    REQUIRE(actor);
    const auto made = objects.ClaimSlot(slot, Priority::Normal, scene.User(actor.Value()));
    REQUIRE(made);
    const SmartObjectClaimHandle claim = made.Value();
    CHECK(log.count == 1 && log.seen[0].payload && log.seen[0].slot == slot);
    ObjectHandle seen;
    CHECK(objects.ReadSlotUser<SmartObjectActorUser>(
        slot, [&](const SmartObjectActorUser& user) noexcept { seen = user.userActor.Handle(); }));
    CHECK(seen == actor.Value());
    CHECK(objects.ReadSlotUser<TestSlotData>(slot, [](const TestSlotData&) noexcept {}).Error() ==
          ErrorCode::NotFound);

    int32 price = 0;
    const auto readPrice = [&](const TestSlotData& data) noexcept { price = data.price; };
    CHECK(objects.SetSlotData(claim, {}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(objects.SetSlotData(claim, scene.Data(3)) && objects.SetSlotData(claim, scene.Data(4)));
    REQUIRE(objects.SetSlotData(claim, scene.User(actor.Value())));
    CHECK(objects.ReadSlotData<TestSlotData>(slot, readPrice) && price == 4);
    REQUIRE(objects.ReleaseSlot(claim));
    CHECK(log.count == 2 && log.seen[1].payload);
    CHECK(objects.ReadSlotData<TestSlotData>(slot, readPrice).Error() == ErrorCode::NotFound);
    CHECK(objects
              .ReadSlotUser<SmartObjectActorUser>(slot, [](const SmartObjectActorUser&) noexcept {})
              .Error() == ErrorCode::NotFound);
    CHECK(objects.SetSlotData(claim, scene.Data(5)).Error() == ErrorCode::InvalidArgument);
}

// 할당에 실패한 예약은 앞 예약을 끊지 않는다.
TEST(SmartObjectClaim_AllocationFailureKeepsTheLoser) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectSlotHandle slot = SlotAt(scene.Put(), 0);
    const SmartObjectClaimHandle first = scene.Claim(slot, Priority::Low);
    Interruption stopped;
    REQUIRE(objects.SetSlotInvalidated(first, stopped.Listener()));
    scene.Memory().FailFrom(1);
    CHECK(objects.ClaimSlot(slot, Priority::High).Error() == ErrorCode::OutOfMemory);
    CHECK(objects.SetSlotData(first, scene.Data(1)).Error() == ErrorCode::OutOfMemory);
    scene.Memory().FailFrom(0);
    CHECK(stopped.count == 0 && objects.IsClaimValid(first));
    CHECK(scene.StateOf(slot) == State::Claimed);
}

} // namespace smart_object_claim_tests_file

} // namespace rocks::test
