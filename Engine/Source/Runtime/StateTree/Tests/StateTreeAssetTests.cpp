#include "StateTreeTestSupport.h"

#include <StateTree/StateTreeInstanceData.h>

// StateTree 에셋·template 시험이다(Docs/Design/StateTree 3.10절, SR1a): 같은 에셋의 template
// 결정성(패키지 왕복 뒤 포함), instance data 전역 자리 만들기·소멸, 에디터 패키지 왕복.
namespace rocks::test {

namespace state_tree_asset_tests_file {

namespace {

using state_tree_fixture::TestCondition;
using state_tree_fixture::TestEvaluator;
using state_tree_fixture::TestEvaluatorNoInstance;
using state_tree_fixture::TestTask;
using state_tree_fixture::TestTaskInstanceData;

// 표본 트리의 값들이다.
constexpr int32 EvaluatorValue = 3;
constexpr int32 GlobalTaskValue = 5;
constexpr int32 TaskValue = 7;
constexpr float DelayDuration = 1.5f;
constexpr uint8 ConditionIndent = 2;

// 표본 트리를 채운다: evaluator 둘(instance 없음·있음), 전역 task, 뿌리 R[task·enter condition 둘·
// 전환(condition 하나)] 아래 K.
bool FillSampleTree(state_tree_test::TreeScene& scene, ObjectHandle tree) noexcept {
    const ObjectHandle plain = scene.Node<TestEvaluatorNoInstance>(tree, "Plain");
    const ObjectHandle evaluator = scene.Node<TestEvaluator>(tree, "Eval");
    const ObjectHandle global = scene.Node<TestTask>(tree, "Global");
    const ObjectHandle task = scene.Node<TestTask>(tree, "Task");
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
    scene.Get<TestTask>(global)->instance.value = GlobalTaskValue;
    TestTask* taskData = scene.Get<TestTask>(task);
    taskData->instance.value = TaskValue;
    taskData->consideredForCompletion = false;
    taskData->transitionHandlingPriority = StateTreeTransitionPriority::High;
    TestCondition* secondData = scene.Get<TestCondition>(second);
    secondData->expressionIndent = ConditionIndent;
    secondData->expressionOperand = StateTreeExpressionOperand::Or;
    secondData->evaluationMode = StateTreeConditionEvaluationMode::ForcedFalse;
    StateTreeState* rootData = scene.Get<StateTreeState>(root);
    rootData->tasksCompletion = StateTreeTaskCompletionType::All;
    rootData->checkPrerequisitesWhenActivatingChildDirectly = false;
    StateTreeTransition* transitionData = scene.Get<StateTreeTransition>(transition);
    transitionData->delayTransition = true;
    transitionData->delayDuration = DelayDuration;
    transitionData->reactivateTargetState = StateTreeTransitionChangeTypeRules::ForceSustained;
    scene.Get<StateTree>(tree)->globalTasksCompletion = StateTreeTaskCompletionType::All;
    return scene.Add(tree, &StateTree::evaluators, plain) &&
           scene.Add(tree, &StateTree::evaluators, evaluator) &&
           scene.Add(tree, &StateTree::globalTasks, global) && scene.AddRoot(tree, root) &&
           scene.AddChild(root, child) && scene.AddTask(root, task) &&
           scene.AddEnterCondition(root, first) && scene.AddEnterCondition(root, second) &&
           scene.AddCondition(transition, guard) && scene.AddTransition(root, transition);
}

bool SameState(const StateTreeCompactState& a, const StateTreeCompactState& b) noexcept {
    return a.name == b.name && a.tag == b.tag && a.parent == b.parent &&
           a.childrenBegin == b.childrenBegin && a.childrenEnd == b.childrenEnd &&
           a.enterConditionsBegin == b.enterConditionsBegin &&
           a.transitionsBegin == b.transitionsBegin && a.tasksBegin == b.tasksBegin &&
           a.parameterDataHandle == b.parameterDataHandle &&
           a.parameterTemplateIndex == b.parameterTemplateIndex &&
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
           a.hasFailedTriggerTransitions == b.hasFailedTriggerTransitions;
}

bool SameTransition(const StateTreeCompactTransition& a,
                    const StateTreeCompactTransition& b) noexcept {
    return a.conditionsBegin == b.conditionsBegin && a.conditionsNum == b.conditionsNum &&
           a.state == b.state && a.delayDuration == b.delayDuration &&
           a.delayRandomVariance == b.delayRandomVariance && a.trigger == b.trigger &&
           a.priority == b.priority && a.fallback == b.fallback &&
           a.changeTypeTargetStateRule == b.changeTypeTargetStateRule &&
           a.transitionEnabled == b.transitionEnabled;
}

bool SameNode(const StateTreeRuntimeNode& a, const StateTreeRuntimeNode& b) noexcept {
    return a.NodeIndex() == b.NodeIndex() && a.NodeId() == b.NodeId() &&
           a.NodeName() == b.NodeName() && a.NodeType() == b.NodeType() && a.Kind() == b.Kind() &&
           a.InstanceDataHandle() == b.InstanceDataHandle() &&
           a.InstanceTemplateIndex() == b.InstanceTemplateIndex();
}

// 두 template의 번호·표·기본값 형식이 같은가.
bool SameTemplates(const StateTreeTemplate& a, const StateTreeTemplate& b) noexcept {
    if (a.States().Size() != b.States().Size() ||
        a.Transitions().Size() != b.Transitions().Size() ||
        a.Frames().Size() != b.Frames().Size() || a.NodeCount() != b.NodeCount() ||
        a.InstanceTemplates().Size() != b.InstanceTemplates().Size() ||
        a.EvaluatorsBegin() != b.EvaluatorsBegin() || a.EvaluatorsNum() != b.EvaluatorsNum() ||
        a.GlobalTasksBegin() != b.GlobalTasksBegin() || a.GlobalTasksNum() != b.GlobalTasksNum() ||
        a.CompletionGlobalTasksMask() != b.CompletionGlobalTasksMask() ||
        a.CompletionGlobalTasksControl() != b.CompletionGlobalTasksControl() ||
        a.GlobalInstanceDataNum() != b.GlobalInstanceDataNum()) {
        return false;
    }

    for (usize index = 0; index < a.States().Size(); ++index) {
        if (!SameState(a.States()[index], b.States()[index])) {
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
    // 이름 표가 같은 번호를 준다.
    const StateTreeTemplate& templ = *first.Value();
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

TEST(StateTreeInstanceData_GlobalSlots) {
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
    const StateTreeDataHandle globalSlot = templ->Node(2).InstanceDataHandle();

    state_tree_test::TreeLiveAllocator allocator(scene.env.allocator);
    {
        StateTreeInstanceData data(allocator);
        REQUIRE(data.Initialize(templ));
        CHECK(data.Template() == templ.Get());
        CHECK(data.GlobalSlotCount() == 2);
        CHECK(data.TypeOf(evaluatorSlot) == GeneratedType<TestTaskInstanceData>::Id());
        auto* evaluatorValue = static_cast<TestTaskInstanceData*>(data.GetMutable(evaluatorSlot));
        auto* globalValue = static_cast<TestTaskInstanceData*>(data.GetMutable(globalSlot));
        REQUIRE(evaluatorValue != nullptr && globalValue != nullptr);
        CHECK(evaluatorValue->value == EvaluatorValue && globalValue->value == GlobalTaskValue);
        // 자리는 기본값의 사본이다.
        evaluatorValue->value = 42;
        CHECK(
            static_cast<const TestTaskInstanceData*>(templ->InstanceTemplates()[0].Data())->value ==
            EvaluatorValue);
        // SR1a는 전역 자리만 둔다(다른 종류·범위 밖은 null).
        CHECK(data.GetMutable(templ->Node(3).InstanceDataHandle()) == nullptr);
        CHECK(data.GetMutable(StateTreeDataHandle{}) == nullptr);
        CHECK(data.TypeOf(StateTreeDataHandle{}) == TypeId{});
        CHECK(allocator.live > 0);
        data.Reset();
        CHECK(data.GlobalSlotCount() == 0 && data.Template() == nullptr);
        CHECK(allocator.live == 0);
        // 다시 만들 수 있고 소멸자가 놓는다.
        REQUIRE(data.Initialize(templ));
        CHECK(data.GlobalSlotCount() == 2);
    }

    CHECK(allocator.live == 0);
    const uint64 needed = allocator.attempts / 2;

    // 어느 할당이 실패해도 만든 자리를 소멸하고 빈 상태로 남는다.
    for (uint64 attempt = 1; attempt <= needed; ++attempt) {
        StateTreeInstanceData data(allocator);
        allocator.FailFrom(attempt);
        auto made = data.Initialize(templ);
        CHECK(!made);
        CHECK(data.GlobalSlotCount() == 0 && data.Template() == nullptr);
        allocator.FailFrom(0);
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
    REQUIRE(root->children.Size() == 1 && root->tasks.Size() == 1);
    REQUIRE(root->enterConditions.Size() == 2 && root->transitions.Size() == 1);
    const TestTask* task = asset_test::Pointer<TestTask>(target, root->tasks[0]);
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
    CHECK(transition->trigger == StateTreeTransitionTrigger::OnStateCompleted);
    CHECK(transition->state.linkType == StateTreeTransitionType::GotoState);
    CHECK(transition->state.id == child->id);
    CHECK(transition->delayTransition && transition->delayDuration == DelayDuration);
    CHECK(transition->reactivateTargetState == StateTreeTransitionChangeTypeRules::ForceSustained);
    CHECK(transition->conditions.Size() == 1);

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
