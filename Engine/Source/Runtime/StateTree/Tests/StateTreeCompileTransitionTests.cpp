#include "StateTreeCompileMessages.h"
#include "StateTreeTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Platform/Memory.h>

// StateTree 컴파일 시험이다(Docs/Design/StateTree 3.10절, SR1a): 전환 대상 풀기·fallback·완료 계열
// 정리·상태 표지, condition 식(Operand·들여쓰기·DeltaIndent), 아직 받지 않는 값, 노드 만들기 실패와
// 누수 없음, id 검사.
namespace rocks::test {

namespace state_tree_compile_transition_tests_file {

namespace {

using state_tree_fixture::TestCondition;
using state_tree_fixture::TestEvaluator;
using state_tree_fixture::TestTask;
using state_tree_fixture::TestTaskNoInstance;
using Trigger = StateTreeTransitionTrigger;
using Type = StateTreeTransitionType;

// 압축 전환의 대상 번호·fallback이 맞는가.
bool Targets(const StateTreeCompactTransition& transition, uint16 state,
             StateTreeSelectionFallback fallback = StateTreeSelectionFallback::None) noexcept {
    return transition.state.index == state && transition.fallback == fallback;
}

// condition 실행 노드의 식 칸이 맞는가.
bool Expression(const StateTreeRuntimeNode& node, StateTreeExpressionOperand operand,
                int8 deltaIndent) noexcept {
    if (node.Kind() != StateTreeNodeKind::Condition) {
        return false;
    }

    const auto& condition = static_cast<const StateTreeRuntimeCondition&>(node);
    return condition.Operand() == operand && condition.DeltaIndent() == deltaIndent;
}

// condition을 만들어 들여쓰기·연산을 정한다.
ObjectHandle MakeCondition(state_tree_test::TreeScene& scene, ObjectHandle tree, StringView name,
                           uint8 indent, StateTreeExpressionOperand operand) noexcept {
    const ObjectHandle condition = scene.Node<TestCondition>(tree, name);
    TestCondition* data = scene.Get<TestCondition>(condition);
    if (data == nullptr) {
        return {};
    }

    data->expressionIndent = indent;
    data->expressionOperand = operand;
    return condition;
}

// 뿌리 상태 하나짜리 트리를 만든다(root에 뿌리 상태).
ObjectHandle SingleStateTree(state_tree_test::TreeScene& scene, uint64 id,
                             ObjectHandle& root) noexcept {
    const ObjectHandle tree = scene.Tree(id);
    root = scene.State(tree, "R");
    return scene.AddRoot(tree, root) ? tree : ObjectHandle{};
}

} // namespace

TEST(StateTreeCompile_Transitions) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    // Root=0 [A=1 [A1=2], B=3(꺼짐), C=4(선택 None), D=5 [D1=6]], Other=7(다른 맨 위).
    const ObjectHandle tree = scene.Tree(50);
    const ObjectHandle root = scene.State(tree, "Root");
    const ObjectHandle a = scene.State(tree, "A");
    const ObjectHandle a1 = scene.State(tree, "A1");
    const ObjectHandle b = scene.State(tree, "B");
    const ObjectHandle c = scene.State(tree, "C");
    const ObjectHandle d = scene.State(tree, "D");
    const ObjectHandle d1 = scene.State(tree, "D1");
    const ObjectHandle other = scene.State(tree, "Other");
    scene.Get<StateTreeState>(b)->enabled = false;
    scene.Get<StateTreeState>(c)->selectionBehavior = StateTreeStateSelectionBehavior::None;
    scene.Get<StateTreeState>(a)->selectionBehavior =
        StateTreeStateSelectionBehavior::TryFollowTransitions;
    REQUIRE(scene.AddRoot(tree, root));
    REQUIRE(scene.AddRoot(tree, other));
    REQUIRE(scene.AddChild(root, a));
    REQUIRE(scene.AddChild(root, ObjectHandle{}));
    REQUIRE(scene.AddChild(root, b));
    REQUIRE(scene.AddChild(root, c));
    REQUIRE(scene.AddChild(root, d));
    REQUIRE(scene.AddChild(a, a1));
    REQUIRE(scene.AddChild(d, d1));

