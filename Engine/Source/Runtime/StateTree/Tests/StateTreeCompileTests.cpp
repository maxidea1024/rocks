#include "StateTreeCompileMessages.h"
#include "StateTreeTestSupport.h"

// StateTree 컴파일 시험이다(Docs/Design/StateTree 3.10절, SR1a): 상태 전위 번호·frame·둘째 차례
// 순회, 노드 번호와 데이터 handle, instance 자리 배치와 기본값, 완료 mask, 상태 수 상한.
namespace rocks::test {

namespace state_tree_compile_tests_file {

namespace {

using state_tree_fixture::TestCondition;
using state_tree_fixture::TestEvaluator;
using state_tree_fixture::TestEvaluatorNoInstance;
using state_tree_fixture::TestStateTask;
using state_tree_fixture::TestStrongTask;
using state_tree_fixture::TestTaskInstanceData;
using state_tree_fixture::TestTaskNoInstance;

constexpr uint16 NoState = StateTreeStateHandle::InvalidIndex;
// 컴파일이 받지 않는 상태 종류다.
constexpr StateTreeStateType UnknownStateType = static_cast<StateTreeStateType>(0xFF);

// 상태의 frame 안 부모·자식 범위·깊이가 맞는가.
bool Placed(const StateTreeCompactState& state, uint16 parent, uint16 childrenBegin,
            uint16 childrenEnd, uint8 depth) noexcept {
    return state.parent.index == parent && state.childrenBegin == childrenBegin &&
           state.childrenEnd == childrenEnd && state.depth == depth;
}

// 데이터 handle이 그 종류·번호·상태인가.
bool SameHandle(StateTreeDataHandle handle, StateTreeDataSourceType source, uint16 index,
                uint16 state = NoState) noexcept {
    return handle.source == source && handle.index == index && handle.state.index == state;
}

// 기본값 표 index 항목의 TestTaskInstanceData 값이다(형식이 다르면 -1).
int32 InstanceValue(const StateTreeTemplate& templ, StateTreeIndex16 index) noexcept {
    if (!index.IsValid() || index.value >= templ.InstanceTemplates().Size()) {
        return -1;
    }

    const StateTreeInstanceValue& value = templ.InstanceTemplates()[index.value];
    if (!value.Type().IsValid() || value.Type().Id() != GeneratedType<TestTaskInstanceData>::Id()) {
        return -1;
    }

    return static_cast<const TestTaskInstanceData*>(value.Data())->value;
}

// count개 상태의 사슬(깊이 0..count-1)을 뿌리로 단다.
bool AddChain(state_tree_test::TreeScene& scene, ObjectHandle tree, uint32 count) noexcept {
    ObjectHandle parent;
    for (uint32 index = 0; index < count; ++index) {
        const ObjectHandle state = scene.State(tree, "Chain");
        const bool linked =
            parent.IsNull() ? scene.AddRoot(tree, state) : scene.AddChild(parent, state);
        if (state.IsNull() || !linked) {
            return false;
        }

        parent = state;
    }

    return true;
}

// state에 TestStateTask count개를 단다(considered가 거짓이면 완료 제외).
bool AddTasks(state_tree_test::TreeScene& scene, ObjectHandle tree, ObjectHandle state,
              uint32 count, bool considered = true) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        const ObjectHandle task = scene.Node<TestStateTask>(tree);
        TestStateTask* data = scene.Get<TestStateTask>(task);
        if (data == nullptr) {
            return false;
        }

