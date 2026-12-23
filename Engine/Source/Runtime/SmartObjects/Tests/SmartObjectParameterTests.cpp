#include "SmartObjectParameterTestSupport.h"

#include <Base/Compiler.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <CoreTypeBindings/CoreValueTypes.h>
#include <SmartObjects/SmartObjectActorUser.generated.h>
#include <SmartObjects/SmartObjectActorUser.h>
#include <SmartObjects/SmartObjectSlotLink.generated.h>
#include <SmartObjects/SmartObjectSlotLink.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <SmartObjectsTestFixtures/TestCheckedData.generated.h>
#include <SmartObjectsTestFixtures/TestCheckedData.h>

// 정의 매개변수를 실행 사본에 넣는 시험이다(Docs/Design/SmartObject 7.3절).
namespace rocks::test {

namespace smart_object_parameter_tests_file {

namespace {

using namespace smart_object_test;
using IssueKind = SmartObjectDefinitionIssue::Kind;
using Kind = PropertyBagPropertyType;

constexpr const char* SkippedWarning =
    "Smart Object ({Asset}) parameter {Id} does not match the given values. The default value is "
    "used";
constexpr int32 FieldMarker = 1;
constexpr int64 GivenMarker = 5;
constexpr int64 OtherMarker = 6;
// 시험 매개변수의 번호다.
constexpr uint64 Marker = 1;
constexpr uint64 Second = 2;
// 할당 실패 주입을 멈추는 횟수다.
constexpr uint64 MaxAttempts = 4096;

// 자리 하나와, marker가 FieldMarker인 자리 행동이 있는 정의다.
struct ParameterScene {
    ParameterScene() noexcept {
        if (!scene.Ready()) {
            return;
        }

        slot = scene.Slot(1);
        behavior = scene.Behavior<TestSlotBehavior>(FieldMarker);
        ready = !slot.IsNull() &&
                scene.Add(slot, &SmartObjectSlotDefinition::behaviors, behavior) &&
                scene.AddData(Slot().definitionData, 2);
    }

    SmartObjectSlotDefinition& Slot() noexcept {
        return *scene.Get<SmartObjectSlotDefinition>(slot);
    }

    PropertyBag& Parameters() noexcept {
        return scene.Definition()->parameters;
    }

    bool Parameter(uint64 number, StringView name, Kind type, TypeId valueType = {}) noexcept {
        return AddParameter(scene, Parameters(), number, name, type, valueType);
    }

    // 기본값이 value인 매개변수 Marker를 행동의 marker에 넣는다.
    bool BindMarker(int64 value) noexcept {
        return Parameter(Marker, "Marker", Kind::Int32) &&
               Parameters().SetInt64("Marker", value).IsOk() &&
               Bind(scene, Marker, behavior, {{TypeIdOf<TestSlotBehavior>(), "marker"}});
    }

    // 만든 실행 사본의 자리 행동의 marker다. 만들지 못했으면 0이다.
    static int32 MarkerIn(const Result<SharedPtr<const SmartObjectTemplate>>& built) noexcept {
        return built ? MarkerOf(built.Value()->FindBehavior(0, TypeIdOf<TestSlotBehavior>())) : 0;
    }