    const ObjectHandle toD = scene.Transition(tree, Trigger::OnTick, Type::GotoState, d);
    scene.Get<StateTreeTransition>(toD)->reactivateTargetState =
        StateTreeTransitionChangeTypeRules::ForceChanged;
    scene.Get<StateTreeTransition>(toD)->priority = StateTreeTransitionPriority::Critical;
    const ObjectHandle succeeded =
        scene.Transition(tree, Trigger::OnStateSucceeded, Type::Succeeded);
    StateTreeTransition* succeededData = scene.Get<StateTreeTransition>(succeeded);
    succeededData->priority = StateTreeTransitionPriority::High;
    succeededData->delayTransition = true;
    succeededData->delayDuration = 2.0f;
    succeededData->delayRandomVariance = 0.5f;
    const ObjectHandle failed = scene.Transition(tree, Trigger::OnStateFailed, Type::Failed);
    scene.Get<StateTreeTransition>(failed)->transitionEnabled = false;
    const ObjectHandle aTransitions[] = {
        toD,
        scene.Transition(tree, Trigger::OnTick, Type::Parent),
        scene.Transition(tree, Trigger::OnTick, Type::NextState),
        scene.Transition(tree, Trigger::OnTick, Type::NextSelectableState),
        succeeded,
        failed,
        scene.Transition(tree, Trigger::OnTick, Type::None),
        scene.Transition(tree, Trigger::OnTick, Type::GotoState, other),
    };
    for (const ObjectHandle transition : aTransitions) {
        REQUIRE(scene.AddTransition(a, transition));
    }

    REQUIRE(scene.AddTransition(a1, scene.Transition(tree, Trigger::OnTick, Type::NextParent)));
    REQUIRE(scene.AddTransition(
        a1, scene.Transition(tree, Trigger::OnTick, Type::NextSelectableParent)));
    // 꺼진 상태도 GotoState 대상이 된다(UE도 막지 않는다).
    REQUIRE(scene.AddTransition(a1, scene.Transition(tree, Trigger::OnTick, Type::GotoState, b)));
    // 값이 0인 지연도 TryFollowTransitions Warning을 낸다(UE는 bDelayTransition만 본다).
    scene.Get<StateTreeState>(a1)->selectionBehavior =
        StateTreeStateSelectionBehavior::TryFollowTransitions;
    const ObjectHandle zeroDelay =
        scene.Transition(tree, Trigger::OnStateCompleted, Type::Succeeded);
    scene.Get<StateTreeTransition>(zeroDelay)->delayTransition = true;
    REQUIRE(scene.AddTransition(a1, zeroDelay));
    {
        auto built = scene.Build(tree);
        REQUIRE(built);
        const StateTreeTemplate& templ = *built.Value();
        REQUIRE(templ.States().Size() == 8);
        const Span<const StateTreeCompactTransition> transitions = templ.Transitions();
        REQUIRE(transitions.Size() == 12);
        const StateTreeCompactState& stateA = templ.States()[1];
        CHECK(stateA.transitionsBegin == 0 && stateA.transitionsNum == 8);
        CHECK(Targets(transitions[0], 5));
        CHECK(transitions[0].changeTypeTargetStateRule ==
              StateTreeTransitionChangeTypeRules::ForceChanged);
        CHECK(transitions[0].priority == StateTreeTransitionPriority::Critical);
        CHECK(Targets(transitions[1], 0));
        // 빈 자식·꺼진 B·선택 None C를 건너뛴 D다.
        CHECK(Targets(transitions[2], 5));
        CHECK(Targets(transitions[3], 5, StateTreeSelectionFallback::NextSelectableSibling));
        // 완료 계열은 우선순위 None·지연 지움이다(TryFollowTransitions Warning은 지우기 전에 난다).
        CHECK(transitions[4].state == StateTreeStateHandle::Succeeded());
        CHECK(transitions[4].priority == StateTreeTransitionPriority::None);
        CHECK(transitions[4].delay.IsEmpty());
        CHECK(transitions[5].state == StateTreeStateHandle::Failed());
        CHECK(!transitions[5].transitionEnabled);
        CHECK(!transitions[6].state.IsValid());
        CHECK(Targets(transitions[7], 7));
        // A1의 NextParent·NextSelectableParent는 A의 다음 선택 가능 형제 D다.
        CHECK(Targets(transitions[8], 5));
        CHECK(Targets(transitions[9], 5, StateTreeSelectionFallback::NextSelectableSibling));
        CHECK(Targets(transitions[10], 3));
        CHECK(transitions[11].delay.IsEmpty());
        // 표지는 켜진 전환만 모은다(꺼진 OnStateFailed는 표지가 없다).
        CHECK(stateA.hasTickTriggerTransitions && stateA.hasSucceededTriggerTransitions);
        CHECK(stateA.hasCompletedTriggerTransitions && !stateA.hasFailedTriggerTransitions);
        CHECK(!templ.States()[0].hasTickTriggerTransitions);
        CHECK(templ.FindTransition(scene.Get<StateTreeTransition>(failed)->id).value == 5);
    }

