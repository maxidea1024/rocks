#include "StateTreeBagTestSupport.h"
#include "StateTreeBindingTestSupport.h"
#include "StateTreeCompileMessages.h"
#include "StateTreeExecTestSupport.h"

#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <StateTree/Execution/StateTreeObjectAccess.h>
#include <StateTree/Execution/StateTreeStartParameters.h>
#include <StateTree/StateTreeObjectHop.h>
#include <StateTreeTestFixtures/BindingReferenceOutputData.generated.h>
#include <StateTreeTestFixtures/BindingReferenceOutputData.h>
#include <StateTreeTestFixtures/BindingUsageData.generated.h>
#include <StateTreeTestFixtures/BindingUsageData.h>
#include <StateTreeTestFixtures/PropertyRefData.generated.h>
#include <StateTreeTestFixtures/PropertyRefData.h>
#include <StateTreeTestFixtures/PropertyRefTask.generated.h>
#include <StateTreeTestFixtures/PropertyRefTask.h>
#include <StateTreeTestFixtures/TestContextObject.generated.h>
#include <StateTreeTestFixtures/TestContextObject.h>
#include <StateTreeTestFixtures/TestLinkedObject.generated.h>
#include <StateTreeTestFixtures/TestLinkedObject.h>
#include <StateTreeTestFixtures/TestStrongInstanceData.generated.h>
#include <StateTreeTestFixtures/TestStrongInstanceData.h>