    DefinitionScene scene;
    ObjectHandle slot;
    ObjectHandle behavior;
    bool ready = false;
};

// 잘못된 binding 하나와 그 종류다.
struct BadBinding {
    IssueKind kind;
    bool (*make)(ParameterScene& scene) noexcept;
};

} // namespace

TEST(SmartObjectParameter_ReachesEveryObject) {
    ConditionLogs logs;
    ParameterScene scene;
    REQUIRE(scene.ready);
    DefinitionScene& definition = scene.scene;
    REQUIRE(scene.BindMarker(GivenMarker));
    REQUIRE(scene.Parameter(2, "Price", Kind::Int32) && scene.Parameter(3, "Enabled", Kind::Bool) &&
            scene.Parameter(4, "Offset", Kind::Struct, TypeIdOf<Vec3d>()) &&
            scene.Parameter(5, "Tags", Kind::Struct, TypeIdOf<tags::TagSet>()));
    PropertyBag& parameters = scene.Parameters();
    const Vec3d offset(1.0, 2.0, 3.0);
    tags::TagSet sit(definition.env.allocator);
    REQUIRE(definition.AddTag(sit, "Sit"));
    REQUIRE(parameters.SetInt64("Price", 30));
    REQUIRE(parameters.SetStruct("Offset", TypeIdOf<Vec3d>(), &offset));
    REQUIRE(parameters.SetStruct("Tags", TypeIdOf<tags::TagSet>(), &sit));

    const TypeId slotType = TypeIdOf<SmartObjectSlotDefinition>();
    REQUIRE(definition.AddData(definition.Definition()->definitionData, 4));
    REQUIRE(Bind(definition, 2, scene.slot,
                 {{slotType, "definitionData", 0}, {TypeIdOf<TestSlotData>(), "price"}}));
    REQUIRE(Bind(definition, 2, definition.definition,
                 {{TypeIdOf<SmartObjectDefinition>(), "definitionData", 0},
                  {TypeIdOf<TestSlotData>(), "price"}}));
    REQUIRE(Bind(definition, 3, scene.slot, {{slotType, "enabled"}}));
    REQUIRE(Bind(definition, 4, scene.slot, {{slotType, "offset"}}));
    REQUIRE(Bind(definition, 5, scene.slot, {{slotType, "activityTags"}}));

    const uint32 before = definition.registry.Stats().liveObjects;
    auto built = definition.Build();
    REQUIRE(built);
    const SmartObjectTemplate& output = *built.Value();
    REQUIRE(output.Slots().Size() == 1);
    const SmartObjectTemplate::Slot& slot = output.Slots()[0];
    CHECK(ParameterScene::MarkerIn(built) == GivenMarker);
    CHECK(slot.definitionData[0].Get<TestSlotData>()->price == 30);
    CHECK(output.DefinitionData()[0].Get<TestSlotData>()->price == 30);
    CHECK(!slot.enabled && slot.local.translation == offset);
    CHECK(slot.activityTags.HasExact(definition.tags.dictionary.Find("Sit")));
    CHECK(slot.id == scene.Slot().id && output.Parameters().Descs().Size() == 5);

    // 원래 정의는 그대로이고 임시 사본은 남지 않는다.
    CHECK(scene.Slot().enabled && scene.Slot().offset == Vec3d{});
    CHECK(scene.Slot().activityTags.tags.IsEmpty());
    CHECK(scene.Slot().definitionData[0].Get<TestSlotData>()->price == 2);
    CHECK(definition.Get<TestSlotBehavior>(scene.behavior)->marker == FieldMarker);
    CHECK(definition.registry.Stats().liveObjects == before);
    CHECK(definition.Issues().IsEmpty());
    CHECK(definition.registry.Stats().liveObjects == before && logs.Total() == 0);
}

// 조건의 필드에도 닿는다. 값이 참이면 조건이 만들기를 거부한다.
TEST(SmartObjectParameter_ReachesConditions) {
    for (const bool refuse : {false, true}) {
        ConditionLogs logs;
        ParameterScene scene;
        TestConditionProbe probe(scene.scene.env.allocator);
        const ObjectHandle condition = scene.scene.Sub<TestWorldCondition>();
        REQUIRE(scene.ready && scene.scene.AddSchema() && !condition.IsNull());
        // 임시 사본의 조건에는 probe가 없으므로 probe를 쓰지 않는 조건으로 만든다.
        scene.scene.Get<TestWorldCondition>(condition)->hasSmallState = true;
        REQUIRE(scene.scene.Add(scene.slot, &SmartObjectSlotDefinition::selectionConditions,
                                condition));
        REQUIRE(scene.Parameter(Marker, "Refuse", Kind::Bool) &&
                scene.Parameters().SetBool("Refuse", refuse));
        REQUIRE(
            Bind(scene.scene, Marker, condition, {{TypeIdOf<TestWorldCondition>(), "failCreate"}}));
        const auto built = scene.scene.Build();
        CHECK(built.IsOk() == !refuse);
        CHECK((logs.Total() == 0) == !refuse);
    }
}

// 배열의 원소 하나와, 매개변수 struct 안의 멤버도 된다. 뒤의 binding이 앞의 결과 위에 쓴다.
TEST(SmartObjectParameter_ReachesElementsInOrder) {
    ParameterScene scene;
    REQUIRE(scene.ready);
    DefinitionScene& definition = scene.scene;
    const TypeId setType = TypeIdOf<tags::TagSet>();
    REQUIRE(scene.Parameter(Marker, "Tags", Kind::Struct, setType) &&
            scene.Parameter(Second, "Tag", Kind::Struct, TypeIdOf<tags::Tag>()));
    tags::TagSet two(definition.env.allocator);
    const tags::Tag guard = definition.tags.Tag("Guard");
    REQUIRE(definition.AddTag(two, "Sit") && definition.AddTag(two, "Sleep"));
    REQUIRE(scene.Parameters().SetStruct("Tags", setType, &two));
    REQUIRE(scene.Parameters().SetStruct("Tag", TypeIdOf<tags::Tag>(), &guard));
    const TypeId slotType = TypeIdOf<SmartObjectSlotDefinition>();
    REQUIRE(Bind(definition, Marker, scene.slot, {{slotType, "activityTags"}}));
    REQUIRE(
        Bind(definition, Second, scene.slot, {{slotType, "activityTags"}, {setType, "tags", 0}}));
    // Tags의 둘째 태그를 실행 태그에 넣는다. 목록 전체를 원소 하나짜리로 바꾸는 것은 아니다.
    REQUIRE(definition.AddTag(scene.Slot().runtimeTags, "Player"));
    REQUIRE(BindPath(definition,
                     {{{}, {}, PropertyBindingNoIndex, ParameterId(Marker)}, {setType, "tags", 1}},
                     scene.slot, {{slotType, "runtimeTags"}, {setType, "tags", 0}}));
    const auto built = definition.Build();
    REQUIRE(built);
    const SmartObjectTemplate::Slot& slot = built.Value()->Slots()[0];
    const auto has = [&](const tags::TagIdSet& set, StringView name) noexcept {
        return set.HasExact(definition.tags.dictionary.Find(name));
    };
    CHECK(slot.activityTags.Tags().Size() == 2 && has(slot.activityTags, "Guard") &&
          has(slot.activityTags, "Sleep"));
    CHECK(slot.runtimeTags.Tags().Size() == 1 && has(slot.runtimeTags, "Sleep"));
}

TEST(SmartObjectParameter_ConvertsNumbers) {
    ParameterScene scene;
    REQUIRE(scene.ready && scene.Parameter(Marker, "Marker", Kind::Float64) &&
            scene.Parameters().SetFloat64("Marker", 2.9));
    REQUIRE(Bind(scene.scene, Marker, scene.behavior, {{TypeIdOf<TestSlotBehavior>(), "marker"}}));
    CHECK(ParameterScene::MarkerIn(scene.scene.Build()) == 2);
}

// 고른 값만 바꾸고 나머지는 정의의 기본값이다.
TEST(SmartObjectParameter_MergesOnlyOverrides) {
    ConditionLogs logs;
    ParameterScene scene;
    REQUIRE(scene.ready && scene.BindMarker(GivenMarker));
    DefinitionScene& definition = scene.scene;
    const auto build = [&](const SmartObjectDefinitionParameters& changes) noexcept {
        auto merged =
            MergeSmartObjectParameters(definition.registry, definition.access,
                                       definition.definition, changes, definition.env.allocator);
        return merged ? ParameterScene::MarkerIn(BuildSmartObjectTemplate(
                            definition.registry, definition.access, definition.definition,
                            definition.tags.dictionary, definition.counting, &merged.Value()))
                      : 0;
    };

    SmartObjectDefinitionParameters changes(definition.env.allocator);
    CHECK(build(changes) == GivenMarker);
    REQUIRE(AddParameter(definition, changes.values, Marker, "Marker", Kind::Int32) &&
            changes.values.SetInt64("Marker", OtherMarker));
    // 값이 있어도 고르지 않으면 기본값이다.
    CHECK(build(changes) == GivenMarker);
    REQUIRE(changes.overrides.TryPushBack(ParameterId(Marker)));
    CHECK(build(changes) == OtherMarker && logs.Total() == 0);

    // 묶음에 없는 id와 정의에 없는 id는 하나씩 알린다.
    REQUIRE(AddParameter(definition, changes.values, 8, "Gone", Kind::Int32));
    REQUIRE(changes.overrides.TryPushBack(ParameterId(8)) &&
            changes.overrides.TryPushBack(ParameterId(9)));
    CHECK(build(changes) == OtherMarker);
    CHECK(logs.Count(LogLevel::Warning, SkippedWarning) == 2 && logs.Total() == 2);

    // 형식이 바뀐 값은 쓰지 않는다.
    SmartObjectDefinitionParameters retyped(definition.env.allocator);
    REQUIRE(AddParameter(definition, retyped.values, Marker, "Marker", Kind::String) &&
            retyped.overrides.TryPushBack(ParameterId(Marker)));
    CHECK(build(retyped) == GivenMarker);
    CHECK(logs.Count(LogLevel::Warning, SkippedWarning) == 3);

    // 다른 struct도 그렇다. 묶음을 다시 만들기 전에 거르므로 그 형식이 없어졌어도 된다.
    SmartObjectDefinitionParameters otherStruct(definition.env.allocator);
    REQUIRE(AddParameter(definition, otherStruct.values, Marker, "Marker", Kind::Struct,
                         TypeIdOf<Vec3d>()) &&
            otherStruct.overrides.TryPushBack(ParameterId(Marker)));
    CHECK(build(otherStruct) == GivenMarker);
    CHECK(logs.Count(LogLevel::Warning, SkippedWarning) == 4);
}

// 하위 객체가 그래프의 기본 한도보다 많은 정의도 binding을 쓸 수 있다.
TEST(SmartObjectParameter_ManySlots) {
    ParameterScene scene;
    REQUIRE(scene.ready && scene.BindMarker(GivenMarker));
    REQUIRE(scene.scene.Add(scene.scene.definition, &SmartObjectDefinition::defaultBehaviors,
                            scene.scene.Behavior<TestSlotBehavior>(FieldMarker)));
    const uint32 count = ObjectGraphLimits{}.maxObjects + 1;
    for (uint32 index = 1; index < count; ++index) {
        REQUIRE(!scene.scene.Slot(index + 1).IsNull());
    }

    const auto built = scene.scene.Build();
    REQUIRE(built);
    CHECK(built.Value()->Slots().Size() == count);
    CHECK(ParameterScene::MarkerIn(built) == GivenMarker);
}

// 만드는 중에 할당에 실패하면 사본을 주지 않고, 정의를 복제한 것도 남기지 않는다.
TEST(SmartObjectParameter_AllocationFailures) {
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < MaxAttempts; ++attempt) {
        ParameterScene scene;
        REQUIRE(scene.ready && scene.BindMarker(GivenMarker));
        const uint32 before = scene.scene.registry.Stats().liveObjects;
        const int64 live = scene.scene.counting.live;
        scene.scene.counting.FailFrom(attempt);
        const auto built = scene.scene.Build();
        finished = scene.scene.counting.attempts < attempt;
        scene.scene.counting.FailFrom(0);
        CHECK(built.IsOk() == finished);
        CHECK(built || built.Error() == ErrorCode::OutOfMemory);
        CHECK(built || scene.scene.counting.live == live);
        CHECK(scene.scene.registry.Stats().liveObjects == before);
    }