    CHECK(logs.Count(LogLevel::Warning, state_tree_test::DelayIgnoredTemplate) == 2);
    CHECK(logs.Count(LogLevel::Warning, state_tree_test::DifferentSubtreeTemplate) == 1);

    // 풀 수 없는 대상들이다: 맨 위 상태의 Parent·NextState·NextParent, 마지막 형제의 NextState,
    // 없는 id, 선택 None 대상, 완료 계열의 None 대상.
    const ObjectHandle broken = scene.Tree(51);
    const ObjectHandle brokenRoot = scene.State(broken, "R");
    const ObjectHandle unselectable = scene.State(broken, "N");
    const ObjectHandle last = scene.State(broken, "Last");
    scene.Get<StateTreeState>(unselectable)->selectionBehavior =
        StateTreeStateSelectionBehavior::None;
    REQUIRE(scene.AddRoot(broken, brokenRoot));
    REQUIRE(scene.AddChild(brokenRoot, unselectable));
    REQUIRE(scene.AddChild(brokenRoot, last));
    const ObjectHandle missingTarget = scene.Transition(broken, Trigger::OnTick, Type::GotoState);
    scene.Get<StateTreeTransition>(missingTarget)->state.id = scene.NextId();
    const ObjectHandle brokenTransitions[] = {
        scene.Transition(broken, Trigger::OnTick, Type::Parent),
        scene.Transition(broken, Trigger::OnTick, Type::NextState),
        scene.Transition(broken, Trigger::OnTick, Type::NextParent),
        missingTarget,
        scene.Transition(broken, Trigger::OnTick, Type::GotoState, unselectable),
        scene.Transition(broken, Trigger::OnStateCompleted, Type::None),
    };
    for (const ObjectHandle transition : brokenTransitions) {
        REQUIRE(scene.AddTransition(brokenRoot, transition));
    }

    REQUIRE(scene.AddTransition(last, scene.Transition(broken, Trigger::OnTick, Type::NextState)));
    auto brokenBuilt = scene.Build(broken);
    REQUIRE(!brokenBuilt);
    CHECK(brokenBuilt.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::NoParentTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::NoNextTemplate) == 2);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::NoNextParentTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::ResolveFailedTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::NotSelectableTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::CompletionNoneTemplate) == 1);
}

