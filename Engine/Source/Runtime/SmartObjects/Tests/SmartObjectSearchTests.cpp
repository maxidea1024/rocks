#include "SmartObjectWorldTestSupport.h"

#include <Base/InitializerList.h>

#include <Base/Compiler.h>
#include <Platform/PlatformMath.h>

// 자리 찾기다(Docs/Design/SmartObject 4.7절).
namespace rocks::test {

namespace smart_object_search_tests_file {

namespace {

using namespace smart_object_test;

using Priority = SmartObjectClaimPriority;
using Why = SmartObjectRejection::Reason;

constexpr double Around = 1000.0;
constexpr uint32 SharedDefinitionObjects = 100;

// World와, 결과와 거른 까닭을 받는 거르개다.
struct SearchScene : WorldScene {
    explicit SearchScene(uint32 slots = 1) noexcept
        : WorldScene(slots), filter(allocator), found(allocator), rejected(allocator) {
        filter.rejections = &rejected;
    }

    // box에서 찾는다. 결과와 거른 까닭은 새로 받는다.
    bool Find(const Box<double>& box = Cube(Around)) noexcept {
        rejected.Clear();
        return Objects().FindSmartObjects(box, filter, {}, found).IsOk();
    }

    // 찾은 자리가 순서까지 expected인지다.
    bool Is(std::initializer_list<SmartObjectSlotHandle> expected) const noexcept {
        if (expected.size() != found.Size()) {
            return false;
        }

        usize index = 0;
        for (const SmartObjectSlotHandle slot : expected) {
            if (found[index++] != slot) {
                return false;
            }
        }

        return true;
    }

    // 하나도 못 찾았고 까닭이 이것 하나인지다.
    bool Refused(Why reason) noexcept {
        if (!Find() || !found.IsEmpty()) {
            return false;
        }

#if ROCKS_BUILD_RELEASE
        static_cast<void>(reason);
        return true;
#else
        return rejected.Size() == 1 && rejected[0].reason == reason;
#endif
    }

