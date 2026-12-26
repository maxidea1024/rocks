#include "StateTreeBagTestSupport.h"
#include "StateTreeBindingTestSupport.h"
#include "StateTreeTestSupport.h"

#include <StateTree/Runtime/StateTreeRuntimeConsideration.h>
#include <StateTree/Runtime/StateTreeRuntimeCondition.h>
#include <StateTree/StateTreeCompactParameters.h>
#include <StateTree/StateTreeInstanceData.h>
#include <StateTree/StateTreeParameterRef.generated.h>
#include <StateTree/StateTreeParameterRef.h>
#include <StateTree/StateTreePropertyFunction.generated.h>
#include <StateTree/StateTreePropertyRef.generated.h>
#include <StateTree/StateTreePropertyRef.h>
#include <StateTreeTestFixtures/ProbeConsideration.generated.h>
#include <StateTreeTestFixtures/ProbeConsideration.h>
#include <StateTreeTestFixtures/ProbeFunction.generated.h>
#include <StateTreeTestFixtures/ProbeFunction.h>
#include <StateTreeTestFixtures/ProbeFunctionInstanceData.generated.h>
#include <StateTreeTestFixtures/ProbeFunctionInstanceData.h>
#include <StateTreeTestFixtures/ProbeExecutionRuntimeData.generated.h>
#include <StateTreeTestFixtures/ProbeExecutionRuntimeData.h>
#include <StateTreeTestFixtures/PropertyRefRequiredData.generated.h>
#include <StateTreeTestFixtures/PropertyRefRequiredData.h>
#include <StateTreeTestFixtures/PropertyRefTask.generated.h>
#include <StateTreeTestFixtures/PropertyRefTask.h>
#include <StateTreeTestFixtures/TestContextValue.generated.h>
#include <StateTreeTestFixtures/TestContextValue.h>