TEST(StateTreeCompile_ConditionExpression) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    using Operand = StateTreeExpressionOperand;
    ObjectHandle root;
    const ObjectHandle tree = SingleStateTree(scene, 60, root);
    REQUIRE(!tree.IsNull());
    const ObjectHandle child = scene.State(tree, "K");
    REQUIRE(scene.AddChild(root, child));
    // 첫 항은 편집 값과 상관없이(Multiply여도 Error 없이) Copy·들여쓰기 0이다. 들여쓰기는 [0, 4]로
    // 자른다.
    const ObjectHandle c0 = MakeCondition(scene, tree, "C0", 3, Operand::Multiply);
    const ObjectHandle c1 = MakeCondition(scene, tree, "C1", 2, Operand::And);
    const ObjectHandle c2 = MakeCondition(scene, tree, "C2", 9, Operand::Or);
    const ObjectHandle c3 = MakeCondition(scene, tree, "C3", 1, Operand::And);
    scene.Get<TestCondition>(c1)->evaluationMode = StateTreeConditionEvaluationMode::ForcedTrue;
    scene.Get<TestCondition>(c2)->stateChangeEvents = true;
    for (const ObjectHandle condition : {c0, c1, c2, c3}) {
        REQUIRE(scene.AddEnterCondition(root, condition));
    }

    const ObjectHandle transition = scene.Transition(tree, Trigger::OnTick, Type::GotoState, child);
    REQUIRE(scene.AddCondition(transition, MakeCondition(scene, tree, "T0", 2, Operand::Or)));
    REQUIRE(scene.AddCondition(transition, MakeCondition(scene, tree, "T1", 1, Operand::Or)));
    REQUIRE(scene.AddTransition(root, transition));
    REQUIRE(scene.AddEnterCondition(child, MakeCondition(scene, tree, "K0", 0, Operand::And)));
    {
        auto built = scene.Build(tree);
        REQUIRE(built);
        const StateTreeTemplate& templ = *built.Value();
        const StateTreeCompactState& r = templ.States()[0];
        REQUIRE(r.enterConditionsNum == 4);
        const uint16 first = r.enterConditionsBegin;
        CHECK(Expression(templ.Node(first), Operand::Copy, 2));
        CHECK(Expression(templ.Node(first + 1), Operand::And, 2));
        CHECK(Expression(templ.Node(first + 2), Operand::Or, -3));
        CHECK(Expression(templ.Node(first + 3), Operand::And, -1));
        const auto& forced = static_cast<const StateTreeRuntimeCondition&>(templ.Node(first + 1));
        CHECK(forced.EvaluationMode() == StateTreeConditionEvaluationMode::ForcedTrue);
        CHECK(r.hasStateChangeConditions && !templ.States()[1].hasStateChangeConditions);
        // 전환 condition 목록은 따로 첫 항 Copy다.
        const StateTreeCompactTransition& compact = templ.Transitions()[0];
        REQUIRE(compact.conditionsNum == 2);
        CHECK(Expression(templ.Node(compact.conditionsBegin), Operand::Copy, 1));
        CHECK(Expression(templ.Node(compact.conditionsBegin + 1), Operand::Or, -1));
        // condition instance는 평가 범위 자리다(번호가 이어진다).
        CHECK(templ.Node(compact.conditionsBegin).InstanceDataHandle().source ==
              StateTreeDataSourceType::EvaluationScopeInstanceData);
        CHECK(templ.Node(compact.conditionsBegin).InstanceDataHandle().index == 4);
    }

    // instance 없는 condition은 평가 범위 자리를 차지하지 않는다.
    {
        ObjectHandle plainRoot;
        const ObjectHandle plain = SingleStateTree(scene, 61, plainRoot);
        const ObjectHandle without = MakeCondition(scene, plain, "W", 0, Operand::And);
        scene.Get<TestCondition>(without)->hasInstance = false;
        REQUIRE(scene.AddEnterCondition(plainRoot, without));
        REQUIRE(
            scene.AddEnterCondition(plainRoot, MakeCondition(scene, plain, "X", 0, Operand::And)));
        auto built = scene.Build(plain);
        REQUIRE(built);
        CHECK(!built.Value()->Node(0).InstanceDataHandle().IsValid());
        CHECK(built.Value()->Node(1).InstanceDataHandle().index == 0);
    }

    // 빈 condition(enter·전환), 첫 항이 아닌 Copy, Multiply는 Error다.
    ObjectHandle badRoot;
    const ObjectHandle bad = SingleStateTree(scene, 62, badRoot);
    REQUIRE(scene.AddEnterCondition(badRoot, ObjectHandle{}));
    REQUIRE(scene.AddEnterCondition(badRoot, MakeCondition(scene, bad, "B1", 0, Operand::Copy)));
    REQUIRE(
        scene.AddEnterCondition(badRoot, MakeCondition(scene, bad, "B2", 0, Operand::Multiply)));
    const ObjectHandle badTransition = scene.Transition(bad, Trigger::OnTick, Type::Succeeded);
    REQUIRE(scene.AddCondition(badTransition, MakeCondition(scene, bad, "B3", 0, Operand::And)));
    REQUIRE(scene.AddCondition(badTransition, ObjectHandle{}));
    REQUIRE(scene.AddTransition(badRoot, badTransition));
    auto badBuilt = scene.Build(bad);
    REQUIRE(!badBuilt);
    CHECK(badBuilt.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::MissingConditionTemplate) == 2);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::CopyOperandTemplate) == 1);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::MultiplyOperandTemplate) == 1);
    CHECK(scene.live == 0);
}

