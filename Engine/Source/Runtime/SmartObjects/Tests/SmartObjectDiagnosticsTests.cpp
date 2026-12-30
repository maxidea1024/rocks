#include "SmartObjectWorldTestSupport.h"

#include <SmartObjects/SmartObjectsTags.h>

// 편집기와 디버거가 읽는 함수의 시험이다(Docs/Design/GameplayDebugger 4.4절).
namespace rocks::test {

namespace smart_object_diagnostics_tests_file {

namespace {

using namespace smart_object_test;

} // namespace

// 없앤 객체의 저장 자리를 다시 써도 등록한 순서다.
TEST(SmartObjectDiagnostics_ListsObjectsInOrder) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectHandle first = scene.Put();
    const SmartObjectHandle second = scene.Put();
    REQUIRE(second.IsSet() && objects.Destroy(first));
    const SmartObjectHandle third = scene.Put();
    REQUIRE(third.IsSet());

    // out에 든 것은 남긴다.
    Array<SmartObjectHandle> listed(scene.allocator);
    REQUIRE(listed.TryPushBack(first) && objects.AppendObjects(listed));
    REQUIRE(listed.Size() == 3);
    CHECK(listed[0] == first && listed[1] == second && listed[2] == third);
}

TEST(SmartObjectDiagnostics_DisabledReasons) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectHandle object = scene.Put();
    const SmartObjectHandle other = scene.Put();
    const tags::Tag why = scene.Tag("Why.A");
    Array<tags::Tag> reasons(scene.allocator);
    CHECK(objects.AppendDisabledReasons(object, reasons) && reasons.IsEmpty());

    // 게임 규칙의 까닭은 나중에 꺼도 먼저 온다.
    REQUIRE(objects.SetEnabledForReason(object, why, false) && objects.SetEnabled(object, false));
    REQUIRE(objects.AppendDisabledReasons(object, reasons) && reasons.Size() == 2);
    CHECK(reasons[0] == scene.Tag("SmartObject.EnabledReason.Gameplay") && reasons[1] == why);
    // 다른 객체를 끈 까닭은 들지 않는다.
    reasons.Clear();
    CHECK(objects.AppendDisabledReasons(other, reasons) && reasons.IsEmpty());

    REQUIRE(objects.Destroy(object));
    CHECK(objects.AppendDisabledReasons(object, reasons).Error() == ErrorCode::StaleHandle);
    CHECK(objects.ReadTags(object, [](const tags::TagIdSet&) noexcept {}).Error() ==
          ErrorCode::StaleHandle);
}

TEST(SmartObjectDiagnostics_ReadsObjectTags) {
    WorldScene scene;
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectHandle object = scene.Put();
    REQUIRE(objects.AddTag(object, scene.Tag("Guard")) &&
            objects.AddSlotTag(SlotAt(object, 0), scene.Tag("Player")));
    bool only = false;
    REQUIRE(objects.ReadTags(object, [&](const tags::TagIdSet& set) noexcept {
        only = set.Count() == 1 && set.HasExact(set.Dictionary().Find("Guard")) &&
               objects.IsBeingRead();
    }));
    CHECK(only && !objects.IsBeingRead());
}

TEST(SmartObjectDiagnostics_CountsComponents) {
    WorldScene scene;
    ObjectHandle seats[2];
    REQUIRE(scene.Ready() && !scene.Seat(Vec3d{}, seats[0]).IsNull());
    // 시작을 기다린다.
    CHECK(scene.Objects().RegisteredComponentCount() == 0);
    REQUIRE(scene.Open() && !scene.Seat(Vec3d{}, seats[1]).IsNull() && scene.Put().IsSet());
    CHECK(scene.Objects().RegisteredComponentCount() == 2);
    CHECK(scene.Objects().ObjectCount() == 3 && scene.Objects().CollectionEntryCount() == 0);
}

} // namespace smart_object_diagnostics_tests_file
} // namespace rocks::test