// StateTree 에셋·template 시험이다(Docs/Design/StateTree 3.10절, SR1a): 같은 에셋의 template
// 결정성(패키지 왕복 뒤 포함), instance data Initialize(template만 쥔다 — SRD25), 에디터 패키지
// 왕복.
namespace rocks::test {

namespace state_tree_asset_tests_file {

namespace {

using state_tree_fixture::ProbeConsideration;
using state_tree_fixture::ProbeExecutionRuntimeData;
using state_tree_fixture::ProbeFunction;
using state_tree_fixture::ProbeFunctionInstanceData;
using state_tree_fixture::PropertyRefRequiredData;
using state_tree_fixture::PropertyRefTask;
using state_tree_fixture::TestCondition;
using state_tree_fixture::TestContextValue;
using state_tree_fixture::TestEvaluator;
using state_tree_fixture::TestEvaluatorNoInstance;
using state_tree_fixture::TestStateTask;
using state_tree_fixture::TestTaskInstanceData;

// 표본 트리의 값들이다.
constexpr int32 EvaluatorValue = 3;
constexpr int32 GlobalTaskValue = 5;
constexpr int32 TaskValue = 7;
constexpr float DelayDuration = 1.5f;
constexpr uint8 ConditionIndent = 2;
// 전역·상태 매개변수의 int32 멤버 이름과 기본값이다.
constexpr StringView ParameterName = "Value";
constexpr StringView ReferenceName = "Ref";
constexpr int32 GlobalParameterValue = 11;
constexpr int32 StateParameterValue = 13;
constexpr float CustomTickRate = 0.5f;
constexpr float ChildWeight = 2.5f;
constexpr float ConsiderationScore = 0.75f;
constexpr int32 FunctionLeft = 17;
constexpr int32 RuntimeCount = 19;
// event 서술의 태그다.
constexpr Guid EventTag{0x5352336100000000ull, 1};

// int32 멤버 하나짜리 매개변수 묶음을 만든다.
bool MakeParameters(state_tree_test::TreeScene& scene, int32 value, PropertyBag& out) noexcept {
    const state_tree_parameter_test::BagMember members[] = {
        {"Value", PropertyBagPropertyType::Int32}};
    return state_tree_parameter_test::MakeBag(scene.registry.Types(), scene.env.allocator, members,
                                              out) &&
           out.SetInt64(ParameterName, value).IsOk();
}

// 전역 매개변수, root 상태 매개변수와 그 사이 binding·Tick 복사 마커를 채운다.
bool FillParameters(state_tree_test::TreeScene& scene, ObjectHandle tree,
                    ObjectHandle root) noexcept {
    StateTree* treeData = scene.Get<StateTree>(tree);
    StateTreeState* rootData = scene.Get<StateTreeState>(root);
    if (!MakeParameters(scene, GlobalParameterValue, treeData->parameters) ||
        !MakeParameters(scene, StateParameterValue, rootData->parameters)) {
        return false;
    }

    treeData->parametersId = scene.NextId();
    rootData->parametersId = scene.NextId();
    rootData->copyParameterBindingsOnTick = true;
    rootData->hasCustomTickRate = true;
    rootData->customTickRate = CustomTickRate;
    scene.Schema(tree)->allowScheduledTick = true;
    const StateTreeBindingSegment value[] = {
        state_tree_binding_test::Segment(state_tree_parameter_test::BagField(0))};
    return state_tree_binding_test::Bind(
        scene, tree, treeData->parametersId, Span<const StateTreeBindingSegment>(value),
        rootData->parametersId, Span<const StateTreeBindingSegment>(value));
}

// 전역 매개변수를 가리키는 property ref task를 child에 더한다.
bool AddReferenceTask(state_tree_test::TreeScene& scene, ObjectHandle tree,
                      ObjectHandle child) noexcept {
    const ObjectHandle task = scene.Node<PropertyRefTask>(tree, "Ref");
    if (task.IsNull() || !scene.AddTask(child, task)) {
        return false;
    }

    const StateTreeBindingSegment value[] = {
        state_tree_binding_test::Segment(state_tree_parameter_test::BagField(0))};
    const StateTreeBindingSegment count[] = {
        state_tree_binding_test::Segment(state_tree_binding_test::FieldOf(
            scene, GeneratedType<PropertyRefRequiredData>::Id(), "count"))};
    return state_tree_binding_test::Bind(scene, tree, scene.Get<StateTree>(tree)->parametersId,
                                         Span<const StateTreeBindingSegment>(value),
                                         scene.Get<PropertyRefTask>(task)->id,
                                         Span<const StateTreeBindingSegment>(count));
}

// child에 필요 event와, 같은 태그를 기다리는 OnEvent 전환을 더한다.
bool AddEvents(state_tree_test::TreeScene& scene, ObjectHandle tree, ObjectHandle child) noexcept {
    StateTreeEventDesc desc;
    desc.tag.id = EventTag;
    desc.payloadType = GeneratedType<TestContextValue>::Id();
    desc.consumeEventOnSelect = false;
    StateTreeState* childData = scene.Get<StateTreeState>(child);
    childData->hasRequiredEventToEnter = true;
    childData->requiredEventToEnter = desc;
    const ObjectHandle transition = scene.Transition(tree, StateTreeTransitionTrigger::OnEvent,
                                                     StateTreeTransitionType::Succeeded);
    StateTreeTransition* data = scene.Get<StateTreeTransition>(transition);
    if (data == nullptr) {
        return false;
    }

    data->requiredEvent = desc;
    return scene.AddTransition(child, transition);
}

// root가 가장 높은 utility로 고르게 하고 child에 weight와 consideration 둘을 더한다.
bool AddConsiderations(state_tree_test::TreeScene& scene, ObjectHandle tree, ObjectHandle root,
                       ObjectHandle child) noexcept {
    const ObjectHandle first = scene.Node<ProbeConsideration>(tree, "Near");
    const ObjectHandle second = scene.Node<ProbeConsideration>(tree, "Healthy");
    ProbeConsideration* secondData = scene.Get<ProbeConsideration>(second);
    if (first.IsNull() || secondData == nullptr) {
        return false;
    }

    secondData->score = ConsiderationScore;
    secondData->expressionIndent = ConditionIndent;
    secondData->expressionOperand = StateTreeExpressionOperand::Multiply;
    scene.Get<StateTreeState>(root)->selectionBehavior =
        StateTreeStateSelectionBehavior::TrySelectChildrenWithHighestUtility;
    scene.Get<StateTreeState>(child)->weight = ChildWeight;
    return scene.Add(child, &StateTreeState::considerations, first) &&
           scene.Add(child, &StateTreeState::considerations, second);
}

// 결과가 task의 value를 채우는 property function을 더한다.
bool AddFunction(state_tree_test::TreeScene& scene, ObjectHandle tree, ObjectHandle task) noexcept {
    const ObjectHandle node = scene.Node<ProbeFunction>(tree, "Scale");
    ProbeFunction* function = scene.Get<ProbeFunction>(node);
    if (function == nullptr || !scene.Add(tree, &StateTree::propertyFunctions, node)) {
        return false;
    }

    function->instance.left = FunctionLeft;
    const StateTreeBindingSegment from[] = {
        state_tree_binding_test::Segment(state_tree_binding_test::FieldOf(
            scene, GeneratedType<ProbeFunctionInstanceData>::Id(), "result"))};
    const StateTreeBindingSegment to[] = {
        state_tree_binding_test::Segment(state_tree_binding_test::FieldOf(
            scene, GeneratedType<TestTaskInstanceData>::Id(), "value"))};
    return state_tree_binding_test::Bind(
        scene, tree, function->id, Span<const StateTreeBindingSegment>(from),
        scene.Get<TestStateTask>(task)->id, Span<const StateTreeBindingSegment>(to));
}

// property ref task의 ref 번호다(그 task가 없으면 무효).
StateTreeIndex16 ReferenceOf(const StateTreeTemplate& templ) noexcept {
    for (const StateTreeInstanceValue& value : templ.InstanceTemplates()) {
        if (value.Type().Id() == GeneratedType<PropertyRefRequiredData>::Id()) {
            return static_cast<const PropertyRefRequiredData*>(value.Data())->count.index;
        }
    }

    return StateTreeIndex16{};
}

// 두 묶음이 같은 서술과 같은 Value(또는 같은 Ref)인가(둘 다 비어 있어도 같다).
bool SameParameters(const PropertyBag& a, const PropertyBag& b) noexcept {
    if (a.IsEmpty() || b.IsEmpty()) {
        return a.IsEmpty() && b.IsEmpty();
    }

    if (a.StructType().Id() != b.StructType().Id()) {
        return false;
    }

    const TypeId type = GeneratedType<StateTreeParameterRef>::Id();
    const auto leftReference = a.GetStruct(ReferenceName, type);
    const auto rightReference = b.GetStruct(ReferenceName, type);
    if (leftReference && rightReference) {
        const auto& left = *static_cast<const StateTreeParameterRef*>(leftReference.Value());
        const auto& right = *static_cast<const StateTreeParameterRef*>(rightReference.Value());
        return left.Type() == right.Type() && left.optional == right.optional &&
               left.index == right.index;
    }

    auto left = a.GetInt64(ParameterName);
    auto right = b.GetInt64(ParameterName);
    return left && right && left.Value() == right.Value();
}

// template의 index 상태 매개변수 기본값이다.
const PropertyBag& StateDefaults(const StateTreeTemplate& templ, usize index) noexcept {
    const StateTreeInstanceValue& value =
        templ.InstanceTemplates()[templ.States()[index].parameterTemplateIndex.value];
    return static_cast<const StateTreeCompactParameters*>(value.Data())->parameters;
}

// K의 매개변수다: 묶지 않아도 되는 매개변수 ref 하나(형식이 패키지에 남는지 본다 — 8.7절).
bool FillParameterReference(state_tree_test::TreeScene& scene, StateTreeState& state) noexcept {
    const TypeId type = GeneratedType<StateTreeParameterRef>::Id();
    const state_tree_parameter_test::BagMember members[] = {
        {"Ref", PropertyBagPropertyType::Struct, type}};
    const StateTreeParameterRef reference =
        StateTreeParameterRef::ToOptional<Array<TestContextValue>>();
    state.parametersId = scene.NextId();
    return state_tree_parameter_test::MakeBag(scene.registry.Types(), scene.env.allocator, members,
                                              state.parameters) &&
           state.parameters.SetStruct(ReferenceName, type, &reference).IsOk();
}

// 표본 트리를 채운다: evaluator 둘(instance 없음·있음), 전역 task, 뿌리 R[task·enter condition 둘·
// 전환(condition 하나)·매개변수·task의 값을 채우는 함수] 아래 K[property ref task·필요
// event·OnEvent 전환·consideration 둘]. 전역 매개변수가 R 매개변수에 묶여 있고 K의 ref가 가리킨다.
bool FillSampleTree(state_tree_test::TreeScene& scene, ObjectHandle tree) noexcept {
    const ObjectHandle plain = scene.Node<TestEvaluatorNoInstance>(tree, "Plain");
    const ObjectHandle evaluator = scene.Node<TestEvaluator>(tree, "Eval");
    const ObjectHandle global = scene.Node<TestStateTask>(tree, "Global");
    const ObjectHandle task = scene.Node<TestStateTask>(tree, "Task");
    const ObjectHandle first = scene.Node<TestCondition>(tree, "First");
    const ObjectHandle second = scene.Node<TestCondition>(tree, "Second");
    const ObjectHandle guard = scene.Node<TestCondition>(tree, "Guard");
    const ObjectHandle root = scene.State(tree, "R");
    const ObjectHandle child = scene.State(tree, "K");
    const ObjectHandle transition =
        scene.Transition(tree, StateTreeTransitionTrigger::OnStateCompleted,
                         StateTreeTransitionType::GotoState, child);
    if (transition.IsNull()) {
        return false;
    }

    scene.Get<TestEvaluator>(evaluator)->instance.value = EvaluatorValue;
    scene.Get<TestStateTask>(global)->instance.value = GlobalTaskValue;
    TestStateTask* taskData = scene.Get<TestStateTask>(task);
    taskData->instance.value = TaskValue;
    taskData->hasRuntime = true;
    taskData->runtime.count = RuntimeCount;
    taskData->consideredForCompletion = false;
    taskData->transitionHandlingPriority = StateTreeTransitionPriority::High;
    TestCondition* secondData = scene.Get<TestCondition>(second);
    secondData->expressionIndent = ConditionIndent;
    secondData->expressionOperand = StateTreeExpressionOperand::Or;
    secondData->evaluationMode = StateTreeConditionEvaluationMode::ForcedFalse;
    StateTreeState* rootData = scene.Get<StateTreeState>(root);
    rootData->tasksCompletion = StateTreeTaskCompletionType::All;
    rootData->checkPrerequisitesWhenActivatingChildDirectly = false;
    // 연결 상태가 아니면 컴파일이 보지 않는다(저장만 확인한다).
    scene.Get<StateTreeState>(child)->linkedSubtree = rootData->id;
    if (!scene.Get<StateTreeState>(child)->parameterOverrides.TryPushBack(rootData->id)) {
        return false;
    }

    StateTreeTransition* transitionData = scene.Get<StateTreeTransition>(transition);
    transitionData->delayTransition = true;
    transitionData->delayDuration = DelayDuration;
    transitionData->reactivateTargetState = StateTreeTransitionChangeTypeRules::ForceSustained;
    scene.Get<StateTree>(tree)->globalTasksCompletion = StateTreeTaskCompletionType::All;
    return AddFunction(scene, tree, task) && scene.Add(tree, &StateTree::evaluators, plain) &&
           scene.Add(tree, &StateTree::evaluators, evaluator) &&
           scene.Add(tree, &StateTree::globalTasks, global) && scene.AddRoot(tree, root) &&
           scene.AddChild(root, child) && scene.AddTask(root, task) &&
           scene.AddEnterCondition(root, first) && scene.AddEnterCondition(root, second) &&
           scene.AddCondition(transition, guard) && scene.AddTransition(root, transition) &&
           FillParameterReference(scene, *scene.Get<StateTreeState>(child)) &&
           FillParameters(scene, tree, root) && AddReferenceTask(scene, tree, child) &&
           AddEvents(scene, tree, child) && AddConsiderations(scene, tree, root, child);
}

bool SameEvent(const StateTreeCompactEventDesc& a, const StateTreeCompactEventDesc& b) noexcept {
    return a.tag == b.tag && a.payloadType == b.payloadType;
}

bool SameState(const StateTreeCompactState& a, const StateTreeCompactState& b) noexcept {
    return a.name == b.name && a.tag == b.tag && a.parent == b.parent &&
           a.childrenBegin == b.childrenBegin && a.childrenEnd == b.childrenEnd &&
           a.enterConditionsBegin == b.enterConditionsBegin &&
           a.considerationsBegin == b.considerationsBegin &&
           a.considerationsNum == b.considerationsNum && a.weight == b.weight &&
           a.considerationScopeSize == b.considerationScopeSize &&
           a.considerationScopeAlignment == b.considerationScopeAlignment &&
           a.transitionsBegin == b.transitionsBegin && a.tasksBegin == b.tasksBegin &&
           a.parameterDataHandle == b.parameterDataHandle &&
           a.parameterTemplateIndex == b.parameterTemplateIndex &&
           a.parameterBindingsBatch == b.parameterBindingsBatch &&
           a.copyParameterBindingsOnTick == b.copyParameterBindingsOnTick &&
           a.hasCustomTickRate == b.hasCustomTickRate && a.customTickRate == b.customTickRate &&
           a.completionTasksMask == b.completionTasksMask &&
           a.completionTasksMaskBufferIndex == b.completionTasksMaskBufferIndex &&
           a.completionTasksMaskBitsOffset == b.completionTasksMaskBitsOffset &&
           a.completionTasksControl == b.completionTasksControl &&
           a.enterConditionsNum == b.enterConditionsNum && a.transitionsNum == b.transitionsNum &&
           a.tasksNum == b.tasksNum && a.enabledTasksNum == b.enabledTasksNum &&
           a.instanceDataNum == b.instanceDataNum && a.depth == b.depth && a.type == b.type &&
           a.selectionBehavior == b.selectionBehavior && a.enabled == b.enabled &&
           a.checkPrerequisitesWhenActivatingChildDirectly ==
               b.checkPrerequisitesWhenActivatingChildDirectly &&
           a.hasStateChangeConditions == b.hasStateChangeConditions &&
           a.hasTickTriggerTransitions == b.hasTickTriggerTransitions &&
           a.hasCompletedTriggerTransitions == b.hasCompletedTriggerTransitions &&
           a.hasSucceededTriggerTransitions == b.hasSucceededTriggerTransitions &&
           a.hasFailedTriggerTransitions == b.hasFailedTriggerTransitions &&
           a.hasEventTriggerTransitions == b.hasEventTriggerTransitions &&
           a.hasRequiredEvent == b.hasRequiredEvent &&
           a.consumeEventOnSelect == b.consumeEventOnSelect &&
           SameEvent(a.requiredEventToEnter, b.requiredEventToEnter);
}

bool SameTransition(const StateTreeCompactTransition& a,
                    const StateTreeCompactTransition& b) noexcept {
    return a.conditionsBegin == b.conditionsBegin && a.conditionsNum == b.conditionsNum &&
           a.state == b.state && a.delay == b.delay && a.trigger == b.trigger &&
           a.priority == b.priority && a.fallback == b.fallback &&
           a.changeTypeTargetStateRule == b.changeTypeTargetStateRule &&
           a.transitionEnabled == b.transitionEnabled &&
           a.consumeEventOnSelect == b.consumeEventOnSelect &&
           SameEvent(a.requiredEvent, b.requiredEvent);
}

// 식을 이루는 노드(condition·consideration)의 연산과 들여쓰기가 같은가.
template <class Node>
bool SameExpressionOf(const StateTreeRuntimeNode& a, const StateTreeRuntimeNode& b) noexcept {
    const Node& left = static_cast<const Node&>(a);
    const Node& right = static_cast<const Node&>(b);
    return left.Operand() == right.Operand() && left.DeltaIndent() == right.DeltaIndent();
}

bool SameExpression(const StateTreeRuntimeNode& a, const StateTreeRuntimeNode& b) noexcept {
    switch (a.Kind()) {
    case StateTreeNodeKind::Condition:
        return SameExpressionOf<StateTreeRuntimeCondition>(a, b);
    case StateTreeNodeKind::Consideration:
        return SameExpressionOf<StateTreeRuntimeConsideration>(a, b);
    default:
        return true;
    }
}

bool SameNode(const StateTreeRuntimeNode& a, const StateTreeRuntimeNode& b) noexcept {
    return a.NodeIndex() == b.NodeIndex() && a.NodeId() == b.NodeId() &&
           a.NodeName() == b.NodeName() && a.NodeType() == b.NodeType() && a.Kind() == b.Kind() &&
           a.InstanceDataHandle() == b.InstanceDataHandle() &&
           a.InstanceTemplateIndex() == b.InstanceTemplateIndex() &&
           a.ExecutionRuntimeIndex() == b.ExecutionRuntimeIndex() && SameExpression(a, b);
}

// 두 실행 runtime data 표가 같은가(표본 트리의 것은 모두 ProbeExecutionRuntimeData다).
bool SameRuntimeData(Span<const StateTreeInstanceValue> a,
                     Span<const StateTreeInstanceValue> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        const TypeId type = GeneratedType<ProbeExecutionRuntimeData>::Id();
        if (a[index].Type().Id() != type || b[index].Type().Id() != type ||
            static_cast<const ProbeExecutionRuntimeData*>(a[index].Data())->count !=
                static_cast<const ProbeExecutionRuntimeData*>(b[index].Data())->count) {
            return false;
        }
    }

