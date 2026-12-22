#include "StateTreeEventTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Platform/PlatformMath.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>

// 무작위·utility 선택의 실행 시험이다(Docs/Design/StateTree 10.6절, SR4a): 점수 식과 weight, 읽을
// 수 없는 소스와 NaN, 평가 범위 instance, 가장 높은 점수·무작위·비례 무작위의 순서와 실패 뒤 다시
// 고르기.
namespace rocks::test {

namespace state_tree_utility_tests_file {

namespace {

using namespace state_tree_event_test;
using state_tree_exec_test::Calls;
using state_tree_exec_test::MakeAllocating;
using state_tree_exec_test::StateNamed;
using state_tree_fixture::ProbeConsideration;
using Behavior = StateTreeStateSelectionBehavior;
using Operand = StateTreeExpressionOperand;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr float Step = 0.1f;
constexpr uint32 Scores = Calls(TestCall::Score);
constexpr const char* NotANumberError =
    "State Tree ({Asset}) consideration ({Node}) returned a score that is not a number";
constexpr const char* NoSourceWarning =
    "State Tree ({Asset}) state ({State}): utility score is 0 because source data cannot be "
    "accessed";
constexpr const char* InstanceError =
    "State Tree ({Asset}) node ({Node}) instance can't be made: {Code}";
constexpr const char* CandidateError =
    "State Tree ({Asset}) state ({State}) can't be added to the selection: {Code}";
constexpr const char* RequestInsideError = "State Tree ({Asset}) can't request a transition while "
                                           "conditions or considerations are evaluated";

// 식 항 하나다.
struct Term {
    float score;
    Operand operand = Operand::And;
    uint8 indent = 0;
};

// Root(task RT)의 선택 방식이 behavior인 트리다. 자식은 시험이 더한다.
struct UtilityTree : ExecScene {
    explicit UtilityTree(Behavior behavior, uint64 id = 1) noexcept : ExecScene(id) {
        root = Root("Root");
        ready = scene.registered && !Task(root, "RT").IsNull() && Choose(root, behavior);
    }

    bool Choose(ObjectHandle state, Behavior behavior) noexcept {
        StateTreeState* data = Get<StateTreeState>(state);
        if (data == nullptr) {
            return false;
        }

        data->selectionBehavior = behavior;
        return true;
    }

    // parent에 상태 name을 더하고 consideration(이름도 name) 하나와 task 하나를 둔다.
    ObjectHandle Scored(ObjectHandle parent, StringView name, float score,
                        float weight = 1.0f) noexcept {
        const Term terms[] = {{score}};
        return Expressed(parent, name, terms, weight);
    }

    ObjectHandle Expressed(ObjectHandle parent, StringView name, Span<const Term> terms,
                           float weight = 1.0f) noexcept {
        const ObjectHandle state = Child(parent, name);
        if (state.IsNull() || Task(state, "T").IsNull()) {
            return {};
        }

        Get<StateTreeState>(state)->weight = weight;
        for (const Term& term : terms) {
            ProbeConsideration* data =
                Get<ProbeConsideration>(Consideration(state, name, term.score));
            if (data == nullptr) {
                return {};
            }

            data->expressionOperand = term.operand;
            data->expressionIndent = term.indent;
        }

        return state;
    }

    // state의 enter condition을 거짓으로 둔다.
    bool Block(ObjectHandle state) noexcept {
        return !EnterCondition(state, "Block", false).IsNull();
    }

    ObjectHandle root;
    bool ready = false;
};

// 트리를 빌드하고 seed로 시작한다.
struct UtilityRun : ExecRun {
    explicit UtilityRun(UtilityTree& tree, uint64 seed = StateTreeDefaultRandomSeed) noexcept
        : UtilityRun(tree.Build(), tree.scene.env.allocator, seed) {
    }

    UtilityRun(SharedPtr<const StateTreeTemplate> templ, Allocator& allocator, uint64 seed) noexcept
        : ExecRun(Move(templ), allocator) {
        if (ready) {
            StateTreeStartParameters parameters;
            parameters.randomSeed = seed;
            status = context.Start(parameters);
        }
    }