        data->consideredForCompletion = considered;
        if (!scene.AddTask(state, task)) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(StateTreeCompile_StateOrder) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle a = scene.State(tree, "A");
    const ObjectHandle a1 = scene.State(tree, "A1");
    const ObjectHandle a11 = scene.State(tree, "A11");
    const ObjectHandle a2 = scene.State(tree, "A2");
    const ObjectHandle b = scene.State(tree, "B");
    scene.Get<StateTreeState>(a2)->enabled = false;
    REQUIRE(scene.AddRoot(tree, a));
    REQUIRE(scene.AddRoot(tree, ObjectHandle{}));
    REQUIRE(scene.AddRoot(tree, b));
    REQUIRE(scene.AddChild(a, a1));
    REQUIRE(scene.AddChild(a, ObjectHandle{}));
    REQUIRE(scene.AddChild(a, a2));
    REQUIRE(scene.AddChild(a1, a11));
    {
        auto built = scene.Build(tree);
        REQUIRE(built);
        const StateTreeTemplate& templ = *built.Value();
        const Span<const StateTreeCompactState> states = templ.States();
        // 전위 깊이 우선: A=0, A1=1, A11=2, A2=3, B=4. 빈 자식·맨 위 칸은 번호를 받지 않는다.
        REQUIRE(states.Size() == 5);
        CHECK(Placed(states[0], NoState, 1, 4, 0));
        CHECK(Placed(states[1], 0, 2, 3, 1));
        CHECK(Placed(states[2], 1, 3, 3, 2));
        CHECK(Placed(states[3], 0, 4, 4, 1));
        CHECK(Placed(states[4], NoState, 5, 5, 0));
        CHECK(states[0].name == scene.N("A") && states[2].name == scene.N("A11"));
        // 꺼진 상태도 번호를 받는다.
        CHECK(!states[3].enabled && states[0].enabled);
        CHECK(states[0].selectionBehavior ==
              StateTreeStateSelectionBehavior::TrySelectChildrenInOrder);
        REQUIRE(templ.Frames().Size() == 2);
        CHECK(templ.Frames()[0].rootState.index == 0 && templ.Frames()[1].rootState.index == 4);
        CHECK(templ.FindState(scene.Get<StateTreeState>(a2)->id).index == 3);
        CHECK(templ.FindState(scene.NextId()) == StateTreeStateHandle::Invalid());
        CHECK(templ.AssetName().ByteCount() != 0);
        CHECK(templ.Asset() == tree);
    }

    CHECK(logs.Count(LogLevel::Warning, state_tree_test::MissingRootTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, state_tree_test::MissingChildTemplate) == 1);

    // 두 번 나온 상태(같은 자식 둘)는 Error이고 둘째 차례로 가지 않는다(Subtree의 자식
    // Unsupported 없음).
    const ObjectHandle twice = scene.Tree(2);
    const ObjectHandle twiceRoot = scene.State(twice, "R");
    const ObjectHandle twiceChild = scene.State(twice, "X");
    REQUIRE(scene.AddRoot(twice, twiceRoot));
    REQUIRE(scene.AddChild(twiceRoot, twiceChild));
    REQUIRE(scene.AddChild(twiceRoot, twiceChild));
    const ObjectHandle twiceSubtree = scene.State(twice, "S", StateTreeStateType::Subtree);
    REQUIRE(scene.AddChild(twiceRoot, twiceSubtree));
    const ObjectHandle twiceUnknown = scene.State(twice, "U");
    scene.Get<StateTreeState>(twiceUnknown)->type = UnknownStateType;
    REQUIRE(scene.AddChild(twiceSubtree, twiceUnknown));
    auto twiceBuilt = scene.Build(twice);
    REQUIRE(!twiceBuilt);
    CHECK(twiceBuilt.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::ReachedTwiceTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::UnsupportedTemplate) == 0);

    // 순환(자기 자신이 자식)이다.
    const ObjectHandle cycle = scene.Tree(3);
    const ObjectHandle cycleRoot = scene.State(cycle, "R");
    REQUIRE(scene.AddRoot(cycle, cycleRoot));
    REQUIRE(scene.AddChild(cycleRoot, cycleRoot));
    auto cycleBuilt = scene.Build(cycle);
    REQUIRE(!cycleBuilt);
    CHECK(cycleBuilt.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::ReachedTwiceTemplate) == 2);