    return true;
}

// 두 template의 번호·테이블·기본값 형식이 같은가.
bool SameTemplates(const StateTreeTemplate& a, const StateTreeTemplate& b) noexcept {
    if (a.States().Size() != b.States().Size() ||
        a.Transitions().Size() != b.Transitions().Size() ||
        a.Frames().Size() != b.Frames().Size() || a.NodeCount() != b.NodeCount() ||
        a.InstanceTemplates().Size() != b.InstanceTemplates().Size() ||
        a.EvaluatorsBegin() != b.EvaluatorsBegin() || a.EvaluatorsNum() != b.EvaluatorsNum() ||
        a.GlobalTasksBegin() != b.GlobalTasksBegin() || a.GlobalTasksNum() != b.GlobalTasksNum() ||
        a.CompletionGlobalTasksMask() != b.CompletionGlobalTasksMask() ||
        a.CompletionGlobalTasksControl() != b.CompletionGlobalTasksControl() ||
        a.GlobalInstanceDataNum() != b.GlobalInstanceDataNum() ||
        a.PropertyReferences().Size() != b.PropertyReferences().Size() ||
        ReferenceOf(a) != ReferenceOf(b) || a.NeedsTagDictionary() != b.NeedsTagDictionary() ||
        !SameRuntimeData(a.ExecutionRuntimeTemplates(), b.ExecutionRuntimeTemplates()) ||
        !SameParameters(a.DefaultParameters(), b.DefaultParameters())) {
        return false;
    }

    for (usize index = 0; index < a.States().Size(); ++index) {
        if (!SameState(a.States()[index], b.States()[index]) ||
            !SameParameters(StateDefaults(a, index), StateDefaults(b, index))) {
            return false;
        }
    }

    for (usize index = 0; index < a.Transitions().Size(); ++index) {
        if (!SameTransition(a.Transitions()[index], b.Transitions()[index])) {
            return false;
        }
    }

    for (usize index = 0; index < a.Frames().Size(); ++index) {
        if (a.Frames()[index].rootState != b.Frames()[index].rootState ||
            a.Frames()[index].numberOfTasksStatusMasks !=
                b.Frames()[index].numberOfTasksStatusMasks) {
            return false;
        }
    }

    for (usize index = 0; index < a.NodeCount(); ++index) {
        if (!SameNode(a.Node(index), b.Node(index))) {
            return false;
        }
    }

    for (usize index = 0; index < a.InstanceTemplates().Size(); ++index) {
        if (a.InstanceTemplates()[index].Type().Id() != b.InstanceTemplates()[index].Type().Id()) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(StateTreeCompile_Deterministic) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    const ObjectHandle tree = scene.Tree(90);
    REQUIRE(FillSampleTree(scene, tree));
    auto first = scene.Build(tree);
    auto second = scene.Build(tree);
    REQUIRE(first && second);
    CHECK(first.Value().Get() != second.Value().Get());
    CHECK(SameTemplates(*first.Value(), *second.Value()));
    const StateTreeTemplate& templ = *first.Value();
    CHECK(!templ.DefaultParameters().IsEmpty() && !StateDefaults(templ, 0).IsEmpty());
    CHECK(templ.States()[0].parameterBindingsBatch.IsValid());
    CHECK(templ.States()[0].copyParameterBindingsOnTick);
    CHECK(templ.States()[0].hasCustomTickRate);
    CHECK(templ.States()[0].customTickRate == CustomTickRate);
    CHECK(templ.PropertyReferences().Size() == 1 && ReferenceOf(templ).value == 0);
    CHECK(templ.NeedsTagDictionary() && templ.States()[1].hasRequiredEvent);
    REQUIRE(templ.ExecutionRuntimeTemplates().Size() == 1);
    CHECK(static_cast<const ProbeExecutionRuntimeData*>(templ.ExecutionRuntimeTemplates()[0].Data())
              ->count == RuntimeCount);
    CHECK(templ.States()[1].requiredEventToEnter.payloadType ==
          GeneratedType<TestContextValue>::Id());
    CHECK(templ.States()[1].considerationsNum == 2 && templ.States()[1].weight == ChildWeight);
    // 이름 테이블이 같은 번호를 준다.
    for (usize index = 0; index < templ.NodeCount(); ++index) {
        CHECK(second.Value()->FindNode(templ.Node(index).NodeId()).value == index);
    }

    // 패키지 왕복 뒤에도 같다.
    asset_test::AssetEnv& env = scene.env;
    const ObjectHandle package = scene.packages[0].Handle();
    Array<uint8> files[1] = {
        asset_test::Write(env.allocator, *env.source, package, asset_test::EditorOptions())};
    REQUIRE(!files[0].IsEmpty());
    RootRef<Object> roots[1];
    ObjectHandle loadedPackages[1];
    REQUIRE(asset_test::LoadAll(env, *env.target, Span<Array<uint8>>(files, 1), PackageKind::Editor,
                                nullptr, Span<RootRef<Object>>(roots, 1),
                                Span<ObjectHandle>(loadedPackages, 1)));
    auto loaded =
        env.target->FindObject(env.target->OwnerAccess(), loadedPackages[0], StringView());
    REQUIRE(loaded);
    auto reloaded = BuildStateTreeTemplate(*env.target, env.target->OwnerAccess(), loaded.Value(),
                                           env.allocator);
    REQUIRE(reloaded);
    CHECK(SameTemplates(*first.Value(), *reloaded.Value()));
}

TEST(StateTreeInstanceData_InitializeHoldsTemplate) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    const ObjectHandle tree = scene.Tree(91);
    REQUIRE(FillSampleTree(scene, tree));
    auto built = scene.Build(tree);
    REQUIRE(built);
    const SharedPtr<const StateTreeTemplate> templ = built.Value();
    REQUIRE(templ->GlobalInstanceDataNum() == 2);
    const StateTreeDataHandle evaluatorSlot = templ->Node(1).InstanceDataHandle();

    // SRD25: Initialize는 template만 쥔다 — 전역 자리는 Start가 만든다(StateTreeExec_StartStop).
    state_tree_test::TreeLiveAllocator allocator(scene.env.allocator);
    {
        StateTreeInstanceData data(allocator);
        REQUIRE(data.Initialize(templ));
        CHECK(data.Template() == templ.Get());
        CHECK(data.GlobalSlotCount() == 0 && data.ActiveSlotCount() == 0);
        CHECK(data.GetMutable(evaluatorSlot) == nullptr);
        CHECK(data.TypeOf(evaluatorSlot) == TypeId{});
        CHECK(data.ExecutionState().treeRunStatus == StateTreeRunStatus::Unset);
        CHECK(data.ExecutionState().lastTickStatus == StateTreeRunStatus::Failed);
        CHECK(!data.ExecutionState().hasFrame);
        // 약한 문맥이 찾아올 연결점 하나만 만든다(9.13절).
        CHECK(allocator.attempts == 1 && allocator.live == 1);
        data.Reset();
        CHECK(data.Template() == nullptr);
        CHECK(allocator.live == 0);
    }

    StateTreeInstanceData empty(allocator);
    auto rejected = empty.Initialize(SharedPtr<const StateTreeTemplate>());
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
}

TEST(StateTreeAsset_PackageRoundTrip) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    const ObjectHandle tree = scene.Tree(92);
    REQUIRE(FillSampleTree(scene, tree));
    asset_test::AssetEnv& env = scene.env;
    const ObjectHandle package = scene.packages[0].Handle();
    const Array<uint8> saved =
        asset_test::Write(env.allocator, *env.source, package, asset_test::EditorOptions());
    REQUIRE(!saved.IsEmpty());
    Array<uint8> files[1] = {asset_test::Copy(env.allocator, saved.View())};
    RootRef<Object> roots[1];
    ObjectHandle loadedPackages[1];
    REQUIRE(asset_test::LoadAll(env, *env.target, Span<Array<uint8>>(files, 1), PackageKind::Editor,
                                nullptr, Span<RootRef<Object>>(roots, 1),
                                Span<ObjectHandle>(loadedPackages, 1)));
    auto asset = env.target->FindObject(env.target->OwnerAccess(), loadedPackages[0], StringView());
    REQUIRE(asset);
    ObjectRegistry& target = *env.target;
    const StateTree* loadedTree = asset_test::Pointer<StateTree>(target, asset.Value());
    REQUIRE(loadedTree != nullptr);
    CHECK(loadedTree->globalTasksCompletion == StateTreeTaskCompletionType::All);
    REQUIRE(loadedTree->evaluators.Size() == 2 && loadedTree->globalTasks.Size() == 1);
    REQUIRE(loadedTree->subTrees.Size() == 1);
    const TestEvaluator* loadedEvaluator =
        asset_test::Pointer<TestEvaluator>(target, loadedTree->evaluators[1]);
    REQUIRE(loadedEvaluator != nullptr);
    CHECK(loadedEvaluator->instance.value == EvaluatorValue);
    CHECK(loadedEvaluator->name == scene.N("Eval"));

