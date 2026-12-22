#include "StateTreeCompileMessages.h"
#include "StateTreeDelegateTestSupport.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <StateTree/Runtime/StateTreeRuntimeConsideration.h>
#include <StateTree/StateTreeConsideration.h>
#include <StateTree/StateTreeConsideration.generated.h>

// 상태 weight와 consideration의 컴파일 시험이다(Docs/Design/StateTree 10.5절, SR4a): 노드 순서와
// 식 칸, 오류와 Warning, binding이 볼 수 있는 소스, 스키마가 막는 노드.
namespace rocks::test {

namespace state_tree_utility_compile_tests_file {

namespace {

using namespace state_tree_delegate_test;
using state_tree_exec_test::StateNamed;
using state_tree_fixture::ProbeCondition;
using state_tree_fixture::ProbeConsideration;
using state_tree_fixture::ProbeEvaluator;
using state_tree_fixture::ProbeTask;
using state_tree_test::TreeLogs;
using Behavior = StateTreeStateSelectionBehavior;
using Operand = StateTreeExpressionOperand;
using Trigger = StateTreeTransitionTrigger;

constexpr Guid EventTag{0x5352346100000000ull, 1};
constexpr usize MaxConsiderations = 255;

// Root(task RT){A, B}이고 Root는 가장 높은 utility의 자식을 고른다.
struct UtilityTree : ExecScene {
    explicit UtilityTree(Behavior behavior = Behavior::TrySelectChildrenWithHighestUtility) noexcept
        : ExecScene(1) {
        root = Root("Root");
        rootTask = Task(root, "RT");
        a = Child(root, "A");
        b = Child(root, "B");
        ready = scene.registered && !rootTask.IsNull() && !b.IsNull();
        if (ready) {
            Get<StateTreeState>(root)->selectionBehavior = behavior;
        }
    }

    ObjectHandle Expressed(ObjectHandle state, StringView name, Operand operand,
                           uint8 indent) noexcept {
        const ObjectHandle node = Consideration(state, name, 1.0f);
        ProbeConsideration* data = Get<ProbeConsideration>(node);
        if (data == nullptr) {
            return {};
        }

        data->expressionOperand = operand;
        data->expressionIndent = indent;
        return node;
    }

    // 빌드가 Error message 하나만 남기고 code로 실패하는지다.
    bool FailsWith(const char* message, ErrorCode code) noexcept {
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        auto built = scene.Build(tree);
        return !built && built.Error() == code && logs.Count(LogLevel::Error, message) == 1 &&
               logs.capture.count == 1;
    }

    // 빌드가 성공하고 Warning message만 count번 남기는지다.
    bool Warns(const char* message, uint32 count) noexcept {
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        auto built = scene.Build(tree);
        return built && logs.Count(LogLevel::Warning, message) == count &&
               logs.capture.count == count;
    }