    // Subtree 자식을 거친 순환(R → S → R)은 첫 차례에 보이지 않고 둘째 차례가 reached twice를 내고
    // 끝난다.
    const ObjectHandle subtreeCycle = scene.Tree(4);
    const ObjectHandle loopRoot = scene.State(subtreeCycle, "R");
    const ObjectHandle loopSubtree = scene.State(subtreeCycle, "S", StateTreeStateType::Subtree);
    REQUIRE(scene.AddRoot(subtreeCycle, loopRoot));
    REQUIRE(scene.AddChild(loopRoot, loopSubtree));
    REQUIRE(scene.AddChild(loopSubtree, loopRoot));
    auto loopBuilt = scene.Build(subtreeCycle);
    REQUIRE(!loopBuilt);
    CHECK(loopBuilt.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::ReachedTwiceTemplate) == 3);

    // 두 부모 아래 Subtree다.
    const ObjectHandle shared = scene.Tree(5);
    const ObjectHandle sharedP = scene.State(shared, "P");
    const ObjectHandle sharedQ = scene.State(shared, "Q");
    const ObjectHandle sharedS = scene.State(shared, "S", StateTreeStateType::Subtree);
    REQUIRE(scene.AddRoot(shared, sharedP));
    REQUIRE(scene.AddRoot(shared, sharedQ));
    REQUIRE(scene.AddChild(sharedP, sharedS));
    REQUIRE(scene.AddChild(sharedQ, sharedS));
    auto sharedBuilt = scene.Build(shared);
    REQUIRE(!sharedBuilt);
    CHECK(sharedBuilt.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::ReachedTwiceTemplate) == 4);

    // 한 단계에서 다른 Error가 이어 나면 반환 오류는 첫 Error의 것이다(모르는 종류의 자식이 낸
    // Unsupported 뒤 reached twice의 InvalidArgument).
    const ObjectHandle mixed = scene.Tree(13);
    const ObjectHandle mixedRoot = scene.State(mixed, "R");
    const ObjectHandle mixedChild = scene.State(mixed, "X");
    REQUIRE(scene.AddRoot(mixed, mixedRoot));
    const ObjectHandle mixedUnknown = scene.State(mixed, "U");
    scene.Get<StateTreeState>(mixedUnknown)->type = UnknownStateType;
    REQUIRE(scene.AddChild(mixedRoot, mixedUnknown));
    REQUIRE(scene.AddChild(mixedRoot, mixedChild));
    REQUIRE(scene.AddChild(mixedRoot, mixedChild));
    auto mixedBuilt = scene.Build(mixed);
    REQUIRE(!mixedBuilt);
    CHECK(mixedBuilt.Error() == ErrorCode::Unsupported);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::UnsupportedTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::ReachedTwiceTemplate) == 5);

    // 깊이 8(상태 9개 사슬)은 Error, 깊이 7까지는 받는다.
    const ObjectHandle deep = scene.Tree(6);
    REQUIRE(AddChain(scene, deep, StateTreeMaxActiveStates + 1));
    auto deepBuilt = scene.Build(deep);
    REQUIRE(!deepBuilt);
    CHECK(deepBuilt.Error() == ErrorCode::CapacityExceeded);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::TooDeepTemplate) == 1);
    const ObjectHandle deepest = scene.Tree(7);
    REQUIRE(AddChain(scene, deepest, StateTreeMaxActiveStates));
    auto deepestBuilt = scene.Build(deepest);
    REQUIRE(deepestBuilt);
    CHECK(deepestBuilt.Value()->States()[StateTreeMaxActiveStates - 1].depth ==
          StateTreeMaxActiveStates - 1);

    // 뿌리가 없다(빈 트리·빈 칸만 있는 트리).
    auto empty = scene.Build(scene.Tree(8));
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::InvalidArgument);
    const ObjectHandle onlyMissing = scene.Tree(9);
    REQUIRE(scene.AddRoot(onlyMissing, ObjectHandle{}));
    auto missingBuilt = scene.Build(onlyMissing);
    REQUIRE(!missingBuilt);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::NoRootTemplate) == 2);
    CHECK(logs.Count(LogLevel::Warning, state_tree_test::MissingRootTemplate) == 2);

    auto nullTree = scene.Build(ObjectHandle{});
    REQUIRE(!nullTree);
    CHECK(nullTree.Error() == ErrorCode::InvalidArgument);
}

