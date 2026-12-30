#include "StateTreeBindingTestSupport.h"
#include "StateTreeExecTestSupport.h"

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Object/TypeRegistry.h>
#include <Platform/PlatformMath.h>
#include <StateTreeTestFixtures/TestContextEnum.generated.h>
#include <StateTreeTestFixtures/TestContextEnum.h>
#include <StateTreeTestFixtures/TestContextObject.generated.h>
#include <StateTreeTestFixtures/TestContextObject.h>
#include <StateTreeTestFixtures/TestContextValue.generated.h>
#include <StateTreeTestFixtures/TestContextValue.h>
#include <StateTreeTestFixtures/TestDerivedContextValue.generated.h>
#include <StateTreeTestFixtures/TestDerivedContextValue.h>
#include <StateTreeTestFixtures/TestTaskInstanceData.generated.h>
#include <StateTreeTestFixtures/TestTaskInstanceData.h>

// StateTree property binding 실행 복사 시험이다(Docs/Design/StateTree 7.8·7.9·7.10절, SR2b3): 복사
// 시점과 순서·출력 복사·나가기 전체 복사, 소스 자리 검사와 condition 강제 거짓, 값 변환(승격·bit·
// 포화·NaN·배열 승격)·파생 문맥 view, 범위 밖 원소 건너뜀, 할당 실패.
namespace rocks::test {

namespace state_tree_binding_exec_tests_file {

namespace {

using state_tree_binding_test::BatchCopies;
using state_tree_binding_test::Bind;
using state_tree_binding_test::BindValues;
using state_tree_binding_test::FieldOf;
using state_tree_binding_test::MakeValuesTree;
using state_tree_binding_test::NodeId;
using state_tree_binding_test::NodeOf;
using state_tree_binding_test::Segment;
using state_tree_binding_test::ValuesField;
using state_tree_binding_test::ValuesTree;
using state_tree_exec_test::ExecRun;
using state_tree_exec_test::ExecScene;
using state_tree_fixture::BindingValues;
using state_tree_fixture::ProbeCondition;
using state_tree_fixture::ProbeEvaluator;
using state_tree_fixture::ProbeTask;
using state_tree_fixture::TestCall;
using state_tree_fixture::TestContextEnum;
using state_tree_fixture::TestContextObject;
using state_tree_fixture::TestContextValue;
using state_tree_fixture::TestDerivedContextValue;
using state_tree_fixture::TestTaskInstanceData;
using Requirement = StateTreeExternalDataRequirement;
using Status = StateTreeRunStatus;

// 실행 복사 로그 template이다(7.9절).
constexpr const char* SkippedTemplate = "State Tree ({Asset}) copy {Index} skipped: {Reason}";
constexpr const char* FailedTemplate = "State Tree ({Asset}) copy {Index} failed: {Code}";
constexpr const char* ForcedFalseTemplate =
    "State Tree ({Asset}): Evaluation forced to false: source data cannot be accessed (e.g. "
    "enter conditions trying to access inactive parent state)";

// 승격 시험 값이다.
constexpr double SaturatingDouble = 1e20;
constexpr float TruncatedFloat = -3.7f;
constexpr int64 TruncatedFloatResult = -3;
constexpr uint8 SmallSource = 200;
constexpr int32 Float32RoundingSource = 16777217;
constexpr float Float32RoundingResult = 16777216.0f;
constexpr float HugeNegativeFloat = -1e30f;
constexpr int32 LabelValue = 7;
constexpr int32 PayloadValue = 11;
constexpr int32 FixedSource = 5;
constexpr int32 KeptFixed = 77;
constexpr int32 MissingElement = 5;
constexpr int32 DerivedValue = 42;
constexpr int32 DerivedExtra = 9;
constexpr int32 ContextValue = 42;
constexpr int32 KeptCount = 55;

// probe instance(TestTaskInstanceData) 멤버끼리 binding이다(source 노드 sourceField → target 노드
// targetField — targetField가 result면 출력 binding이다).
bool BindProbe(ExecScene& exec, Guid source, StringView sourceField, Guid target,
               StringView targetField) noexcept {
    const TypeId type = GeneratedType<TestTaskInstanceData>::Id();
    const StateTreeBindingSegment from[] = {Segment(FieldOf(exec.scene, type, sourceField))};
    const StateTreeBindingSegment to[] = {Segment(FieldOf(exec.scene, type, targetField))};
    return Bind(exec.scene, exec.tree, source, Span<const StateTreeBindingSegment>(from), target,
                Span<const StateTreeBindingSegment>(to));
}

// 실행 중인 task instance 값이다(활성 자리 — 없으면 빈 포인터).
BindingValues* TaskValues(ExecRun& run, Guid task) noexcept {
    const StateTreeTemplate* templ = run.data.Template();
    if (templ == nullptr) {
        return nullptr;
    }

    return static_cast<BindingValues*>(
        run.data.GetMutable(NodeOf(*templ, task).InstanceDataHandle()));
}

// 실행 중인 probe task instance 값이다(활성 자리 — 없으면 빈 포인터).
const TestTaskInstanceData* ProbeValues(ExecRun& run, Guid task) noexcept {
    const StateTreeTemplate* templ = run.data.Template();
    if (templ == nullptr) {
        return nullptr;
    }

    return static_cast<const TestTaskInstanceData*>(
        run.data.GetMutable(NodeOf(*templ, task).InstanceDataHandle()));
}

} // namespace

TEST(StateTreeBinding_ExecValues) {
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    Allocator& allocator = scene.env.allocator;
    BindingValues source(allocator);
    BindingValues target(allocator);
    source.precise = SaturatingDouble;
    source.amount = TruncatedFloat;
    source.ready = 1;
    source.flag = true;
    source.small = SmallSource;
    source.count = Float32RoundingSource;
    source.mode = TestContextEnum::Second;
    source.fixed[2] = FixedSource;
    for (int32 value = 1; value <= 3; ++value) {
        REQUIRE(source.counts.TryPushBack(value));
    }

    TestContextValue label;
    label.value = LabelValue;
    REQUIRE(source.labels.TryPushBack(label));
    REQUIRE(source.payload.Emplace<TestContextValue>(scene.registry.Types(), allocator));
    source.payload.Get<TestContextValue>()->value = PayloadValue;
    // 대상 기본값: 배열 승격은 길이를 소스로 맞추고, 건너뛴 원소 대상은 값 그대로다.
    REQUIRE(target.ratios.TryPushBack(9.0));
    target.fixed[2] = KeptFixed;
    const StateTreeExternalDataDesc descs[] = {
        {GeneratedType<TestContextValue>::Id(), "Value", scene.NextId(), Requirement::Required},
        {GeneratedType<TestContextObject>::Id(), "Object", scene.NextId(), Requirement::Required}};
    ValuesTree made;
    REQUIRE(MakeValuesTree(scene, 1, source, target, made));
    scene.Schema(made.tree)->contextDescs = Span<const StateTreeExternalDataDesc>(descs);
    const Guid e = made.evaluator;
    const Guid t = made.task;
    REQUIRE(BindValues(scene, made.tree, e, "precise", t, "count"));
    REQUIRE(BindValues(scene, made.tree, e, "amount", t, "wide"));
    REQUIRE(BindValues(scene, made.tree, e, "ready", t, "flag"));
    REQUIRE(BindValues(scene, made.tree, e, "flag", t, "ready"));
    REQUIRE(BindValues(scene, made.tree, e, "ready", t, "small"));
    REQUIRE(BindValues(scene, made.tree, e, "small", t, "precise"));
    REQUIRE(BindValues(scene, made.tree, e, "count", t, "amount"));
    REQUIRE(BindValues(scene, made.tree, e, "counts", t, "ratios"));
    REQUIRE(BindValues(scene, made.tree, e, "labels", t, "labels"));
    REQUIRE(BindValues(scene, made.tree, e, "mode", t, "mode"));
    const StateTreeBindingSegment fixedSource[] = {Segment(ValuesField(scene, "fixed"), 2)};
    const StateTreeBindingSegment fixedFirst[] = {Segment(ValuesField(scene, "fixed"), 0)};
    REQUIRE(Bind(scene, made.tree, e, Span<const StateTreeBindingSegment>(fixedSource), t,
                 Span<const StateTreeBindingSegment>(fixedFirst)));
    const StateTreeBindingSegment payload[] = {
        Segment(ValuesField(scene, "payload"), StateTreeBindingNoIndex,
                GeneratedType<TestContextValue>::Id()),
        Segment(FieldOf(scene, GeneratedType<TestContextValue>::Id(), "value"))};
    const StateTreeBindingSegment fixedSecond[] = {Segment(ValuesField(scene, "fixed"), 1)};
    REQUIRE(Bind(scene, made.tree, e, Span<const StateTreeBindingSegment>(payload), t,
                 Span<const StateTreeBindingSegment>(fixedSecond)));
    // 소스 배열 길이 밖 원소는 실행 중 건너뛴다(컴파일은 길이를 모른다).
    const StateTreeBindingSegment missing[] = {
        Segment(ValuesField(scene, "counts"), MissingElement)};
    const StateTreeBindingSegment fixedThird[] = {Segment(ValuesField(scene, "fixed"), 2)};
    REQUIRE(Bind(scene, made.tree, e, Span<const StateTreeBindingSegment>(missing), t,
                 Span<const StateTreeBindingSegment>(fixedThird)));
    const StateTreeBindingSegment innerTarget[] = {Segment(ValuesField(scene, "inner"))};
    const StateTreeBindingSegment ownerTarget[] = {Segment(ValuesField(scene, "owner"))};
    REQUIRE(Bind(scene, made.tree, descs[0].id, {}, t,
                 Span<const StateTreeBindingSegment>(innerTarget)));
    REQUIRE(Bind(scene, made.tree, descs[1].id, {}, t,
                 Span<const StateTreeBindingSegment>(ownerTarget)));
    auto built = scene.Build(made.tree);
    REQUIRE(built);

    // 문맥: Value는 파생 struct view(컴파일 형식 하위 객체를 읽는다), Object는 객체 handle이다.
    auto derivedType = scene.registry.Types().AcquireValueType(
        GeneratedType<TestDerivedContextValue>::Id(), TypeKind::Struct);
    auto objectType = scene.registry.Types().Acquire(GeneratedType<TestContextObject>::Id());
    REQUIRE(derivedType && objectType);
    const ObjectHandle object = asset_test::Make<TestContextObject>(
        scene.registry, GeneratedType<TestContextObject>::Id(), made.tree, "ContextObject");
    REQUIRE(!object.IsNull());
    TestDerivedContextValue derived;
    derived.value = DerivedValue;
    derived.extra = DerivedExtra;
    // 하위 객체 주소가 달라야 reflectedBase 변환을 빠뜨린 것을 잡는다. 비리플렉션 base는 비어
    // 있어야 하므로(생성 코드가 단언한다) Itanium ABI에서는 두 주소가 늘 같다.
    if (ROCKS_PLATFORM_WINDOWS) {
        REQUIRE(static_cast<const void*>(static_cast<const TestContextValue*>(&derived)) !=
                static_cast<const void*>(&derived));
    }

    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    ExecRun run(built.Value(), allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.SetContextDataByName(
        "Value", StateTreeDataView::Struct(derivedType.Value(), &derived)));
    REQUIRE(run.context.SetContextDataByName(
        "Object", StateTreeDataView::Object(objectType.Value(), object)));
    REQUIRE(run.context.Start() == Status::Running);

    const BindingValues* values = TaskValues(run, t);
    REQUIRE(values != nullptr);
    // 실수 → 정수는 0 쪽으로 자르고 포화한다. 정수 → Float32는 가까운 값이다.
    CHECK(values->count == NumericLimits<int32>::Max());
    CHECK(values->wide == TruncatedFloatResult);
    CHECK(values->amount == Float32RoundingResult);
    CHECK(values->precise == static_cast<double>(SmallSource));
    // bit 소스·bit 대상, bit 소스 승격이다.
    CHECK(values->flag);
    CHECK(values->ready == 1);
    CHECK(values->small == 1);
    CHECK(values->mode == TestContextEnum::Second);
    REQUIRE(values->ratios.Size() == 3);
    CHECK(values->ratios[0] == 1.0 && values->ratios[1] == 2.0 && values->ratios[2] == 3.0);
    REQUIRE(values->labels.Size() == 1);
    CHECK(values->labels[0].value == LabelValue);
    CHECK(values->fixed[0] == FixedSource);
    CHECK(values->fixed[1] == PayloadValue);
    CHECK(values->fixed[2] == KeptFixed);
    CHECK(values->inner.value == DerivedValue);
    CHECK(values->owner.Handle() == object);
    CHECK(logs.Count(LogLevel::Debug, SkippedTemplate) == 1);
    CHECK(logs.CountContaining(LogLevel::Debug, "ArrayIndexOutOfRange") == 1);
    CHECK(logs.Count(LogLevel::Error, FailedTemplate) == 0);
    CHECK(run.context.Stop() == Status::Stopped);
}

TEST(StateTreeBinding_ExecSaturation) {
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    Allocator& allocator = scene.env.allocator;
    BindingValues source(allocator);
    BindingValues target(allocator);
    source.precise = platform::PlatformMath::QuietNaN<double>();
    source.amount = HugeNegativeFloat;
    ValuesTree made;
    REQUIRE(MakeValuesTree(scene, 1, source, target, made));
    REQUIRE(BindValues(scene, made.tree, made.evaluator, "precise", made.task, "count"));
    REQUIRE(BindValues(scene, made.tree, made.evaluator, "precise", made.task, "amount"));
    REQUIRE(BindValues(scene, made.tree, made.evaluator, "amount", made.task, "wide"));
    auto built = scene.Build(made.tree);
    REQUIRE(built);
    ExecRun run(built.Value(), allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);

    const BindingValues* values = TaskValues(run, made.task);
    REQUIRE(values != nullptr);
    // NaN → 정수는 0, Float64 NaN → Float32는 NaN, 범위 밖 음수는 최솟값이다.
    CHECK(values->count == 0);
    CHECK(values->amount != values->amount);
    CHECK(values->wide == NumericLimits<int64>::Min());
    CHECK(run.context.Stop() == Status::Stopped);
}

TEST(StateTreeBinding_ExecTiming) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle evaluator = exec.Evaluator("E");
    const ObjectHandle global = exec.Task(ObjectHandle{}, "G");
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle rootTask = exec.Task(root, "RT");
    const ObjectHandle disabled = exec.Task(root, "D");
    const ObjectHandle noCopy = exec.Task(root, "NT");
    const ObjectHandle last = exec.Task(root, "LT");
    REQUIRE(!evaluator.IsNull() && !global.IsNull() && !rootTask.IsNull() && !disabled.IsNull() &&
            !noCopy.IsNull() && !last.IsNull());
    exec.Get<ProbeTask>(disabled)->taskEnabled = false;
    exec.Get<ProbeTask>(noCopy)->shouldCopyBoundPropertiesOnTick = false;
    exec.Get<ProbeTask>(noCopy)->shouldCopyBoundPropertiesOnExitState = false;
    const Guid e = NodeId<ProbeEvaluator>(exec.scene, evaluator);
    const Guid g = NodeId<ProbeTask>(exec.scene, global);
    // G 입력 ← E.result, G 출력 G.result → E.value, 상태 task 입력 ← G.result, LT 입력 ← D.value.
    REQUIRE(BindProbe(exec, e, "result", g, "value"));
    REQUIRE(BindProbe(exec, e, "value", g, "result"));
    REQUIRE(BindProbe(exec, g, "result", NodeId<ProbeTask>(exec.scene, rootTask), "value"));
    REQUIRE(BindProbe(exec, g, "result", NodeId<ProbeTask>(exec.scene, disabled), "value"));
    REQUIRE(BindProbe(exec, g, "result", NodeId<ProbeTask>(exec.scene, noCopy), "value"));
    REQUIRE(BindProbe(exec, NodeId<ProbeTask>(exec.scene, disabled), "value",
                      NodeId<ProbeTask>(exec.scene, last), "value"));
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    const state_tree_fixture::TestCallLog& log = exec.log;
    constexpr int32 Offset = state_tree_fixture::TestOutputOffset;