    // Root로 전환해 자식을 다시 고른 뒤 활성 경로가 path인지다.
    bool Reselects(StringView path) noexcept {
        context.RequestTransition(StateNamed(*data.Template(), "Root"));
        status = context.Tick(Step);
        return ActiveIs(path);
    }

    Status status = Status::Unset;
};

// terms 식과 weight의 상태 점수가 expected인지다. 점수 expected인 상태와 견준다: 앞에 두면 같거나
// 클 때, 뒤에 두면 클 때만 고른다.
bool ScoreIs(Span<const Term> terms, float weight, float expected) noexcept {
    for (const bool first : {true, false}) {
        UtilityTree tree(Behavior::TrySelectChildrenWithHighestUtility);
        const auto add = [&](bool measured) noexcept {
            return !(measured ? tree.Expressed(tree.root, "X", terms, weight)
                              : tree.Scored(tree.root, "Y", 1.0f, expected))
                        .IsNull();
        };
        if (!tree.ready || !add(first) || !add(!first)) {
            return false;
        }

        UtilityRun run(tree);
        if (!run.ActiveIs(first ? "Root.X" : "Root.Y")) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(StateTreeUtility_ScoreExpression) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    const float infinity = platform::PlatformMath::Infinity<float>();
    struct Case {
        Term terms[4];
        uint32 count;
        float weight;
        float expected;
    };

    const Case cases[] = {
        {{{0.5f}}, 1, 1.0f, 0.5f},
        // 연산 셋.
        {{{0.5f}, {0.75f, Operand::And}}, 2, 1.0f, 0.5f},
        {{{0.5f}, {0.75f, Operand::Or}}, 2, 1.0f, 0.75f},
        {{{0.5f}, {0.75f, Operand::Multiply}}, 2, 1.0f, 0.375f},
        // 왼쪽부터 합친다: (0.5 And 0.25) Or 0.75.
        {{{0.5f}, {0.25f, Operand::And}, {0.75f, Operand::Or}}, 3, 1.0f, 0.75f},
        // 들여쓴 항은 앞 항과 묶인다: 0.5 And (0.25 Or 0.75).
        {{{0.5f}, {0.25f, Operand::And}, {0.75f, Operand::Or, 1}}, 3, 1.0f, 0.5f},
        // 0.5 × (0.25 Or 0.5) — 묶지 않으면 0.5다.
        {{{0.5f}, {0.25f, Operand::Multiply}, {0.5f, Operand::Or, 1}}, 3, 1.0f, 0.25f},
        // 들여쓰기가 여러 단계 깊어졌다가 돌아온다: 0.75 And (0.5 × (0.25 Or 1)).
        {{{0.75f}, {0.5f, Operand::And}, {0.25f, Operand::Multiply, 1}, {1.0f, Operand::Or, 3}},
         4,
         1.0f,
         0.5f},
        // 자르기는 노드마다다.
        {{{2.0f}}, 1, 1.0f, 1.0f},
        {{{-1.0f}, {0.5f, Operand::Or}}, 2, 1.0f, 0.5f},
        {{{infinity}, {0.5f, Operand::Multiply}}, 2, 1.0f, 0.5f},
        {{{-infinity}}, 1, 1.0f, 0.0f},
        // weight는 자른 뒤에 곱하므로 1을 넘을 수 있다.
        {{{0.5f}}, 1, 4.0f, 2.0f},
        {{{1.0f}}, 1, 0.0f, 0.0f},
        // consideration이 없으면 weight와 관계없이 0이다.
        {{}, 0, 5.0f, 0.0f},
    };
    for (const Case& test : cases) {
        CHECK(ScoreIs(Span<const Term>(test.terms, test.count), test.weight, test.expected));
    }

    CHECK(logs.Count(LogLevel::Error, NotANumberError) == 0);
}

// NaN은 Error이고 식 전체가 0이다. 남은 consideration은 부르지 않고 다른 자식의 선택은 그대로다.
TEST(StateTreeUtility_ScoreNotANumber) {
    for (const Behavior behavior : {Behavior::TrySelectChildrenWithHighestUtility,
                                    Behavior::TrySelectChildrenAtRandomWeightedByUtility}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        UtilityTree tree(behavior);
        REQUIRE(tree.ready);
        const Term terms[] = {
            {1.0f}, {platform::PlatformMath::QuietNaN<float>(), Operand::Or}, {1.0f, Operand::Or}};
        REQUIRE(!tree.Expressed(tree.root, "X", terms).IsNull());
        REQUIRE(!tree.Scored(tree.root, "Y", 0.25f).IsNull());
        UtilityRun run(tree);
        CHECK(run.status == Status::Running);
        CHECK(run.ActiveIs("Root.Y"));
        CHECK(CallsAre(tree.log, "X.Score X.Score Y.Score", Scores));
        CHECK(logs.Count(LogLevel::Error, NotANumberError) == 1);
    }
}

// 고르지 않은 상태의 매개변수는 읽을 수 없어 0점이다. 그 상태가 활성이면 읽힌다(SRD76).
TEST(StateTreeUtility_ScoreMissingSource) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    UtilityTree tree(Behavior::TrySelectChildrenWithHighestUtility);
    REQUIRE(tree.ready);
    const ObjectHandle x = tree.Child(tree.root, "X");
    const ObjectHandle bound = tree.Consideration(x, "Bound", 1.0f);
    REQUIRE(!bound.IsNull() && !tree.Consideration(x, "After", 1.0f).IsNull());
    REQUIRE(!tree.Task(x, "XT").IsNull());
    tree.Get<ProbeConsideration>(bound)->scoreFromValue = true;
    REQUIRE(!tree.Scored(tree.root, "Y", 0.25f).IsNull());
    const Guid parameters = AddParameters(tree, x, 100);
    REQUIRE(parameters != Guid{});
    REQUIRE(FeedNode(tree, parameters, IdOf<ProbeConsideration>(tree, bound)));
    UtilityRun run(tree);
    REQUIRE(run.status == Status::Running);
    CHECK(run.ActiveIs("Root.Y"));
    CHECK(CallsAre(tree.log, "Y.Score", Scores));
    CHECK(logs.Count(LogLevel::Warning, NoSourceWarning) == 1);

    // 바로 고른 상태에는 점수를 매기지 않는다.
    tree.log.Clear();
    run.context.RequestTransition(StateNamed(*run.data.Template(), "X"));
    CHECK(run.context.Tick(Step) == Status::Running);
    CHECK(run.ActiveIs("Root.X"));
    CHECK(tree.log.CountCalls(TestCall::Score) == 0);
    CHECK(run.Reselects("Root.X"));
    CHECK(tree.log.Find("Bound", TestCall::Score).value == 100);
    CHECK(tree.log.Count("After", TestCall::Score) == 1);
    CHECK(logs.Count(LogLevel::Warning, NoSourceWarning) == 1);
}

// 평가 범위 instance는 평가마다 기본값이고, 자식 여럿이 같은 버퍼를 차례로 쓴다.
TEST(StateTreeUtility_ScoreScopeInstances) {
    UtilityTree tree(Behavior::TrySelectChildrenWithHighestUtility);
    REQUIRE(tree.ready);
    const Term terms[] = {{0.5f}, {0.75f}};
    REQUIRE(!tree.Expressed(tree.root, "A", terms).IsNull());
    REQUIRE(!tree.Scored(tree.root, "B", 0.25f).IsNull());
    int32 next = 7;
    const auto fill = [&](ObjectHandle state) noexcept {
        for (const ObjectHandle node : tree.Get<StateTreeState>(state)->considerations.View()) {
            tree.Get<ProbeConsideration>(node)->instance.value = next++;
            REQUIRE(MakeAllocating(tree.Get<ProbeConsideration>(node)));
            tree.Get<ProbeConsideration>(node)->allocating.value =
                tree.Get<ProbeConsideration>(node)->instance.value;
        }
    };
    for (const ObjectHandle child : tree.Get<StateTreeState>(tree.root)->children.View()) {
        fill(child);
    }

    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(templ->MaxEvaluationScopeSize() >= templ->States()[1].considerationScopeSize);
    CHECK(templ->States()[1].considerationScopeSize > templ->States()[2].considerationScopeSize);
    state_tree_test::TreeLiveAllocator allocator(tree.scene.env.allocator);
    {
        UtilityRun run(templ, allocator, StateTreeDefaultRandomSeed);
        REQUIRE(run.status == Status::Running);
        for (uint32 round = 0; round < 2; ++round) {
            CHECK(run.ActiveIs("Root.A"));
            CHECK(CallsAre(tree.log, "A.Score A.Score B.Score", Scores));
            CHECK(tree.log.Find("A", TestCall::Score, 0).value == 7);
            CHECK(tree.log.Find("A", TestCall::Score, 1).value == 8);
            CHECK(tree.log.Find("B", TestCall::Score).value == 9);
            tree.log.Clear();
            CHECK(run.Reselects("Root.A"));
        }
    }

    CHECK(allocator.live == 0);
}

// instance나 후보 목록을 만들지 못하면 tree가 Failed로 끝난다(SRD26).
TEST(StateTreeUtility_ScoreAllocationFailure) {
    for (const bool instance : {true, false}) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        UtilityTree tree(Behavior::TrySelectChildrenInOrder);
        REQUIRE(tree.ready);
        REQUIRE(!tree.Scored(tree.root, "Start", 1.0f).IsNull());
        const ObjectHandle group = tree.Child(tree.root, "G");
        REQUIRE(tree.Choose(group, Behavior::TrySelectChildrenWithHighestUtility));
        const ObjectHandle a = tree.Scored(group, "A", 1.0f);
        REQUIRE(!a.IsNull());
        if (instance) {
            const ObjectHandle node = tree.Get<StateTreeState>(a)->considerations[0];
            REQUIRE(MakeAllocating(tree.Get<ProbeConsideration>(node)));
        }

        const SharedPtr<const StateTreeTemplate> templ = tree.Build();
        REQUIRE(templ.Get() != nullptr);
        state_tree_test::TreeLiveAllocator allocator(tree.scene.env.allocator);
        {
            UtilityRun run(templ, allocator, StateTreeDefaultRandomSeed);
            REQUIRE(run.ActiveIs("Root.Start"));
            tree.log.Clear();
            run.context.RequestTransition(StateNamed(*templ, "G"));
            allocator.FailFrom(1);
            CHECK(run.context.Tick(Step) == Status::Failed);
            allocator.FailFrom(0);
            CHECK(tree.log.CountCalls(TestCall::Score) == (instance ? 0u : 1u));
            CHECK(logs.Count(LogLevel::Error, InstanceError) == (instance ? 1u : 0u));
            CHECK(logs.Count(LogLevel::Error, CandidateError) == (instance ? 0u : 1u));
        }

        CHECK(allocator.live == 0);
    }
}

// 점수를 매기는 콜백에서는 전환을 요청할 수 없다. 약한 문맥은 점수를 매길 때 이미 활성인 상태의
// 것만 유효하다(10.3절) — 그 뒤에 골라 들어가도 앞의 것은 무효다.
TEST(StateTreeUtility_ScoreCallbackRules) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    UtilityTree tree(Behavior::TrySelectChildrenWithHighestUtility);
    REQUIRE(tree.ready);
    const ObjectHandle a = tree.Scored(tree.root, "A", 1.0f);
    const ObjectHandle b = tree.Scored(tree.root, "B", 0.5f);
    REQUIRE(!a.IsNull() && !b.IsNull());
    REQUIRE(!tree.Goto(a, Trigger::OnTick, tree.root).IsNull());
    StateTreeStateHandle target;
    StateTreeWeakExecutionContext fromA;
    StateTreeWeakExecutionContext fromB;
    CallbackOf callback([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                            TestCall) noexcept {
        (node.NodeName() == StringView("A") ? fromA : fromB) = context.MakeWeakExecutionContext();
        if (target.IsValid()) {
            context.RequestTransition(target);
        }
    });
    for (const ObjectHandle state : {a, b}) {
        const ObjectHandle node = tree.Get<StateTreeState>(state)->considerations[0];
        tree.Get<ProbeConsideration>(node)->callback = &callback;
    }