TEST(StateTreeCompile_NodeOrder) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    const ObjectHandle tree = scene.Tree(10);
    const ObjectHandle e1 = scene.Node<TestEvaluator>(tree, "E1");
    const ObjectHandle e2 = scene.Node<TestEvaluatorNoInstance>(tree);
    const ObjectHandle g1 = scene.Node<TestStateTask>(tree, "G1");
    const ObjectHandle t1 = scene.Node<TestStateTask>(tree, "T1");
    const ObjectHandle t2 = scene.Node<TestTaskNoInstance>(tree, "T2");
    const ObjectHandle t3 = scene.Node<TestStateTask>(tree, "T3");
    const ObjectHandle c1 = scene.Node<TestCondition>(tree, "C1");
    const ObjectHandle c2 = scene.Node<TestCondition>(tree, "C2");
    const ObjectHandle c3 = scene.Node<TestCondition>(tree, "C3");
    REQUIRE(scene.Add(tree, &StateTree::evaluators, e1));
    REQUIRE(scene.Add(tree, &StateTree::evaluators, ObjectHandle{}));
    REQUIRE(scene.Add(tree, &StateTree::evaluators, e2));
    REQUIRE(scene.Add(tree, &StateTree::globalTasks, g1));
    REQUIRE(scene.Add(tree, &StateTree::globalTasks, ObjectHandle{}));
    const ObjectHandle root = scene.State(tree, "R");
    const ObjectHandle child = scene.State(tree, "K");
    REQUIRE(scene.AddRoot(tree, root));
    REQUIRE(scene.AddChild(root, child));
    REQUIRE(scene.AddTask(root, t1));
    REQUIRE(scene.AddTask(root, ObjectHandle{}));
    REQUIRE(scene.AddTask(root, t2));
    REQUIRE(scene.AddEnterCondition(root, c1));
    const ObjectHandle transition = scene.Transition(tree, StateTreeTransitionTrigger::OnTick,
                                                     StateTreeTransitionType::Succeeded);
    REQUIRE(scene.AddCondition(transition, c2));
    REQUIRE(scene.AddTransition(root, transition));
    REQUIRE(scene.AddTransition(root, ObjectHandle{}));
    REQUIRE(scene.AddTask(child, t3));
    REQUIRE(scene.AddEnterCondition(child, c3));
    {
        auto built = scene.Build(tree);
        REQUIRE(built);
        const StateTreeTemplate& templ = *built.Value();
        // evaluator → 전역 task → 상태 task(상태 순) → 상태마다 enter condition → 전환 condition.
        REQUIRE(templ.NodeCount() == 9);
        CHECK(scene.live == 9);
        CHECK(templ.EvaluatorsBegin() == 0 && templ.EvaluatorsNum() == 2);
        CHECK(templ.GlobalTasksBegin() == 2 && templ.GlobalTasksNum() == 1);
        const Span<const StateTreeCompactState> states = templ.States();
        REQUIRE(states.Size() == 2);
        CHECK(states[0].tasksBegin == 3 && states[0].tasksNum == 2);
        CHECK(states[1].tasksBegin == 5 && states[1].tasksNum == 1);
        CHECK(states[0].enterConditionsBegin == 6 && states[0].enterConditionsNum == 1);
        CHECK(states[1].enterConditionsBegin == 8 && states[1].enterConditionsNum == 1);
        CHECK(states[0].transitionsBegin == 0 && states[0].transitionsNum == 1);
        REQUIRE(templ.Transitions().Size() == 1);
        CHECK(templ.Transitions()[0].conditionsBegin == 7 &&
              templ.Transitions()[0].conditionsNum == 1);
        for (usize index = 0; index < templ.NodeCount(); ++index) {
            CHECK(templ.Node(index).NodeIndex() == index);
        }

        CHECK(templ.Node(0).Kind() == StateTreeNodeKind::Evaluator);
        CHECK(templ.Node(1).Kind() == StateTreeNodeKind::Evaluator);
        CHECK(templ.Node(2).Kind() == StateTreeNodeKind::Task);
        CHECK(templ.Node(5).Kind() == StateTreeNodeKind::Task);
        CHECK(templ.Node(6).Kind() == StateTreeNodeKind::Condition);
        CHECK(templ.Node(8).Kind() == StateTreeNodeKind::Condition);
        CHECK(templ.Node(0).NodeName() == StringView("E1"));
        CHECK(templ.Node(7).NodeName() == StringView("C2"));
        // 이름이 없으면 클래스 도구 이름이다.
        CHECK(templ.Node(1).NodeName() == StringView("TestEvaluatorNoInstance"));
        CHECK(templ.Node(3).NodeType() == GeneratedType<TestStateTask>::Id());
        CHECK(templ.Node(4).NodeType() == GeneratedType<TestTaskNoInstance>::Id());
        CHECK(templ.Node(3).NodeId() == scene.Get<TestStateTask>(t1)->id);

        // 데이터 handle: 전역 자리는 instance가 있는 노드만, 상태 task는 [매개변수, task…],
        // condition은 평가 범위 자리다.
        using Source = StateTreeDataSourceType;
        CHECK(SameHandle(templ.Node(0).InstanceDataHandle(), Source::GlobalInstanceData, 0));
        CHECK(!templ.Node(1).InstanceDataHandle().IsValid());
        CHECK(SameHandle(templ.Node(2).InstanceDataHandle(), Source::GlobalInstanceData, 1));
        CHECK(SameHandle(templ.Node(3).InstanceDataHandle(), Source::ActiveInstanceData, 1, 0));
        CHECK(!templ.Node(4).InstanceDataHandle().IsValid());
        CHECK(SameHandle(templ.Node(5).InstanceDataHandle(), Source::ActiveInstanceData, 4, 1));
        CHECK(
            SameHandle(templ.Node(6).InstanceDataHandle(), Source::EvaluationScopeInstanceData, 0));
        CHECK(
            SameHandle(templ.Node(7).InstanceDataHandle(), Source::EvaluationScopeInstanceData, 1));
        CHECK(
            SameHandle(templ.Node(8).InstanceDataHandle(), Source::EvaluationScopeInstanceData, 2));

        // 노드 id 표다.
        CHECK(templ.FindNode(scene.Get<TestStateTask>(t1)->id).value == 3);
        CHECK(templ.FindNode(scene.Get<TestCondition>(c3)->id).value == 8);
        CHECK(!templ.FindNode(scene.NextId()).IsValid());
        CHECK(templ.FindTransition(scene.Get<StateTreeTransition>(transition)->id).value == 0);
    }

    CHECK(scene.live == 0);
    CHECK(logs.Count(LogLevel::Warning, state_tree_test::MissingEvaluatorTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, state_tree_test::MissingGlobalTaskTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, state_tree_test::MissingTaskTemplate) == 1);
    CHECK(logs.Count(LogLevel::Warning, state_tree_test::MissingTransitionTemplate) == 1);

    // 노드 하나가 두 자리(task 둘)에 놓이면 Error다.
    const ObjectHandle nodeTwice = scene.Tree(11);
    const ObjectHandle nodeRoot = scene.State(nodeTwice, "R");
    const ObjectHandle reused = scene.Node<TestStateTask>(nodeTwice, "Reused");
    REQUIRE(scene.AddRoot(nodeTwice, nodeRoot));
    REQUIRE(scene.AddTask(nodeRoot, reused));
    REQUIRE(scene.AddTask(nodeRoot, reused));
    auto nodeBuilt = scene.Build(nodeTwice);
    REQUIRE(!nodeBuilt);
    CHECK(nodeBuilt.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::NodeTwiceTemplate) == 1);
    CHECK(scene.live == 0);

    // 전환 하나가 두 자리에 놓이면 Error다.
    const ObjectHandle transitionTwice = scene.Tree(12);
    const ObjectHandle transitionRoot = scene.State(transitionTwice, "R");
    const ObjectHandle reusedTransition = scene.Transition(
        transitionTwice, StateTreeTransitionTrigger::OnTick, StateTreeTransitionType::Succeeded);
    REQUIRE(scene.AddRoot(transitionTwice, transitionRoot));
    REQUIRE(scene.AddTransition(transitionRoot, reusedTransition));
    REQUIRE(scene.AddTransition(transitionRoot, reusedTransition));
    auto transitionBuilt = scene.Build(transitionTwice);
    REQUIRE(!transitionBuilt);
    CHECK(transitionBuilt.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::TransitionTwiceTemplate) == 1);
}

