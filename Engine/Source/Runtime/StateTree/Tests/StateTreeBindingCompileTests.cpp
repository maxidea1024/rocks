#include "StateTreeCompileMessages.h"
#include "StateTreeTestSupport.h"

#include <StateTree/StateTreePropertyBinding.generated.h>
#include <StateTree/StateTreePropertyBinding.h>
#include <StateTreeTestFixtures/BindingBadContextData.generated.h>
#include <StateTreeTestFixtures/BindingBadContextData.h>
#include <StateTreeTestFixtures/BindingCondition.generated.h>
#include <StateTreeTestFixtures/BindingCondition.h>
#include <StateTreeTestFixtures/BindingContextData.generated.h>
#include <StateTreeTestFixtures/BindingContextData.h>
#include <StateTreeTestFixtures/BindingEvaluator.generated.h>
#include <StateTreeTestFixtures/BindingEvaluator.h>
#include <StateTreeTestFixtures/BindingTask.generated.h>
#include <StateTreeTestFixtures/BindingTask.h>
#include <StateTreeTestFixtures/BindingUsageData.generated.h>
#include <StateTreeTestFixtures/BindingUsageData.h>
#include <StateTreeTestFixtures/BindingValues.generated.h>
#include <StateTreeTestFixtures/BindingValues.h>
#include <StateTreeTestFixtures/TestContextObject.generated.h>
#include <StateTreeTestFixtures/TestContextObject.h>
#include <StateTreeTestFixtures/TestContextValue.generated.h>
#include <StateTreeTestFixtures/TestContextValue.h>
#include <StateTreeTestFixtures/TestDerivedContextValue.generated.h>
#include <StateTreeTestFixtures/TestDerivedContextValue.h>