    SmartObjectRequestFilter filter;
    Array<SmartObjectSlotHandle> found;
    Array<SmartObjectRejection> rejected;
};

} // namespace

TEST(SmartObjectSearch_EachFilterRejects) {
    SearchScene scene;
    REQUIRE(scene.Ready());
    SmartObjectDefinition* const definition = scene.definitions.Definition();
    REQUIRE(scene.definitions.Require(definition->userTagFilter, "Guard"));
    REQUIRE(scene.definitions.AddTag(definition->activityTags, "Sit.Bench"));
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectSlotHandle slot = SlotAt(scene.Put(), 0);

    // 사용자 태그.
    CHECK(scene.Refused(Why::Definition));
    REQUIRE(scene.definitions.AddTag(scene.filter.userTags, "Guard"));
    CHECK(scene.Find() && scene.Is({slot}) && scene.rejected.IsEmpty());

    // 활동 태그. 정의의 하위 태그는 상위를 찾는 질의에 맞는다.
    REQUIRE(scene.definitions.Require(scene.filter.activityRequirements, "Sleep"));
    CHECK(scene.Refused(Why::Definition));
    REQUIRE(scene.definitions.Require(scene.filter.activityRequirements, "Sit"));
    CHECK(scene.Find() && scene.Is({slot}));

    // 행동 클래스는 하나만 있으면 된다.
    REQUIRE(scene.filter.behaviorClasses.TryPushBack(
        ClassRef<SmartObjectBehaviorDefinition>(TypeIdOf<TestOtherBehavior>())));
    CHECK(scene.Refused(Why::Definition));
    REQUIRE(scene.filter.behaviorClasses.TryPushBack(
        ClassRef<SmartObjectBehaviorDefinition>(TypeIdOf<TestSlotBehavior>())));
    CHECK(scene.Find() && scene.Is({slot}));

    // 거르는 함수.
    scene.filter.predicate = [](void*, SmartObjectHandle) noexcept { return false; };
    CHECK(scene.Refused(Why::Predicate));
    scene.filter.predicate = nullptr;

    // 꺼진 객체와 자리.
    REQUIRE(objects.SetEnabled(slot.object, false));
    CHECK(scene.Refused(Why::ObjectDisabled));
    scene.filter.includeDisabledSlots = true;
    CHECK(scene.Refused(Why::ObjectDisabled));
    scene.filter.includeDisabledSlots = false;
    REQUIRE(objects.SetEnabled(slot.object, true) && objects.SetSlotEnabled(slot, false));
    CHECK(scene.Refused(Why::SlotDisabled));
    scene.filter.includeDisabledSlots = true;
    CHECK(scene.Find() && scene.Is({slot}));
    scene.filter.includeDisabledSlots = false;
    REQUIRE(objects.SetSlotEnabled(slot, true));

    // 예약과 점유. 우선순위가 더 높으면 예약만 한 자리는 찾는다.
    const SmartObjectClaimHandle claim = scene.Claim(slot, Priority::Normal);
    CHECK(scene.Refused(Why::SlotClaimed));
    scene.filter.claimPriority = Priority::High;
    CHECK(scene.Find() && scene.Is({slot}));
    REQUIRE(scene.Occupy(claim));
    CHECK(scene.Refused(Why::SlotClaimed));
    scene.filter.includeClaimedSlots = true;
    CHECK(scene.Find() && scene.Is({slot}));
}

// 자리마다 다른 행동과 활동 태그로 거른다.
TEST(SmartObjectSearch_SlotsDifferByDefinition) {
    SearchScene scene(3);
    REQUIRE(scene.Ready());
    const ObjectHandle middle = scene.definitions.Definition()->slots[1];
    REQUIRE(scene.definitions.Add(middle, &SmartObjectSlotDefinition::behaviors,
                                  scene.definitions.Sub<TestOtherBehavior>()));
    REQUIRE(scene.Open());
    const SmartObjectHandle object = scene.Put();
    REQUIRE(scene.filter.behaviorClasses.TryPushBack(
        ClassRef<SmartObjectBehaviorDefinition>(TypeIdOf<TestOtherBehavior>())));
    CHECK(scene.Find() && scene.Is({SlotAt(object, 1)}));
#if !ROCKS_BUILD_RELEASE
    REQUIRE(scene.rejected.Size() == 2);
    CHECK(scene.rejected[0].slot == SlotAt(object, 0) &&
          scene.rejected[1].slot == SlotAt(object, 2));
    CHECK(scene.rejected[0].reason == Why::SlotDefinition);
#endif
}

// 순서는 만든 순서다. 저장소 자리를 다시 써도 그렇다.
TEST(SmartObjectSearch_OrderIsCreationOrder) {
    SearchScene scene(2);
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectHandle first = scene.Put(Vec3d(500.0, 0.0, 0.0));
    const SmartObjectHandle second = scene.Put(Vec3d(-500.0, 0.0, 0.0));
    const SmartObjectHandle third = scene.Put();
    CHECK(scene.Find() && scene.Is({SlotAt(first, 0), SlotAt(first, 1), SlotAt(second, 0),
                                    SlotAt(second, 1), SlotAt(third, 0), SlotAt(third, 1)}));
    REQUIRE(objects.Destroy(first));
    const SmartObjectHandle last = scene.Put(Vec3d(500.0, 0.0, 0.0));
    CHECK(last.index == first.index);
    CHECK(scene.Find() && scene.Is({SlotAt(second, 0), SlotAt(second, 1), SlotAt(third, 0),
                                    SlotAt(third, 1), SlotAt(last, 0), SlotAt(last, 1)}));

    // 첫 결과만 찾는다. 앞 자리가 안 되면 다음 자리다.
    REQUIRE(scene.Claim(SlotAt(second, 0)).IsSet());
    auto one = objects.FindSmartObject(Cube(Around), scene.filter, {});
    REQUIRE(one);
    CHECK(one.Value() == SlotAt(second, 1));
    one = objects.FindSmartObject(Box<double>{Vec3d(5000.0, 0.0, 0.0), Vec3d(5001.0, 1.0, 1.0)},
                                  scene.filter, {});
    REQUIRE(one);
    CHECK(!one.Value().IsSet());
}

// 원점이 상자 안이어야 한다. 경계 위는 밖이고, 자리만 상자에 걸친 객체도 밖이다.
TEST(SmartObjectSearch_BoxHoldsTheOrigin) {
    SearchScene scene(4);
    REQUIRE(scene.Open());
    const SmartObjectHandle object = scene.Put();
    const Vec3d axes[] = {Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), Vec3d(0.0, 0.0, 1.0)};
    constexpr double Side = 10.0;
    for (const Vec3d& axis : axes) {
        for (const double direction : {-1.0, 1.0}) {
            const Vec3d edge = axis * (Side * direction);
            const Box<double> touching{Vec3d(-Side, -Side, -Side) + edge,
                                       Vec3d(Side, Side, Side) + edge};
            CHECK(scene.Find(touching) && scene.found.IsEmpty());
            const Vec3d inside = edge * 0.99;
            const Box<double> holding{Vec3d(-Side, -Side, -Side) + inside,
                                      Vec3d(Side, Side, Side) + inside};
            CHECK(scene.Find(holding) && scene.found.Size() == 4);
        }
    }