    // Start: E.TreeStart(0, result 100) → G 입력 100·Enter·출력 E.value = 200 → 선택 앞 evaluator
    // tick(UE TickEvaluatorsForSelect — E 201, result 301) → 상태 task 입력 G.result 200. 꺼진 D는
    // 들어가기 복사가 없어 LT는 D 기본값 0을 받는다.
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(log.Find("E", TestCall::TreeStart).value == 0);
    CHECK(log.Find("G", TestCall::EnterState).value == Offset);
    CHECK(log.Find("E", TestCall::Tick).value == 2 * Offset + 1);
    CHECK(log.Find("RT", TestCall::EnterState).value == 2 * Offset);
    CHECK(log.Find("NT", TestCall::EnterState).value == 2 * Offset);
    CHECK(log.Find("LT", TestCall::EnterState).value == 0);
    CHECK(log.Count("D", TestCall::EnterState) == 0);

    // Tick: E 202(result 302) → G 입력 302·Tick 303(result 403)·출력 E.value = 403 → RT 입력
    // 403·Tick 404. NT는 Tick 복사가 꺼져 200 → 201, LT는 D 값 0 → 1이다.
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    CHECK(log.Find("E", TestCall::Tick, 1).value == 2 * Offset + 2);
    CHECK(log.Find("G", TestCall::Tick).value == 3 * Offset + 3);
    CHECK(log.Find("RT", TestCall::Tick).value == 4 * Offset + 4);
    CHECK(log.Find("NT", TestCall::Tick).value == 2 * Offset + 1);
    CHECK(log.Find("LT", TestCall::Tick).value == 1);