// StateTree property binding 컴파일 시험이다(Docs/Design/StateTree 7.10절, SR2b2): 복사 종류 판정·
// 정렬·묶음, 소스 접근 규칙, 출력 binding, 용도 검사, 문맥 자동 binding, 오류 진단.
namespace rocks::test {

namespace state_tree_binding_compile_tests_file {

namespace {

using state_tree_fixture::BindingBadContextData;
using state_tree_fixture::BindingCondition;
using state_tree_fixture::BindingContextData;
using state_tree_fixture::BindingEvaluator;
using state_tree_fixture::BindingTask;
using state_tree_fixture::BindingUsageData;
using state_tree_fixture::BindingValues;
using state_tree_fixture::TestContextObject;
using state_tree_fixture::TestContextValue;
using state_tree_fixture::TestDerivedContextValue;
using Requirement = StateTreeExternalDataRequirement;
using Kind = StateTreeCopyKind;

// 등록되지 않은 노드 id다.
constexpr Guid MissingId{0x5352324200000000ull, 0x1ull};

// struct type의 name 멤버 필드 id다(없으면 빈 값).
Guid FieldOf(state_tree_test::TreeScene& scene, TypeId type, StringView name) noexcept {
    auto lease = scene.registry.Types().AcquireValueType(type, TypeKind::Struct);
    if (!lease) {
        return Guid{};
    }

    for (const FieldSchema& field : lease.Value().Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

Guid ValuesField(state_tree_test::TreeScene& scene, StringView name) noexcept {
    return FieldOf(scene, GeneratedType<BindingValues>::Id(), name);
}

StateTreeBindingSegment Segment(Guid field, int32 index = StateTreeBindingNoIndex,
                                TypeId instanced = TypeId{}) noexcept {
    StateTreeBindingSegment segment;
    segment.field = field;
    segment.arrayIndex = index;
    segment.instancedType = instanced;
    return segment;
}

// 트리에 binding 하나를 더한다(소스·대상 세그먼트는 위에서부터).
bool Bind(state_tree_test::TreeScene& scene, ObjectHandle tree, Guid sourceId,
          Span<const StateTreeBindingSegment> source, Guid targetId,
          Span<const StateTreeBindingSegment> target) noexcept {
    StateTree* data = scene.Get<StateTree>(tree);
    if (data == nullptr) {
        return false;
    }

    StateTreePropertyBinding binding(data->bindings.GetAllocator());
    binding.source.structId = sourceId;
    binding.target.structId = targetId;
    for (const StateTreeBindingSegment& segment : source) {
        if (!binding.source.segments.TryPushBack(segment)) {
            return false;
        }
    }

    for (const StateTreeBindingSegment& segment : target) {
        if (!binding.target.segments.TryPushBack(segment)) {
            return false;
        }
    }

    return data->bindings.TryPushBack(Move(binding)).IsOk();
}

// 한 단계 경로끼리 binding이다(소스·대상 멤버 이름은 BindingValues 멤버).
bool BindValues(state_tree_test::TreeScene& scene, ObjectHandle tree, Guid sourceId,
                StringView sourceField, Guid targetId, StringView targetField) noexcept {
    const StateTreeBindingSegment source[] = {Segment(ValuesField(scene, sourceField))};
    const StateTreeBindingSegment target[] = {Segment(ValuesField(scene, targetField))};
    return Bind(scene, tree, sourceId, Span<const StateTreeBindingSegment>(source), targetId,
                Span<const StateTreeBindingSegment>(target));
}

// 시험 노드 T를 만들고 instance 기본값을 둔다(값은 빌드 동안 살아 있어야 한다).
template <class T, class Data>
ObjectHandle BindingNode(state_tree_test::TreeScene& scene, ObjectHandle tree, StringView name,
                         const Data* values) noexcept {
    const ObjectHandle node = scene.Node<T>(tree, name);
    T* data = scene.Get<T>(node);
    if (data == nullptr) {
        return {};
    }

    if (values != nullptr) {
        data->defaults = StateTreeInstanceDefaults::Of(*values);
    }

    return node;
}

template <class T>
Guid NodeId(state_tree_test::TreeScene& scene, ObjectHandle node) noexcept {
    const T* data = scene.Get<T>(node);
    return data != nullptr ? data->id : Guid{};
}

// 뿌리 상태 Root, evaluator E·Root task T가 있는 트리다(둘 다 values 기본값).
struct ValuesTree {
    ObjectHandle tree;
    ObjectHandle root;
    Guid evaluator;
    Guid task;
};

bool MakeValuesTree(state_tree_test::TreeScene& scene, uint64 id, const BindingValues& source,
                    const BindingValues& target, ValuesTree& out) noexcept {
    out.tree = scene.Tree(id);
    out.root = scene.State(out.tree, "Root");
    if (out.tree.IsNull() || out.root.IsNull() || !scene.AddRoot(out.tree, out.root)) {
        return false;
    }

    const ObjectHandle evaluator = BindingNode<BindingEvaluator>(scene, out.tree, "E", &source);
    const ObjectHandle task = BindingNode<BindingTask>(scene, out.tree, "T", &target);
    out.evaluator = NodeId<BindingEvaluator>(scene, evaluator);
    out.task = NodeId<BindingTask>(scene, task);
    return scene.Add(out.tree, &StateTree::evaluators, evaluator) && scene.AddTask(out.root, task);
}

const StateTreeRuntimeNode& NodeOf(const StateTreeTemplate& templ, Guid id) noexcept {
    return templ.Node(templ.FindNode(id).value);
}

// 묶음의 복사들이다.
Span<const StateTreePropertyCopy> BatchCopies(const StateTreeTemplate& templ,
                                              StateTreeIndex16 batch) noexcept {
    if (!batch.IsValid()) {
        return {};
    }

    const StateTreeCopyBatch& range = templ.CopyBatches()[batch.value];
    return templ.Copies().Slice(range.begin, static_cast<usize>(range.end - range.begin));
}

bool SameHandle(StateTreeDataHandle left, StateTreeDataHandle right) noexcept {
    return left.source == right.source && left.index == right.index;
}

// CompileCopies의 기대 복사 하나다(대상 BindingValues 멤버·원소와 종류).
struct ExpectedCopy {
    const char* target;
    int32 element;
    Kind kind;
};

constexpr ExpectedCopy ExpectedCopies[] = {{"count", StateTreeBindingNoIndex, Kind::Plain},
                                           {"wide", StateTreeBindingNoIndex, Kind::Promote},
                                           {"small", StateTreeBindingNoIndex, Kind::Plain},
                                           {"precise", StateTreeBindingNoIndex, Kind::Promote},
                                           {"flag", StateTreeBindingNoIndex, Kind::Bit},
                                           {"inner", StateTreeBindingNoIndex, Kind::Struct},
                                           {"counts", StateTreeBindingNoIndex, Kind::Complex},
                                           {"ratios", StateTreeBindingNoIndex, Kind::PromoteArray},
                                           {"fixed", 1, Kind::Plain},
                                           {"owner", StateTreeBindingNoIndex, Kind::ObjectHandle}};
constexpr usize ExpectedCopyCount = sizeof(ExpectedCopies) / sizeof(ExpectedCopies[0]);

// 기대 복사마다 묶음 안 위치를 positions에 쓴다: 대상 멤버의 스키마 순번 → 원소 index(원소 아님이
// 먼저) 순(7.7절 SRD54 — 구현과 같은 키를 스키마에서 따로 만든다).
bool SortedPositions(state_tree_test::TreeScene& scene, Span<const ExpectedCopy> expected,
                     usize* positions) noexcept {
    auto lease = scene.registry.Types().AcquireValueType(GeneratedType<BindingValues>::Id(),
                                                         TypeKind::Struct);
    if (!lease) {
        return false;
    }

    uint64 keys[ExpectedCopyCount];
    for (usize index = 0; index < expected.Size(); ++index) {
        const usize member = lease.Value().FieldIndex(ValuesField(scene, expected[index].target));
        if (member == StructView::NoField) {
            return false;
        }

        keys[index] = (static_cast<uint64>(member) << 32) |
                      static_cast<uint64>(static_cast<int64>(expected[index].element) + 1);
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        positions[index] = 0;
        for (usize other = 0; other < expected.Size(); ++other) {
            positions[index] += keys[other] < keys[index] ? 1 : 0;
        }
    }

    return true;
}

} // namespace

TEST(StateTreeBinding_CompileCopies) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    Allocator& allocator = scene.env.allocator;
    BindingValues source(allocator);
    BindingValues target(allocator);
    REQUIRE(source.payload.Emplace<TestContextValue>(scene.registry.Types(), allocator));
    const StateTreeExternalDataDesc descs[] = {
        {GeneratedType<TestContextValue>::Id(), "Value", scene.NextId(), Requirement::Required},
        {GeneratedType<TestContextObject>::Id(), "Object", scene.NextId(), Requirement::Required}};
    ValuesTree made;
    REQUIRE(MakeValuesTree(scene, 1, source, target, made));
    scene.Schema(made.tree)->contextDescs = Span<const StateTreeExternalDataDesc>(descs);
    const Guid e = made.evaluator;
    const Guid t = made.task;

    // 대상 멤버 순서와 다르게 더한다(컴파일이 대상 경로 순으로 정렬한다).
    REQUIRE(BindValues(scene, made.tree, e, "counts", t, "ratios"));
    REQUIRE(BindValues(scene, made.tree, e, "count", t, "count"));
    REQUIRE(BindValues(scene, made.tree, e, "count", t, "precise"));
    REQUIRE(BindValues(scene, made.tree, e, "mode", t, "small"));
    REQUIRE(BindValues(scene, made.tree, e, "ready", t, "flag"));
    REQUIRE(BindValues(scene, made.tree, e, "counts", t, "counts"));
    const StateTreeBindingSegment inner[] = {
        Segment(ValuesField(scene, "inner")),
        Segment(FieldOf(scene, GeneratedType<TestContextValue>::Id(), "value"))};
    const StateTreeBindingSegment fixed[] = {Segment(ValuesField(scene, "fixed"), 1)};
    REQUIRE(Bind(scene, made.tree, e, Span<const StateTreeBindingSegment>(inner), t,
                 Span<const StateTreeBindingSegment>(fixed)));
    // InstancedStruct 단계 형식은 instance 기본값에서 채운다(저장된 형식은 보지 않는다).
    const StateTreeBindingSegment payload[] = {
        Segment(ValuesField(scene, "payload"), StateTreeBindingNoIndex,
                GeneratedType<BindingUsageData>::Id()),
        Segment(FieldOf(scene, GeneratedType<TestContextValue>::Id(), "value"))};
    const StateTreeBindingSegment wideTarget[] = {Segment(ValuesField(scene, "wide"))};
    REQUIRE(Bind(scene, made.tree, e, Span<const StateTreeBindingSegment>(payload), t,
                 Span<const StateTreeBindingSegment>(wideTarget)));
    // 문맥 data 통째: struct는 Struct, 객체는 ObjectHandle이다.
    const StateTreeBindingSegment innerTarget[] = {Segment(ValuesField(scene, "inner"))};
    const StateTreeBindingSegment ownerTarget[] = {Segment(ValuesField(scene, "owner"))};
    REQUIRE(Bind(scene, made.tree, descs[0].id, {}, t,
                 Span<const StateTreeBindingSegment>(innerTarget)));
    REQUIRE(Bind(scene, made.tree, descs[1].id, {}, t,
                 Span<const StateTreeBindingSegment>(ownerTarget)));

    auto built = scene.Build(made.tree);
    REQUIRE(built);
    const StateTreeTemplate& templ = *built.Value();
    const StateTreeRuntimeNode& evaluator = NodeOf(templ, e);
    const StateTreeRuntimeNode& task = NodeOf(templ, t);
    CHECK(!evaluator.BindingsBatch().IsValid());
    CHECK(!evaluator.OutputBindingsBatch().IsValid());
    CHECK(!task.OutputBindingsBatch().IsValid());
    const Span<const StateTreePropertyCopy> copies = BatchCopies(templ, task.BindingsBatch());
    REQUIRE(copies.Size() == ExpectedCopyCount);
    CHECK(templ.CopyBatches().Size() == 1);
    // 묶음은 대상 멤버의 스키마 순번(필드 id 순 — 선언 순서가 아니다) → 원소 순이다.
    usize at[ExpectedCopyCount];
    REQUIRE(SortedPositions(scene, Span<const ExpectedCopy>(ExpectedCopies), at));
    for (usize index = 0; index < ExpectedCopyCount; ++index) {
        CHECK(copies[at[index]].kind == ExpectedCopies[index].kind);
        CHECK(!copies[at[index]].output);
    }

    const StateTreePropertyCopy& count = copies[at[0]];
    const StateTreePropertyCopy& wide = copies[at[1]];
    const StateTreePropertyCopy& precise = copies[at[3]];
    const StateTreePropertyCopy& flag = copies[at[4]];
    const StateTreePropertyCopy& innerCopy = copies[at[5]];
    const StateTreePropertyCopy& counts = copies[at[6]];
    const StateTreePropertyCopy& ratios = copies[at[7]];
    const StateTreePropertyCopy& owner = copies[at[9]];
    CHECK(wide.promoteFrom == ValueKind::Int32 && wide.promoteTo == ValueKind::Int64);
    CHECK(precise.promoteFrom == ValueKind::Int32 && precise.promoteTo == ValueKind::Float64);
    CHECK(ratios.promoteFrom == ValueKind::Int32 && ratios.promoteTo == ValueKind::Float64);
    // 소스 자리: 노드는 그 instance data, 문맥은 그 desc handle이다.
    CHECK(SameHandle(count.sourceHandle, evaluator.InstanceDataHandle()));
    CHECK(count.sourceType == GeneratedType<BindingValues>::Id());
    const Span<const StateTreeDataDesc> contextDescs = templ.ContextDataDescs();
    CHECK(SameHandle(innerCopy.sourceHandle, contextDescs[0].handle));
    CHECK(innerCopy.source.whole && innerCopy.source.stepsCount == 0);
    CHECK(SameHandle(owner.sourceHandle, contextDescs[1].handle));
    CHECK(owner.source.whole && owner.sourceType == GeneratedType<TestContextObject>::Id());
    // bit 끝은 bit 함수, 배열 승격은 원소 함수와 대상 길이 함수, 그 밖은 배열 칸이 비어 있다.
    CHECK(flag.source.readBit != nullptr && flag.target.readBit == nullptr);
    CHECK(ratios.source.elementAddress != nullptr && ratios.target.elementAddress != nullptr);
    CHECK(ratios.target.arrayResize != nullptr && ratios.source.arrayResize == nullptr);
    CHECK(counts.source.elementAddress == nullptr && counts.target.arrayResize == nullptr);
    // 단계 pool 범위가 끝마다 맞다(InstancedStruct 경로는 단계가 셋이다).
    for (const StateTreePropertyCopy& copy : copies) {
        CHECK(copy.source.stepsBegin + copy.source.stepsCount <= templ.CopySteps().Size());
        CHECK(copy.target.stepsBegin + copy.target.stepsCount <= templ.CopySteps().Size());
    }

    CHECK(wide.source.stepsCount == 3);
    CHECK(!templ.BindingTypes().IsEmpty());
}

TEST(StateTreeBinding_CompileReferences) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    BindingValues source(scene.env.allocator);
    BindingValues target(scene.env.allocator);