    // 상태(id·이름·필드·자식)와 하위 객체 task·condition·전환이 돌아온다.
    const StateTreeState* source =
        scene.Get<StateTreeState>(scene.Get<StateTree>(tree)->subTrees[0]);
    const StateTreeState* root =
        asset_test::Pointer<StateTreeState>(target, loadedTree->subTrees[0]);
    REQUIRE(source != nullptr && root != nullptr);
    CHECK(root->id == source->id && root->name == scene.N("R"));
    CHECK(root->tasksCompletion == StateTreeTaskCompletionType::All);
    CHECK(!root->checkPrerequisitesWhenActivatingChildDirectly);
    const StateTree* sourceTree = scene.Get<StateTree>(tree);
    CHECK(loadedTree->parametersId == sourceTree->parametersId);
    CHECK(!loadedTree->parameters.IsEmpty());
    CHECK(SameParameters(loadedTree->parameters, sourceTree->parameters));
    CHECK(root->parametersId == source->parametersId);
    CHECK(!root->parameters.IsEmpty() && SameParameters(root->parameters, source->parameters));
    CHECK(root->copyParameterBindingsOnTick);
    CHECK(root->hasCustomTickRate && root->customTickRate == CustomTickRate);
    // 전역 → R 매개변수 복사, K의 property ref, 함수 → Task다.
    CHECK(loadedTree->bindings.Size() == 3);
    REQUIRE(loadedTree->propertyFunctions.Size() == 1);
    const ProbeFunction* function =
        asset_test::Pointer<ProbeFunction>(target, loadedTree->propertyFunctions[0]);
    REQUIRE(function != nullptr);
    CHECK(function->instance.left == FunctionLeft);
    CHECK(function->id ==
          scene.Get<StateTreePropertyFunction>(sourceTree->propertyFunctions[0])->id);
    REQUIRE(root->children.Size() == 1 && root->tasks.Size() == 1);
    REQUIRE(root->enterConditions.Size() == 2 && root->transitions.Size() == 1);
    const TestStateTask* task = asset_test::Pointer<TestStateTask>(target, root->tasks[0]);
    REQUIRE(task != nullptr);
    CHECK(task->instance.value == TaskValue && !task->consideredForCompletion);
    CHECK(task->transitionHandlingPriority == StateTreeTransitionPriority::High);
    const TestCondition* condition =
        asset_test::Pointer<TestCondition>(target, root->enterConditions[1]);
    REQUIRE(condition != nullptr);
    CHECK(condition->expressionIndent == ConditionIndent);
    CHECK(condition->expressionOperand == StateTreeExpressionOperand::Or);
    CHECK(condition->evaluationMode == StateTreeConditionEvaluationMode::ForcedFalse);
    const StateTreeTransition* transition =
        asset_test::Pointer<StateTreeTransition>(target, root->transitions[0]);
    REQUIRE(transition != nullptr);
    const StateTreeState* child = asset_test::Pointer<StateTreeState>(target, root->children[0]);
    REQUIRE(child != nullptr);
    CHECK(child->linkedSubtree == root->id);
    REQUIRE(child->parameterOverrides.Size() == 1);
    CHECK(child->parameterOverrides[0] == root->id);
    const auto reference =
        child->parameters.GetStruct(ReferenceName, GeneratedType<StateTreeParameterRef>::Id());
    REQUIRE(reference);
    const auto& loadedReference = *static_cast<const StateTreeParameterRef*>(reference.Value());
    CHECK(loadedReference.valueType == StateTreeRefValueType::Struct);
    CHECK(loadedReference.typeId == GeneratedType<TestContextValue>::Id());
    CHECK(loadedReference.isArray && loadedReference.optional);
    CHECK(transition->trigger == StateTreeTransitionTrigger::OnStateCompleted);
    CHECK(transition->state.linkType == StateTreeTransitionType::GotoState);
    CHECK(transition->state.id == child->id);
    CHECK(transition->delayTransition && transition->delayDuration == DelayDuration);
    CHECK(transition->reactivateTargetState == StateTreeTransitionChangeTypeRules::ForceSustained);
    CHECK(transition->conditions.Size() == 1);