TEST(StateTreeCompile_InstanceLayout) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    const ObjectHandle tree = scene.Tree(20);
    const ObjectHandle e0 = scene.Node<TestEvaluatorNoInstance>(tree, "E0");
    const ObjectHandle e1 = scene.Node<TestEvaluator>(tree, "E1");
    const ObjectHandle g = scene.Node<TestStateTask>(tree, "G");
    const ObjectHandle a = scene.Node<TestTaskNoInstance>(tree, "A");
    const ObjectHandle b = scene.Node<TestStateTask>(tree, "B");
    const ObjectHandle c = scene.Node<TestStateTask>(tree, "C");
    const ObjectHandle d = scene.Node<TestStateTask>(tree, "D");
    scene.Get<TestEvaluator>(e1)->instance.value = 7;
    scene.Get<TestStateTask>(g)->instance.value = 9;
    scene.Get<TestStateTask>(b)->instance.value = 11;
    scene.Get<TestStateTask>(c)->instance.value = 13;
    scene.Get<TestStateTask>(d)->instance.value = 15;
    REQUIRE(scene.Add(tree, &StateTree::evaluators, e0));
    REQUIRE(scene.Add(tree, &StateTree::evaluators, e1));
    REQUIRE(scene.Add(tree, &StateTree::globalTasks, g));
    const ObjectHandle root = scene.State(tree, "R");
    const ObjectHandle k = scene.State(tree, "K");
    const ObjectHandle l = scene.State(tree, "L");
    const ObjectHandle k2 = scene.State(tree, "K2");
    REQUIRE(scene.AddRoot(tree, root));
    REQUIRE(scene.AddChild(root, k));
    REQUIRE(scene.AddChild(k, l));
    REQUIRE(scene.AddChild(root, k2));
    REQUIRE(scene.AddTask(root, a));
    REQUIRE(scene.AddTask(root, b));
    REQUIRE(scene.AddTask(k, c));
    REQUIRE(scene.AddTask(k2, d));

    auto built = scene.Build(tree);
    REQUIRE(built);
    const StateTreeTemplate& templ = *built.Value();
    using Source = StateTreeDataSourceType;
    // instance 없는 evaluator는 자리가 없고 다음 노드가 그 번호를 쓴다.
    CHECK(!templ.Node(0).InstanceDataHandle().IsValid());
    CHECK(!templ.Node(0).InstanceTemplateIndex().IsValid());
    CHECK(SameHandle(templ.Node(1).InstanceDataHandle(), Source::GlobalInstanceData, 0));
    CHECK(SameHandle(templ.Node(2).InstanceDataHandle(), Source::GlobalInstanceData, 1));
    CHECK(templ.GlobalInstanceDataNum() == 2);
    // 기본값 표 앞 전역 자리 수만큼이 전역 자리 기본값이다(노드 필드 값을 복사).
    CHECK(templ.Node(1).InstanceTemplateIndex().value == 0);
    CHECK(templ.Node(2).InstanceTemplateIndex().value == 1);
    CHECK(InstanceValue(templ, StateTreeIndex16{0}) == 7);
    CHECK(InstanceValue(templ, StateTreeIndex16{1}) == 9);

    // 상태 순 R=0, K=1, L=2, K2=3. 상태 첫 자리 = 부모 첫 자리 + 부모 자리 수, 매개변수 자리가 첫
    // 칸.
    const Span<const StateTreeCompactState> states = templ.States();
    REQUIRE(states.Size() == 4);
    CHECK(SameHandle(states[0].parameterDataHandle, Source::StateParameterData, 0, 0));
    CHECK(states[0].instanceDataNum == 3);
    // instance 없는 task도 자리 하나를 차지한다(handle만 무효).
    CHECK(!templ.Node(3).InstanceDataHandle().IsValid());
    CHECK(SameHandle(templ.Node(4).InstanceDataHandle(), Source::ActiveInstanceData, 2, 0));
    CHECK(SameHandle(states[1].parameterDataHandle, Source::StateParameterData, 3, 1));
    CHECK(SameHandle(templ.Node(5).InstanceDataHandle(), Source::ActiveInstanceData, 4, 1));
    CHECK(states[1].instanceDataNum == 2);
    CHECK(SameHandle(states[2].parameterDataHandle, Source::StateParameterData, 5, 2));
    CHECK(states[2].instanceDataNum == 1);
    // 형제는 같은 첫 자리에서 시작한다(활성 경로 하나의 자리만 이어진다).
    CHECK(SameHandle(states[3].parameterDataHandle, Source::StateParameterData, 3, 3));
    CHECK(SameHandle(templ.Node(6).InstanceDataHandle(), Source::ActiveInstanceData, 4, 3));

    // 기본값 표 순서: E1, G, R 매개변수, B, K 매개변수, C, L 매개변수, K2 매개변수, D.
    const Span<const StateTreeInstanceValue> defaults = templ.InstanceTemplates();
    REQUIRE(defaults.Size() == 9);
    CHECK(states[0].parameterTemplateIndex.value == 2);
    CHECK(defaults[2].Type().Id() == GeneratedType<StateTreeCompactParameters>::Id());
    CHECK(static_cast<const StateTreeCompactParameters*>(defaults[2].Data())->parameters.IsEmpty());
    CHECK(templ.Node(4).InstanceTemplateIndex().value == 3);
    CHECK(InstanceValue(templ, templ.Node(4).InstanceTemplateIndex()) == 11);
    CHECK(InstanceValue(templ, templ.Node(5).InstanceTemplateIndex()) == 13);
    CHECK(InstanceValue(templ, templ.Node(6).InstanceTemplateIndex()) == 15);
    CHECK(states[3].parameterTemplateIndex.value == 7);

    // 기본값은 사본이다(노드 필드를 바꿔도 template은 그대로).
    scene.Get<TestStateTask>(b)->instance.value = 99;
    CHECK(InstanceValue(templ, templ.Node(4).InstanceTemplateIndex()) == 11);

    // 강한 참조 멤버(복사 op 없음) instance는 Error다.
    const ObjectHandle strong = scene.Tree(21);
    const ObjectHandle strongRoot = scene.State(strong, "R");
    REQUIRE(scene.AddRoot(strong, strongRoot));
    REQUIRE(scene.AddTask(strongRoot, scene.Node<TestStrongTask>(strong, "Strong")));
    auto strongBuilt = scene.Build(strong);
    REQUIRE(!strongBuilt);
    CHECK(strongBuilt.Error() == ErrorCode::Unsupported);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::CantCopyTemplate) == 1);
}

