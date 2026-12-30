#include "SmartObjectParameterTestSupport.h"

#include "../Private/SmartObjectsSettingsRegistration.h"

#include <Base/Compiler.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Platform/PlatformMath.h>
#include <SmartObjects/SmartObjectSettings.generated.h>
#include <SmartObjects/SmartObjectSettings.h>
#include <SmartObjects/SmartObjectSlotEntrance.generated.h>
#include <SmartObjects/SmartObjectSlotEntrance.h>
#include <SmartObjects/SmartObjectSlotLink.generated.h>
#include <SmartObjects/SmartObjectSlotLink.h>
#include <SmartObjects/SmartObjectSlotUserCollision.generated.h>
#include <SmartObjects/SmartObjectSlotUserCollision.h>
#include <SmartObjects/SmartObjectsModule.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>

// 정의 에셋의 저장과 검사다(Docs/Design/SmartObject 3.1–3.3·3.6절).
namespace rocks::test {

namespace smart_object_definition_tests_file {

namespace {

using namespace smart_object_test;
using IssueKind = SmartObjectDefinitionIssue::Kind;

constexpr int32 DefinitionPrice = 7;
constexpr int32 SlotPrice = 11;
constexpr int32 DefaultMarker = 1;
constexpr int32 SlotMarker = 2;
constexpr Vec3d SlotOffset{10.0, -20.0, 30.0};
constexpr uint8 ConditionDepth = 3;
constexpr uint8 PreconditionDepth = 1;
constexpr float DrawnSize = 25.0f;

// 자리에 넣는 엔진의 값 셋을 기본값과 다르게 채운다. 이어지는 자리는 1번이다.
bool FillEngineData(DefinitionScene& scene, ObjectHandle slot) noexcept {
    auto& entrance = scene.AddSlotData<SmartObjectSlotEntrance>(slot);
    entrance.offset = SlotOffset;
    entrance.rotation = Rotator<double>(0.0, 45.0, 0.0);
    entrance.isEntry = false;
    entrance.isExit = false;
    entrance.traceGroundLocation = false;
    entrance.checkTransitionTrajectory = true;
    entrance.priority = SmartObjectEntrancePriority::Higher;
    entrance.trajectoryStartHeight = 1.0f;
    entrance.trajectorySlotHeight = 2.0f;
    entrance.transitionCheckRadius = 3.0f;
    auto& link = scene.AddSlotData<SmartObjectSlotLink>(slot);
    link.tag = scene.tags.Tag("Player");
    link.linkedSlotId = Guid{DefinitionScene::DefinitionId, 1};
    auto& collision = scene.AddSlotData<SmartObjectSlotUserCollision>(slot);
    collision.useUserCapsuleSize = false;
    collision.capsule.radius = 4.0f;
    collision.capsule.height = 5.0f;
    collision.capsule.stepHeight = 6.0f;
    return scene.AddTag(entrance.tags, "Sit");
}

void CheckEngineData(DefinitionScene& scene, const SmartObjectSlotDefinition& slot) noexcept {
    REQUIRE(slot.definitionData.Size() == 3);
    const auto* const entrance = slot.definitionData[0].Get<SmartObjectSlotEntrance>();
    const auto* const link = slot.definitionData[1].Get<SmartObjectSlotLink>();
    const auto* const collision = slot.definitionData[2].Get<SmartObjectSlotUserCollision>();
    REQUIRE(entrance != nullptr && link != nullptr && collision != nullptr);
    CHECK(entrance->offset == SlotOffset);
    CHECK(entrance->rotation == Rotator<double>(0.0, 45.0, 0.0));
    REQUIRE(entrance->tags.tags.Size() == 1);
    CHECK(entrance->tags.tags[0] == scene.tags.Tag("Sit"));
    CHECK(!entrance->isEntry && !entrance->isExit && !entrance->traceGroundLocation);
    CHECK(entrance->checkTransitionTrajectory);
    CHECK(entrance->priority == SmartObjectEntrancePriority::Higher);
    CHECK(entrance->trajectoryStartHeight == 1.0f && entrance->trajectorySlotHeight == 2.0f);
    CHECK(entrance->transitionCheckRadius == 3.0f);
    CHECK(link->tag == scene.tags.Tag("Player"));
    CHECK(link->linkedSlotId == Guid(DefinitionScene::DefinitionId, 1));
    CHECK(!collision->useUserCapsuleSize);
    CHECK(collision->capsule.radius == 4.0f && collision->capsule.height == 5.0f &&
          collision->capsule.stepHeight == 6.0f);
}

// 모든 필드를 기본값과 다르게 채운다.
bool FillDefinition(DefinitionScene& scene) noexcept {
    SmartObjectDefinition& definition = *scene.Definition();
    const ObjectHandle first = scene.Slot(1);
    const ObjectHandle second = scene.Slot(2);
    const ObjectHandle precondition = scene.Sub<TestWorldCondition>();
    const ObjectHandle nested = scene.Sub<TestWorldCondition>();
    const ObjectHandle selection = scene.Sub<TestWorldCondition>();
    SmartObjectSlotDefinition* const slot = scene.Get<SmartObjectSlotDefinition>(first);
    TestWorldCondition* const condition = scene.Get<TestWorldCondition>(selection);
    TestWorldCondition* const later = scene.Get<TestWorldCondition>(nested);
    if (slot == nullptr || condition == nullptr || later == nullptr || second.IsNull() ||
        !scene.AddSchema()) {
        return false;
    }

    later->expressionDepth = PreconditionDepth;

    definition.userTagsFilteringPolicy = SmartObjectTagFilteringPolicy::Combine;
    definition.activityTagsMergingPolicy = SmartObjectTagMergingPolicy::Combine;
    condition->conditionOperator = WorldConditionOperator::Or;
    condition->expressionDepth = ConditionDepth;
    condition->invert = true;
#if ROCKS_WITH_EDITOR_DATA
    auto name = scene.env.names.TryIntern("Left");
    if (!name) {
        return false;
    }

    slot->name = name.Value();
    slot->debugColor = Color::Red();
    slot->debugShape = SmartObjectSlotShape::Rectangle;
    slot->debugSize = DrawnSize;
#endif
    slot->offset = SlotOffset;
    slot->rotation = Rotator<double>(0.0, 90.0, 0.0);
    slot->enabled = false;
    return AddParameter(scene, definition.parameters, 1, "Price", PropertyBagPropertyType::Int32) &&
           definition.parameters.SetInt64("Price", SlotPrice).IsOk() &&
           Bind(scene, 1, first,
                {{TypeIdOf<SmartObjectSlotDefinition>(), "definitionData", 0},
                 {TypeIdOf<TestSlotData>(), "price"}}) &&
           FillEngineData(scene, second) && scene.Require(definition.userTagFilter, "Player") &&
           scene.AddTag(definition.activityTags, "Sit") &&
           scene.AddData(definition.definitionData, DefinitionPrice) &&
           scene.Add(scene.definition, &SmartObjectDefinition::defaultBehaviors,
                     scene.Behavior<TestSlotBehavior>(DefaultMarker)) &&
           scene.Add(scene.definition, &SmartObjectDefinition::preconditions, precondition) &&
           scene.Add(scene.definition, &SmartObjectDefinition::preconditions, nested) &&
           scene.Require(slot->userTagFilter, "Guard") &&
           scene.AddTag(slot->activityTags, "Sit.Bench") &&
           scene.AddTag(slot->runtimeTags, "Sleep") &&
           scene.AddData(slot->definitionData, SlotPrice) &&
           scene.Add(first, &SmartObjectSlotDefinition::behaviors,
                     scene.Behavior<TestSitBehavior>(SlotMarker)) &&
           scene.Add(first, &SmartObjectSlotDefinition::selectionConditions, selection);
}

void CheckRoundTrip(PackageKind kind) noexcept {
    DefinitionScene scene(kind);
    REQUIRE(scene.Ready());
    REQUIRE(FillDefinition(scene));
    const PackageWriteOptions options =
        kind == PackageKind::Cooked ? asset_test::CookedOptions() : asset_test::EditorOptions();
    AssetDiagnostic failure;
    const Array<uint8> saved = asset_test::Write(scene.env.allocator, scene.registry,
                                                 scene.package.Handle(), options, &failure);
    REQUIRE(!saved.IsEmpty());
    Array<uint8> files[1] = {asset_test::Copy(scene.env.allocator, saved.View())};
    RootRef<Object> roots[1];
    ObjectHandle packages[1];
    ObjectRegistry& target = *scene.env.target;
    REQUIRE(asset_test::LoadAll(scene.env, target, Span<Array<uint8>>(files, 1), kind, nullptr,
                                Span<RootRef<Object>>(roots, 1), Span<ObjectHandle>(packages, 1)));
    auto asset = target.FindObject(target.OwnerAccess(), packages[0], StringView());
    REQUIRE(asset.IsOk());
    const SmartObjectDefinition* const loaded =
        asset_test::Pointer<SmartObjectDefinition>(target, asset.Value());
    REQUIRE(loaded != nullptr);

    // 객체 단위의 값이다.
    CHECK(loaded->userTagsFilteringPolicy == SmartObjectTagFilteringPolicy::Combine);
    CHECK(loaded->activityTagsMergingPolicy == SmartObjectTagMergingPolicy::Combine);
    CHECK(asset_test::Pointer<SmartObjectConditionSchema>(
              target, loaded->conditionSchema.Handle()) != nullptr);
    REQUIRE(loaded->userTagFilter.tags.Size() == 1 && loaded->activityTags.tags.Size() == 1);
    CHECK(loaded->userTagFilter.tags[0] == scene.tags.Tag("Player"));
    CHECK(tags::IsWellFormed(loaded->userTagFilter));
    CHECK(loaded->activityTags.tags[0] == scene.tags.Tag("Sit"));
    REQUIRE(loaded->definitionData.Size() == 1);
    const TestSlotData* const data = loaded->definitionData[0].Get<TestSlotData>();
    REQUIRE(data != nullptr);
    CHECK(data->price == DefinitionPrice);
    CHECK(!data->handle.IsSet() && data->handle.slot == 0);
    REQUIRE(loaded->preconditions.conditions.Size() == 2);
    for (usize index = 0; index < 2; ++index) {
        const TestWorldCondition* const precondition = asset_test::Pointer<TestWorldCondition>(
            target, loaded->preconditions.conditions.View()[index]);
        REQUIRE(precondition != nullptr);
        CHECK(precondition->expressionDepth == (index == 0 ? 0 : PreconditionDepth));
    }

    REQUIRE(loaded->defaultBehaviors.Size() == 1 && loaded->slots.Size() == 2);
    const TestSlotBehavior* const defaultBehavior =
        asset_test::Pointer<TestSlotBehavior>(target, loaded->defaultBehaviors[0]);
    REQUIRE(defaultBehavior != nullptr);
    CHECK(defaultBehavior->marker == DefaultMarker);

    // 자리의 값이다.
    const SmartObjectSlotDefinition* const slot =
        asset_test::Pointer<SmartObjectSlotDefinition>(target, loaded->slots[0]);
    const SmartObjectSlotDefinition* const plain =
        asset_test::Pointer<SmartObjectSlotDefinition>(target, loaded->slots[1]);
    REQUIRE(slot != nullptr && plain != nullptr);
    CHECK(slot->id == Guid(DefinitionScene::DefinitionId, 1));
    CHECK(plain->id == Guid(DefinitionScene::DefinitionId, 2) && plain->enabled);
    CheckEngineData(scene, *plain);
#if ROCKS_WITH_EDITOR_DATA
    // 편집기 전용 값은 쿠킹하지 않는다.
    const bool cooked = kind == PackageKind::Cooked;
    CHECK(slot->name.IsNone() == cooked);
    CHECK(slot->debugColor == (cooked ? Color::Yellow() : Color::Red()));
    CHECK(slot->debugShape ==
          (cooked ? SmartObjectSlotShape::Circle : SmartObjectSlotShape::Rectangle));
    CHECK(slot->debugSize == (cooked ? SmartObjectSlotDefinition::DefaultDebugSize : DrawnSize));
#endif
    CHECK(slot->offset == SlotOffset);
    CHECK(slot->rotation == Rotator<double>(0.0, 90.0, 0.0));
    CHECK(!slot->enabled);
    REQUIRE(slot->userTagFilter.tags.Size() == 1 && slot->activityTags.tags.Size() == 1 &&
            slot->runtimeTags.tags.Size() == 1);
    CHECK(slot->userTagFilter.tags[0] == scene.tags.Tag("Guard"));
    CHECK(slot->activityTags.tags[0] == scene.tags.Tag("Sit.Bench"));
    CHECK(slot->runtimeTags.tags[0] == scene.tags.Tag("Sleep"));
    REQUIRE(slot->definitionData.Size() == 1 && slot->behaviors.Size() == 1);
    const TestSlotData* const slotData = slot->definitionData[0].Get<TestSlotData>();
    REQUIRE(slotData != nullptr);
    CHECK(slotData->price == SlotPrice);
    const TestSitBehavior* const behavior =
        asset_test::Pointer<TestSitBehavior>(target, slot->behaviors[0]);
    REQUIRE(behavior != nullptr);
    CHECK(behavior->marker == SlotMarker);
    REQUIRE(slot->selectionConditions.conditions.Size() == 1);
    const TestWorldCondition* const condition = asset_test::Pointer<TestWorldCondition>(
        target, slot->selectionConditions.conditions.View()[0]);
    REQUIRE(condition != nullptr);
    CHECK(condition->conditionOperator == WorldConditionOperator::Or);
    CHECK(condition->expressionDepth == ConditionDepth && condition->invert);

    // 매개변수와 binding이다.
    const auto price = loaded->parameters.GetInt64("Price");
    CHECK(price && price.Value() == SlotPrice);
    REQUIRE(loaded->parameterBindings.Size() == 1);
    const SmartObjectParameterBinding& binding = loaded->parameterBindings[0];
    CHECK(binding.target.Handle() == loaded->slots[0]);
    REQUIRE(binding.source.Size() == 1 && binding.path.Size() == 2);
    CHECK(binding.source[0].field == ParameterId(1));
    CHECK(binding.path[0].arrayIndex == 0 && binding.path[1].arrayIndex == PropertyBindingNoIndex);

    // 다시 저장한 byte가 같다.
    auto contents =
        ReadPackage(scene.env.allocator, saved.View(), asset_test::LoadOptions(kind).read);
    REQUIRE(contents.IsOk());
    const Array<uint8> resaved =
        asset_test::ResaveAsRead(scene.env.allocator, target, packages[0], contents.Value());
    CHECK(asset_test::SameBytes(saved.View(), resaved.View()));
}

// 자리 둘과 기본 행동이 있는 맞는 정의다.
struct ValidDefinition {
    ValidDefinition() noexcept {
        ready = scene.Ready();
        if (!ready) {
            return;
        }

        first = scene.Slot(1);
        second = scene.Slot(2);
        ready = !first.IsNull() && !second.IsNull() &&
                scene.Add(scene.definition, &SmartObjectDefinition::defaultBehaviors,
                          scene.Behavior<TestSlotBehavior>(DefaultMarker));
    }