TEST(StateTreeCompile_Unsupported) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    uint64 nextTree = 70;
    uint32 expected = 0;
    // 트리 하나를 만들어 change로 값 하나를 바꾸고 Unsupported Error 하나를 확인한다.
    const auto expectUnsupported = [&](auto&& change) noexcept {
        ObjectHandle root;
        const ObjectHandle tree = SingleStateTree(scene, nextTree++, root);
        if (tree.IsNull() || !change(tree, root)) {
            return false;
        }

        auto built = scene.Build(tree);
        ++expected;
        return !built && built.Error() == ErrorCode::Unsupported &&
               logs.Count(LogLevel::Error, state_tree_test::UnsupportedTemplate) == expected;
    };

    // 상태 종류: 맨 위 Linked·LinkedAsset, 자식 Subtree, 맨 위 Subtree.
    for (const StateTreeStateType type :
         {StateTreeStateType::Linked, StateTreeStateType::LinkedAsset}) {
        CHECK(expectUnsupported([&](ObjectHandle, ObjectHandle root) noexcept {
            scene.Get<StateTreeState>(root)->type = type;
            return true;
        }));
    }

    CHECK(expectUnsupported([&](ObjectHandle tree, ObjectHandle root) noexcept {
        return scene.AddChild(root, scene.State(tree, "S", StateTreeStateType::Subtree));
    }));
    CHECK(expectUnsupported([&](ObjectHandle tree, ObjectHandle) noexcept {
        return scene.AddRoot(tree, scene.State(tree, "S", StateTreeStateType::Subtree));
    }));

    // 선택 방식 셋.
    for (const StateTreeStateSelectionBehavior behavior :
         {StateTreeStateSelectionBehavior::TrySelectChildrenAtRandom,
          StateTreeStateSelectionBehavior::TrySelectChildrenWithHighestUtility,
          StateTreeStateSelectionBehavior::TrySelectChildrenAtRandomWeightedByUtility}) {
        CHECK(expectUnsupported([&](ObjectHandle, ObjectHandle root) noexcept {
            scene.Get<StateTreeState>(root)->selectionBehavior = behavior;
            return true;
        }));
    }

    // 섞인 OnDelegate(섞인 OnEvent는 StateTreeEvents_CompileTriggers).
    CHECK(expectUnsupported([&](ObjectHandle tree, ObjectHandle root) noexcept {
        const Trigger mixed = static_cast<Trigger>(static_cast<uint8>(Trigger::OnDelegate) |
                                                   static_cast<uint8>(Trigger::OnTick));
        const ObjectHandle transition = scene.Transition(tree, mixed, Type::Succeeded);
        return scene.AddTransition(root, transition);
    }));
}

// 켠 지연의 시간과 편차는 0–655.35초여야 한다. 끈 지연과 완료 계열의 지연은 값을 보지
// 않는다(9.11절).
TEST(StateTreeCompile_TransitionDelay) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    ObjectHandle root;
    const ObjectHandle tree = SingleStateTree(scene, 95, root);
    const ObjectHandle transition = scene.Transition(tree, Trigger::OnTick, Type::Succeeded);
    REQUIRE(scene.AddTransition(root, transition));
    StateTreeTransition* data = scene.Get<StateTreeTransition>(transition);
    const float infinity = platform::BitCast<float>(0x7f800000u);
    const float notANumber = platform::BitCast<float>(0x7fc00000u);
    struct Case {
        float duration;
        float variance;
        bool accepted;
    };

    const Case cases[] = {
        {0.0f, 0.0f, true},      {1.5f, 0.25f, true},       {0.0f, 655.35f, true},
        {655.35f, 0.0f, true},   {-0.01f, 0.0f, false},     {655.36f, 0.0f, false},
        {infinity, 0.0f, false}, {notANumber, 0.0f, false}, {1.0f, -0.01f, false},
        {1.0f, 655.36f, false},  {1.0f, notANumber, false}};
    uint32 errors = 0;
    for (const Case& item : cases) {
        data->delayDuration = item.duration;
        data->delayRandomVariance = item.variance;
        data->delayTransition = true;
        data->trigger = Trigger::OnTick;
        auto built = scene.Build(tree);
        if (item.accepted) {
            REQUIRE(built);
            StateTreeRandomDuration expected;
            expected.Set(item.duration, item.variance);
            CHECK(built.Value()->Transitions()[0].delay == expected);
        } else {
            REQUIRE(!built);
            CHECK(built.Error() == ErrorCode::InvalidArgument);
            ++errors;
        }

        CHECK(logs.Count(LogLevel::Error, state_tree_test::DelayRangeTemplate) == errors);
        for (const bool completion : {true, false}) {
            data->trigger = completion ? Trigger::OnStateCompleted : Trigger::OnTick;
            data->delayTransition = completion;
            auto ignored = scene.Build(tree);
            REQUIRE(ignored);
            CHECK(ignored.Value()->Transitions()[0].delay.IsEmpty());
        }

        CHECK(logs.Count(LogLevel::Error, state_tree_test::DelayRangeTemplate) == errors);
    }

    // TryFollowTransitions 상태에서는 고르는 동안 따라가지 않는다고 알리고, 지연은 남는다.
    CHECK(logs.Count(LogLevel::Warning, state_tree_test::DelayIgnoredTemplate) == 0);
    scene.Get<StateTreeState>(root)->selectionBehavior =
        StateTreeStateSelectionBehavior::TryFollowTransitions;
    data->delayDuration = 1.5f;
    data->delayRandomVariance = 0.0f;
    data->delayTransition = true;
    auto followed = scene.Build(tree);
    REQUIRE(followed);
    CHECK(!followed.Value()->Transitions()[0].delay.IsEmpty());
    CHECK(logs.Count(LogLevel::Warning, state_tree_test::DelayIgnoredTemplate) == 1);
}