    // Weak 파생 → 기반은 Complex다.
    ValuesTree derived;
    REQUIRE(MakeValuesTree(scene, 1, source, target, derived));
    REQUIRE(
        BindValues(scene, derived.tree, derived.evaluator, "derivedOwner", derived.task, "owner"));
    {
        auto built = scene.Build(derived.tree);
        REQUIRE(built);
        const Span<const StateTreePropertyCopy> copies =
            BatchCopies(*built.Value(), NodeOf(*built.Value(), derived.task).BindingsBatch());
        REQUIRE(copies.Size() == 1);
        CHECK(copies[0].kind == Kind::Complex);
    }

    // 기반 → 파생, 파생 struct → 기반 struct, 수 → enum은 호환이 아니다.
    ValuesTree wrong;
    REQUIRE(MakeValuesTree(scene, 2, source, target, wrong));
    REQUIRE(BindValues(scene, wrong.tree, wrong.evaluator, "owner", wrong.task, "derivedOwner"));
    REQUIRE(BindValues(scene, wrong.tree, wrong.evaluator, "derived", wrong.task, "inner"));
    REQUIRE(BindValues(scene, wrong.tree, wrong.evaluator, "count", wrong.task, "mode"));
    REQUIRE(BindValues(scene, wrong.tree, wrong.evaluator, "inner", wrong.task, "other"));
    auto wrongBuilt = scene.Build(wrong.tree);
    REQUIRE(!wrongBuilt);
    CHECK(wrongBuilt.Error() == ErrorCode::TypeMismatch);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::IncompatibleTemplate) == 4);
}