    // Stop: 나가기 처음의 전체 복사 — G ← E.result 302, RT·꺼진 D ← G.result 403, LT ← D 403(꺼진
    // task도 복사한다), NT는 나가기 복사가 꺼져 201 그대로다. 그 뒤 G.ExitState(302, result 402)
    // 출력이 E.value = 402를 쓰고 E.TreeStop이 그것을 본다.
    CHECK(run.context.Stop() == Status::Stopped);
    CHECK(log.Find("LT", TestCall::ExitState).value == 4 * Offset + 3);
    CHECK(log.Find("NT", TestCall::ExitState).value == 2 * Offset + 1);
    CHECK(log.Find("RT", TestCall::ExitState).value == 4 * Offset + 3);
    CHECK(log.Count("D", TestCall::ExitState) == 0);
    CHECK(log.Find("G", TestCall::ExitState).value == 3 * Offset + 2);
    CHECK(log.Find("E", TestCall::TreeStop).value == 4 * Offset + 2);
}

// evaluator가 대상인 입력·출력, 상태 task의 들어가기·Tick·나가기 출력, TriggerTransitions 앞
// 입력이다.
TEST(StateTreeBinding_ExecNodeTargets) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle sink = exec.Evaluator("E0");
    const ObjectHandle source = exec.Evaluator("E1");
    const ObjectHandle target = exec.Evaluator("E2");
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle task = exec.Task(root, "T");
    REQUIRE(!sink.IsNull() && !source.IsNull() && !target.IsNull() && !task.IsNull());
    exec.Get<ProbeTask>(task)->shouldAffectTransitions = true;
    const Guid e0 = NodeId<ProbeEvaluator>(exec.scene, sink);
    const Guid e1 = NodeId<ProbeEvaluator>(exec.scene, source);
    const Guid e2 = NodeId<ProbeEvaluator>(exec.scene, target);
    const Guid t = NodeId<ProbeTask>(exec.scene, task);
    // E2 입력 ← E1.result, E2.result → E1.value, T 입력 ← E1.result, T.result → E0.value.
    REQUIRE(BindProbe(exec, e1, "result", e2, "value"));
    REQUIRE(BindProbe(exec, e1, "value", e2, "result"));
    REQUIRE(BindProbe(exec, e1, "result", t, "value"));
    REQUIRE(BindProbe(exec, e0, "value", t, "result"));
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    const state_tree_fixture::TestCallLog& log = exec.log;
    constexpr int32 Offset = state_tree_fixture::TestOutputOffset;