    // weight와 consideration의 식 칸·값도 돌아온다.
    CHECK(root->selectionBehavior ==
          StateTreeStateSelectionBehavior::TrySelectChildrenWithHighestUtility);
    CHECK(child->weight == ChildWeight);
    REQUIRE(child->considerations.Size() == 2);
    const ProbeConsideration* consideration =
        asset_test::Pointer<ProbeConsideration>(target, child->considerations[1]);
    REQUIRE(consideration != nullptr);
    CHECK(consideration->score == ConsiderationScore);
    CHECK(consideration->expressionIndent == ConditionIndent);
    CHECK(consideration->expressionOperand == StateTreeExpressionOperand::Multiply);

    // 필요 event와 OnEvent 전환의 서술도 돌아온다.
    CHECK(child->hasRequiredEventToEnter && child->requiredEventToEnter.tag.id == EventTag);
    CHECK(child->requiredEventToEnter.payloadType == GeneratedType<TestContextValue>::Id());
    CHECK(!child->requiredEventToEnter.consumeEventOnSelect);
    REQUIRE(child->transitions.Size() == 1);
    const StateTreeTransition* onEvent =
        asset_test::Pointer<StateTreeTransition>(target, child->transitions[0]);
    REQUIRE(onEvent != nullptr);
    CHECK(onEvent->trigger == StateTreeTransitionTrigger::OnEvent);
    CHECK(onEvent->requiredEvent.tag.id == EventTag);
    CHECK(onEvent->requiredEvent.payloadType == GeneratedType<TestContextValue>::Id());
    CHECK(!onEvent->requiredEvent.consumeEventOnSelect);

    // 재저장 byte가 같다.
    auto contents =
        ReadPackage(env.allocator, saved.View(), asset_test::LoadOptions(PackageKind::Editor).read);
    REQUIRE(contents);
    const Array<uint8> resaved =
        asset_test::ResaveAsRead(env.allocator, target, loadedPackages[0], contents.Value());
    CHECK(asset_test::SameBytes(saved.View(), resaved.View()));
}

} // namespace state_tree_asset_tests_file

} // namespace rocks::test