TEST(StateTreeBinding_CompileOutputs) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    BindingValues values(scene.env.allocator);
    BindingUsageData usage;

    // 출력 멤버(BindOutput)는 대상 → 소스 복사다(호환 판정도 뒤집는다 — int32 → int64 승격).
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.State(tree, "Root");
    REQUIRE(scene.AddRoot(tree, root));
    const ObjectHandle evaluator = BindingNode<BindingEvaluator>(scene, tree, "E", &values);
    const ObjectHandle task = BindingNode<BindingTask>(scene, tree, "T", &usage);
    REQUIRE(scene.Add(tree, &StateTree::evaluators, evaluator));
    REQUIRE(scene.AddTask(root, task));
    const Guid e = NodeId<BindingEvaluator>(scene, evaluator);
    const Guid t = NodeId<BindingTask>(scene, task);
    const Guid usageType = GeneratedType<BindingUsageData>::Id();
    const StateTreeBindingSegment count[] = {Segment(ValuesField(scene, "count"))};
    const StateTreeBindingSegment wide[] = {Segment(ValuesField(scene, "wide"))};
    const StateTreeBindingSegment required[] = {Segment(FieldOf(scene, usageType, "required"))};
    const StateTreeBindingSegment result[] = {Segment(FieldOf(scene, usageType, "result"))};
    REQUIRE(Bind(scene, tree, e, Span<const StateTreeBindingSegment>(count), t,
                 Span<const StateTreeBindingSegment>(required)));
    REQUIRE(Bind(scene, tree, e, Span<const StateTreeBindingSegment>(wide), t,
                 Span<const StateTreeBindingSegment>(result)));
    {
        auto built = scene.Build(tree);
        REQUIRE(built);
        const StateTreeRuntimeNode& runtime = NodeOf(*built.Value(), t);
        const Span<const StateTreePropertyCopy> inputs =
            BatchCopies(*built.Value(), runtime.BindingsBatch());
        const Span<const StateTreePropertyCopy> outputs =
            BatchCopies(*built.Value(), runtime.OutputBindingsBatch());
        REQUIRE(inputs.Size() == 1);
        REQUIRE(outputs.Size() == 1);
        CHECK(!inputs[0].output && inputs[0].kind == Kind::Plain);
        CHECK(outputs[0].output && outputs[0].kind == Kind::Promote);
        CHECK(outputs[0].promoteFrom == ValueKind::Int32 &&
              outputs[0].promoteTo == ValueKind::Int64);
    }

    // condition의 출력 binding은 받지 않는다(필수 입력 누락도 함께 알린다).
    const ObjectHandle conditionTree = scene.Tree(2);
    const ObjectHandle conditionRoot = scene.State(conditionTree, "Root");
    REQUIRE(scene.AddRoot(conditionTree, conditionRoot));
    const ObjectHandle conditionSource =
        BindingNode<BindingEvaluator>(scene, conditionTree, "E", &values);
    const ObjectHandle condition = BindingNode<BindingCondition>(scene, conditionTree, "C", &usage);
    REQUIRE(scene.Add(conditionTree, &StateTree::evaluators, conditionSource));
    REQUIRE(scene.AddEnterCondition(conditionRoot, condition));
    REQUIRE(Bind(scene, conditionTree, NodeId<BindingEvaluator>(scene, conditionSource),
                 Span<const StateTreeBindingSegment>(wide),
                 NodeId<BindingCondition>(scene, condition),
                 Span<const StateTreeBindingSegment>(result)));
    auto conditionBuilt = scene.Build(conditionTree);
    REQUIRE(!conditionBuilt);
    CHECK(conditionBuilt.Error() == ErrorCode::Unsupported);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::OutputOnConditionTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::InputExpectedTemplate) == 1);
}