    // Start: E1 0(result 100) → E2 입력 100·출력 E1.value = 200 → 선택 앞 tick E1 201(result 301) →
    // E2 입력 301·302(result 402)·출력 E1.value = 402 → T 입력 301·출력 E0.value = 401.
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(log.Find("E1", TestCall::TreeStart).value == 0);
    CHECK(log.Find("E2", TestCall::TreeStart).value == Offset);
    CHECK(log.Find("E1", TestCall::Tick).value == 2 * Offset + 1);
    CHECK(log.Find("E2", TestCall::Tick).value == 3 * Offset + 2);
    CHECK(log.Find("T", TestCall::EnterState).value == 3 * Offset + 1);

    // Tick: E0 402(T 들어가기 출력), E1 403(E2 Tick 출력, result 503), E2 504(result 604 →
    // E1.value), T 입력 503·504(result 604 → E0.value), TriggerTransitions 앞 입력이 503으로
    // 되돌린다.
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    CHECK(log.Find("E0", TestCall::Tick, 1).value == 4 * Offset + 2);
    CHECK(log.Find("E1", TestCall::Tick, 1).value == 4 * Offset + 3);
    CHECK(log.Find("E2", TestCall::Tick, 1).value == 5 * Offset + 4);
    CHECK(log.Find("T", TestCall::Tick).value == 5 * Offset + 4);
    CHECK(log.Find("T", TestCall::TriggerTransitions).value == 5 * Offset + 3);