    SmartObjectSlotDefinition& First() noexcept {
        return *scene.Get<SmartObjectSlotDefinition>(first);
    }

    SmartObjectSlotDefinition& Second() noexcept {
        return *scene.Get<SmartObjectSlotDefinition>(second);
    }

    // 잘못이 expected 하나뿐인지다.
    bool Reports(const SmartObjectDefinitionIssue& expected) noexcept {
        const Array<SmartObjectDefinitionIssue> issues = scene.Issues();
        return issues.Size() == 1 && issues[0] == expected;
    }

    DefinitionScene scene;
    ObjectHandle first;
    ObjectHandle second;
    bool ready = false;
};

} // namespace

TEST(SmartObjectDefinition_EditorRoundTrip) {
    CheckRoundTrip(PackageKind::Editor);
}

TEST(SmartObjectDefinition_CookedRoundTrip) {
    CheckRoundTrip(PackageKind::Cooked);
}

TEST(SmartObjectDefinition_SettingsFillNewDefinitions) {
    ConditionLogs logs;
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    SmartObjectDefinition& definition = *scene.Definition();
    CHECK(definition.userTagsFilteringPolicy == SmartObjectTagFilteringPolicy::Override);
    CHECK(definition.activityTagsMergingPolicy == SmartObjectTagMergingPolicy::Override);
    SmartObjectSettings settings;
    CHECK(settings.defaultUserTagsFilteringPolicy == SmartObjectTagFilteringPolicy::Override);
    CHECK(settings.defaultActivityTagsMergingPolicy == SmartObjectTagMergingPolicy::Override);
    settings.defaultUserTagsFilteringPolicy = SmartObjectTagFilteringPolicy::NoFilter;
    settings.defaultActivityTagsMergingPolicy = SmartObjectTagMergingPolicy::Combine;
    REQUIRE(InitializeNewSmartObjectDefinition(scene.registry, scene.access, scene.definition,
                                               settings));
    CHECK(definition.userTagsFilteringPolicy == SmartObjectTagFilteringPolicy::NoFilter);
    CHECK(definition.activityTagsMergingPolicy == SmartObjectTagMergingPolicy::Combine);
    const ObjectHandle schema = definition.conditionSchema.Handle();
    REQUIRE(scene.Get<SmartObjectConditionSchema>(schema) != nullptr);
    // 고른 스키마를 바꾸지 않는다.
    REQUIRE(InitializeNewSmartObjectDefinition(scene.registry, scene.access, scene.definition,
                                               settings));
    CHECK(definition.conditionSchema.Handle() == schema);
    const auto wrong =
        InitializeNewSmartObjectDefinition(scene.registry, scene.access, schema, settings);
    CHECK(!wrong && wrong.Error() == ErrorCode::TypeMismatch);
    // 조건만 더하면 바로 만들어진다.
    REQUIRE(!scene.Slot(1).IsNull());
    REQUIRE(scene.Add(scene.definition, &SmartObjectDefinition::defaultBehaviors,
                      scene.Behavior<TestSlotBehavior>(DefaultMarker)));
    TestConditionProbe probe(scene.env.allocator);
    REQUIRE(
        scene.Add(scene.definition, &SmartObjectDefinition::preconditions, scene.Condition(probe)));
    CHECK(scene.Build().IsOk());
    CHECK(logs.Total() == 0);
}

// 모듈이 설정을 등록해 설정 파일의 값이 들어온다.
TEST(SmartObjectDefinition_ModuleRegistersTheSettings) {
    rocks::test::config::ConfigFixture fixture;
    rocks::config::ConfigContext& context = fixture.Context();
    REQUIRE(RegisterSmartObjectsTypes(fixture.registration));
    REQUIRE(RegisterSmartObjectSettings(context));
    REQUIRE(context.AddLayerText(rocks::config::ConfigLayer::Engine, "Engine.json5", "Engine",
                                 "<engine>",
                                 R"({ SmartObjects: { defaultUserTagsFilteringPolicy: "NoFilter",
                                                      defaultActivityTagsMergingPolicy:
                                                          "Combine" } })"));
    REQUIRE(context.Sync());
    const auto* const settings = static_cast<const SmartObjectSettings*>(
        context.FindSettings(TypeIdOf<SmartObjectSettings>()));
    REQUIRE(settings != nullptr);
    CHECK(settings->defaultUserTagsFilteringPolicy == SmartObjectTagFilteringPolicy::NoFilter);
    CHECK(settings->defaultActivityTagsMergingPolicy == SmartObjectTagMergingPolicy::Combine);
}

TEST(SmartObjectDefinition_ConditionSchemaGivesTheContext) {
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    REQUIRE(scene.AddSchema());
    const SmartObjectConditionSchema* const schema =
        scene.Get<SmartObjectConditionSchema>(scene.Definition()->conditionSchema.Handle());
    REQUIRE(schema != nullptr);
    auto layout =
        WorldConditionContextLayout::Make(scene.env.types, *schema, "Test", scene.env.allocator);
    REQUIRE(layout.IsOk());
    CHECK(layout.Value()->Size() == 4);
    const auto user = layout.Value()->Find(SmartObjectConditionSchema::UserActorName);
    CHECK(user.IsValid() && !user.IsPersistent());
    CHECK(layout.Value()->Find(SmartObjectConditionSchema::SmartObjectActorName).IsPersistent());
    CHECK(layout.Value()->Find(SmartObjectConditionSchema::SmartObjectHandleName).IsPersistent());
    CHECK(layout.Value()->Find(SmartObjectConditionSchema::SlotHandleName).IsPersistent());
}

TEST(SmartObjectValidation_ValidDefinitionHasNoIssues) {
    ValidDefinition valid;
    REQUIRE(valid.ready);
    CHECK(valid.scene.Issues().IsEmpty());
}

TEST(SmartObjectValidation_NoSlots) {
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    const Array<SmartObjectDefinitionIssue> issues = scene.Issues();
    REQUIRE(issues.Size() == 1);
    CHECK(issues[0] == SmartObjectDefinitionIssue{IssueKind::NoSlots});
    // 자리가 없어도 객체 단위의 잘못을 이어서 알린다.
    REQUIRE(scene.Add(scene.definition, &SmartObjectDefinition::defaultBehaviors, ObjectHandle{}));
    const Array<SmartObjectDefinitionIssue> both = scene.Issues();
    REQUIRE(both.Size() == 2);
    CHECK(both[0] == SmartObjectDefinitionIssue{IssueKind::NoSlots});
    CHECK(both[1] == SmartObjectDefinitionIssue{IssueKind::EmptyBehavior});
}

TEST(SmartObjectValidation_TooManySlots) {
    ConditionLogs logs;
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    // 빈 칸도 자리로 세므로 객체를 만들지 않는다.
    for (usize index = 0; index < SmartObjectMaxSlots; ++index) {
        REQUIRE(scene.Add(scene.definition, &SmartObjectDefinition::slots, ObjectHandle{}));
    }

    // 상한까지는 자리마다 본다.
    const Array<SmartObjectDefinitionIssue> atLimit = scene.Issues();
    REQUIRE(atLimit.Size() == SmartObjectMaxSlots);
    CHECK((atLimit[SmartObjectMaxSlots - 1] ==
           SmartObjectDefinitionIssue{IssueKind::EmptySlot, SmartObjectMaxSlots - 1}));
    REQUIRE(scene.Add(scene.definition, &SmartObjectDefinition::slots, ObjectHandle{}));

    const Array<SmartObjectDefinitionIssue> issues = scene.Issues();
    REQUIRE(issues.Size() == 1);
    CHECK(issues[0] == SmartObjectDefinitionIssue{IssueKind::TooManySlots});
    const auto made = scene.Build();
    CHECK(!made && made.Error() == ErrorCode::CapacityExceeded);
    CHECK(logs.Count(LogLevel::Error, "more than 65535 slots") == 1);
}

TEST(SmartObjectValidation_SlotEntries) {
    ValidDefinition valid;
    REQUIRE(valid.ready);
    DefinitionScene& scene = valid.scene;
    REQUIRE(scene.Add(scene.definition, &SmartObjectDefinition::slots, ObjectHandle{}));
    CHECK(valid.Reports({IssueKind::EmptySlot, 2}));
    ValidDefinition repeated;
    REQUIRE(repeated.ready);
    REQUIRE(repeated.scene.Add(repeated.scene.definition, &SmartObjectDefinition::slots,
                               repeated.first));
    // 같은 객체의 id는 다시 따지지 않는다.
    CHECK(repeated.Reports({IssueKind::RepeatedSlot, 2}));
}

TEST(SmartObjectValidation_UnreadableSlot) {
    ConditionLogs logs;
    ValidDefinition valid;
    REQUIRE(valid.ready);
    valid.Second().id = Guid{};
    REQUIRE(valid.scene.Destroy(valid.first));
    // 읽지 못하는 자리 뒤의 잘못도 나온다.
    const Array<SmartObjectDefinitionIssue> issues = valid.scene.Issues();
    REQUIRE(issues.Size() == 2);
    CHECK((issues[0] == SmartObjectDefinitionIssue{IssueKind::UnreadableSlot, 0}));
    CHECK((issues[1] == SmartObjectDefinitionIssue{IssueKind::InvalidSlotId, 1}));
    CHECK(!valid.scene.Build().IsOk());
    CHECK(logs.Count(LogLevel::Error, "the slot object can't be read (slot 0") == 1);
    CHECK(logs.Total() == 2);
}

TEST(SmartObjectValidation_SlotValues) {
    ValidDefinition valid;
    REQUIRE(valid.ready);
    const Guid id = valid.Second().id;
    valid.Second().id = valid.First().id;
    CHECK(valid.Reports({IssueKind::InvalidSlotId, 1}));
    valid.Second().id = Guid{};
    CHECK(valid.Reports({IssueKind::InvalidSlotId, 1}));
    valid.Second().id = id;
    valid.Second().offset.y = platform::PlatformMath::Infinity<double>();
    CHECK(valid.Reports({IssueKind::InvalidSlotTransform, 1}));
    valid.Second().offset = Vec3d{};
    valid.Second().rotation.yaw = platform::PlatformMath::QuietNaN<double>();
    CHECK(valid.Reports({IssueKind::InvalidSlotTransform, 1}));
    valid.Second().rotation = Rotator<double>{};
    CHECK(valid.scene.Issues().IsEmpty());
}

TEST(SmartObjectValidation_Behaviors) {
    DefinitionScene scene;
    REQUIRE(scene.Ready());
    const ObjectHandle first = scene.Slot(1);
    REQUIRE(!first.IsNull() && !scene.Slot(2).IsNull());
    REQUIRE(scene.Add(first, &SmartObjectSlotDefinition::behaviors,
                      scene.Behavior<TestSlotBehavior>(SlotMarker)));
    // 기본 행동이 없으면 행동이 없는 자리만 잘못이다.
    Array<SmartObjectDefinitionIssue> issues = scene.Issues();
    REQUIRE(issues.Size() == 1);
    CHECK((issues[0] == SmartObjectDefinitionIssue{IssueKind::MissingBehavior, 1}));
    REQUIRE(scene.Add(first, &SmartObjectSlotDefinition::behaviors, ObjectHandle{}));
    REQUIRE(scene.Add(scene.definition, &SmartObjectDefinition::defaultBehaviors, ObjectHandle{}));
    issues = scene.Issues();
    REQUIRE(issues.Size() == 2);
    CHECK(issues[0] == SmartObjectDefinitionIssue{IssueKind::EmptyBehavior});
    CHECK((issues[1] == SmartObjectDefinitionIssue{IssueKind::EmptyBehavior, 0, 1}));
}

TEST(SmartObjectValidation_UserTagFilters) {
    ValidDefinition valid;
    REQUIRE(valid.ready);
    // 식 없이 태그만 있는 질의는 모양이 깨졌다.
    const tags::Tag tag = valid.scene.tags.Tag("Player");
    REQUIRE(valid.First().userTagFilter.tags.TryPushBack(tag).IsOk());
    CHECK(valid.Reports({IssueKind::MalformedUserTagFilter, 0}));
    valid.First().userTagFilter.tags.Clear();
    REQUIRE(valid.scene.Definition()->userTagFilter.tags.TryPushBack(tag).IsOk());
    CHECK(valid.Reports({IssueKind::MalformedUserTagFilter}));
}

TEST(SmartObjectValidation_ConditionsNeedTheSchema) {
    ValidDefinition valid;
    REQUIRE(valid.ready);
    DefinitionScene& scene = valid.scene;
    REQUIRE(scene.Add(valid.second, &SmartObjectSlotDefinition::selectionConditions,
                      scene.Sub<TestWorldCondition>()));
    CHECK(valid.Reports({IssueKind::MissingConditionSchema, 1}));
    REQUIRE(scene.Add(scene.definition, &SmartObjectDefinition::preconditions,
                      scene.Sub<TestWorldCondition>()));
    CHECK(scene.Issues().Size() == 2);
    REQUIRE(scene.AddSchema());
    CHECK(scene.Issues().IsEmpty());
}

TEST(SmartObjectValidation_Entrances) {
    ValidDefinition valid;
    REQUIRE(valid.ready);
    REQUIRE(valid.scene.AddData(valid.Second().definitionData, SlotPrice));
    auto& entrance = valid.scene.AddSlotData<SmartObjectSlotEntrance>(valid.second);
    CHECK(valid.scene.Issues().IsEmpty());
    const SmartObjectDefinitionIssue expected{IssueKind::InvalidEntrance, 1, 1};
    entrance.offset.x = platform::PlatformMath::Infinity<double>();
    CHECK(valid.Reports(expected));
    entrance.offset = Vec3d{};
    entrance.rotation.roll = platform::PlatformMath::QuietNaN<double>();
    CHECK(valid.Reports(expected));
    entrance.rotation = Rotator<double>{};
    for (float SmartObjectSlotEntrance::* const field :
         {&SmartObjectSlotEntrance::trajectoryStartHeight,
          &SmartObjectSlotEntrance::trajectorySlotHeight,
          &SmartObjectSlotEntrance::transitionCheckRadius}) {
        const float before = entrance.*field;
        entrance.*field = platform::PlatformMath::Infinity<float>();
        CHECK(valid.Reports(expected));
        entrance.*field = before;
    }

    // 반지름은 길을 확인할 때만 쓴다.
    entrance.transitionCheckRadius = 0.0f;
    CHECK(valid.scene.Issues().IsEmpty());
    entrance.checkTransitionTrajectory = true;
    CHECK(valid.Reports(expected));
}

TEST(SmartObjectValidation_UserCollisions) {
    ValidDefinition valid;
    REQUIRE(valid.ready);
    auto& collision = valid.scene.AddSlotData<SmartObjectSlotUserCollision>(valid.first);
    collision.capsule.radius = 0.0f;
    CHECK(valid.scene.Issues().IsEmpty());
    collision.useUserCapsuleSize = false;
    CHECK(valid.Reports({IssueKind::InvalidUserCollision, 0, 0}));
    collision.capsule = SmartObjectUserCapsule{};
    CHECK(valid.scene.Issues().IsEmpty());
    collision.capsule.height = platform::PlatformMath::Infinity<float>();
    CHECK(valid.Reports({IssueKind::InvalidUserCollision, 0, 0}));
    collision.capsule = SmartObjectUserCapsule{};
    collision.capsule.stepHeight = -1.0f;
    CHECK(valid.Reports({IssueKind::InvalidUserCollision, 0, 0}));
}

TEST(SmartObjectValidation_SlotLinks) {
    ValidDefinition valid;
    REQUIRE(valid.ready);
    auto& link = valid.scene.AddSlotData<SmartObjectSlotLink>(valid.first);
    CHECK(valid.Reports({IssueKind::UnknownLinkedSlot, 0, 0}));
    link.linkedSlotId = Guid{DefinitionScene::DefinitionId, 9};
    CHECK(valid.Reports({IssueKind::UnknownLinkedSlot, 0, 0}));
    // 뒤의 자리와 자기 자신은 된다.
    link.linkedSlotId = valid.Second().id;
    CHECK(valid.scene.Issues().IsEmpty());
    link.linkedSlotId = valid.First().id;
    CHECK(valid.scene.Issues().IsEmpty());
}

TEST(SmartObjectValidation_BuildReportsEveryIssue) {
    ConditionLogs logs;
    ValidDefinition valid;
    REQUIRE(valid.ready);
    valid.First().id = Guid{};
    valid.Second().offset.x = platform::PlatformMath::Infinity<double>();
    const auto made = valid.scene.Build();
    REQUIRE(!made.IsOk());
    CHECK(made.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, "the slot id is empty or used twice (slot 0") == 1);
    CHECK(logs.Count(LogLevel::Error, "the slot offset or rotation is not finite (slot 1") == 1);
    // 이름이 없는 대표 에셋은 id로 부른다.
    StringBuilder<128> name(valid.scene.env.allocator);
    REQUIRE(valid.scene.Definition()->Id() == asset_test::FixedId(DefinitionScene::DefinitionId));
    REQUIRE(name.TryAppendFormat("Smart Object ({})", valid.scene.Definition()->Id()));
    CHECK(logs.Count(LogLevel::Error, name.View()) == 2);
    CHECK(logs.Total() == 2);
}

} // namespace smart_object_definition_tests_file

} // namespace rocks::test