TEST(StateTreeBinding_CompileVisibility) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    BindingValues values(scene.env.allocator);

    // E·G(전역) → Root[enter C1, T1, T2, 전환 condition C2] → Child[T3]다.
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.State(tree, "Root");
    const ObjectHandle child = scene.State(tree, "Child");
    REQUIRE(scene.AddRoot(tree, root));
    REQUIRE(scene.AddChild(root, child));
    const ObjectHandle e = BindingNode<BindingEvaluator>(scene, tree, "E", &values);
    const ObjectHandle g = BindingNode<BindingTask>(scene, tree, "G", &values);
    const ObjectHandle c1 = BindingNode<BindingCondition>(scene, tree, "C1", &values);
    const ObjectHandle t1 = BindingNode<BindingTask>(scene, tree, "T1", &values);
    const ObjectHandle t2 = BindingNode<BindingTask>(scene, tree, "T2", &values);
    const ObjectHandle c2 = BindingNode<BindingCondition>(scene, tree, "C2", &values);
    const ObjectHandle t3 = BindingNode<BindingTask>(scene, tree, "T3", &values);
    const ObjectHandle transition = scene.Transition(
        tree, StateTreeTransitionTrigger::OnStateSucceeded, StateTreeTransitionType::Succeeded);
    REQUIRE(scene.Add(tree, &StateTree::evaluators, e));
    REQUIRE(scene.Add(tree, &StateTree::globalTasks, g));
    REQUIRE(scene.AddEnterCondition(root, c1));
    REQUIRE(scene.AddTask(root, t1));
    REQUIRE(scene.AddTask(root, t2));
    REQUIRE(scene.AddTransition(root, transition));
    REQUIRE(scene.AddCondition(transition, c2));
    REQUIRE(scene.AddTask(child, t3));
    const Guid eId = NodeId<BindingEvaluator>(scene, e);
    const Guid gId = NodeId<BindingTask>(scene, g);
    const Guid c1Id = NodeId<BindingCondition>(scene, c1);
    const Guid t1Id = NodeId<BindingTask>(scene, t1);
    const Guid t2Id = NodeId<BindingTask>(scene, t2);
    const Guid c2Id = NodeId<BindingCondition>(scene, c2);
    const Guid t3Id = NodeId<BindingTask>(scene, t3);

    // 보이는 소스: 앞 전역 → 뒤 전역, 전역 → 상태, 같은 상태 앞 task → 뒤 task·전환 condition,
    // 조상 task → 자손 task.
    REQUIRE(BindValues(scene, tree, eId, "count", gId, "count"));
    REQUIRE(BindValues(scene, tree, gId, "count", c1Id, "count"));
    REQUIRE(BindValues(scene, tree, t1Id, "count", t2Id, "count"));
    REQUIRE(BindValues(scene, tree, t1Id, "count", c2Id, "count"));
    REQUIRE(BindValues(scene, tree, t1Id, "count", t3Id, "count"));
    {
        auto built = scene.Build(tree);
        REQUIRE(built);
        CHECK(built.Value()->CopyBatches().Size() == 5);
    }

    // 보이지 않는 소스: 뒤 전역 → 앞 전역, 상태 → 전역, 뒤 task → 앞 task, task → 같은 상태
    // enter condition, 자손 → 조상, condition 소스.
    REQUIRE(BindValues(scene, tree, gId, "wide", eId, "wide"));
    REQUIRE(BindValues(scene, tree, t1Id, "wide", gId, "wide"));
    REQUIRE(BindValues(scene, tree, t2Id, "wide", t1Id, "wide"));
    REQUIRE(BindValues(scene, tree, t1Id, "wide", c1Id, "wide"));
    REQUIRE(BindValues(scene, tree, t3Id, "wide", t1Id, "precise"));
    REQUIRE(BindValues(scene, tree, c1Id, "wide", t2Id, "wide"));
    auto hidden = scene.Build(tree);
    REQUIRE(!hidden);
    CHECK(hidden.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::SourceNotUpdatedTemplate) == 6);
}