    // Stop: 전체 복사로 E2·T 입력 503. T.ExitState 출력 E0.value = 603, E2.TreeStop 출력 E1.value =
    // 603 (둘 다 Tick 출력이 쓴 604를 덮는다).
    CHECK(run.context.Stop() == Status::Stopped);
    CHECK(log.Find("T", TestCall::ExitState).value == 5 * Offset + 3);
    CHECK(log.Find("E2", TestCall::TreeStop).value == 5 * Offset + 3);
    CHECK(log.Find("E1", TestCall::TreeStop).value == 6 * Offset + 3);
    CHECK(log.Find("E0", TestCall::TreeStop).value == 6 * Offset + 3);
}

// Failed 결과는 출력을 복사하지 않는다. condition 상태 변화 event마다 앞에서 입력을 복사한다.
TEST(StateTreeBinding_ExecFailedOutput) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle evaluator = exec.Evaluator("E");
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle failing = exec.Child(root, "A");
    const ObjectHandle next = exec.Child(root, "B");
    const ObjectHandle task = exec.Task(failing, "F");
    REQUIRE(!evaluator.IsNull() && !task.IsNull() && !exec.Task(next, "BT").IsNull());
    exec.Get<ProbeTask>(task)->tickResult = Status::Failed;
    const ObjectHandle entering = exec.EnterCondition(failing, "K", true);
    REQUIRE(!entering.IsNull());
    exec.Get<ProbeCondition>(entering)->stateChangeEvents = true;
    const ObjectHandle transition =
        exec.Goto(failing, StateTreeTransitionTrigger::OnStateFailed, next);
    REQUIRE(!transition.IsNull());
    const ObjectHandle guard = exec.TransitionCondition(transition, "C", true);
    REQUIRE(!guard.IsNull());
    const Guid e = NodeId<ProbeEvaluator>(exec.scene, evaluator);
    const Guid f = NodeId<ProbeTask>(exec.scene, task);
    // F 입력 ← E.result, F.result → E.value, K ← E.result, C ← E.value.
    REQUIRE(BindProbe(exec, e, "result", f, "value"));
    REQUIRE(BindProbe(exec, e, "value", f, "result"));
    REQUIRE(BindProbe(exec, e, "result", NodeId<ProbeCondition>(exec.scene, entering), "value"));
    REQUIRE(BindProbe(exec, e, "value", NodeId<ProbeCondition>(exec.scene, guard), "value"));
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    const state_tree_fixture::TestCallLog& log = exec.log;
    constexpr int32 Offset = state_tree_fixture::TestOutputOffset;

    // Start: 선택 앞 tick E 1(result 101) → K 평가 101 → F 입력 101·출력 E.value = 201.
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(run.ActiveIs("Root.A"));
    CHECK(log.Find("K", TestCall::TestCondition).value == Offset + 1);
    CHECK(log.Find("K", TestCall::EnterState).value == Offset + 1);
    CHECK(log.Find("F", TestCall::EnterState).value == Offset + 1);

    // Tick: E 202(result 302) → F 303(result 403)·Failed라 출력이 없어 E.value는 202 그대로다. 전환
    // condition C가 나가기 출력보다 먼저 그것을 본다.
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    CHECK(run.ActiveIs("Root.B"));
    CHECK(log.Find("E", TestCall::Tick, 1).value == 2 * Offset + 2);
    CHECK(log.Find("F", TestCall::Tick).value == 3 * Offset + 3);
    CHECK(log.Find("K", TestCall::StateCompleted).value == 3 * Offset + 2);
    CHECK(log.Find("C", TestCall::TestCondition).value == 2 * Offset + 2);
    CHECK(log.Find("K", TestCall::ExitState).value == 3 * Offset + 2);
    CHECK(log.Find("F", TestCall::ExitState).value == 3 * Offset + 2);

    // F.ExitState 출력(result 402)은 완료 결과와 상관없이 E.value에 간다.
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    CHECK(log.Find("E", TestCall::Tick, 2).value == 4 * Offset + 3);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 다시 고른 상태(Sustained)의 상태 변화 호출을 받지 않는 task: 들어가기 입력은 복사하고
// 나가기·들어가기 출력은 복사하지 않는다.
TEST(StateTreeBinding_ExecSustained) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle evaluator = exec.Evaluator("E");
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle task = exec.Task(root, "S");
    REQUIRE(!evaluator.IsNull() && !task.IsNull());
    exec.Get<ProbeTask>(task)->shouldStateChangeOnReselect = false;
    exec.Get<ProbeTask>(task)->shouldCallTick = false;
    // 나가기 전체 복사를 꺼 들어가기 입력 복사만 값을 바꾸게 한다.
    exec.Get<ProbeTask>(task)->shouldCopyBoundPropertiesOnExitState = false;
    REQUIRE(!exec.Goto(root, StateTreeTransitionTrigger::OnTick, root).IsNull());
    const Guid e = NodeId<ProbeEvaluator>(exec.scene, evaluator);
    const Guid s = NodeId<ProbeTask>(exec.scene, task);
    REQUIRE(BindProbe(exec, e, "result", s, "value"));
    REQUIRE(BindProbe(exec, e, "value", s, "result"));
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    const state_tree_fixture::TestCallLog& log = exec.log;
    constexpr int32 Offset = state_tree_fixture::TestOutputOffset;

    // Start: 선택 앞 tick E 1(result 101) → S 입력 101·result 201 → E.value = 201.
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(log.Find("S", TestCall::EnterState).value == Offset + 1);

    // Tick: E 202(result 302) → Root 다시 고르기. S는 불리지 않고 입력만 302가 된다.
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    CHECK(log.Find("E", TestCall::Tick, 1).value == 2 * Offset + 2);
    CHECK(log.Count("S", TestCall::EnterState) == 1);
    CHECK(log.Count("S", TestCall::ExitState) == 0);
    const TestTaskInstanceData* values = ProbeValues(run, s);
    REQUIRE(values != nullptr);
    CHECK(values->value == 3 * Offset + 2);
    CHECK(values->result == 2 * Offset + 1);

    // 출력이 갔으면 E.value가 S.result 201로 돌아가 202다.
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    CHECK(log.Find("E", TestCall::Tick, 2).value == 2 * Offset + 3);
    CHECK(run.context.Stop() == Status::Stopped);
}