TEST(StateTreeCompile_CompletionMask) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);

    // 전역 task 0개: 전역 자기 bit 0, 뿌리는 bit 1에서 시작한다.
    {
        const ObjectHandle tree = scene.Tree(30);
        const ObjectHandle root = scene.State(tree, "R");
        const ObjectHandle child = scene.State(tree, "K");
        REQUIRE(scene.AddRoot(tree, root));
        REQUIRE(scene.AddChild(root, child));
        REQUIRE(AddTasks(scene, tree, root, 4));
        TestStateTask* excluded =
            scene.Get<TestStateTask>(scene.Get<StateTreeState>(root)->tasks[1]);
        TestStateTask* disabled =
            scene.Get<TestStateTask>(scene.Get<StateTreeState>(root)->tasks[2]);
        REQUIRE(excluded != nullptr && disabled != nullptr);
        excluded->consideredForCompletion = false;
        disabled->taskEnabled = false;
        scene.Get<StateTreeState>(root)->tasksCompletion = StateTreeTaskCompletionType::All;
        auto built = scene.Build(tree);
        REQUIRE(built);
        const StateTreeTemplate& templ = *built.Value();
        CHECK(templ.CompletionGlobalTasksMask() == 0x1u);
        CHECK(templ.CompletionGlobalTasksControl() == StateTreeTaskCompletionType::Any);
        const StateTreeCompactState& r = templ.States()[0];
        // task 0·3만 완료에 들고(1 완료 제외, 2 꺼짐) bit 1에서 시작한다.
        CHECK(r.completionTasksMask == 0x12u);
        CHECK(r.completionTasksMaskBufferIndex == 0 && r.completionTasksMaskBitsOffset == 1);
        CHECK(r.tasksNum == 4 && r.enabledTasksNum == 3);
        CHECK(r.completionTasksControl == StateTreeTaskCompletionType::All);
        CHECK(
            !static_cast<const StateTreeRuntimeTask&>(templ.Node(r.tasksBegin + 2)).TaskEnabled());
        // 빈 상태는 자기 bit 하나(task bit들 위)다: 시작 bit 5.
        const StateTreeCompactState& k = templ.States()[1];
        CHECK(k.completionTasksMask == 0x20u && k.completionTasksMaskBitsOffset == 5);
        CHECK(templ.Frames()[0].numberOfTasksStatusMasks == 1);
    }

    // 32 bit 넘김: 전역 1 bit, R 30 bit(1–30), K 2 bit는 다음 mask의 0 bit, L은 그 뒤.
    {
        const ObjectHandle tree = scene.Tree(31);
        REQUIRE(scene.Add(tree, &StateTree::globalTasks, scene.Node<TestStateTask>(tree)));
        const ObjectHandle root = scene.State(tree, "R");
        const ObjectHandle child = scene.State(tree, "K");
        const ObjectHandle leaf = scene.State(tree, "L");
        REQUIRE(scene.AddRoot(tree, root));
        REQUIRE(scene.AddChild(root, child));
        REQUIRE(scene.AddChild(child, leaf));
        REQUIRE(AddTasks(scene, tree, root, 30));
        REQUIRE(AddTasks(scene, tree, child, 2));
        REQUIRE(AddTasks(scene, tree, leaf, 1));
        auto built = scene.Build(tree);
        REQUIRE(built);
        const StateTreeTemplate& templ = *built.Value();
        CHECK(templ.CompletionGlobalTasksMask() == 0x1u);
        const Span<const StateTreeCompactState> states = templ.States();
        CHECK(states[0].completionTasksMask == 0x7FFFFFFEu);
        CHECK(states[0].completionTasksMaskBufferIndex == 0);
        CHECK(states[1].completionTasksMask == 0x3u);
        CHECK(states[1].completionTasksMaskBufferIndex == 1 &&
              states[1].completionTasksMaskBitsOffset == 0);
        CHECK(states[2].completionTasksMask == 0x4u);
        CHECK(states[2].completionTasksMaskBufferIndex == 1 &&
              states[2].completionTasksMaskBitsOffset == 2);
        CHECK(templ.Frames()[0].numberOfTasksStatusMasks == 2);
    }

    // 전역 task 33개는 Error다.
    {
        const ObjectHandle tree = scene.Tree(32);
        for (uint32 index = 0; index <= StateTreeMaxTasksPerGroup; ++index) {
            REQUIRE(scene.Add(tree, &StateTree::globalTasks, scene.Node<TestStateTask>(tree)));
        }

        REQUIRE(AddChain(scene, tree, 1));
        auto built = scene.Build(tree);
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::CapacityExceeded);
        CHECK(logs.Count(LogLevel::Error, state_tree_test::GlobalTasksLimitTemplate) == 1);
    }

    // 상태 task 33개는 Error다.
    {
        const ObjectHandle tree = scene.Tree(33);
        const ObjectHandle root = scene.State(tree, "R");
        REQUIRE(scene.AddRoot(tree, root));
        REQUIRE(AddTasks(scene, tree, root, StateTreeMaxTasksPerGroup + 1));
        auto built = scene.Build(tree);
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::CapacityExceeded);
        CHECK(logs.Count(LogLevel::Error, state_tree_test::TasksLimitTemplate) == 1);
    }

    // task 32개가 모두 완료 제외면 자기 bit까지 33 bit라 Error다(UE는 mask 0 — SRD21).
    {
        const ObjectHandle tree = scene.Tree(34);
        const ObjectHandle root = scene.State(tree, "R");
        REQUIRE(scene.AddRoot(tree, root));
        REQUIRE(AddTasks(scene, tree, root, StateTreeMaxTasksPerGroup, false));
        auto built = scene.Build(tree);
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::CapacityExceeded);
        CHECK(logs.Count(LogLevel::Error, state_tree_test::CompletionBitsTemplate) == 1);
    }

    CHECK(scene.live == 0);
}