// 객체의 멤버로 들어가는 binding 시험이다(Docs/Design/StateTree 12.10절, SR6f): 값·bit·enum·struct·
// 배열 원소·getter 필드 읽기와 변환, 강한·약한·Soft 참조를 지나는 경로, 노드 값의 약한 참조에서
// 시작하는 경로, 매개변수 묶음의 참조와 짧은 배열, 파생 클래스 지정, 객체와 ObjectRef → Weak·Soft,
// 매번 새로 읽기, 없는 객체·다른 클래스·유효하지 않은 객체 건너뜀, 객체 접근 요구, 컴파일 오류,
// 할당 실패.
namespace rocks::test {

namespace state_tree_binding_object_tests_file {

namespace {

using state_tree_binding_test::BatchCopies;
using state_tree_binding_test::Bind;
using state_tree_binding_test::BindingNode;
using state_tree_binding_test::FieldOf;
using state_tree_binding_test::MakeValuesTree;
using state_tree_binding_test::NodeId;
using state_tree_binding_test::NodeOf;
using state_tree_binding_test::Segment;
using state_tree_binding_test::ValuesField;
using state_tree_binding_test::ValuesTree;
using state_tree_exec_test::ExecRun;
using state_tree_fixture::BindingReferenceOutputData;
using state_tree_fixture::BindingTask;
using state_tree_fixture::BindingUsageData;
using state_tree_fixture::BindingValues;
using state_tree_fixture::PropertyRefData;
using state_tree_fixture::PropertyRefTask;
using state_tree_fixture::TestContextEnum;
using state_tree_fixture::TestContextObject;
using state_tree_fixture::TestContextValue;
using state_tree_fixture::TestLinkedObject;
using state_tree_fixture::TestStrongInstanceData;
using state_tree_parameter_test::BagField;
using state_tree_parameter_test::BagMember;
using state_tree_parameter_test::MakeBag;
using Requirement = StateTreeExternalDataRequirement;
using Status = StateTreeRunStatus;

constexpr const char* SkippedTemplate = "State Tree ({Asset}) copy {Index} skipped: {Reason}";
constexpr const char* UnreadableTemplate =
    "State Tree ({Asset}) copy {Index} could not read an object: {Code}";
constexpr const char* FailedTemplate = "State Tree ({Asset}) copy {Index} failed: {Code}";
constexpr const char* NoAccessTemplate = "State Tree ({Asset}) needs object access ({Code})";
constexpr const char* BadClassTemplate =
    "State Tree ({Asset}) {Owner}: binding can't continue into {Source} as class ({Id})";
constexpr const char* UnresolvedTemplate =
    "State Tree ({Asset}) {Owner}: failed to resolve binding path {Path}: {Reason}";
constexpr const char* ReferenceTemplate =
    "State Tree ({Asset}) {Owner}: property reference {Target} can't point into object member "
    "{Source}";
constexpr int32 FirstCount = 5;
constexpr int32 SecondCount = 6;
constexpr int32 ChangedCount = 7;
constexpr int32 InnerValue = 11;
constexpr int32 LevelValue = 4;
constexpr int32 ElementValue = 13;
constexpr int32 ContextValue = 17;
constexpr int32 KeptValue = 77;
constexpr float DeltaSeconds = 0.1f;

template <class T>
Guid ClassField(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

StateTreeBindingSegment Linked(StringView name, int32 index = StateTreeBindingNoIndex,
                               TypeId instanced = TypeId{}) noexcept {
    return Segment(ClassField<TestLinkedObject>(name), index, instanced);
}

// 정한 Soft 참조 하나를 로드된 것으로 답하고, 정한 객체 하나를 없는 것으로 본다.
class TestObjects final : public StateTreeObjectAccess {
public:
    using StateTreeObjectAccess::StateTreeObjectAccess;

    StateTreeObjectState Inspect(ObjectHandle object) const noexcept override {
        return object == hidden ? StateTreeObjectState::Missing
                                : StateTreeObjectAccess::Inspect(object);
    }

    Result<ObjectHandle>
    FindLoaded(const SoftObjectRef<Object>& reference) const noexcept override {
        return Result<ObjectHandle>::Success(reference.asset == loadedAsset ? loaded
                                                                            : ObjectHandle{});
    }

    AssetId loadedAsset;
    ObjectHandle loaded;
    ObjectHandle hidden;
};

// 문맥 객체 Object(TestLinkedObject), 값이 있는 evaluator와 받는 task가 있는 tree다.
struct ObjectScene {
    ObjectScene() noexcept
        : source(scene.env.allocator), target(scene.env.allocator),
          objects(scene.registry, scene.access),
          descs{{GeneratedType<TestLinkedObject>::Id(), "Object", scene.NextId(),
                 Requirement::Required}} {
        target.count = KeptValue;
        target.wide = KeptValue;
    }

    // 기본값을 채운 뒤 부른다.
    bool Make() noexcept {
        if (!scene.registered || !MakeValuesTree(scene, 1, source, target, made)) {
            return false;
        }

        scene.Schema(made.tree)->contextDescs = Span<const StateTreeExternalDataDesc>(descs);
        auto type = scene.registry.Types().Acquire(GeneratedType<TestLinkedObject>::Id());
        if (!type) {
            return false;
        }

        linkedType = Move(type.Value());
        first = NewObject<TestLinkedObject>("First");
        second = NewObject<TestLinkedObject>("Second");
        return !first.IsNull() && !second.IsNull();
    }

    template <class T>
    ObjectHandle NewObject(StringView name) noexcept {
        return asset_test::Make<T>(scene.registry, GeneratedType<T>::Id(), made.tree, name);
    }

    TestLinkedObject& Linked(ObjectHandle object) noexcept {
        return *scene.Get<TestLinkedObject>(object);
    }

    template <usize N>
    bool FromObject(const StateTreeBindingSegment (&path)[N], StringView field) noexcept {
        return From(descs[0].id, path, field);
    }

    template <usize N>
    bool From(const Guid& sourceId, const StateTreeBindingSegment (&path)[N],
              StringView field) noexcept {
        const StateTreeBindingSegment to[] = {Segment(ValuesField(scene, field))};
        return Bind(scene, made.tree, sourceId, Span<const StateTreeBindingSegment>(path),
                    made.task, Span<const StateTreeBindingSegment>(to));
    }

    bool SetNext(ObjectHandle owner, ObjectHandle next) noexcept {
        return scene.registry.SetReference(scene.access, owner, Linked(owner).next, next).IsOk();
    }

    state_tree_test::TreeScene scene;
    BindingValues source;
    BindingValues target;
    TestObjects objects;
    StateTreeExternalDataDesc descs[1];
    ValuesTree made;
    // 문맥 객체의 형식이다. view가 빌리므로 실행보다 오래 산다.
    TypeLease linkedType;
    ObjectHandle first;
    ObjectHandle second;
};

// 문맥 객체와 객체 접근을 준 실행이다.
struct ObjectRun : ExecRun {
    ObjectRun(ObjectScene& tree, SharedPtr<const StateTreeTemplate> templ,
              Allocator& allocator) noexcept
        : ExecRun(Move(templ), allocator), task(tree.made.task) {
        ready = ready && context.SetContextDataByName(
                             "Object", StateTreeDataView::Object(tree.linkedType, tree.first));
        context.SetObjectAccess(&tree.objects);
    }

    BindingValues* Values() noexcept {
        return static_cast<BindingValues*>(
            data.GetMutable(NodeOf(*data.Template(), task).InstanceDataHandle()));
    }

    Guid task;
};

} // namespace

TEST(StateTreeBindingObject_ReadsFields) {
    ObjectScene tree;
    REQUIRE(tree.Make());
    TestLinkedObject& first = tree.Linked(tree.first);
    first.count = FirstCount;
    first.ready = 1;
    first.mode = TestContextEnum::Second;
    first.inner.value = InnerValue;
    first.level = LevelValue;
    first.value = ContextValue;
    REQUIRE(first.counts.TryPushBack(1));
    REQUIRE(first.counts.TryPushBack(ElementValue));
    const Guid value = FieldOf(tree.scene, GeneratedType<TestContextValue>::Id(), "value");
    const StateTreeBindingSegment count[] = {Linked("count")};
    const StateTreeBindingSegment ready[] = {Linked("ready")};
    const StateTreeBindingSegment mode[] = {Linked("mode")};
    const StateTreeBindingSegment inner[] = {Linked("inner")};
    const StateTreeBindingSegment innerValue[] = {Linked("inner"), Segment(value)};
    const StateTreeBindingSegment counts[] = {Linked("counts")};
    const StateTreeBindingSegment element[] = {Linked("counts", 1)};
    const StateTreeBindingSegment level[] = {Linked("level")};
    const StateTreeBindingSegment inherited[] = {Segment(ClassField<TestLinkedObject>("value"))};
    REQUIRE(tree.FromObject(count, "count"));
    REQUIRE(tree.FromObject(ready, "flag"));
    REQUIRE(tree.FromObject(mode, "mode"));
    REQUIRE(tree.FromObject(inner, "inner"));
    REQUIRE(tree.FromObject(innerValue, "wide"));
    REQUIRE(tree.FromObject(counts, "ratios"));
    REQUIRE(tree.FromObject(element, "amount"));
    REQUIRE(tree.FromObject(level, "precise"));
    const StateTreeBindingSegment fixed[] = {Segment(ValuesField(tree.scene, "fixed"), 0)};
    REQUIRE(Bind(tree.scene, tree.made.tree, tree.descs[0].id,
                 Span<const StateTreeBindingSegment>(inherited), tree.made.task,
                 Span<const StateTreeBindingSegment>(fixed)));
    auto built = tree.scene.Build(tree.made.tree);
    REQUIRE(built);
    CHECK(built.Value()->NeedsObjectAccess());
    for (const StateTreePropertyCopy& copy : built.Value()->Copies()) {
        REQUIRE(copy.objectHopsCount == 1);
        const StateTreeObjectHop& hop = built.Value()->ObjectHops()[copy.objectHopsBegin];
        CHECK(hop.reference == ValueKind::Opaque);
        CHECK(hop.classType == GeneratedType<TestLinkedObject>::Id());
    }

    ObjectRun run(tree, built.Value(), tree.scene.env.allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    const BindingValues* values = run.Values();
    REQUIRE(values != nullptr);
    CHECK(values->count == FirstCount);
    CHECK(values->flag);
    CHECK(values->mode == TestContextEnum::Second);
    CHECK(values->inner.value == InnerValue);
    CHECK(values->wide == InnerValue);
    REQUIRE(values->ratios.Size() == 2);
    CHECK(values->ratios[1] == ElementValue);
    CHECK(values->amount == ElementValue);
    CHECK(values->precise == LevelValue * TestLinkedObject::ShownScale);
    CHECK(values->fixed[0] == ContextValue);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 강한·약한·Soft 참조를 지나고, 복사마다 참조를 새로 따라간다.
TEST(StateTreeBindingObject_FollowsReferences) {
    ObjectScene tree;
    REQUIRE(tree.Make());
    const AssetId softAsset = asset_test::FixedId(0x5351);
    TestLinkedObject& first = tree.Linked(tree.first);
    first.count = FirstCount;
    tree.Linked(tree.second).count = SecondCount;
    first.links[1] = WeakObjectRef<TestLinkedObject>(tree.second);
    REQUIRE(first.soft.TryAssign(softAsset, StringView()));
    REQUIRE(tree.SetNext(tree.first, tree.second));
    REQUIRE(tree.SetNext(tree.second, tree.first));
    tree.objects.loadedAsset = softAsset;
    tree.objects.loaded = tree.second;
    const StateTreeBindingSegment strong[] = {Linked("next"), Linked("count")};
    const StateTreeBindingSegment twice[] = {Linked("next"), Linked("next"), Linked("count")};
    const StateTreeBindingSegment weak[] = {Linked("links", 1), Linked("count")};
    const StateTreeBindingSegment soft[] = {Linked("soft"), Linked("count")};
    REQUIRE(tree.FromObject(strong, "count"));
    REQUIRE(tree.FromObject(twice, "wide"));
    REQUIRE(tree.FromObject(weak, "amount"));
    REQUIRE(tree.FromObject(soft, "precise"));
    auto built = tree.scene.Build(tree.made.tree);
    REQUIRE(built);
    ObjectRun run(tree, built.Value(), tree.scene.env.allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    const BindingValues* values = run.Values();
    REQUIRE(values != nullptr);
    CHECK(values->count == SecondCount);
    CHECK(values->wide == FirstCount);
    CHECK(values->amount == SecondCount);
    CHECK(values->precise == SecondCount);

    // 참조를 바꾸면 다음 복사가 새 객체를 읽는다.
    const ObjectHandle third = tree.NewObject<TestLinkedObject>("Third");
    REQUIRE(!third.IsNull());
    tree.Linked(third).count = ChangedCount;
    REQUIRE(tree.SetNext(tree.first, third));
    REQUIRE(run.context.Tick(DeltaSeconds) == Status::Running);
    values = run.Values();
    REQUIRE(values != nullptr);
    CHECK(values->count == ChangedCount);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 노드 값의 약한 참조에서 객체로 들어간다. 참조의 클래스보다 파생인 멤버는 세그먼트에 클래스를
// 적는다.
TEST(StateTreeBindingObject_StartsFromNodeValues) {
    ObjectScene tree;
    REQUIRE(tree.Make());
    tree.Linked(tree.first).count = FirstCount;
    // 기본값은 복사 전에 바뀌지 않으므로 문맥 객체를 evaluator 값으로 받는다.
    const StateTreeBindingSegment owner[] = {Segment(ValuesField(tree.scene, "owner"))};
    REQUIRE(Bind(tree.scene, tree.made.tree, tree.descs[0].id, {}, tree.made.evaluator,
                 Span<const StateTreeBindingSegment>(owner)));
    const TypeId linked = GeneratedType<TestLinkedObject>::Id();
    const StateTreeBindingSegment derived[] = {
        Segment(ValuesField(tree.scene, "owner"), StateTreeBindingNoIndex, linked),
        Linked("count")};
    REQUIRE(tree.From(tree.made.evaluator, derived, "count"));
    auto built = tree.scene.Build(tree.made.tree);
    REQUIRE(built);
    const auto copies =
        BatchCopies(*built.Value(), NodeOf(*built.Value(), tree.made.task).BindingsBatch());
    REQUIRE(copies.Size() == 1 && copies[0].objectHopsCount == 1);
    const StateTreeObjectHop& hop = built.Value()->ObjectHops()[copies[0].objectHopsBegin];
    CHECK(hop.reference == ValueKind::WeakObjectReference);
    CHECK(hop.classType == linked);
    CHECK(copies[0].sourceType == GeneratedType<BindingValues>::Id());

    ObjectRun run(tree, built.Value(), tree.scene.env.allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    REQUIRE(run.Values() != nullptr);
    CHECK(run.Values()->count == FirstCount);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 매개변수 묶음의 칸에 든 참조에서 시작한다. 빈 참조와 배열에 없는 원소는 그 복사만 건너뛴다.
TEST(StateTreeBindingObject_StartsFromParameters) {
    ObjectScene tree;
    REQUIRE(tree.Make());
    tree.Linked(tree.first).count = FirstCount;
    tree.Linked(tree.second).count = SecondCount;
    const AssetId softAsset = asset_test::FixedId(0x5352);
    tree.objects.loadedAsset = softAsset;
    tree.objects.loaded = tree.second;
    const TypeId linked = GeneratedType<TestLinkedObject>::Id();
    const BagMember members[] = {
        {"Target", PropertyBagPropertyType::Object, linked},
        {"Asset", PropertyBagPropertyType::SoftObject, linked},
        {"Others", PropertyBagPropertyType::Object, linked, PropertyBagContainerType::Array}};
    PropertyBag defaults;
    PropertyBag given;
    REQUIRE(MakeBag(tree.scene.registry.Types(), tree.scene.env.allocator, members, defaults));
    REQUIRE(MakeBag(tree.scene.registry.Types(), tree.scene.env.allocator, members, given));
    FieldValue target(tree.scene.env.allocator);
    target.kind = ValueKind::WeakObjectReference;
    target.reference = tree.first;
    REQUIRE(given.SetValue("Target", target));
    FieldValue asset(tree.scene.env.allocator);
    asset.kind = ValueKind::SoftObjectReference;
    asset.guid = softAsset.value;
    REQUIRE(given.SetValue("Asset", asset));

    StateTree* const data = tree.scene.Get<StateTree>(tree.made.tree);
    REQUIRE(data != nullptr);
    data->parameters = Move(defaults);
    data->parametersId = tree.scene.NextId();
    const StateTreeBindingSegment weak[] = {Segment(BagField(0)), Linked("count")};
    const StateTreeBindingSegment soft[] = {Segment(BagField(1)), Linked("count")};
    const StateTreeBindingSegment element[] = {Segment(BagField(2), 0), Linked("count")};
    REQUIRE(tree.From(data->parametersId, weak, "amount"));
    REQUIRE(tree.From(data->parametersId, soft, "precise"));
    REQUIRE(tree.From(data->parametersId, element, "count"));
    auto built = tree.scene.Build(tree.made.tree);
    REQUIRE(built);

    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    {
        ObjectRun run(tree, built.Value(), tree.scene.env.allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(logs.Count(LogLevel::Debug, SkippedTemplate) == 3);
        CHECK(run.context.Stop() == Status::Stopped);
    }

    // 끝낼 때도 복사하므로(ExitState) 시작 앞의 수와 견준다.
    const uint32 skippedBefore = logs.Count(LogLevel::Debug, SkippedTemplate);
    StateTreeStartParameters parameters;
    parameters.globalParameters = &given;
    ObjectRun run(tree, built.Value(), tree.scene.env.allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start(parameters) == Status::Running);
    REQUIRE(run.Values() != nullptr);
    CHECK(run.Values()->amount == FirstCount);
    CHECK(run.Values()->precise == SecondCount);
    CHECK(run.Values()->count == KeptValue);
    CHECK(logs.Count(LogLevel::Debug, SkippedTemplate) == skippedBefore + 1);
    CHECK(logs.Count(LogLevel::Warning, UnreadableTemplate) == 0);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 객체와 그 ObjectRef 멤버를 약한 참조와 Soft 참조에 넣는다.
TEST(StateTreeBindingObject_WritesReferences) {
    ObjectScene tree;
    REQUIRE(tree.Make());
    REQUIRE(tree.SetNext(tree.first, tree.second));
    const StateTreeBindingSegment next[] = {Linked("next")};
    const StateTreeBindingSegment soft[] = {Segment(ValuesField(tree.scene, "softOwner"))};
    REQUIRE(tree.FromObject(next, "owner"));
    REQUIRE(Bind(tree.scene, tree.made.tree, tree.descs[0].id, {}, tree.made.task,
                 Span<const StateTreeBindingSegment>(soft)));
    auto built = tree.scene.Build(tree.made.tree);
    REQUIRE(built);
    ObjectRun run(tree, built.Value(), tree.scene.env.allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    const BindingValues* values = run.Values();
    REQUIRE(values != nullptr);
    CHECK(values->owner.Handle() == tree.second);
    String path(tree.scene.env.allocator);
    REQUIRE(tree.scene.registry.GetObjectPath(tree.scene.access, tree.first, path));
    CHECK(!path.View().IsEmpty());
    CHECK(values->softOwner.asset == asset_test::FixedId(state_tree_test::TreeIdBase + 1));
    CHECK(values->softOwner.objectPath.View() == path.View());

    // 빈 참조는 빈 참조로 옮긴다.
    REQUIRE(tree.SetNext(tree.first, ObjectHandle{}));
    REQUIRE(run.context.Tick(DeltaSeconds) == Status::Running);
    REQUIRE(run.Values() != nullptr);
    CHECK(run.Values()->owner.Handle().IsNull());
    CHECK(run.context.Stop() == Status::Stopped);
}

// 지날 객체가 없거나 세그먼트가 적은 클래스가 아니면 그 복사만 건너뛰고 대상 값은 그대로다.
TEST(StateTreeBindingObject_SkipsOnlyThatCopy) {
    ObjectScene tree;
    REQUIRE(tree.Make());
    tree.Linked(tree.first).count = FirstCount;
    const ObjectHandle plain = tree.NewObject<TestContextObject>("Plain");
    REQUIRE(!plain.IsNull());
    tree.Linked(tree.first).peer = WeakObjectRef<TestContextObject>(plain);
    const StateTreeBindingSegment count[] = {Linked("count")};
    const StateTreeBindingSegment empty[] = {Linked("next"), Linked("count")};
    const StateTreeBindingSegment other[] = {
        Linked("peer", StateTreeBindingNoIndex, GeneratedType<TestLinkedObject>::Id()),
        Linked("count")};
    REQUIRE(tree.FromObject(count, "amount"));
    REQUIRE(tree.FromObject(empty, "count"));
    REQUIRE(tree.FromObject(other, "wide"));
    auto built = tree.scene.Build(tree.made.tree);
    REQUIRE(built);
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ObjectRun run(tree, built.Value(), tree.scene.env.allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    REQUIRE(run.Values() != nullptr);
    CHECK(run.Values()->amount == FirstCount);
    CHECK(run.Values()->count == KeptValue);
    CHECK(run.Values()->wide == KeptValue);
    CHECK(logs.Count(LogLevel::Debug, SkippedTemplate) == 2);

    // 객체 접근이 없는 것으로 보는 객체도 건너뛴다.
    tree.Linked(tree.first).count = SecondCount;
    tree.objects.hidden = tree.first;
    REQUIRE(run.context.Tick(DeltaSeconds) == Status::Running);
    REQUIRE(run.Values() != nullptr);
    CHECK(run.Values()->amount == FirstCount);
    CHECK(run.context.Stop() == Status::Stopped);
}

TEST(StateTreeBindingObject_NeedsObjectAccess) {
    ObjectScene tree;
    REQUIRE(tree.Make());
    const StateTreeBindingSegment count[] = {Linked("count")};
    REQUIRE(tree.FromObject(count, "count"));
    auto built = tree.scene.Build(tree.made.tree);
    REQUIRE(built);
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ObjectRun run(tree, built.Value(), tree.scene.env.allocator);
    REQUIRE(run.ready);
    run.context.SetObjectAccess(nullptr);
    CHECK(run.context.Start() == Status::Failed);
    CHECK(logs.Count(LogLevel::Error, NoAccessTemplate) == 1);
}

TEST(StateTreeBindingObject_CompileErrors) {
    ObjectScene tree;
    REQUIRE(tree.Make());
    const TypeId plain = GeneratedType<TestContextObject>::Id();
    const Guid count = ClassField<TestLinkedObject>("count");
    // 없는 필드, 참조 뒤의 없는 필드, 파생이 아닌 클래스, 참조의 클래스에 없는 멤버, 맞지 않는
    // 형식.
    const StateTreeBindingSegment unknown[] = {Segment(Guid{1, 2})};
    const StateTreeBindingSegment unknownNext[] = {Linked("next"), Segment(Guid{1, 2})};
    const StateTreeBindingSegment notDerived[] = {Linked("next", StateTreeBindingNoIndex, plain),
                                                  Linked("count")};
    const StateTreeBindingSegment baseOnly[] = {Linked("peer"), Segment(count)};
    const StateTreeBindingSegment mismatch[] = {Linked("inner")};
    REQUIRE(tree.FromObject(unknown, "count"));
    REQUIRE(tree.FromObject(unknownNext, "wide"));
    REQUIRE(tree.FromObject(notDerived, "amount"));
    REQUIRE(tree.FromObject(baseOnly, "precise"));
    REQUIRE(tree.FromObject(mismatch, "flag"));
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    CHECK(!tree.scene.Build(tree.made.tree));
    CHECK(logs.Count(LogLevel::Error, UnresolvedTemplate) == 3);
    CHECK(logs.CountContaining(LogLevel::Error, "Object.next.") == 1);
    CHECK(logs.Count(LogLevel::Error, BadClassTemplate) == 1);
    CHECK(logs.CountContaining(LogLevel::Error, "can't continue into Object.next as class") == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::IncompatibleTemplate) == 1);
}

// 객체 필드에는 쓸 자리가 없다: 출력도 property ref도 묶을 수 없고, 객체에 든 property ref는
// 복사하지 못한다.
TEST(StateTreeBindingObject_RejectsWritesAndReferences) {
    ObjectScene tree;
    REQUIRE(tree.Make());
    BindingUsageData usage;
    PropertyRefData refs;
    const ObjectHandle writer =
        BindingNode<BindingTask>(tree.scene, tree.made.tree, "Writer", &usage);
    const ObjectHandle pointer =
        BindingNode<PropertyRefTask>(tree.scene, tree.made.tree, "Pointer", &refs);
    REQUIRE(tree.scene.AddTask(tree.made.root, writer));
    REQUIRE(tree.scene.AddTask(tree.made.root, pointer));
    const StateTreeBindingSegment count[] = {Linked("count")};
    const StateTreeBindingSegment held[] = {Linked("held")};
    const StateTreeBindingSegment result[] = {
        Segment(FieldOf(tree.scene, GeneratedType<BindingUsageData>::Id(), "result"))};
    const StateTreeBindingSegment required[] = {
        Segment(FieldOf(tree.scene, GeneratedType<BindingUsageData>::Id(), "required"))};
    const StateTreeBindingSegment reference[] = {
        Segment(FieldOf(tree.scene, GeneratedType<PropertyRefData>::Id(), "count"))};
    const Span<const StateTreeBindingSegment> source(count);
    REQUIRE(Bind(tree.scene, tree.made.tree, tree.descs[0].id, source,
                 NodeId<BindingTask>(tree.scene, writer),
                 Span<const StateTreeBindingSegment>(result)));
    REQUIRE(Bind(tree.scene, tree.made.tree, tree.descs[0].id, source,
                 NodeId<BindingTask>(tree.scene, writer),
                 Span<const StateTreeBindingSegment>(required)));
    REQUIRE(Bind(tree.scene, tree.made.tree, tree.descs[0].id, source,
                 NodeId<PropertyRefTask>(tree.scene, pointer),
                 Span<const StateTreeBindingSegment>(reference)));
    REQUIRE(tree.FromObject(held, "inner"));
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    CHECK(!tree.scene.Build(tree.made.tree));
    CHECK(logs.Count(LogLevel::Error, state_tree_test::OutputToObjectTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, ReferenceTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::GlobalReferenceCopyTemplate) == 1);
    CHECK(logs.CountContaining(LogLevel::Error, "object member Object.held holds") == 1);
    CHECK(logs.CountContaining(LogLevel::Error, "") == 3);
}

// 문맥 struct의 ObjectRef에는 출력하지 못한다. 그 자리는 쓰기 barrier를 지나야 바뀐다.
TEST(StateTreeBindingObject_RejectsOutputToStrongReferences) {
    ObjectScene tree;
    REQUIRE(tree.Make());
    const StateTreeExternalDataDesc strong[] = {{GeneratedType<TestStrongInstanceData>::Id(),
                                                 "Strong", tree.scene.NextId(),
                                                 Requirement::Required}};
    tree.scene.Schema(tree.made.tree)->contextDescs = Span<const StateTreeExternalDataDesc>(strong);
    const BindingReferenceOutputData outputs(tree.scene.env.allocator);
    const Guid type = GeneratedType<BindingReferenceOutputData>::Id();
    const StateTreeBindingSegment to[] = {
        Segment(FieldOf(tree.scene, GeneratedType<TestStrongInstanceData>::Id(), "target"))};
    constexpr StringView Names[] = {"weak", "soft"};
    for (const StringView name : Names) {
        const ObjectHandle writer =
            BindingNode<BindingTask>(tree.scene, tree.made.tree, name, &outputs);
        REQUIRE(tree.scene.AddTask(tree.made.root, writer));
        const StateTreeBindingSegment from[] = {Segment(FieldOf(tree.scene, type, name))};
        REQUIRE(Bind(
            tree.scene, tree.made.tree, strong[0].id, Span<const StateTreeBindingSegment>(to),
            NodeId<BindingTask>(tree.scene, writer), Span<const StateTreeBindingSegment>(from)));
    }

    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    CHECK(!tree.scene.Build(tree.made.tree));
    CHECK(logs.Count(LogLevel::Error, state_tree_test::IncompatibleTemplate) == 2);
    CHECK(logs.CountContaining(LogLevel::Error, "") == 2);
}

// 복사 도중의 할당 실패는 tree를 실패로 끝내고 새는 것이 없다.
TEST(StateTreeBindingObject_AllocationFailure) {
    ObjectScene tree;
    REQUIRE(tree.Make());
    REQUIRE(tree.Linked(tree.first).counts.TryPushBack(1));
    const StateTreeBindingSegment counts[] = {Linked("counts")};
    const StateTreeBindingSegment soft[] = {Segment(ValuesField(tree.scene, "softOwner"))};
    REQUIRE(tree.FromObject(counts, "ratios"));
    REQUIRE(Bind(tree.scene, tree.made.tree, tree.descs[0].id, {}, tree.made.task,
                 Span<const StateTreeBindingSegment>(soft)));
    auto built = tree.scene.Build(tree.made.tree);
    REQUIRE(built);
    state_tree_test::TreeLiveAllocator live(tree.scene.env.allocator);
    uint64 needed = 0;
    {
        ObjectRun run(tree, built.Value(), live);
        REQUIRE(run.ready);
        live.FailFrom(0);
        REQUIRE(run.context.Start() == Status::Running);
        REQUIRE(run.context.Stop() == Status::Stopped);
        needed = live.attempts;
    }

    REQUIRE(needed > 0);
    uint32 copyFailures = 0;
    for (uint64 attempt = 1; attempt <= needed; ++attempt) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        {
            ObjectRun run(tree, built.Value(), live);
            REQUIRE(run.ready);
            live.FailFrom(attempt);
            const Status started = run.context.Start();
            CHECK(started == Status::Running || started == Status::Failed);
            static_cast<void>(run.context.Stop());
            copyFailures += logs.Count(LogLevel::Error, FailedTemplate);
        }

        live.FailFrom(0);
        CHECK(live.live == 0);
    }

    // 배열 길이 바꾸기와 Soft 경로 만들기가 각각 실패한다.
    CHECK(copyFailures >= 2);
}

} // namespace state_tree_binding_object_tests_file

} // namespace rocks::test