TEST(StateTreeBinding_ExecConditions) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle parentTask = exec.Task(root, "PT");
    const ObjectHandle guarded = exec.Child(root, "A");
    const ObjectHandle fallback = exec.Child(root, "B");
    REQUIRE(!parentTask.IsNull() && !guarded.IsNull() && !fallback.IsNull());
    REQUIRE(!exec.Task(fallback, "BT").IsNull());
    const ObjectHandle condition = exec.EnterCondition(guarded, "C", true);
    REQUIRE(!condition.IsNull());
    exec.Get<ProbeCondition>(condition)->stateChangeEvents = true;
    REQUIRE(!exec.Goto(fallback, StateTreeTransitionTrigger::OnTick, guarded).IsNull());
    REQUIRE(BindProbe(exec, NodeId<ProbeTask>(exec.scene, parentTask), "result",
                      NodeId<ProbeCondition>(exec.scene, condition), "value"));
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ExecRun run(templ, exec.scene.env.allocator);
    REQUIRE(run.ready);
    const state_tree_fixture::TestCallLog& log = exec.log;
    constexpr int32 Offset = state_tree_fixture::TestOutputOffset;

    // Start: A를 고를 때 PT는 아직 활성이 아니다 — 목록이 강제 거짓이고 C는 불리지 않는다.
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(run.ActiveIs("Root.B"));
    CHECK(log.Count("C", TestCall::TestCondition) == 0);
    CHECK(logs.Count(LogLevel::Warning, ForcedFalseTemplate) == 1);

    // Tick: PT 1(result 101) 뒤 B → A 전환. 평가 앞 복사 101, 상태 변화 event 앞 복사도 101(평가가
    // 더한 1000을 덮는다).
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    CHECK(run.ActiveIs("Root.A"));
    CHECK(log.Count("C", TestCall::TestCondition) == 1);
    CHECK(log.Find("C", TestCall::TestCondition).value == Offset + 1);
    CHECK(log.Find("C", TestCall::EnterState).value == Offset + 1);
    CHECK(logs.Count(LogLevel::Warning, ForcedFalseTemplate) == 1);
    CHECK(run.context.Stop() == Status::Stopped);
}