    UtilityRun run(tree);
    REQUIRE(run.ActiveIs("Root.A"));
    CHECK(!fromA.IsValid() && !fromB.IsValid());
    target = StateNamed(*run.data.Template(), "B");
    CHECK(run.context.Tick(Step) == Status::Running);
    CHECK(run.ActiveIs("Root.A"));
    // A와 B의 점수마다 한 번이다.
    CHECK(logs.Count(LogLevel::Error, RequestInsideError) == 2);
    CHECK(fromA.IsValid() && !fromB.IsValid());
}

TEST(StateTreeUtility_HighestOrder) {
    struct Case {
        float scores[4];
        bool blocked[4];
        // 고를 자식이다(빈 글은 선택 실패).
        StringView expected;
    };

    const Case cases[] = {
        {{0.25f, 1.0f, 0.5f, 0.75f}, {}, "Root.B"},
        // 같은 점수는 앞의 자식이다.
        {{0.25f, 0.5f, 0.5f, 0.5f}, {}, "Root.B"},
        // 실패하면 다음으로 높은 것이다.
        {{0.25f, 1.0f, 0.5f, 0.75f}, {false, true, false, true}, "Root.C"},
        // 실패한 뒤에도 같은 점수는 자식 순서다(SRD75 — 마지막 후보를 옮기면 D다).
        {{0.5f, 0.5f, 0.5f, 0.5f}, {true, false, false, false}, "Root.B"},
        {{0.5f, 0.5f, 0.5f, 0.5f}, {true, true, false, false}, "Root.C"},
        // 0점 후보도 걷는다.
        {{0.0f, 0.0f, 1.0f, 0.0f}, {true, false, true, false}, "Root.B"},
        {{0.5f, 0.5f, 0.5f, 0.5f}, {true, true, true, true}, ""},
    };
    constexpr StringView Names[] = {"A", "B", "C", "D"};
    for (const Case& test : cases) {
        UtilityTree tree(Behavior::TrySelectChildrenWithHighestUtility);
        REQUIRE(tree.ready);
        for (uint32 index = 0; index < 4; ++index) {
            const ObjectHandle state = tree.Scored(tree.root, Names[index], test.scores[index]);
            REQUIRE(!state.IsNull());
            REQUIRE(!test.blocked[index] || tree.Block(state));
        }

        UtilityRun run(tree);
        CHECK(run.ActiveIs(test.expected));
        CHECK(run.status == (test.expected.IsEmpty() ? Status::Failed : Status::Running));
        // 후보가 실패해도 점수는 자식마다 한 번만 매긴다.
        CHECK(CallsAre(tree.log, "A.Score B.Score C.Score D.Score", Scores));
    }
}

// 꺼진 자식은 점수가 높아도 걷기에서 떨어진다. 자식이 없으면 그 상태를 고른다.
TEST(StateTreeUtility_HighestDisabledAndLeaf) {
    UtilityTree tree(Behavior::TrySelectChildrenWithHighestUtility);
    REQUIRE(tree.ready);
    const ObjectHandle off = tree.Scored(tree.root, "Off", 1.0f);
    REQUIRE(!off.IsNull() && !tree.Scored(tree.root, "On", 0.5f).IsNull());
    tree.Get<StateTreeState>(off)->enabled = false;
    UtilityRun run(tree);
    CHECK(run.ActiveIs("Root.On"));

    for (const Behavior behavior :
         {Behavior::TrySelectChildrenAtRandom, Behavior::TrySelectChildrenWithHighestUtility,
          Behavior::TrySelectChildrenAtRandomWeightedByUtility}) {
        UtilityTree leaf(behavior);
        REQUIRE(leaf.ready);
        UtilityRun leafRun(leaf);
        CHECK(leafRun.status == Status::Running);
        CHECK(leafRun.ActiveIs("Root"));
    }
}

// 안쪽 선택이 후보를 이어 쌓고 되돌린다: 안쪽이 모두 실패하면 바깥의 남은 후보로 이어 간다.
TEST(StateTreeUtility_HighestNested) {
    for (const bool blocked : {false, true}) {
        UtilityTree tree(Behavior::TrySelectChildrenWithHighestUtility);
        REQUIRE(tree.ready);
        REQUIRE(!tree.Scored(tree.root, "A", 0.25f).IsNull());
        const ObjectHandle group = tree.Scored(tree.root, "G", 1.0f);
        REQUIRE(!tree.Scored(tree.root, "B", 0.5f).IsNull());
        REQUIRE(tree.Choose(group, Behavior::TrySelectChildrenWithHighestUtility));
        for (const StringView name : {StringView("G1"), StringView("G2"), StringView("G3")}) {
            const ObjectHandle child =
                tree.Scored(group, name, name == StringView("G2") ? 1.0f : 0.5f);
            REQUIRE(!child.IsNull());
            REQUIRE(!blocked || tree.Block(child));
        }

        UtilityRun run(tree);
        CHECK(run.ActiveIs(blocked ? "Root.B" : "Root.G.G2"));
        CHECK(CallsAre(tree.log, "A.Score G.Score B.Score G1.Score G2.Score G3.Score", Scores));
    }
}

// 방식이 다른 선택이 겹쳐도 후보 배열과 난수 순서를 지킨다: 안쪽이 모두 실패하면 바깥이 남은
// 후보로 이어 간다.
TEST(StateTreeUtility_MixedNested) {
    constexpr uint64 SeedCount = 32;
    constexpr Behavior Random = Behavior::TrySelectChildrenAtRandom;
    constexpr Behavior Weighted = Behavior::TrySelectChildrenAtRandomWeightedByUtility;
    constexpr Behavior Highest = Behavior::TrySelectChildrenWithHighestUtility;
    struct Case {
        Behavior outer;
        Behavior inner;
    };

    for (const Case& test : {Case{Random, Weighted}, Case{Weighted, Random}, Case{Random, Highest},
                             Case{Highest, Weighted}}) {
        UtilityTree tree(test.outer);
        REQUIRE(tree.ready);
        const ObjectHandle group = tree.Scored(tree.root, "G", 1.0f);
        REQUIRE(!group.IsNull() && tree.Choose(group, test.inner));
        for (const StringView name : {StringView("G1"), StringView("G2"), StringView("G3")}) {
            const ObjectHandle child = tree.Scored(group, name, 0.5f);
            REQUIRE(!child.IsNull() && tree.Block(child));
        }

        REQUIRE(!tree.Scored(tree.root, "B", 0.5f).IsNull());
        const SharedPtr<const StateTreeTemplate> templ = tree.Build();
        REQUIRE(templ.Get() != nullptr);
        uint32 entered = 0;
        for (uint64 seed = 1; seed <= SeedCount; ++seed) {
            tree.log.Clear();
            UtilityRun run(templ, tree.scene.env.allocator, seed);
            CHECK(run.ActiveIs("Root.B"));
            // 안쪽에 들어간 시도는 막힌 셋을 한 번씩만 걷는다.
            const uint32 walked = tree.log.CountCalls(TestCall::TestCondition);
            CHECK(walked == 0 || walked == 3);
            entered += walked != 0 ? 1u : 0u;
        }

        CHECK(entered != 0);
        CHECK(test.outer == Highest ? entered == SeedCount : entered < SeedCount);
    }
}

// 부모의 필요 event 후보마다 점수를 다시 매긴다(10.4절).
TEST(StateTreeUtility_EventCandidates) {
    EventScene tree;
    REQUIRE(tree.Ready());
    const ObjectHandle root = tree.Root("Root");
    const ObjectHandle start = tree.Child(root, "Start");
    const ObjectHandle group = tree.Child(root, "G");
    REQUIRE(!tree.Task(root, "RT").IsNull() && !group.IsNull());
    REQUIRE(RequireEvent(tree, group, EventDesc(tree.mode, GeneratedType<TestContextValue>::Id())));
    tree.Get<StateTreeState>(group)->selectionBehavior =
        Behavior::TrySelectChildrenWithHighestUtility;
    // A의 점수는 event의 value(백분율)다. A는 value가 80일 때만 들어갈 수 있다.
    const ObjectHandle a = tree.Child(group, "A");
    const ObjectHandle score = tree.Consideration(a, "A", 1.0f);
    REQUIRE(FeedProbe<ProbeConsideration>(tree, StateId(tree, group), score));
    tree.Get<ProbeConsideration>(score)->scoreFromValue = true;
    const ObjectHandle enter = tree.EnterCondition(a, "Enter", true);
    REQUIRE(FeedProbe<ProbeCondition>(tree, StateId(tree, group), enter));
    tree.Get<ProbeCondition>(enter)->compareValue = true;
    tree.Get<ProbeCondition>(enter)->expectedValue = 80;
    REQUIRE(!tree.Goto(start, Trigger::OnTick, group).IsNull());
    CHECK(TicksTo(tree, "Root.G.A", [&](StateTreeExecutionContext& context) noexcept {
        return Send(tree, context, tree.mode, 20) && Send(tree, context, tree.mode, 80);
    }));
    CHECK(ValuesAre(tree.log, "A", TestCall::Score, 20, 80));
}

// 익숙해진 tree는 다시 고를 때 할당하지 않는다. 실패한 선택이 쓴 난수는 되돌리지 않는다(10.4절).
TEST(StateTreeUtility_ReselectWithoutAllocation) {
    UtilityTree tree(Behavior::TrySelectChildrenInOrder);
    REQUIRE(tree.ready);
    const ObjectHandle start = tree.Child(tree.root, "Start");
    const ObjectHandle group = tree.Child(tree.root, "G");
    REQUIRE(!tree.Task(start, "ST").IsNull() && !group.IsNull());
    REQUIRE(tree.Choose(group, Behavior::TrySelectChildrenAtRandomWeightedByUtility));
    for (const StringView name : {StringView("A"), StringView("B"), StringView("C")}) {
        const ObjectHandle child = tree.Scored(group, name, 0.5f);
        REQUIRE(!child.IsNull() && tree.Block(child));
    }

    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(tree.scene.env.allocator);
    {
        UtilityRun run(templ, allocator, 7);
        REQUIRE(run.ActiveIs("Root.Start"));
        RandomStream random(7);
        for (uint32 round = 0; round < 4; ++round) {
            allocator.FailFrom(0);
            run.context.RequestTransition(StateNamed(*templ, "G"));
            CHECK(run.context.Tick(Step) == Status::Running);
            CHECK(run.ActiveIs("Root.Start"));
            CHECK(round == 0 || allocator.attempts == 0);
            for (uint32 draw = 0; draw < 3; ++draw) {
                static_cast<void>(random.NextDouble01());
            }

            CHECK(run.data.ExecutionState().random.GetState() == random.GetState());
        }
    }

    CHECK(allocator.live == 0);
}

// 남은 후보에서 고르게 뽑는다. 뽑는 순서를 같은 난수로 따라가 견준다.
TEST(StateTreeUtility_RandomSequence) {
    constexpr uint32 ChildCount = 4;
    constexpr StringView Names[ChildCount] = {"A", "B", "C", "D"};
    constexpr StringView Paths[ChildCount] = {"Root.A", "Root.B", "Root.C", "Root.D"};
    constexpr uint64 SeedCount = 48;
    for (const uint32 blockedCount : {0u, 2u, ChildCount}) {
        UtilityTree tree(Behavior::TrySelectChildrenAtRandom);
        REQUIRE(tree.ready);
        for (uint32 index = 0; index < ChildCount; ++index) {
            const ObjectHandle state = tree.Child(tree.root, Names[index]);
            REQUIRE(!tree.Task(state, "T").IsNull());
            REQUIRE(index >= blockedCount || tree.Block(state));
        }

        const SharedPtr<const StateTreeTemplate> templ = tree.Build();
        REQUIRE(templ.Get() != nullptr);
        uint32 picked[ChildCount] = {};
        for (uint64 seed = 1; seed <= SeedCount; ++seed) {
            uint32 left[ChildCount] = {0, 1, 2, 3};
            uint32 count = ChildCount;
            uint32 chosen = ChildCount;
            RandomStream random(seed);
            while (count != 0 && chosen == ChildCount) {
                const uint32 at = random.NextUInt32Below(count);
                chosen = left[at] >= blockedCount ? left[at] : ChildCount;
                --count;
                for (uint32 index = at; index < count; ++index) {
                    left[index] = left[index + 1];
                }
            }

            tree.log.Clear();
            UtilityRun run(templ, tree.scene.env.allocator, seed);
            if (chosen == ChildCount) {
                CHECK(run.status == Status::Failed);
                continue;
            }

            ++picked[chosen];
            CHECK(run.ActiveIs(Paths[chosen]));
            CHECK(run.data.ExecutionState().random.GetState() == random.GetState());
        }

        for (uint32 index = 0; index < ChildCount; ++index) {
            CHECK((picked[index] != 0) == (index >= blockedCount));
        }
    }
}

// 점수에 비례해 뽑는다. 0점은 후보가 아니고, 실패한 후보는 합에서도 빠진다.
TEST(StateTreeUtility_WeightedSequence) {
    constexpr uint32 ChildCount = 4;
    constexpr StringView Names[ChildCount] = {"A", "B", "C", "D"};
    constexpr StringView Paths[ChildCount] = {"Root.A", "Root.B", "Root.C", "Root.D"};
    // A 0.25, B 0, C 0.5 × 4, D 0.5다.
    constexpr float Raw[ChildCount] = {0.25f, 0.0f, 0.5f, 0.5f};
    constexpr float Weights[ChildCount] = {1.0f, 1.0f, 4.0f, 1.0f};
    constexpr uint64 SeedCount = 96;
    // seed 1–96에서 뽑힌 횟수다(난수 stream이나 뽑는 식이 바뀌면 달라진다).
    constexpr uint32 Counts[ChildCount] = {11, 0, 74, 11};
    constexpr uint32 BlockedCounts[ChildCount] = {40, 0, 0, 56};
    for (const bool blockHighest : {false, true}) {
        UtilityTree tree(Behavior::TrySelectChildrenAtRandomWeightedByUtility);
        REQUIRE(tree.ready);
        for (uint32 index = 0; index < ChildCount; ++index) {
            const ObjectHandle state =
                tree.Scored(tree.root, Names[index], Raw[index], Weights[index]);
            REQUIRE(!state.IsNull());
            REQUIRE(!blockHighest || index != 2 || tree.Block(state));
        }

        const SharedPtr<const StateTreeTemplate> templ = tree.Build();
        REQUIRE(templ.Get() != nullptr);
        uint32 picked[ChildCount] = {};
        for (uint64 seed = 1; seed <= SeedCount; ++seed) {
            bool left[ChildCount] = {true, false, true, true};
            uint32 chosen = ChildCount;
            RandomStream random(seed);
            while (chosen == ChildCount) {
                double total = 0.0;
                for (uint32 index = 0; index < ChildCount; ++index) {
                    total += left[index] ? static_cast<double>(Raw[index] * Weights[index]) : 0.0;
                }

                const double drawn = random.NextDouble01() * total;
                double reached = 0.0;
                uint32 at = 0;
                for (; at < ChildCount; ++at) {
                    reached += left[at] ? static_cast<double>(Raw[at] * Weights[at]) : 0.0;
                    if (left[at] && drawn < reached) {
                        break;
                    }
                }

                REQUIRE(at < ChildCount);
                left[at] = false;
                chosen = blockHighest && at == 2 ? ChildCount : at;
            }

            ++picked[chosen];
            tree.log.Clear();
            UtilityRun run(templ, tree.scene.env.allocator, seed);
            CHECK(run.ActiveIs(Paths[chosen]));
            CHECK(run.data.ExecutionState().random.GetState() == random.GetState());
        }

        const uint32* const expected = blockHighest ? BlockedCounts : Counts;
        for (uint32 index = 0; index < ChildCount; ++index) {
            CHECK(picked[index] == expected[index]);
        }
    }

    // 모두 0점이면 고를 것이 없다.
    UtilityTree zero(Behavior::TrySelectChildrenAtRandomWeightedByUtility);
    REQUIRE(zero.ready);
    REQUIRE(!zero.Scored(zero.root, "A", 0.0f).IsNull());
    REQUIRE(!zero.Scored(zero.root, "B", 1.0f, 0.0f).IsNull());
    UtilityRun run(zero);
    CHECK(run.status == Status::Failed);
}

} // namespace state_tree_utility_tests_file

} // namespace rocks::test