TEST(StateTreeBinding_CompileUsage) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    BindingContextData context;
    BindingBadContextData bad;
    BindingUsageData usage;

    // 문맥 멤버는 형식이 맞고 이름이 가장 가까운 문맥 data 통째에 묶인다(같은 점수면 앞의 것).
    const StateTreeExternalDataDesc descs[] = {
        {GeneratedType<TestDerivedContextValue>::Id(), "Derived", scene.NextId(),
         Requirement::Required},
        {GeneratedType<TestContextValue>::Id(), "Value", scene.NextId(), Requirement::Required},
        {GeneratedType<TestContextObject>::Id(), "Object", scene.NextId(), Requirement::Required}};
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.State(tree, "Root");
    REQUIRE(scene.AddRoot(tree, root));
    scene.Schema(tree)->contextDescs = Span<const StateTreeExternalDataDesc>(descs);
    const ObjectHandle task = BindingNode<BindingTask>(scene, tree, "T", &context);
    REQUIRE(scene.AddTask(root, task));
    {
        auto built = scene.Build(tree);
        REQUIRE(built);
        const StateTreeTemplate& templ = *built.Value();
        const Span<const StateTreePropertyCopy> copies =
            BatchCopies(templ, NodeOf(templ, NodeId<BindingTask>(scene, task)).BindingsBatch());
        REQUIRE(copies.Size() == 2);
        CHECK(copies[0].kind == Kind::Struct);
        CHECK(SameHandle(copies[0].sourceHandle, templ.ContextDataDescs()[1].handle));
        CHECK(copies[1].kind == Kind::ObjectHandle);
        CHECK(SameHandle(copies[1].sourceHandle, templ.ContextDataDescs()[2].handle));
    }

    // 문맥 data가 없으면 수동 binding이 필요하다, struct·객체 참조가 아닌 문맥 멤버는 Error다,
    // 필수 입력은 binding이 있어야 한다(선택 입력은 없어도 된다).
    const ObjectHandle missing = scene.Tree(2);
    const ObjectHandle missingRoot = scene.State(missing, "Root");
    REQUIRE(scene.AddRoot(missing, missingRoot));
    REQUIRE(scene.AddTask(missingRoot, BindingNode<BindingTask>(scene, missing, "T", &context)));
    REQUIRE(scene.AddTask(missingRoot, BindingNode<BindingTask>(scene, missing, "B", &bad)));
    REQUIRE(scene.AddTask(missingRoot, BindingNode<BindingTask>(scene, missing, "U", &usage)));
    auto missingBuilt = scene.Build(missing);
    REQUIRE(!missingBuilt);
    CHECK(missingBuilt.Error() == ErrorCode::NotFound);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::ContextNotFoundTemplate) == 2);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::ContextTypeTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::InputExpectedTemplate) == 1);
    CHECK(logs.CountContaining(LogLevel::Error, "'required'") == 1);
    CHECK(logs.CountContaining(LogLevel::Error, "'optional'") == 0);
}