TEST(StateTreeBinding_ExecOptionalContext) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const StateTreeExternalDataDesc descs[] = {{GeneratedType<TestContextValue>::Id(), "Value",
                                                exec.scene.NextId(), Requirement::Optional}};
    exec.scene.Schema(exec.tree)->contextDescs = Span<const StateTreeExternalDataDesc>(descs);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle guarded = exec.Child(root, "X");
    REQUIRE(!guarded.IsNull() && !exec.Child(root, "Y").IsNull());
    const ObjectHandle condition = exec.EnterCondition(guarded, "C", true);
    REQUIRE(!condition.IsNull());
    const StateTreeBindingSegment source[] = {
        Segment(FieldOf(exec.scene, GeneratedType<TestContextValue>::Id(), "value"))};
    const StateTreeBindingSegment target[] = {
        Segment(FieldOf(exec.scene, GeneratedType<TestTaskInstanceData>::Id(), "value"))};
    REQUIRE(Bind(exec.scene, exec.tree, descs[0].id, Span<const StateTreeBindingSegment>(source),
                 NodeId<ProbeCondition>(exec.scene, condition),
                 Span<const StateTreeBindingSegment>(target)));
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ.Get() != nullptr);
    auto valueType = exec.scene.registry.Types().AcquireValueType(
        GeneratedType<TestContextValue>::Id(), TypeKind::Struct);
    REQUIRE(valueType);
    TestContextValue value;
    value.value = ContextValue;
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);

    // 빈 선택 문맥 data: 소스 자리가 없어 목록이 강제 거짓이다.
    {
        ExecRun run(templ, exec.scene.env.allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(run.ActiveIs("Root.Y"));
        CHECK(exec.log.Count("C", TestCall::TestCondition) == 0);
        CHECK(logs.Count(LogLevel::Warning, ForcedFalseTemplate) == 1);
        CHECK(run.context.Stop() == Status::Stopped);
    }

    // 값이 있으면 평가 앞에 복사한다.
    {
        ExecRun run(templ, exec.scene.env.allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.SetContextDataByName(
            "Value", StateTreeDataView::Struct(valueType.Value(), &value)));
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(run.ActiveIs("Root.X"));
        CHECK(exec.log.Find("C", TestCall::TestCondition).value == ContextValue);
        CHECK(logs.Count(LogLevel::Warning, ForcedFalseTemplate) == 1);
        CHECK(run.context.Stop() == Status::Stopped);
    }
}

