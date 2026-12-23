#include "SmartObjectEntranceTestSupport.h"

#include <Base/InitializerList.h>

#include <Platform/PlatformMath.h>

// 자리의 입구를 모으고 고르는 규칙이다(Docs/Design/SmartObject 5.3–5.5절). 막힘은
// SmartObjectEntranceCheckTests, 준비와 filter는 SmartObjectEntranceFilterTests가 본다.
namespace rocks::test {

namespace smart_object_entrance_tests_file {

namespace {

using namespace smart_object_test;
using Priority = SmartObjectEntrancePriority;
using Type = SmartObjectLocationType;

constexpr uint32 SlotItself = SmartObjectEntranceHandle::SlotItself;
constexpr double Tolerance = 1.0e-6;

bool IsAt(const Vec3d& location, const Vec3d& expected) noexcept {
    return (location - expected).IsNearlyZero(Tolerance);
}

// 360°를 넘나드는 표기의 차이는 보지 않는다.
bool IsFacing(const Rotator<double>& rotation, const Rotator<double>& expected) noexcept {
    const Quatd a = rotation.ToQuaternion();
    const Quatd b = expected.ToQuaternion();
    return (a.GetAxisX() - b.GetAxisX()).IsNearlyZero(Tolerance) &&
           (a.GetAxisZ() - b.GetAxisZ()).IsNearlyZero(Tolerance);
}

SmartObjectEntranceRequest Nearest(const Vec3d& location) noexcept {
    SmartObjectEntranceRequest request = Unchecked();
    request.selection = SmartObjectEntranceSelection::NearestToSearchLocation;
    request.searchLocation = location;
    return request;
}

} // namespace

TEST(SmartObjectEntrance_FlagsPickTheLocationType) {
    EntranceScene scene;
    REQUIRE(scene.scene.Ready());
    // 번호의 0번 bit가 들어가는 입구이고 1번 bit가 나오는 입구다.
    for (uint32 bits = 0; bits < 4; ++bits) {
        SmartObjectSlotEntrance& entrance = scene.Entrance(Vec3d(100.0, 100.0 * bits, 0.0));
        entrance.isEntry = (bits & 1) != 0;
        entrance.isExit = (bits & 2) != 0;
    }

    REQUIRE(scene.Open());
    CHECK(Lists(scene.Query(Unchecked(Type::Entry)), {1, 3}));
    CHECK(Lists(scene.Query(Unchecked(Type::Exit)), {2, 3}));
    CHECK(scene.Found(Unchecked(Type::Entry)) == 1);
    CHECK(scene.Found(Unchecked(Type::Exit)) == 2);
}

TEST(SmartObjectEntrance_SlotLocationIsTheFallback) {
    EntranceScene scene(2);
    REQUIRE(scene.scene.Ready());
    scene.Entrance(Vec3d(100.0, 0.0, 0.0)).isExit = false;
    REQUIRE(scene.Open());
    SmartObjectEntranceRequest request = Unchecked(Type::Exit);
    CHECK(scene.Found(request) == EntranceScene::NoEntrance);
    CHECK(scene.Query(request).IsEmpty());
    request.useSlotLocationAsFallback = true;
    CHECK(scene.Found(request) == SlotItself);
    // 맞는 입구가 있으면 자리는 후보가 아니다.
    request.locationType = Type::Entry;
    CHECK(scene.Found(request) == 0);
    // 입구가 하나도 없는 자리다.
    const auto second = scene.Find(request, 1);
    REQUIRE(second.IsOk());
    CHECK(second.Value().entrance.IsSlotItself() && second.Value().tags.tags.IsEmpty());
    CHECK(IsAt(second.Value().location.location, Vec3d(WorldScene::SlotSpacing, 0.0, 0.0)));
}

TEST(SmartObjectEntrance_PriorityComesBeforeDistance) {
    EntranceScene scene;
    REQUIRE(scene.scene.Ready());
    scene.Entrance(Vec3d(300.0, 0.0, 0.0));
    scene.Entrance(Vec3d(100.0, 0.0, 0.0));
    scene.Entrance(Vec3d(400.0, 0.0, 0.0)).priority = Priority::High;
    // 1번과 거리가 같다.
    scene.Entrance(Vec3d(-100.0, 0.0, 0.0));
    scene.Entrance(Vec3d(0.0, 0.0, 0.0)).priority = Priority::Lowest;
    REQUIRE(scene.Open());
    CHECK(Lists(scene.Query(Unchecked()), {2, 0, 1, 3, 4}));
    CHECK(Lists(scene.Query(Nearest(Vec3d{})), {2, 1, 3, 0, 4}));
    CHECK(Lists(scene.Query(Nearest(Vec3d(-1000.0, 0.0, 0.0))), {2, 3, 1, 0, 4}));
    CHECK(scene.Found(Nearest(Vec3d{})) == 2);
}

TEST(SmartObjectEntrance_SearchLocationMustBeFinite) {
    EntranceScene scene;
    REQUIRE(scene.scene.Ready());
    scene.Entrance(Vec3d(100.0, 0.0, 0.0));
    REQUIRE(scene.Open());
    SmartObjectEntranceRequest request =
        Nearest(Vec3d(platform::PlatformMath::QuietNaN<double>(), 0.0, 0.0));
    CHECK(scene.Find(request).Error() == ErrorCode::InvalidArgument);
    // 거리를 재지 않으면 보지 않는 값이다.
    request.selection = SmartObjectEntranceSelection::First;
    CHECK(scene.Found(request) == 0);
}

TEST(SmartObjectEntrance_ResultCarriesTheEntrance) {
    EntranceScene scene;
    REQUIRE(scene.scene.Ready());
    SmartObjectSlotEntrance& entrance = scene.Entrance(Vec3d(100.0, 20.0, 5.0));
    entrance.rotation = Rotator<double>(10.0, 30.0, 0.0);
    REQUIRE(scene.scene.definitions.AddTag(entrance.tags, "Sit.Bench"));
    REQUIRE(scene.Open());
    const auto entry = scene.Find(Unchecked(Type::Entry));
    REQUIRE(entry.IsOk());
    CHECK(IsAt(entry.Value().location.location, Vec3d(100.0, 20.0, 5.0)));
    CHECK(entry.Value().location.polyRef == InvalidNavPolyRef);
    CHECK(IsFacing(entry.Value().rotation, Rotator<double>(10.0, 30.0, 0.0)));
    REQUIRE(entry.Value().tags.tags.Size() == 1);
    CHECK(entry.Value().tags.tags[0] == scene.scene.Tag("Sit.Bench"));
    // 나올 때는 yaw만 반대다.
    const auto exit = scene.Find(Unchecked(Type::Exit));
    REQUIRE(exit.IsOk());
    CHECK(IsAt(exit.Value().location.location, Vec3d(100.0, 20.0, 5.0)));
    CHECK(IsFacing(exit.Value().rotation, Rotator<double>(10.0, 210.0, 0.0)));
}

// 자리의 방향, 객체의 방향과 크기가 차례로 걸린다. 기대 값은 손으로 셈한 것이다.
TEST(SmartObjectEntrance_FollowsTheObjectTransform) {
    EntranceScene scene;
    REQUIRE(scene.scene.Ready());
    DefinitionScene& definitions = scene.scene.definitions;
    SmartObjectSlotDefinition* const slot =
        definitions.Get<SmartObjectSlotDefinition>(definitions.Definition()->slots[0]);
    REQUIRE(slot != nullptr);
    slot->offset = Vec3d(50.0, 0.0, 0.0);
    slot->rotation = Rotator<double>(0.0, 90.0, 0.0);
    scene.Entrance(Vec3d(100.0, 0.0, 0.0));
    REQUIRE(scene.Open());

    // 자리의 앞은 객체의 오른쪽(+Y)이다. 객체가 90° 돌았으므로 월드의 −X가 된다.
    const Transform scaled(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d(10.0, 20.0, 30.0),
                           Vec3d(2.0, 2.0, 2.0));
    Array<SmartObjectEntranceResult> found = scene.Query(Unchecked(), scaled);
    REQUIRE(found.Size() == 1);
    CHECK(IsAt(found[0].location.location, Vec3d(10.0 - 200.0, 20.0 + 100.0, 30.0)));
    CHECK(IsFacing(found[0].rotation, Rotator<double>(0.0, 180.0, 0.0)));

    // 앞이 30° 들렸다. 자리는 그 축을 따라 50, 입구는 옆(+Y)으로 100이다.
    const Transform tilted(Rotator<double>(30.0, 0.0, 0.0).ToQuaternion(), Vec3d{},
                           Vec3d(1.0, 1.0, 1.0));
    constexpr double Cos30 = 0.86602540378443865;
    constexpr double Sin30 = 0.5;
    found = scene.Query(Unchecked(), tilted);
    REQUIRE(found.Size() == 1);
    CHECK(IsAt(found[0].location.location, Vec3d(50.0 * Cos30, 100.0, 50.0 * Sin30)));
    const Quatd leaning = found[0].rotation.ToQuaternion();
    CHECK((leaning.GetAxisX() - Vec3d(0.0, 1.0, 0.0)).IsNearlyZero(Tolerance));
    CHECK((leaning.GetAxisZ() - Vec3d(-Sin30, 0.0, Cos30)).IsNearlyZero(Tolerance));

    // 세우면 방향만 남는다.
    SmartObjectEntranceRequest upright = Unchecked();
    upright.keepUpright = true;
    found = scene.Query(upright, tilted);
    REQUIRE(found.Size() == 1);
    CHECK(IsAt(found[0].location.location, Vec3d(50.0 * Cos30, 100.0, 50.0 * Sin30)));
    CHECK(found[0].rotation.pitch == 0.0 && found[0].rotation.roll == 0.0);
    CHECK(IsFacing(found[0].rotation, Rotator<double>(0.0, 90.0, 0.0)));
}

TEST(SmartObjectEntrance_UpdateChecksOnlyTheGivenOne) {
    EntranceScene scene;
    REQUIRE(scene.scene.Ready());
    scene.Entrance(Vec3d(200.0, 0.0, 0.0)).isExit = false;
    scene.Entrance(Vec3d(-200.0, 0.0, 0.0));
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.scene.Objects();
    const SmartObjectEntranceRequest request = CheckingEntrance();
    const auto first = scene.Find(request);
    REQUIRE(first.IsOk());
    SmartObjectEntranceHandle handle = first.Value().entrance;
    CHECK(handle.IsSet() && handle.entrance == 0);
    auto again = objects.UpdateEntrance(handle, request);
    REQUIRE(again.IsOk());
    CHECK(again.Value().entrance == handle);
    // 나오는 입구가 아니다.
    SmartObjectEntranceRequest leaving = request;
    leaving.locationType = Type::Exit;
    CHECK(objects.UpdateEntrance(handle, leaving).Error() == ErrorCode::NotFound);
    leaving.useSlotLocationAsFallback = true;
    again = objects.UpdateEntrance(handle, leaving);
    REQUIRE(again.IsOk());
    CHECK(again.Value().entrance.IsSlotItself());

    // 막히면 비어 있는 다른 입구로 바꾸지 않는다.
    REQUIRE(!scene.Block(Vec3d(200.0, 0.0, 100.0), Vec3d(20.0, 20.0, 50.0)).IsNull());
    REQUIRE(scene.Settle());
    CHECK(objects.UpdateEntrance(handle, request).Error() == ErrorCode::NotFound);
    CHECK(scene.Found(request) == 1);

    // 자리 자신은 입구가 있어도 자리만 본다.
    handle.entrance = SlotItself;
    again = objects.UpdateEntrance(handle, request);
    REQUIRE(again.IsOk());
    CHECK(again.Value().entrance.IsSlotItself());
    CHECK(IsAt(again.Value().location.location, Vec3d{}));

    handle.entrance = 2;
    CHECK(objects.UpdateEntrance(handle, request).Error() == ErrorCode::InvalidArgument);
    CHECK(objects.UpdateEntrance({}, request).Error() == ErrorCode::StaleHandle);
    handle.entrance = 0;
    REQUIRE(objects.Destroy(scene.object));
    CHECK(objects.UpdateEntrance(handle, request).Error() == ErrorCode::StaleHandle);
    CHECK(scene.Find(request).Error() == ErrorCode::StaleHandle);
}

// 놓지 않은 정의다. 막힌 입구도 나온다.
TEST(SmartObjectEntrance_QueryListsEverySlot) {
    EntranceScene scene(2);
    REQUIRE(scene.scene.Ready());
    scene.Entrance(Vec3d(0.0, 100.0, 0.0), 0);
    scene.Entrance(Vec3d(0.0, 100.0, 0.0), 1);
    scene.Entrance(Vec3d(0.0, -100.0, 0.0), 1).priority = Priority::Highest;
    REQUIRE(scene.Open());
    const ObjectHandle wall = scene.Block(Vec3d(0.0, 100.0, 100.0), Vec3d(20.0, 20.0, 50.0));
    REQUIRE(!wall.IsNull() && scene.Settle());
    SmartObjectEntranceRequest request = CheckingEntrance();
    Array<SmartObjectEntranceResult> found = scene.Query(request);
    REQUIRE(Lists(found, {0, 1, 0}));
    CHECK(found[0].entrance.slot.slot == 0 && !found[0].valid);
    CHECK(found[1].entrance.slot.slot == 1 && found[1].valid);
    CHECK(found[2].entrance.slot.slot == 1 && found[2].valid);
    CHECK(!found[0].entrance.IsSet() && !found[1].entrance.IsSet());
    // 이미 놓은 객체를 검사할 때는 그 Actor를 뺀다.
    request.ignoredActor = wall;
    found = scene.Query(request);
    REQUIRE(found.Size() == 3);
    CHECK(found[0].valid);

    // 실패하면 앞의 결과를 남기지 않는다.
    Transform broken = At(Vec3d{});
    broken.translation.x = platform::PlatformMath::Infinity<double>();
    CHECK(SmartObjectSubsystem::QueryEntrances(*scene.scene.world, *scene.scene.Shape(), broken,
                                               request, found)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(found.IsEmpty());
}

TEST(SmartObjectEntrance_AllocationFailures) {
    EntranceScene scene;
    REQUIRE(scene.scene.Ready());
    constexpr usize EntranceCount = 3;
    for (usize index = 0; index < EntranceCount; ++index) {
        SmartObjectSlotEntrance& entrance = scene.Entrance(Vec3d(100.0 * index, 0.0, 0.0));
        REQUIRE(scene.scene.definitions.AddTag(entrance.tags, "Sit"));
    }

    REQUIRE(scene.Open());
    ConditionAllocator& memory = scene.scene.Memory();
    constexpr uint64 AttemptLimit = 64;
    for (const bool all : {false, true}) {
        bool finished = false;
        uint64 failures = 0;
        for (uint64 attempt = 1; attempt < AttemptLimit && !finished; ++attempt) {
            const int64 before = memory.live;
            ErrorCode error = ErrorCode::None;
            {
                Array<SmartObjectEntranceResult> results(memory);
                memory.FailOnlyAt(attempt);
                if (all) {
                    const auto listed = SmartObjectSubsystem::QueryEntrances(
                        *scene.scene.world, *scene.scene.Shape(), At(Vec3d{}), Unchecked(),
                        results);
                    error = listed ? ErrorCode::None : listed.Error();
                    CHECK(results.Size() == (listed ? EntranceCount : 0));
                } else {
                    const auto found = scene.Find(Unchecked());
                    error = found ? ErrorCode::None : found.Error();
                }

                memory.FailFrom(0);
            }

            CHECK(error == ErrorCode::None || error == ErrorCode::OutOfMemory);
            CHECK(memory.live == before);
            finished = error == ErrorCode::None;
            failures += finished ? 0u : 1u;
        }

        // filter의 값, 후보 목록, 태그다. 모두 찾으면 결과 목록과 입구마다의 태그가 더 있다.
        CHECK(finished);
        CHECK(failures >= (all ? 6u : 3u));
    }
}

} // namespace smart_object_entrance_tests_file

} // namespace rocks::test