TEST(StateTreeCompile_Failures) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeScene scene;
    REQUIRE(scene.registered);
    // 노드 만들기 실패·빈 포인터 성공·다른 종류다. 먼저 만든 실행 노드는 모두 소멸한다.
    const auto expectNodeFailure = [&](uint64 id, auto&& mark, const char* message,
                                       ErrorCode code) noexcept {
        ObjectHandle root;
        const ObjectHandle tree = SingleStateTree(scene, id, root);
        const ObjectHandle evaluator = scene.Node<TestEvaluator>(tree, "E");
        const ObjectHandle good = scene.Node<TestTask>(tree, "Good");
        const ObjectHandle bad = scene.Node<TestTask>(tree, "Bad");
        if (tree.IsNull() || !scene.Add(tree, &StateTree::evaluators, evaluator) ||
            !scene.AddTask(root, good) || !scene.AddTask(root, bad)) {
            return false;
        }

        mark(*scene.Get<TestTask>(bad));
        const uint32 before = logs.Count(LogLevel::Error, message);
        auto built = scene.Build(tree);
        return !built && built.Error() == code && scene.live == 0 &&
               logs.Count(LogLevel::Error, message) == before + 1;
    };
    CHECK(expectNodeFailure(
        80, [](TestTask& task) noexcept { task.failCreate = true; },
        state_tree_test::CantCreateTemplate, ErrorCode::InvalidArgument));
    CHECK(expectNodeFailure(
        81, [](TestTask& task) noexcept { task.returnNull = true; },
        state_tree_test::CantCreateTemplate, ErrorCode::InvalidArgument));
    CHECK(expectNodeFailure(
        82, [](TestTask& task) noexcept { task.wrongKind = true; },
        state_tree_test::OtherKindTemplate, ErrorCode::InvalidArgument));

    // 상태·노드·전환 id 빈 값과 중복이다.
    ObjectHandle idRoot;
    const ObjectHandle ids = SingleStateTree(scene, 83, idRoot);
    const ObjectHandle second = scene.State(ids, "Second");
    const ObjectHandle third = scene.State(ids, "Third");
    REQUIRE(scene.AddChild(idRoot, second));
    REQUIRE(scene.AddChild(idRoot, third));
    scene.Get<StateTreeState>(second)->id = Guid{};
    scene.Get<StateTreeState>(third)->id = scene.Get<StateTreeState>(idRoot)->id;
    const ObjectHandle emptyTask = scene.Node<TestTaskNoInstance>(ids, "EmptyTask");
    const ObjectHandle sameTaskA = scene.Node<TestTaskNoInstance>(ids, "SameA");
    const ObjectHandle sameTaskB = scene.Node<TestTaskNoInstance>(ids, "SameB");
    scene.Get<TestTaskNoInstance>(emptyTask)->id = Guid{};
    scene.Get<TestTaskNoInstance>(sameTaskB)->id = scene.Get<TestTaskNoInstance>(sameTaskA)->id;
    REQUIRE(scene.AddTask(idRoot, emptyTask));
    REQUIRE(scene.AddTask(idRoot, sameTaskA));
    REQUIRE(scene.AddTask(idRoot, sameTaskB));
    const ObjectHandle emptyTransition = scene.Transition(ids, Trigger::OnTick, Type::Succeeded);
    const ObjectHandle sameTransitionA = scene.Transition(ids, Trigger::OnTick, Type::Succeeded);
    const ObjectHandle sameTransitionB = scene.Transition(ids, Trigger::OnTick, Type::Failed);
    scene.Get<StateTreeTransition>(emptyTransition)->id = Guid{};
    scene.Get<StateTreeTransition>(sameTransitionB)->id =
        scene.Get<StateTreeTransition>(sameTransitionA)->id;
    REQUIRE(scene.AddTransition(idRoot, emptyTransition));
    REQUIRE(scene.AddTransition(idRoot, sameTransitionA));
    REQUIRE(scene.AddTransition(idRoot, sameTransitionB));
    auto idBuilt = scene.Build(ids);
    REQUIRE(!idBuilt);
    CHECK(idBuilt.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::EmptyIdTemplate) == 3);
    CHECK(logs.Count(LogLevel::Error, state_tree_test::IdTwiceTemplate) == 3);
    CHECK(scene.live == 0);

    // 노드 이름은 실행 데이터라 읽지 못하면(다른 name pool의 이름) 그 오류로 실패한다 — 진단
    // 이름처럼 대체 글자로 남기지 않는다.
    {
        SystemAllocator foreignAllocator;
        NamePool foreign(foreignAllocator);
        REQUIRE(foreign.Initialize());
        auto foreignName = foreign.TryIntern("Foreign");
        REQUIRE(foreignName);
        ObjectHandle foreignRoot;
        const ObjectHandle foreignTree = SingleStateTree(scene, 85, foreignRoot);
        REQUIRE(!foreignTree.IsNull());
        const ObjectHandle foreignTask = scene.Node<TestTask>(foreignTree);
        REQUIRE(scene.AddTask(foreignRoot, foreignTask));
        scene.Get<TestTask>(foreignTask)->name = foreignName.Value();
        auto foreignBuilt = scene.Build(foreignTree);
        REQUIRE(!foreignBuilt);
        CHECK(foreignBuilt.Error() == ErrorCode::StaleHandle);
        CHECK(logs.Count(LogLevel::Error, state_tree_test::NodeNameUnreadableTemplate) == 1);
        CHECK(scene.live == 0);
        REQUIRE(foreign.Shutdown());
    }

    // 할당 실패는 어느 자리에서 나도 오류로 전파되고 남는 블록·실행 노드가 없다.
    ObjectHandle memoryRoot;
    const ObjectHandle memory = SingleStateTree(scene, 84, memoryRoot);
    REQUIRE(scene.Add(memory, &StateTree::evaluators, scene.Node<TestEvaluator>(memory, "E")));
    REQUIRE(scene.AddTask(memoryRoot, scene.Node<TestTask>(memory, "T")));
    REQUIRE(scene.AddEnterCondition(memoryRoot, scene.Node<TestCondition>(memory, "C")));
    const ObjectHandle memoryChild = scene.State(memory, "K");
    REQUIRE(scene.AddChild(memoryRoot, memoryChild));
    REQUIRE(scene.AddTransition(
        memoryRoot, scene.Transition(memory, Trigger::OnTick, Type::GotoState, memoryChild)));
    state_tree_test::TreeLiveAllocator allocator(scene.env.allocator);
    uint64 needed = 0;
    {
        auto built = BuildStateTreeTemplate(scene.registry, scene.access, memory, allocator);
        REQUIRE(built);
        needed = allocator.attempts;
    }

    REQUIRE(allocator.live == 0);
    for (uint64 attempt = 1; attempt <= needed; ++attempt) {
        allocator.FailFrom(attempt);
        auto failed = BuildStateTreeTemplate(scene.registry, scene.access, memory, allocator);
        CHECK(!failed);
        CHECK(allocator.live == 0 && scene.live == 0);
    }
}

} // namespace state_tree_compile_transition_tests_file

} // namespace rocks::test