TEST(StateTreeBinding_CompileErrors) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    BindingValues values(scene.env.allocator);
    const StateTreeExternalDataDesc descs[] = {
        {GeneratedType<TestContextObject>::Id(), "Object", scene.NextId(), Requirement::Required}};

    // 대상: 없는 노드, instance가 없는 노드, 빈 경로, 같은 경로 두 번.
    ValuesTree targets;
    REQUIRE(MakeValuesTree(scene, 1, values, values, targets));
    const ObjectHandle empty = BindingNode<BindingTask>(scene, targets.tree, "Empty",
                                                        static_cast<const BindingValues*>(nullptr));
    REQUIRE(scene.AddTask(targets.root, empty));
    REQUIRE(BindValues(scene, targets.tree, targets.evaluator, "count", MissingId, "count"));
    REQUIRE(BindValues(scene, targets.tree, targets.evaluator, "count",
                       NodeId<BindingTask>(scene, empty), "count"));
    const StateTreeBindingSegment count[] = {Segment(ValuesField(scene, "count"))};
    REQUIRE(Bind(scene, targets.tree, targets.evaluator, Span<const StateTreeBindingSegment>(count),
                 targets.task, {}));
    REQUIRE(BindValues(scene, targets.tree, targets.evaluator, "count", targets.task, "wide"));
    REQUIRE(BindValues(scene, targets.tree, targets.evaluator, "small", targets.task, "wide"));
    auto targetsBuilt = scene.Build(targets.tree);
    REQUIRE(!targetsBuilt);
    CHECK(targetsBuilt.Error() == ErrorCode::NotFound);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::BindingTargetNotFoundTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::BindingTargetNoDataTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::BoundDirectlyTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::BoundTwiceTemplate) == 1);
    CHECK(logs.CountContaining(LogLevel::Error, "property wide is bound twice") == 1);

    // 소스: 없는 id, instance가 없는 노드, 객체 멤버, 객체 → Soft, 출력 → 객체.
    ValuesTree sources;
    REQUIRE(MakeValuesTree(scene, 2, values, values, sources));
    scene.Schema(sources.tree)->contextDescs = Span<const StateTreeExternalDataDesc>(descs);
    const ObjectHandle bare = BindingNode<BindingEvaluator>(
        scene, sources.tree, "Bare", static_cast<const BindingValues*>(nullptr));
    REQUIRE(scene.Add(sources.tree, &StateTree::evaluators, bare));
    REQUIRE(BindValues(scene, sources.tree, MissingId, "count", sources.task, "count"));
    REQUIRE(BindValues(scene, sources.tree, NodeId<BindingEvaluator>(scene, bare), "count",
                       sources.task, "wide"));
    REQUIRE(BindValues(scene, sources.tree, descs[0].id, "count", sources.task, "small"));
    const StateTreeBindingSegment soft[] = {Segment(ValuesField(scene, "softOwner"))};
    REQUIRE(Bind(scene, sources.tree, descs[0].id, {}, sources.task,
                 Span<const StateTreeBindingSegment>(soft)));
    auto sourcesBuilt = scene.Build(sources.tree);
    REQUIRE(!sourcesBuilt);
    CHECK(sourcesBuilt.Error() == ErrorCode::NotFound);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::SourceNotFoundTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::SourceNoDataTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::ObjectMembersTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::ObjectToSoftTemplate) == 1);

    // 출력 → 객체 문맥이다.
    BindingUsageData usage;
    const ObjectHandle outputTree = scene.Tree(3);
    const ObjectHandle outputRoot = scene.State(outputTree, "Root");
    REQUIRE(scene.AddRoot(outputTree, outputRoot));
    scene.Schema(outputTree)->contextDescs = Span<const StateTreeExternalDataDesc>(descs);
    const ObjectHandle outputTask = BindingNode<BindingTask>(scene, outputTree, "T", &usage);
    REQUIRE(scene.AddTask(outputRoot, outputTask));
    const Guid usageType = GeneratedType<BindingUsageData>::Id();
    const StateTreeBindingSegment result[] = {Segment(FieldOf(scene, usageType, "result"))};
    const StateTreeBindingSegment required[] = {Segment(FieldOf(scene, usageType, "required"))};
    REQUIRE(Bind(scene, outputTree, descs[0].id, {}, NodeId<BindingTask>(scene, outputTask),
                 Span<const StateTreeBindingSegment>(result)));
    REQUIRE(Bind(scene, outputTree, descs[0].id, {}, NodeId<BindingTask>(scene, outputTask),
                 Span<const StateTreeBindingSegment>(required)));
    auto outputBuilt = scene.Build(outputTree);
    REQUIRE(!outputBuilt);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::OutputToObjectTemplate) == 1);
    // object → int32 필수 입력은 호환이 아니다(binding은 있으니 입력 누락은 아니다).
    CHECK(logs.Count(LogLevel::Error, state_tree_test::IncompatibleTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::InputExpectedTemplate) == 0);

    // 경로: 없는 멤버, 음수 원소 번호, 상한보다 긴 경로, 원소가 아닌 멤버의 번호(소스 — 대상이 풀린
    // 뒤에 푼다).
    ValuesTree paths;
    REQUIRE(MakeValuesTree(scene, 4, values, values, paths));
    const StateTreeBindingSegment unknown[] = {Segment(MissingId)};
    const StateTreeBindingSegment negative[] = {Segment(ValuesField(scene, "fixed"), -2)};
    const StateTreeBindingSegment indexed[] = {Segment(ValuesField(scene, "count"), 0)};
    const StateTreeBindingSegment wide[] = {Segment(ValuesField(scene, "wide"))};
    StateTreeBindingSegment deep[MaxPropertyPathSteps + 1];
    for (StateTreeBindingSegment& segment : deep) {
        segment = Segment(ValuesField(scene, "inner"));
    }

    REQUIRE(Bind(scene, paths.tree, paths.evaluator, Span<const StateTreeBindingSegment>(unknown),
                 paths.task, Span<const StateTreeBindingSegment>(count)));
    REQUIRE(Bind(scene, paths.tree, paths.evaluator, Span<const StateTreeBindingSegment>(count),
                 paths.task, Span<const StateTreeBindingSegment>(negative)));
    REQUIRE(Bind(scene, paths.tree, paths.evaluator, Span<const StateTreeBindingSegment>(deep),
                 paths.task, Span<const StateTreeBindingSegment>(soft)));
    REQUIRE(Bind(scene, paths.tree, paths.evaluator, Span<const StateTreeBindingSegment>(indexed),
                 paths.task, Span<const StateTreeBindingSegment>(wide)));
    auto pathsBuilt = scene.Build(paths.tree);
    REQUIRE(!pathsBuilt);
    CHECK(pathsBuilt.Error() == ErrorCode::NotFound);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::PathFailedTemplate) == 2);
    CHECK(logs.CountContaining(LogLevel::Error, "UnknownField") == 1);
    CHECK(logs.CountContaining(LogLevel::Error, "NotArray") == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::NegativeIndexTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::PathTooLongTemplate) == 1);
}

} // namespace state_tree_binding_compile_tests_file

} // namespace rocks::test