    ObjectHandle root;
    ObjectHandle rootTask;
    ObjectHandle a;
    ObjectHandle b;
    bool ready = false;
};

// consideration 실행 노드의 식 칸이 맞는가.
bool Expression(const StateTreeRuntimeNode& node, Operand operand, int8 deltaIndent) noexcept {
    if (node.Kind() != StateTreeNodeKind::Consideration) {
        return false;
    }

    const auto& consideration = static_cast<const StateTreeRuntimeConsideration&>(node);
    return consideration.Operand() == operand && consideration.DeltaIndent() == deltaIndent;
}

} // namespace

// consideration은 모든 상태의 전환 condition 뒤에 상태 순으로 온다. 식 칸은 condition과 같은
// 규칙이고 Multiply도 받는다.
TEST(StateTreeUtilityCompile_NodeOrder) {
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    UtilityTree tree;
    REQUIRE(tree.ready);
    tree.Get<StateTreeState>(tree.a)->weight = 2.5f;
    // 첫 항은 편집 값과 상관없이 Copy·들여쓰기 0이고, 들여쓰기는 4에서 자른다.
    REQUIRE(!tree.Expressed(tree.a, "A0", Operand::Copy, 3).IsNull());
    REQUIRE(!tree.Expressed(tree.a, "A1", Operand::Multiply, 1).IsNull());
    REQUIRE(!tree.Expressed(tree.a, "A2", Operand::Or, 9).IsNull());
    REQUIRE(!tree.Expressed(tree.a, "A3", Operand::And, 1).IsNull());
    REQUIRE(!tree.Expressed(tree.b, "B0", Operand::And, 0).IsNull());
    REQUIRE(!tree.EnterCondition(tree.a, "Enter", true).IsNull());
    const ObjectHandle transition = tree.Goto(tree.b, Trigger::OnTick, tree.a);
    REQUIRE(!tree.TransitionCondition(transition, "Leave", true).IsNull());
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(logs.capture.count == 0);

    const StateTreeCompactState& root = templ->States()[StateNamed(*templ, "Root").index];
    const StateTreeCompactState& a = templ->States()[StateNamed(*templ, "A").index];
    const StateTreeCompactState& b = templ->States()[StateNamed(*templ, "B").index];
    CHECK(root.considerationsNum == 0 && root.weight == 1.0f && root.considerationScopeSize == 0);
    REQUIRE(a.considerationsNum == 4 && b.considerationsNum == 1);
    CHECK(a.weight == 2.5f && b.weight == 1.0f);
    CHECK(a.considerationsBegin == templ->Transitions()[0].conditionsBegin + 1);
    CHECK(b.considerationsBegin == a.considerationsBegin + 4);
    CHECK(templ->NodeCount() == static_cast<usize>(b.considerationsBegin) + 1);
    const uint16 first = a.considerationsBegin;
    CHECK(Expression(templ->Node(first), Operand::Copy, 1));
    CHECK(Expression(templ->Node(first + 1), Operand::Multiply, 3));
    CHECK(Expression(templ->Node(first + 2), Operand::Or, -3));
    CHECK(Expression(templ->Node(first + 3), Operand::And, -1));
    CHECK(Expression(templ->Node(b.considerationsBegin), Operand::Copy, 0));

    // instance는 condition과 같은 평가 범위 자리이고 번호가 condition 둘 뒤로 이어진다.
    for (uint16 at = 0; at < 5; ++at) {
        const StateTreeDataHandle handle =
            templ->Node(static_cast<uint16>(first + at)).InstanceDataHandle();
        CHECK(handle.source == StateTreeDataSourceType::EvaluationScopeInstanceData);
        CHECK(handle.index == at + 2);
    }

    CHECK(a.considerationScopeSize > b.considerationScopeSize && b.considerationScopeSize != 0);
    CHECK(a.considerationScopeAlignment == b.considerationScopeAlignment);
    CHECK(templ->MaxEvaluationScopeSize() >= a.considerationScopeSize);
}

TEST(StateTreeUtilityCompile_Weight) {
    const float infinity = platform::PlatformMath::Infinity<float>();
    for (const float weight :
         {-0.5f, infinity, -infinity, platform::PlatformMath::QuietNaN<float>()}) {
        UtilityTree tree;
        REQUIRE(tree.ready);
        tree.Get<StateTreeState>(tree.a)->weight = weight;
        CHECK(tree.FailsWith(state_tree_test::WeightTemplate, ErrorCode::InvalidArgument));
    }

    UtilityTree zero;
    REQUIRE(zero.ready);
    zero.Get<StateTreeState>(zero.a)->weight = 0.0f;
    CHECK(zero.Warns(state_tree_test::WeightTemplate, 0));
}

TEST(StateTreeUtilityCompile_Expression) {
    {
        UtilityTree tree;
        REQUIRE(tree.ready);
        REQUIRE(!tree.Expressed(tree.a, "First", Operand::Copy, 0).IsNull());
        REQUIRE(!tree.Expressed(tree.a, "Second", Operand::Copy, 0).IsNull());
        CHECK(
            tree.FailsWith(state_tree_test::ConsiderationCopyTemplate, ErrorCode::InvalidArgument));
    }

    {
        UtilityTree tree;
        REQUIRE(tree.ready);
        REQUIRE(tree.scene.Add(tree.a, &StateTreeState::considerations, ObjectHandle{}));
        CHECK(tree.FailsWith(state_tree_test::MissingConsiderationTemplate,
                             ErrorCode::InvalidArgument));
    }

    UtilityTree tree;
    REQUIRE(tree.ready);
    for (usize index = 0; index < MaxConsiderations; ++index) {
        REQUIRE(!tree.Expressed(tree.a, "N", Operand::And, 0).IsNull());
    }

    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(templ->States()[StateNamed(*templ, "A").index].considerationsNum == MaxConsiderations);
    REQUIRE(!tree.Expressed(tree.a, "N", Operand::And, 0).IsNull());
    CHECK(
        tree.FailsWith(state_tree_test::ConsiderationsLimitTemplate, ErrorCode::CapacityExceeded));
}

// 부모가 점수를 보지 않으면 Warning이고 그래도 컴파일한다. 맨 위 상태에는 부모가 없다.
TEST(StateTreeUtilityCompile_Unused) {
    struct Case {
        Behavior behavior;
        uint32 warnings;
    };

    for (const Case& test :
         {Case{Behavior::TrySelectChildrenInOrder, 2}, Case{Behavior::TrySelectChildrenAtRandom, 2},
          Case{Behavior::TrySelectChildrenWithHighestUtility, 0},
          Case{Behavior::TrySelectChildrenAtRandomWeightedByUtility, 0}}) {
        UtilityTree tree(test.behavior);
        REQUIRE(tree.ready);
        REQUIRE(!tree.Consideration(tree.a, "A0", 1.0f).IsNull());
        REQUIRE(!tree.Consideration(tree.a, "A1", 1.0f).IsNull());
        REQUIRE(!tree.Consideration(tree.b, "B0", 1.0f).IsNull());
        CHECK(tree.Warns(state_tree_test::ConsiderationsUnusedTemplate, test.warnings));
    }

    UtilityTree top;
    REQUIRE(top.ready);
    REQUIRE(!top.Consideration(top.root, "R0", 1.0f).IsNull());
    CHECK(top.Warns(state_tree_test::ConsiderationsUnusedTemplate, 1));
}

// 볼 수 있는 소스는 같은 상태의 enter condition과 같다.
TEST(StateTreeUtilityCompile_BindingSources) {
    // 전역 매개변수·evaluator·조상 task는 경고 없이 묶인다.
    {
        UtilityTree tree;
        REQUIRE(tree.ready);
        const Guid globals = AddGlobals(tree, 10);
        const Guid evaluator = IdOf<ProbeEvaluator>(tree, tree.Evaluator("E"));
        const StateTreeBindingSegment value = ProbeField(tree, "value");
        const auto consideration = [&](StringView name) noexcept {
            return IdOf<ProbeConsideration>(tree, tree.Consideration(tree.a, name, 1.0f));
        };
        REQUIRE(globals != Guid{} && evaluator != Guid{});
        REQUIRE(FeedNode(tree, globals, consideration("A0")));
        REQUIRE(Link(tree, evaluator, value, consideration("A1"), value));
        REQUIRE(
            Link(tree, IdOf<ProbeTask>(tree, tree.rootTask), value, consideration("A2"), value));
        CHECK(tree.Warns(state_tree_test::OwnStateSourceTemplate, 0));
        const SharedPtr<const StateTreeTemplate> templ = tree.Build();
        REQUIRE(templ.Get() != nullptr);
        CHECK(templ->CopyBatches().Size() == 3);
    }

    // 자기 상태의 task와 다른 consideration은 소스가 아니다.
    for (const bool fromTask : {true, false}) {
        UtilityTree tree;
        REQUIRE(tree.ready);
        const Guid source =
            fromTask ? IdOf<ProbeTask>(tree, tree.Task(tree.a, "AT"))
                     : IdOf<ProbeConsideration>(tree, tree.Consideration(tree.a, "A0", 1.0f));
        const Guid target = IdOf<ProbeConsideration>(tree, tree.Consideration(tree.a, "A1", 1.0f));
        const StateTreeBindingSegment value = ProbeField(tree, "value");
        REQUIRE(source != Guid{} && target != Guid{});
        REQUIRE(Link(tree, source, value, target, value));
        CHECK(
            tree.FailsWith(state_tree_test::SourceNotUpdatedTemplate, ErrorCode::InvalidArgument));
    }
}

// 자기 상태의 매개변수·event를 읽으면 Warning이다. 조상의 것과 enter condition은 그렇지 않다.
TEST(StateTreeUtilityCompile_BindingOwnState) {
    enum class Reader : uint8 {
        Consideration,
        EnterCondition,
        ChildConsideration
    };
    struct Case {
        Reader reader;
        uint32 warnings;
    };

    for (const Case& test : {Case{Reader::Consideration, 1}, Case{Reader::EnterCondition, 0},
                             Case{Reader::ChildConsideration, 0}}) {
        for (const bool event : {false, true}) {
            UtilityTree tree;
            REQUIRE(tree.ready);
            const ObjectHandle child = tree.Child(tree.a, "Child");
            REQUIRE(!child.IsNull());
            tree.Get<StateTreeState>(tree.a)->selectionBehavior =
                Behavior::TrySelectChildrenWithHighestUtility;
            const Guid parameters = AddParameters(tree, tree.a, 1);
            REQUIRE(RequireEvent(tree, tree.a,
                                 EventDesc(EventTag, GeneratedType<TestContextValue>::Id())));
            const Guid reader =
                test.reader == Reader::EnterCondition
                    ? IdOf<ProbeCondition>(tree, tree.EnterCondition(tree.a, "R", true))
                    : IdOf<ProbeConsideration>(
                          tree,
                          tree.Consideration(test.reader == Reader::Consideration ? tree.a : child,
                                             "R", 1.0f));
            REQUIRE(parameters != Guid{} && reader != Guid{});
            REQUIRE(event
                        ? FeedEvent(tree, StateId(tree, tree.a), reader, ProbeField(tree, "value"))
                        : FeedNode(tree, parameters, reader));
            CHECK(tree.Warns(state_tree_test::OwnStateSourceTemplate, test.warnings));
        }
    }
}

// 자기 상태의 매개변수를 property ref로 가리켜도 같은 Warning이다.
TEST(StateTreeUtilityCompile_OwnStateReference) {
    UtilityTree tree;
    REQUIRE(tree.ready);
    const PropertyRefData references;
    const Guid parameters = AddParameters(tree, tree.a, 1);
    const ObjectHandle node = tree.Consideration(tree.a, "R", 1.0f);
    REQUIRE(parameters != Guid{} && !node.IsNull());
    tree.Get<ProbeConsideration>(node)->defaults = StateTreeInstanceDefaults::Of(references);
    REQUIRE(Link(tree, parameters, BagValue(), IdOf<ProbeConsideration>(tree, node),
                 FieldSegment<PropertyRefData>(tree, "count")));
    CHECK(tree.Warns(state_tree_test::OwnStateSourceTemplate, 1));
}

// condition과 같이 출력 binding과 listener를 받지 않는다. dispatcher는 소스가 되지 않는다.
TEST(StateTreeUtilityCompile_BindingTargets) {
    {
        UtilityTree tree;
        REQUIRE(tree.ready);
        const state_tree_fixture::BindingUsageData usage;
        const ObjectHandle node = tree.Consideration(tree.a, "O", 1.0f);
        REQUIRE(!node.IsNull());
        tree.Get<ProbeConsideration>(node)->defaults = StateTreeInstanceDefaults::Of(usage);
        const Guid target = IdOf<ProbeConsideration>(tree, node);
        const Guid source = IdOf<ProbeTask>(tree, tree.rootTask);
        const StateTreeBindingSegment value = ProbeField(tree, "value");
        using Usage = state_tree_fixture::BindingUsageData;
        REQUIRE(Link(tree, source, value, target, FieldSegment<Usage>(tree, "required")));
        REQUIRE(Link(tree, source, value, target, FieldSegment<Usage>(tree, "result")));
        CHECK(tree.FailsWith(state_tree_test::OutputOnEvaluationTemplate, ErrorCode::Unsupported));
    }

    for (const bool listens : {true, false}) {
        DelegateScene tree;
        const ObjectHandle root = tree.Root("Root");
        const ObjectHandle state = tree.Child(root, "A");
        REQUIRE(tree.Ready() && !state.IsNull());
        tree.Get<StateTreeState>(root)->selectionBehavior =
            Behavior::TrySelectChildrenWithHighestUtility;
        const Guid task = tree.Add(root, "RT");
        const Guid child = tree.Add(state, "AT");
        const ObjectHandle node = tree.Consideration(state, "D", 1.0f);
        REQUIRE(task != Guid{} && child != Guid{} && !node.IsNull());
        tree.Get<ProbeConsideration>(node)->defaults = StateTreeInstanceDefaults::Of(tree.values);
        const Guid consideration = IdOf<ProbeConsideration>(tree, node);
        REQUIRE(listens ? tree.Listen(task, "first", consideration)
                        : tree.Listen(consideration, "first", child));
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        CHECK(tree.Build().Get() == nullptr);
        CHECK(logs.Count(LogLevel::Error, listens ? state_tree_test::DelegateListenerPlaceTemplate
                                                  : state_tree_test::DelegateSourceTemplate) == 1);
    }
}

TEST(StateTreeUtilityCompile_SchemaRejects) {
    UtilityTree tree;
    REQUIRE(tree.ready);
    REQUIRE(!tree.Consideration(tree.a, "A0", 1.0f).IsNull());
    tree.scene.Schema(tree.tree)->rejectedNodeType = GeneratedType<StateTreeConsideration>::Id();
    CHECK(tree.FailsWith(state_tree_test::NodeNotAllowedTemplate, ErrorCode::InvalidArgument));
}

} // namespace state_tree_utility_compile_tests_file

} // namespace rocks::test
