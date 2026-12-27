#include "SmartObjectTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Platform/PlatformMath.h>
#include <SmartObjects/SmartObjectSlotEntrance.generated.h>
#include <SmartObjects/SmartObjectSlotEntrance.h>
#include <SmartObjects/SmartObjectSlotLink.generated.h>
#include <SmartObjects/SmartObjectSlotLink.h>
#include <SmartObjects/SmartObjectSlotUserCollision.generated.h>
#include <SmartObjects/SmartObjectSlotUserCollision.h>

// 정의의 실행 사본이다(Docs/Design/SmartObject 3.3–3.5절).
namespace rocks::test {

namespace smart_object_template_tests_file {

namespace {

using namespace smart_object_test;

constexpr int32 DefaultMarker = 1;
constexpr int32 SlotMarker = 2;

// 기본 행동 하나와 자리 하나가 있는 정의다. 자리를 돌려준다.
ObjectHandle MakeOneSlot(DefinitionScene& scene) noexcept {
    const bool added = scene.Add(scene.definition, &SmartObjectDefinition::defaultBehaviors,
                                 scene.Behavior<TestSlotBehavior>(DefaultMarker));
    return added ? scene.Slot(1) : ObjectHandle{};
}

} // namespace

TEST(SmartObjectTemplate_CopiesSlots) {
    ConditionLogs logs;
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    const ObjectHandle first = MakeOneSlot(scene);
    const ObjectHandle second = scene.Slot(2);
    SmartObjectSlotDefinition* const slot = scene.Get<SmartObjectSlotDefinition>(second);
    REQUIRE(!first.IsNull() && slot != nullptr);
    slot->offset = Vec3d{100.0, 0.0, 0.0};
    slot->rotation = Rotator<double>(0.0, 90.0, 0.0);
    slot->enabled = false;
    REQUIRE(scene.AddTag(slot->runtimeTags, "Sleep"));
    REQUIRE(slot->definitionData.TryPushBack(InstancedStruct<>()).IsOk());
    REQUIRE(scene.AddData(slot->definitionData, 5));
    REQUIRE(scene.AddData(scene.Definition()->definitionData, 9));
    auto made = scene.Build();
    REQUIRE(made.IsOk());
    const SmartObjectTemplate& output = *made.Value();
    CHECK(!output.Name().IsEmpty());
    REQUIRE(output.Slots().Size() == 2);
    CHECK(output.Slots()[0].enabled && !output.Slots()[1].enabled);
    CHECK(output.FindSlot(Guid(DefinitionScene::DefinitionId, 2)) == 1);
    CHECK(output.FindSlot(Guid{}) == IndexNone);
    const SmartObjectTemplate::Slot& copied = output.Slots()[1];
    // 자리의 앞(+X)이 객체의 오른쪽(+Y)을 본다.
    const Vec3d ahead = copied.local.TransformPoint(Vec3d{10.0, 0.0, 0.0});
    CHECK((ahead - Vec3d{100.0, 10.0, 0.0}).Length() < 1.0e-6);
    CHECK(copied.runtimeTags.HasExact(scene.tags.dictionary.Find("Sleep")));
    // 빈 칸은 옮기지 않는다.
    REQUIRE(copied.definitionData.Size() == 1 && output.DefinitionData().Size() == 1);
    REQUIRE(copied.definitionData[0].Get<TestSlotData>() != nullptr);
    CHECK(copied.definitionData[0].Get<TestSlotData>()->price == 5);
    // 저장하지 않는 값도 실행 사본에는 그대로 간다.
    CHECK(copied.definitionData[0].Get<TestSlotData>()->handle.IsSet());
    REQUIRE(output.DefinitionData()[0].Get<TestSlotData>() != nullptr);
    CHECK(output.DefinitionData()[0].Get<TestSlotData>()->price == 9);
    // 조건이 없으면 template도 layout도 없다.
    CHECK(output.Preconditions().Get() == nullptr && output.ConditionLayout().Get() == nullptr);
    CHECK(copied.selectionConditions.Get() == nullptr);
    // 상자는 원점과 자리마다의 40·40·90 상자를 담는다.
    CHECK(output.LocalBounds().min == Vec3d(-40.0, -40.0, -90.0));
    CHECK(output.LocalBounds().max == Vec3d(140.0, 40.0, 90.0));
    CHECK(logs.Total() == 0);
}

#if ROCKS_WITH_EDITOR_DATA
// 그릴 수 없는 크기는 알리고 기본값으로 그린다. 정의의 잘못은 아니다.
TEST(SmartObjectTemplate_CopiesTheEditorMark) {
    ConditionLogs logs;
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    REQUIRE(!MakeOneSlot(scene).IsNull());
    constexpr float DrawnSize = 25.0f;
    const float sizes[] = {DrawnSize, 0.0f, -1.0f, platform::PlatformMath::Infinity<float>(),
                           platform::PlatformMath::QuietNaN<float>()};
    constexpr usize SizeCount = sizeof(sizes) / sizeof(sizes[0]);
    for (usize index = 0; index < SizeCount; ++index) {
        auto* const slot =
            scene.Get<SmartObjectSlotDefinition>(scene.Slot(static_cast<uint64>(index) + 2));
        REQUIRE(slot != nullptr);
        slot->debugColor = Color::Red();
        slot->debugShape = SmartObjectSlotShape::Rectangle;
        slot->debugSize = sizes[index];
    }

    const auto made = scene.Build();
    REQUIRE(made && made.Value()->Slots().Size() == SizeCount + 1);
    const Span<const SmartObjectTemplate::Slot> slots = made.Value()->Slots();
    CHECK(slots[0].mark.color == Color::Yellow() &&
          slots[0].mark.shape == SmartObjectSlotShape::Circle &&
          slots[0].mark.size == SmartObjectSlotDefinition::DefaultDebugSize);
    for (usize index = 1; index < slots.Size(); ++index) {
        CHECK(slots[index].mark.color == Color::Red() &&
              slots[index].mark.shape == SmartObjectSlotShape::Rectangle);
        CHECK(slots[index].mark.size ==
              (index == 1 ? DrawnSize : SmartObjectSlotDefinition::DefaultDebugSize));
    }

    CHECK(logs.Total() == SizeCount - 1);
    CHECK(scene.Issues().IsEmpty());
}
#endif

// 자유 값에 섞인 입구·연결·충돌을 적힌 순서대로 모은다.
TEST(SmartObjectTemplate_ListsEngineSlotData) {
    ConditionLogs logs;
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    const ObjectHandle first = MakeOneSlot(scene);
    const ObjectHandle second = scene.Slot(2);
    REQUIRE(!first.IsNull() && !second.IsNull());
    scene.AddSlotData<SmartObjectSlotEntrance>(first).offset.x = 1.0;
    auto& forward = scene.AddSlotData<SmartObjectSlotLink>(first);
    forward.tag = scene.tags.Tag("Sit");
    forward.linkedSlotId = Guid{DefinitionScene::DefinitionId, 2};
    REQUIRE(scene.AddData(scene.Get<SmartObjectSlotDefinition>(first)->definitionData, 5));
    scene.AddSlotData<SmartObjectSlotEntrance>(first).offset.x = 2.0;
    scene.AddSlotData<SmartObjectSlotUserCollision>(first).capsule.radius = 3.0f;
    // 태그가 없는 연결도 된다.
    scene.AddSlotData<SmartObjectSlotLink>(second).linkedSlotId =
        Guid{DefinitionScene::DefinitionId, 1};
    const auto made = scene.Build();
    REQUIRE(made.IsOk());
    const SmartObjectTemplate::Slot& left = made.Value()->Slots()[0];
    const SmartObjectTemplate::Slot& right = made.Value()->Slots()[1];
    REQUIRE(left.entrances.Size() == 2 && left.links.Size() == 1);
    CHECK(left.entrances[0]->offset.x == 1.0 && left.entrances[1]->offset.x == 2.0);
    CHECK(left.links[0].tag == scene.tags.dictionary.Find("Sit") && left.links[0].slot == 1);
    REQUIRE(left.userCollisions.Size() == 1);
    CHECK(left.userCollisions[0]->capsule.radius == 3.0f);
    // 목록은 사본 안의 값을 가리킨다.
    REQUIRE(left.definitionData.Size() == 5);
    CHECK(left.definitionData[3].Get<SmartObjectSlotEntrance>() == left.entrances[1]);
    CHECK(right.entrances.IsEmpty() && right.userCollisions.IsEmpty());
    REQUIRE(right.links.Size() == 1);
    CHECK(!right.links[0].tag.IsValid() && right.links[0].slot == 0);
    CHECK(logs.Total() == 0);
}

TEST(SmartObjectTemplate_UnknownLinkTagWarns) {
    ConditionLogs logs;
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    const ObjectHandle first = MakeOneSlot(scene);
    REQUIRE(!first.IsNull());
    auto& link = scene.AddSlotData<SmartObjectSlotLink>(first);
    link.tag = tags::Tag{Guid{1, 2}};
    link.linkedSlotId = Guid{DefinitionScene::DefinitionId, 1};
    const auto made = scene.Build();
    REQUIRE(made.IsOk());
    REQUIRE(made.Value()->Slots()[0].links.Size() == 1);
    CHECK(!made.Value()->Slots()[0].links[0].tag.IsValid());
    CHECK(logs.Count(LogLevel::Warning, "uses 1 tags that are not in the tag dictionary") == 1);
    CHECK(logs.Total() == 1);
}

// 뒤집힌 객체에서도 자리가 객체를 따라간다.
TEST(SmartObjectTemplate_SlotTransformFollowsNegativeScale) {
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    SmartObjectSlotDefinition* const slot =
        scene.Get<SmartObjectSlotDefinition>(MakeOneSlot(scene));
    REQUIRE(slot != nullptr);
    slot->offset = Vec3d{50.0, 10.0, 0.0};
    slot->rotation = Rotator<double>(0.0, 30.0, 0.0);
    const auto made = scene.Build();
    REQUIRE(made.IsOk());
    const Transform mirrored(Quatd::Identity(), Vec3d(1000.0, 0.0, 0.0), Vec3d(-1.0, 1.0, 1.0));
    const Transform place = made.Value()->SlotTransform(0, mirrored);
    constexpr double Tolerance = 1.0e-6;
    CHECK((place.translation - Vec3d(950.0, 10.0, 0.0)).IsNearlyZero(Tolerance));
    // 자리의 앞으로 10은 월드에서도 뒤집힌 앞이다.
    const Vec3d ahead = place.TransformPoint(Vec3d(10.0, 0.0, 0.0));
    const Vec3d expected = mirrored.TransformPoint(
        made.Value()->Slots()[0].local.TransformPoint(Vec3d(10.0, 0.0, 0.0)));
    CHECK((ahead - expected).IsNearlyZero(Tolerance));
}

TEST(SmartObjectTemplate_BoundsHoldTheOrigin) {
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    SmartObjectSlotDefinition* const slot =
        scene.Get<SmartObjectSlotDefinition>(MakeOneSlot(scene));
    REQUIRE(slot != nullptr);
    slot->offset = Vec3d{500.0, 500.0, 500.0};
    const auto made = scene.Build();
    REQUIRE(made.IsOk());
    CHECK(made.Value()->LocalBounds().min == Vec3d{});
    CHECK(made.Value()->LocalBounds().max == Vec3d(540.0, 540.0, 590.0));
}

TEST(SmartObjectTemplate_ActivityTagPolicies) {
    constexpr SmartObjectTagMergingPolicy Policies[] = {SmartObjectTagMergingPolicy::Combine,
                                                        SmartObjectTagMergingPolicy::Override};
    for (const SmartObjectTagMergingPolicy policy : Policies) {
        for (uint32 bits = 0; bits < 4; ++bits) {
            const bool objectTag = (bits & 1) != 0;
            const bool slotTag = (bits & 2) != 0;
            DefinitionScene scene;
            REQUIRE(scene.Ready());
            SmartObjectSlotDefinition* const slot =
                scene.Get<SmartObjectSlotDefinition>(MakeOneSlot(scene));
            REQUIRE(slot != nullptr);
            scene.Definition()->activityTagsMergingPolicy = policy;
            REQUIRE(!objectTag || scene.AddTag(scene.Definition()->activityTags, "Sit"));
            REQUIRE(!slotTag || scene.AddTag(slot->activityTags, "Sleep"));
            const auto made = scene.Build();
            REQUIRE(made.IsOk());
            const tags::TagId sit = scene.tags.dictionary.Find("Sit");
            const tags::TagId sleep = scene.tags.dictionary.Find("Sleep");
            const SmartObjectTemplate::Slot& copied = made.Value()->Slots()[0];
            const bool keepsObject = policy == SmartObjectTagMergingPolicy::Combine || !slotTag;
            CHECK(copied.activityTags.HasExact(sit) == (objectTag && keepsObject));
            CHECK(copied.activityTags.HasExact(sleep) == slotTag);
            CHECK(!copied.ownActivityTags.HasExact(sit));
            CHECK(copied.ownActivityTags.HasExact(sleep) == slotTag);
            CHECK(made.Value()->ActivityTags().HasExact(sit) == objectTag);
        }
    }
}

TEST(SmartObjectTemplate_UserTagPolicies) {
    constexpr SmartObjectTagFilteringPolicy Policies[] = {SmartObjectTagFilteringPolicy::NoFilter,
                                                          SmartObjectTagFilteringPolicy::Combine,
                                                          SmartObjectTagFilteringPolicy::Override};
    for (const SmartObjectTagFilteringPolicy policy : Policies) {
        for (uint32 bits = 0; bits < 4; ++bits) {
            const bool objectFilter = (bits & 1) != 0;
            const bool slotFilter = (bits & 2) != 0;
            DefinitionScene scene;
            REQUIRE(scene.Ready());
            SmartObjectSlotDefinition* const slot =
                scene.Get<SmartObjectSlotDefinition>(MakeOneSlot(scene));
            REQUIRE(slot != nullptr);
            scene.Definition()->userTagsFilteringPolicy = policy;
            REQUIRE(!objectFilter || scene.Require(scene.Definition()->userTagFilter, "Player"));
            REQUIRE(!slotFilter || scene.Require(slot->userTagFilter, "Guard"));
            const auto made = scene.Build();
            REQUIRE(made.IsOk());
            for (uint32 user = 0; user < 4; ++user) {
                const bool player = (user & 1) != 0;
                const bool guard = (user & 2) != 0;
                tags::TagIdSet userTags = scene.tags.Set(player ? "Player" : "");
                REQUIRE(!guard || userTags.TryAdd(scene.tags.dictionary.Find("Guard")).IsOk());
                const bool objectMatches = !objectFilter || player;
                const bool slotMatches = !slotFilter || guard;
                bool expected = true;
                if (policy == SmartObjectTagFilteringPolicy::Combine) {
                    expected = objectMatches && slotMatches;
                } else if (policy == SmartObjectTagFilteringPolicy::Override) {
                    expected = slotFilter ? slotMatches : objectMatches;
                }

                CHECK(made.Value()->MatchesUser(0, userTags) == expected);
            }
        }
    }
}

TEST(SmartObjectTemplate_UnknownTagsAreDropped) {
    ConditionLogs logs;
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    SmartObjectSlotDefinition* const slot =
        scene.Get<SmartObjectSlotDefinition>(MakeOneSlot(scene));
    REQUIRE(slot != nullptr);
    REQUIRE(slot->activityTags.tags.TryPushBack(tags::Tag{Guid{1, 2}}).IsOk());
    REQUIRE(scene.AddTag(slot->activityTags, "Sit"));
    const auto made = scene.Build();
    REQUIRE(made.IsOk());
    CHECK(made.Value()->Slots()[0].activityTags.Tags().Size() == 1);
    CHECK(logs.Count(LogLevel::Warning, "uses 1 tags that are not in the tag dictionary") == 1);
    CHECK(logs.Total() == 1);
}

// 자리에 태그를 적었는지로 물려받기를 정한다. 적은 태그가 모두 사라졌어도 물려받지 않는다.
TEST(SmartObjectTemplate_UnknownSlotTagsStillOverride) {
    ConditionLogs logs;
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    SmartObjectSlotDefinition* const slot =
        scene.Get<SmartObjectSlotDefinition>(MakeOneSlot(scene));
    REQUIRE(slot != nullptr);
    REQUIRE(scene.AddTag(scene.Definition()->activityTags, "Sit"));
    REQUIRE(slot->activityTags.tags.TryPushBack(tags::Tag{Guid{1, 2}}).IsOk());
    const auto made = scene.Build();
    REQUIRE(made.IsOk());
    CHECK(made.Value()->Slots()[0].activityTags.IsEmpty());
    CHECK(logs.Total() == 1);
}

TEST(SmartObjectTemplate_WarnsAboutUnknownTagsInFilters) {
    ConditionLogs logs;
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    SmartObjectSlotDefinition* const slot =
        scene.Get<SmartObjectSlotDefinition>(MakeOneSlot(scene));
    REQUIRE(slot != nullptr);
    const tags::Tag removed{Guid{1, 2}};
    REQUIRE(tags::TryMakeTagQuery(tags::TagQueryExpressionType::AllTagsMatch,
                                  Span<const tags::Tag>(&removed, 1), slot->userTagFilter));
    const auto made = scene.Build();
    REQUIRE(made.IsOk());
    // 아무도 갖지 않은 태그를 바라므로 아무도 통과하지 못한다.
    CHECK(!made.Value()->MatchesUser(0, scene.tags.Set("Player")));
    CHECK(logs.Count(LogLevel::Warning, "uses 1 tags that are not in the tag dictionary") == 1);
    CHECK(logs.Total() == 1);
}

// 읽지 못하는 행동·스키마와 복사하지 못하는 값을 모두 알린다.
TEST(SmartObjectTemplate_ReportsUnreadableParts) {
    ConditionLogs logs;
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    const ObjectHandle first = MakeOneSlot(scene);
    const ObjectHandle second = scene.Slot(2);
    SmartObjectSlotDefinition* const slot = scene.Get<SmartObjectSlotDefinition>(second);
    REQUIRE(!first.IsNull() && slot != nullptr && scene.AddSchema());
    const ObjectHandle behavior = scene.Behavior<TestSlotBehavior>(SlotMarker);
    TestConditionProbe probe(scene.env.allocator);
    REQUIRE(scene.Add(first, &SmartObjectSlotDefinition::behaviors, behavior));
    REQUIRE(
        scene.Add(first, &SmartObjectSlotDefinition::selectionConditions, scene.Condition(probe)));
    REQUIRE(
        scene.Add(second, &SmartObjectSlotDefinition::selectionConditions, scene.Condition(probe)));
    InstancedStruct<> fixed;
    REQUIRE(fixed.Emplace<TestMoveOnlyData>(scene.env.types, scene.env.allocator));
    REQUIRE(slot->definitionData.TryPushBack(Move(fixed)));
    REQUIRE(scene.Destroy(behavior));
    REQUIRE(scene.Destroy(scene.Definition()->conditionSchema.Handle()));
    CHECK(!scene.Build().IsOk());
    // 스키마는 두 자리가 쓰지만 한 번만 알린다.
    CHECK(logs.Count(LogLevel::Error, "condition schema (") == 1);
    CHECK(logs.Count(LogLevel::Error, "behavior (") == 1);
    CHECK(logs.Count(LogLevel::Error, "can't be used: Unsupported (slot 1, entry 0)") == 1);
    CHECK(logs.Total() == 3);
    CHECK(scene.counting.live == 0);
}

TEST(SmartObjectTemplate_FindsBehaviorsByClass) {
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    const ObjectHandle first = MakeOneSlot(scene);
    REQUIRE(!first.IsNull() && !scene.Slot(2).IsNull());
    REQUIRE(
        scene.Add(first, &SmartObjectSlotDefinition::behaviors, scene.Sub<TestOtherBehavior>()));
    REQUIRE(scene.Add(first, &SmartObjectSlotDefinition::behaviors,
                      scene.Behavior<TestSitBehavior>(SlotMarker)));
    REQUIRE(scene.Add(first, &SmartObjectSlotDefinition::behaviors,
                      scene.Behavior<TestSlotBehavior>(SlotMarker + 1)));
    const auto made = scene.Build();
    REQUIRE(made.IsOk());
    const SmartObjectTemplate& output = *made.Value();
    // 자리의 파생이 기본 행동의 정확한 클래스보다 먼저다. 자리 안에서는 순서가 먼저다.
    CHECK(MarkerOf(output.FindBehavior(0, TypeIdOf<TestSlotBehavior>())) == SlotMarker);
    CHECK(MarkerOf(output.FindBehavior(0, TypeIdOf<TestSitBehavior>())) == SlotMarker);
    CHECK(MarkerOf(output.FindBehavior(0, TypeIdOf<TestOtherBehavior>())) ==
          TestOtherBehavior::OtherMarker);
    CHECK(MarkerOf(output.FindBehavior(0, TypeIdOf<SmartObjectBehaviorDefinition>())) ==
          TestOtherBehavior::OtherMarker);
    // 자리에 없으면 기본 행동이다. 기반은 파생을 찾는 데 맞지 않는다.
    CHECK(MarkerOf(output.FindBehavior(1, TypeIdOf<TestSlotBehavior>())) == DefaultMarker);
    CHECK(output.FindBehavior(1, TypeIdOf<TestSitBehavior>()) == nullptr);
    CHECK(output.FindBehavior(1, TypeIdOf<TestOtherBehavior>()) == nullptr);
}

TEST(SmartObjectTemplate_ConditionsShareTheLayout) {
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    const ObjectHandle slot = MakeOneSlot(scene);
    TestConditionProbe probe(scene.env.allocator);
    REQUIRE(!slot.IsNull() && scene.AddSchema());
    REQUIRE(
        scene.Add(scene.definition, &SmartObjectDefinition::preconditions, scene.Condition(probe)));
    REQUIRE(
        scene.Add(slot, &SmartObjectSlotDefinition::selectionConditions, scene.Condition(probe)));
    const auto made = scene.Build();
    REQUIRE(made.IsOk());
    const auto& preconditions = made.Value()->Preconditions();
    const auto& selection = made.Value()->Slots()[0].selectionConditions;
    REQUIRE(preconditions.Get() != nullptr && selection.Get() != nullptr);
    REQUIRE(made.Value()->ConditionLayout().Get() != nullptr);
    CHECK(&preconditions->Layout() == made.Value()->ConditionLayout().Get());
    CHECK(&selection->Layout() == made.Value()->ConditionLayout().Get());
}

TEST(SmartObjectTemplate_ReportsEveryFailedPart) {
    ConditionLogs logs;
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    const ObjectHandle first = MakeOneSlot(scene);
    const ObjectHandle second = scene.Slot(2);
    REQUIRE(!first.IsNull() && !second.IsNull() && scene.AddSchema());
    const ObjectHandle failing = scene.Behavior<TestSlotBehavior>(SlotMarker);
    const ObjectHandle blank = scene.Behavior<TestSlotBehavior>(SlotMarker);
    const ObjectHandle condition = scene.Sub<TestWorldCondition>();
    REQUIRE(!failing.IsNull() && !blank.IsNull() && !condition.IsNull());
    scene.Get<TestSlotBehavior>(failing)->failCreate = true;
    scene.Get<TestSlotBehavior>(blank)->returnNull = true;
    REQUIRE(scene.Add(first, &SmartObjectSlotDefinition::behaviors, failing));
    REQUIRE(scene.Add(first, &SmartObjectSlotDefinition::behaviors, blank));
    REQUIRE(scene.Add(second, &SmartObjectSlotDefinition::selectionConditions, condition));
    const auto made = scene.Build();
    REQUIRE(!made.IsOk());
    // 첫 오류다.
    CHECK(made.Error() == ErrorCode::Unsupported);
    CHECK(logs.Count(LogLevel::Error, "can't be used: Unsupported (slot 0, entry 0)") == 1);
    CHECK(logs.Count(LogLevel::Error, "can't be used: InvalidArgument (slot 0, entry 1)") == 1);
    // probe가 없어 만들지 못한 조건이다.
    CHECK(logs.Count(LogLevel::Error, "can't be created: InvalidArgument") == 1);
    CHECK(logs.Total() == 3);
    CHECK(scene.counting.live == 0);
}

TEST(SmartObjectTemplate_AllocationFailures) {
    ConditionLogs logs;
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    const ObjectHandle first = MakeOneSlot(scene);
    SmartObjectSlotDefinition* const slot = scene.Get<SmartObjectSlotDefinition>(first);
    TestConditionProbe probe(scene.env.allocator);
    REQUIRE(slot != nullptr && scene.AddSchema() && !scene.Slot(2).IsNull());
    REQUIRE(scene.AddTag(scene.Definition()->activityTags, "Sit"));
    REQUIRE(scene.Require(scene.Definition()->userTagFilter, "Player"));
    REQUIRE(scene.AddData(scene.Definition()->definitionData, 1));
    REQUIRE(scene.AddTag(slot->activityTags, "Sleep"));
    REQUIRE(scene.AddTag(slot->runtimeTags, "Guard"));
    REQUIRE(scene.Require(slot->userTagFilter, "Guard"));
    REQUIRE(scene.AddData(slot->definitionData, 2));
    REQUIRE(scene.AddTag(scene.AddSlotData<SmartObjectSlotEntrance>(first).tags, "Sit"));
    (void)scene.AddSlotData<SmartObjectSlotUserCollision>(first);
    scene.AddSlotData<SmartObjectSlotLink>(first).linkedSlotId =
        Guid{DefinitionScene::DefinitionId, 2};
    REQUIRE(scene.Add(first, &SmartObjectSlotDefinition::behaviors,
                      scene.Behavior<TestSitBehavior>(SlotMarker)));
    REQUIRE(
        scene.Add(scene.definition, &SmartObjectDefinition::preconditions, scene.Condition(probe)));
    REQUIRE(
        scene.Add(first, &SmartObjectSlotDefinition::selectionConditions, scene.Condition(probe)));
    constexpr uint64 AttemptLimit = 256;
    bool finished = false;
    for (uint64 attempt = 1; attempt < AttemptLimit && !finished; ++attempt) {
        // 한 번만 실패해도 그 오류가 나오고 남는 메모리가 없다.
        scene.counting.FailOnlyAt(attempt);
        ErrorCode error = ErrorCode::None;
        {
            const auto made = scene.Build();
            error = made ? ErrorCode::None : made.Error();
        }

        CHECK(error == ErrorCode::None || error == ErrorCode::OutOfMemory);
        finished = error == ErrorCode::None;
        CHECK(scene.counting.live == 0);
    }

    CHECK(finished);
    CHECK(scene.counting.attempts > 15);
    CHECK(logs.Total() == 0);
}

} // namespace smart_object_template_tests_file

} // namespace rocks::test