    CHECK(finished);
}

// binding이 없으면 값은 실행 사본에만 있고 정의를 복제하지 않는다.
TEST(SmartObjectParameter_WithoutBindings) {
    ParameterScene scene;
    REQUIRE(scene.ready && scene.Parameter(Marker, "Marker", Kind::Int32) &&
            scene.Parameters().SetInt64("Marker", GivenMarker));
    const auto built = scene.scene.Build();
    REQUIRE(built);
    CHECK(ParameterScene::MarkerIn(built) == FieldMarker);
    const auto value = built.Value()->Parameters().GetInt64("Marker");
    CHECK(value && value.Value() == GivenMarker);
}

TEST(SmartObjectParameter_ReportsBadBindings) {
    const BadBinding cases[] = {
        {IssueKind::UnknownParameter,
         [](ParameterScene& scene) noexcept {
             return Bind(scene.scene, 9, scene.behavior,
                         {{TypeIdOf<TestSlotBehavior>(), "marker"}});
         }},
        {IssueKind::UnknownParameter,
         [](ParameterScene& scene) noexcept {
             return BindPath(scene.scene, {}, scene.behavior,
                             {{TypeIdOf<TestSlotBehavior>(), "marker"}});
         }},
        {IssueKind::InvalidBindingTarget,
         [](ParameterScene& scene) noexcept {
             return Bind(scene.scene, Marker, ObjectHandle{},
                         {{TypeIdOf<TestSlotBehavior>(), "marker"}});
         }},
        // 정의 밖의 객체다.
        {IssueKind::InvalidBindingTarget,
         [](ParameterScene& scene) noexcept {
             return Bind(scene.scene, Marker, scene.scene.package.Handle(),
                         {{TypeIdOf<TestSlotBehavior>(), "marker"}});
         }},
        {IssueKind::InvalidBindingPath,
         [](ParameterScene& scene) noexcept {
             return Bind(scene.scene, Marker, scene.behavior, {});
         }},
        // 자리에는 행동의 필드가 없다.
        {IssueKind::InvalidBindingPath,
         [](ParameterScene& scene) noexcept {
             return Bind(scene.scene, Marker, scene.slot,
                         {{TypeIdOf<TestSlotBehavior>(), "marker"}});
         }},
        // 없는 원소와 음수 번호다.
        {IssueKind::InvalidBindingPath,
         [](ParameterScene& scene) noexcept {
             return Bind(scene.scene, Marker, scene.slot,
                         {{TypeIdOf<SmartObjectSlotDefinition>(), "definitionData", 5},
                          {TypeIdOf<TestSlotData>(), "price"}});
         }},
        {IssueKind::InvalidBindingPath,
         [](ParameterScene& scene) noexcept {
             return Bind(scene.scene, Marker, scene.slot,
                         {{TypeIdOf<SmartObjectSlotDefinition>(), "definitionData", -2},
                          {TypeIdOf<TestSlotData>(), "price"}});
         }},
        // 담긴 struct가 다르다.
        {IssueKind::InvalidBindingPath,
         [](ParameterScene& scene) noexcept {
             (void)scene.scene.AddSlotData<SmartObjectSlotLink>(scene.slot);
             scene.Slot().definitionData[1].Get<SmartObjectSlotLink>()->linkedSlotId =
                 scene.Slot().id;
             return Bind(scene.scene, Marker, scene.slot,
                         {{TypeIdOf<SmartObjectSlotDefinition>(), "definitionData", 1},
                          {TypeIdOf<TestSlotData>(), "price"}});
         }},
#if ROCKS_WITH_EDITOR_DATA
        // 쿠킹한 정의에 없는 필드다.
        {IssueKind::InvalidBindingPath,
         [](ParameterScene& scene) noexcept {
             return scene.Parameter(Second, "Name", Kind::Name) &&
                    Bind(scene.scene, Second, scene.slot,
                         {{TypeIdOf<SmartObjectSlotDefinition>(), "name"}});
         }},
#endif
        {IssueKind::ReservedBindingTarget,
         [](ParameterScene& scene) noexcept {
             return Bind(scene.scene, Marker, scene.slot,
                         {{TypeIdOf<SmartObjectSlotDefinition>(), "id"}});
         }},
        {IssueKind::ReservedBindingTarget,
         [](ParameterScene& scene) noexcept {
             return Bind(scene.scene, Marker, scene.scene.definition,
                         {{TypeIdOf<SmartObjectDefinition>(), "parameters"}});
         }},
        {IssueKind::ReservedBindingTarget,
         [](ParameterScene& scene) noexcept {
             return Bind(scene.scene, Marker, scene.scene.definition,
                         {{TypeIdOf<SmartObjectDefinition>(), "parameterBindings"}});
         }},
        {IssueKind::ReservedBindingTarget,
         [](ParameterScene& scene) noexcept {
             return Bind(scene.scene, Marker, scene.scene.definition,
                         {{TypeIdOf<SmartObjectDefinition>(), "conditionSchema"}});
         }},
        {IssueKind::IncompatibleBinding,
         [](ParameterScene& scene) noexcept {
             return Bind(scene.scene, Marker, scene.slot,
                         {{TypeIdOf<SmartObjectSlotDefinition>(), "activityTags"}});
         }},
        // 하위 객체의 목록은 바꾸지 못한다.
        {IssueKind::IncompatibleBinding,
         [](ParameterScene& scene) noexcept {
             return Bind(scene.scene, Marker, scene.slot,
                         {{TypeIdOf<SmartObjectSlotDefinition>(), "behaviors"}});
         }},
        // 조건 스키마는 값을 바꿀 수 있는 객체가 아니다.
        {IssueKind::ReservedBindingTarget,
         [](ParameterScene& scene) noexcept {
             return scene.scene.AddSchema() &&
                    Bind(scene.scene, Marker, scene.scene.Definition()->conditionSchema.Handle(),
                         {{TypeIdOf<TestSlotBehavior>(), "marker"}});
         }},
        // 값의 검증이 거부한다.
        {IssueKind::RejectedBindingValue,
         [](ParameterScene& scene) noexcept {
             (void)scene.scene.AddSlotData<smart_object_fixture::TestCheckedData>(scene.slot);
             return scene.Parameter(Second, "Level", Kind::Int32) &&
                    scene.Parameters().SetInt64("Level", -1).IsOk() &&
                    Bind(scene.scene, Second, scene.slot,
                         {{TypeIdOf<SmartObjectSlotDefinition>(), "definitionData", 1},
                          {TypeIdOf<smart_object_fixture::TestCheckedData>(), "level"}});
         }},
        {IssueKind::RepeatedBinding,
         [](ParameterScene& scene) noexcept {
             return Bind(scene.scene, Marker, scene.behavior,
                         {{TypeIdOf<TestSlotBehavior>(), "marker"}});
         }},
    };

    for (const BadBinding& bad : cases) {
        ConditionLogs logs;
        ParameterScene scene;
        // 0번은 맞는 binding이다.
        REQUIRE(scene.ready && scene.BindMarker(GivenMarker) && bad.make(scene));
        const uint32 before = scene.scene.registry.Stats().liveObjects;
        const Array<SmartObjectDefinitionIssue> issues = scene.scene.Issues();
        REQUIRE(issues.Size() == 1);
        CHECK(issues[0].kind == bad.kind && issues[0].item == 1);
        CHECK(issues[0].slot == SmartObjectDefinitionIssue::NoSlot && logs.Total() == 0);
        const auto built = scene.scene.Build();
        CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
        CHECK(logs.Total() == 1 && scene.scene.registry.Stats().liveObjects == before);
    }
}

// World의 객체를 가리키는 값은 에셋마다 나누는 실행 사본에 둘 수 없다.
TEST(SmartObjectParameter_RefusesWorldObjects) {
    ParameterScene scene;
    REQUIRE(scene.ready && scene.Parameter(Marker, "Marker", Kind::Int32) &&
            scene.Parameter(2, "Object", Kind::Object, TypeIdOf<SmartObjectSlotDefinition>()) &&
            scene.Parameter(3, "User", Kind::Struct, TypeIdOf<SmartObjectActorUser>()));
    const Array<SmartObjectDefinitionIssue> issues = scene.scene.Issues();
    REQUIRE(issues.Size() == 2);
    for (uint32 index = 0; index < 2; ++index) {
        CHECK(issues[index].kind == IssueKind::UnsupportedParameter);
        CHECK(issues[index].item == index + 1);
    }
}

// 검사는 매개변수를 넣은 결과를 본다. 복제할 수 없는 정의는 원래 정의의 잘못을 알린다.
TEST(SmartObjectParameter_ChecksTheResult) {
    {
        ParameterScene scene;
        const Vec3d broken(platform::PlatformMath::Infinity<double>(), 0.0, 0.0);
        REQUIRE(scene.ready && scene.Parameter(Marker, "Offset", Kind::Struct, TypeIdOf<Vec3d>()) &&
                scene.Parameters().SetStruct("Offset", TypeIdOf<Vec3d>(), &broken));
        REQUIRE(Bind(scene.scene, Marker, scene.slot,
                     {{TypeIdOf<SmartObjectSlotDefinition>(), "offset"}}));
        const Array<SmartObjectDefinitionIssue> issues = scene.scene.Issues();
        REQUIRE(issues.Size() == 1);
        CHECK((issues[0] == SmartObjectDefinitionIssue{IssueKind::InvalidSlotTransform, 0, 0}));
    }

    {
        ParameterScene scene;
        const ObjectHandle gone = scene.scene.Slot(2);
        REQUIRE(scene.ready && scene.BindMarker(GivenMarker) && scene.scene.Destroy(gone));
        const Array<SmartObjectDefinitionIssue> issues = scene.scene.Issues();
        REQUIRE(!issues.IsEmpty());
        CHECK(issues[0].kind == IssueKind::UnreadableSlot && issues[0].slot == 1);
    }
}

} // namespace smart_object_parameter_tests_file

} // namespace rocks::test