TEST(StateTreeCompile_Limits) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    // 뿌리 하나 + 자식 0xFFFB개 = 상태 0xFFFC개(마지막 번호 0xFFFB — Stopped 0xFFFC와 겹치지
    // 않는다).
    const ObjectHandle tree = scene.Tree(40);
    const ObjectHandle root = scene.State(tree, "R");
    REQUIRE(scene.AddRoot(tree, root));
    {
        StateTreeState* rootData = scene.Get<StateTreeState>(root);
        REQUIRE(rootData != nullptr);
        auto borrow = scene.registry.Resolve<StateTreeState>(scene.access, root);
        REQUIRE(borrow);
        for (uint32 index = 1; index < StateTreeMaxStates; ++index) {
            const ObjectHandle child = scene.State(tree, "S");
            REQUIRE(!child.IsNull());
            REQUIRE(scene.registry.AddReference(scene.access, root, rootData->children, child));
        }
    }

    {
        auto built = scene.Build(tree);
        REQUIRE(built);
        const Span<const StateTreeCompactState> states = built.Value()->States();
        REQUIRE(states.Size() == StateTreeMaxStates);
        CHECK(states[0].childrenEnd == StateTreeMaxStates);
        CHECK(states[StateTreeMaxStates - 1].parent.index == 0);
        CHECK(
            !StateTreeStateHandle{static_cast<uint16>(StateTreeMaxStates - 1)}.IsCompletionState());
    }

    // 하나 더하면 Error다.
    REQUIRE(scene.AddChild(root, scene.State(tree, "S")));
    auto over = scene.Build(tree);
    REQUIRE(!over);
    CHECK(over.Error() == ErrorCode::CapacityExceeded);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::TooManyStatesTemplate) == 1);
}

} // namespace state_tree_compile_tests_file

} // namespace rocks::test