    const Box<double> farSlot{Vec3d(250.0, -50.0, -50.0), Vec3d(350.0, 50.0, 50.0)};
    CHECK(scene.Find(farSlot) && scene.found.IsEmpty());

    // 뒤집힌 상자와 유한하지 않은 상자다. out은 빈다.
    REQUIRE(scene.Find() && !scene.found.IsEmpty());
    const double huge = platform::PlatformMath::Infinity<double>();
    const Box<double> broken[] = {{Vec3d(1.0, 0.0, 0.0), Vec3d(-1.0, 1.0, 1.0)},
                                  {Vec3d{}, Vec3d(huge, 1.0, 1.0)}};
    for (const Box<double>& box : broken) {
        CHECK(scene.Objects().FindSmartObjects(box, scene.filter, {}, scene.found).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(scene.found.IsEmpty());
    }

    REQUIRE(scene.Objects().SetTransform(object, At(Vec3d(300.0, 0.0, 0.0))));
    CHECK(scene.Find(farSlot) && scene.found.Size() == 4);
    CHECK(scene.Find(Cube(Side)) && scene.found.IsEmpty());
}

// 결과의 자리 위치는 객체의 위치·방향·크기를 따른다.
TEST(SmartObjectSearch_SlotTransformFollowsTheObject) {
    SearchScene scene(2);
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectHandle object = scene.Put();
    const Quatd turned = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
    REQUIRE(objects.SetTransform(object,
                                 Transform(turned, Vec3d(10.0, 0.0, 0.0), Vec3d(2.0, 1.0, 1.0))));
    const auto slot = objects.SlotTransform(SlotAt(object, 1));
    REQUIRE(slot);
    const Vec3d expected(10.0, 2.0 * WorldScene::SlotSpacing, 0.0);
    CHECK((slot.Value().translation - expected).Length() < 1.0e-9);
    const Vec3d ahead = slot.Value().TransformPoint(Vec3d(1.0, 0.0, 0.0)) - expected;
    CHECK((ahead - Vec3d(0.0, 2.0, 0.0)).Length() < 1.0e-9);
    const double huge = platform::PlatformMath::Infinity<double>();
    CHECK(objects.SetTransform(object, At(Vec3d(huge, 0.0, 0.0))).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(objects.ObjectTransform(object).Value().translation == Vec3d(10.0, 0.0, 0.0));
}

// 움직인 컴포넌트는 프레임을 기다리지 않고 새 위치로 찾는다.
TEST(SmartObjectSearch_MovedSeatIsFoundAtOnce) {
    SearchScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    ObjectHandle seat;
    REQUIRE(!scene.Seat(Vec3d{}, seat).IsNull());
    const SmartObjectHandle object = scene.ObjectOf(seat);
    const Vec3d places[] = {Vec3d(100.0, 0.0, 0.0), Vec3d(5000.0, 0.0, 0.0)};
    REQUIRE(scene.On(seat, [&](SmartObjectComponent& value) noexcept {
        return value.SetRelativeLocation(places[0]).IsOk() &&
               value.SetRelativeLocation(places[1]).IsOk();
    }));
    const auto placed = objects.ObjectTransform(object);
    CHECK(placed && placed.Value().translation == places[1]);
    CHECK(scene.Find() && scene.found.IsEmpty());
    const Box<double> there{places[1] - Vec3d(1.0, 1.0, 1.0), places[1] + Vec3d(1.0, 1.0, 1.0)};
    CHECK(scene.Find(there) && scene.Is({SlotAt(object, 0)}));

    // 프레임이 지나도 같다.
    REQUIRE(scene.On(seat, [&](SmartObjectComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d{}).IsOk();
    }));
    REQUIRE(scene.Frame());
    CHECK(scene.Find() && scene.Is({SlotAt(object, 0)}));
}

// 색인을 옮기지 못한 객체는 다음에 다시 옮긴다. 실패가 이어져도 한 번만 알린다. 색인의 처음 뿌리
// 밖으로 옮겨야 할당한다.
TEST(SmartObjectSearch_FailedMoveIsTriedAgain) {
    ConditionLogs logs;
    SearchScene scene;
    REQUIRE(scene.Open());
    ObjectHandle seat;
    REQUIRE(!scene.Seat(Vec3d{}, seat).IsNull());
    const Vec3d place(100000.0, 0.0, 0.0);
    REQUIRE(scene.On(seat, [&](SmartObjectComponent& value) noexcept {
        return value.SetRelativeLocation(place).IsOk();
    }));
    const Box<double> there{place - Vec3d(1.0, 1.0, 1.0), place + Vec3d(1.0, 1.0, 1.0)};
    scene.Memory().FailFrom(1);
    for (uint32 index = 0; index < 3; ++index) {
        (void)scene.Find(there);
    }

    scene.Memory().FailFrom(0);
    CHECK(logs.Count(LogLevel::Error, "can't be found until its move succeeds") == 1);
    CHECK(scene.Find(there) && scene.Is({SlotAt(scene.ObjectOf(seat), 0)}));
}

// 정의를 나눠 쓰는 객체가 많아도 정의는 한 번 거른다. 거르기의 할당 수가 그것을 보인다.
TEST(SmartObjectSearch_DefinitionIsCheckedOnce) {
    SearchScene scene;
    REQUIRE(scene.Open() && scene.Shape());
    REQUIRE(scene.definitions.Require(scene.filter.activityRequirements, "Sit"));
    scene.filter.rejections = nullptr;
    const auto attempts = [&]() noexcept {
        scene.Memory().FailFrom(0);
        const bool searched = scene.Find();
        return searched && scene.found.IsEmpty() ? scene.Memory().attempts : 0u;
    };
    REQUIRE(scene.Put().IsSet());
    const uint64 one = attempts();
    for (uint32 index = 1; index < SharedDefinitionObjects; ++index) {
        REQUIRE(scene.Put().IsSet());
    }

    // 후보 목록이 자라는 것뿐이다. 객체마다 거르면 객체 수만큼 는다.
    const uint64 many = attempts();
    CHECK(one != 0 && many < one + SharedDefinitionObjects / 2);
}

TEST(SmartObjectSearch_ActorsAndSlots) {
    SearchScene scene(2);
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    ObjectHandle seats[2];
    ObjectHandle actors[4];
    actors[0] = scene.Seat(Vec3d{}, seats[0]);
    actors[1] = scene.Seat(Vec3d{}, seats[1]);
    const SmartObjectHandle alone = scene.Put();
    auto plain = scene.world->SpawnActor<Actor>();
    REQUIRE(!actors[0].IsNull() && !actors[1].IsNull() && plain);

    // 같은 Actor가 두 번 와도 결과는 한 번이고, 없는 Actor는 건너뛴다. 순서는 만든 순서다.
    const ObjectHandle first = actors[0];
    actors[0] = actors[1];
    actors[1] = first;
    actors[2] = first;
    actors[3] = plain.Value();
    const auto find = [&](Span<const ObjectHandle> from) noexcept {
        return objects.FindSmartObjectsInActors(from, scene.filter, {}, scene.found).IsOk();
    };
    const SmartObjectHandle ordered[] = {scene.ObjectOf(seats[0]), scene.ObjectOf(seats[1])};
    CHECK(find(actors));
    CHECK(scene.Is({SlotAt(ordered[0], 0), SlotAt(ordered[0], 1), SlotAt(ordered[1], 0),
                    SlotAt(ordered[1], 1)}));
    const ObjectHandle missing[] = {ObjectHandle{}};
    CHECK(find(missing) && scene.found.IsEmpty());

    REQUIRE(scene.Claim(SlotAt(alone, 0)).IsSet());
    CHECK(objects.FindSlots(alone, scene.filter, {}, scene.found) && scene.Is({SlotAt(alone, 1)}));
    REQUIRE(objects.Destroy(alone));
    CHECK(objects.FindSlots(alone, scene.filter, {}, scene.found).Error() ==
          ErrorCode::StaleHandle);
    CHECK(scene.found.IsEmpty());
}

// 어느 할당이 실패해도 오류이고 out은 빈다.
TEST(SmartObjectSearch_AllocationFailureGivesNothing) {
    SearchScene scene(3);
    REQUIRE(scene.Open());
    REQUIRE(scene.definitions.AddTag(scene.filter.userTags, "Guard"));
    REQUIRE(scene.Put().IsSet() && scene.Put().IsSet());
    REQUIRE(scene.Find());
    const usize expected = scene.found.Size();
    constexpr uint64 MaxAttempts = 100;
    bool searched = false;
    for (uint64 attempt = 1; !searched && attempt < MaxAttempts; ++attempt) {
        const int64 before = scene.Memory().live;
        scene.Memory().FailFrom(attempt);
        const auto result =
            scene.Objects().FindSmartObjects(Cube(Around), scene.filter, {}, scene.found);
        scene.Memory().FailFrom(0);
        searched = result.IsOk();
        CHECK(searched || (result.Error() == ErrorCode::OutOfMemory && scene.found.IsEmpty()));
        CHECK(scene.Memory().live == before);
    }

    CHECK(searched && scene.found.Size() == expected);
}

} // namespace smart_object_search_tests_file

} // namespace rocks::test