// 빈 선택 문맥 data에 묶인 입력은 그것만 빠지고 같은 task의 나머지 입력은 복사된다(7.9절).
TEST(StateTreeBinding_ExecOptionalContextTask) {
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    Allocator& allocator = scene.env.allocator;
    BindingValues source(allocator);
    BindingValues target(allocator);
    source.flag = true;
    source.precise = static_cast<double>(FixedSource);
    source.amount = static_cast<float>(LabelValue);
    source.mode = TestContextEnum::Second;
    target.count = KeptCount;
    const StateTreeExternalDataDesc descs[] = {
        {GeneratedType<TestContextValue>::Id(), "Value", scene.NextId(), Requirement::Optional}};
    ValuesTree made;
    REQUIRE(MakeValuesTree(scene, 1, source, target, made));
    scene.Schema(made.tree)->contextDescs = Span<const StateTreeExternalDataDesc>(descs);
    const Guid e = made.evaluator;
    const Guid t = made.task;
    const StateTreeBindingSegment contextValue[] = {
        Segment(FieldOf(scene, GeneratedType<TestContextValue>::Id(), "value"))};
    const StateTreeBindingSegment countTarget[] = {Segment(ValuesField(scene, "count"))};
    REQUIRE(Bind(scene, made.tree, descs[0].id, Span<const StateTreeBindingSegment>(contextValue),
                 t, Span<const StateTreeBindingSegment>(countTarget)));
    REQUIRE(BindValues(scene, made.tree, e, "flag", t, "flag"));
    REQUIRE(BindValues(scene, made.tree, e, "precise", t, "precise"));
    REQUIRE(BindValues(scene, made.tree, e, "amount", t, "amount"));
    REQUIRE(BindValues(scene, made.tree, e, "mode", t, "mode"));
    auto built = scene.Build(made.tree);
    REQUIRE(built);
    // 문맥 복사 뒤에 다른 복사가 있어야 이어지는지 본다(순서는 필드 id 순이다).
    const StateTreeTemplate& templ = *built.Value();
    const Span<const StateTreePropertyCopy> copies =
        BatchCopies(templ, NodeOf(templ, t).BindingsBatch());
    REQUIRE(!copies.IsEmpty());
    REQUIRE(copies[copies.Size() - 1].sourceHandle.source != StateTreeDataSourceType::ContextData);
    ExecRun run(built.Value(), allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);

    const BindingValues* values = TaskValues(run, t);
    REQUIRE(values != nullptr);
    CHECK(values->count == KeptCount);
    CHECK(values->flag);
    CHECK(values->precise == static_cast<double>(FixedSource));
    CHECK(values->amount == static_cast<float>(LabelValue));
    CHECK(values->mode == TestContextEnum::Second);
    CHECK(run.context.Stop() == Status::Stopped);
}

TEST(StateTreeBinding_ExecAllocationFailure) {
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    Allocator& allocator = scene.env.allocator;
    BindingValues source(allocator);
    BindingValues target(allocator);
    for (int32 value = 1; value <= 3; ++value) {
        REQUIRE(source.counts.TryPushBack(value));
    }

    TestContextValue label;
    label.value = LabelValue;
    REQUIRE(source.labels.TryPushBack(label));
    ValuesTree made;
    REQUIRE(MakeValuesTree(scene, 1, source, target, made));
    REQUIRE(BindValues(scene, made.tree, made.evaluator, "counts", made.task, "ratios"));
    REQUIRE(BindValues(scene, made.tree, made.evaluator, "labels", made.task, "labels"));
    auto built = scene.Build(made.tree);
    REQUIRE(built);
    state_tree_test::TreeLiveAllocator live(allocator);
    uint64 needed = 0;
    {
        ExecRun run(built.Value(), live);
        REQUIRE(run.ready);
        live.FailFrom(0);
        REQUIRE(run.context.Start() == Status::Running);
        REQUIRE(run.context.Stop() == Status::Stopped);
        needed = live.attempts;
    }

    REQUIRE(needed > 0);
    REQUIRE(live.live == 0);
    // 할당이 실패하는 시도마다: 복사 실패는 Error와 Failed이고 누수가 없다.
    uint32 copyFailures = 0;
    for (uint64 attempt = 1; attempt <= needed; ++attempt) {
        state_tree_test::TreeLogs attemptLogs(LogLevel::Warning);
        LogInstallScope attemptInstalled(attemptLogs.logs);
        {
            ExecRun run(built.Value(), live);
            REQUIRE(run.ready);
            live.FailFrom(attempt);
            const Status started = run.context.Start();
            CHECK(started == Status::Running || started == Status::Failed);
            static_cast<void>(run.context.Stop());
            const uint32 failures = attemptLogs.Count(LogLevel::Error, FailedTemplate);
            if (failures != 0 && started == Status::Failed) {
                ++copyFailures;
            }

            CHECK(run.data.GlobalSlotCount() == 0 && run.data.ActiveSlotCount() == 0);
        }

        live.FailFrom(0);
        CHECK(live.live == 0);
    }

    // 배열 승격 길이 바꾸기와 배열 copy가 각각 실패한다.
    CHECK(copyFailures >= 2);
}

} // namespace state_tree_binding_exec_tests_file

} // namespace rocks::test
