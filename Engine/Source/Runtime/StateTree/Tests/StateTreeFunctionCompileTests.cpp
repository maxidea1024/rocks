#include "StateTreeCompileMessages.h"
#include "StateTreeFunctionTestSupport.h"

#include <Base/InitializerList.h>

// property function의 컴파일 시험이다(Docs/Design/StateTree 10.7절, SR4b1): 노드 순서와 묶음 범위,
// 주인과 볼 수 있는 소스, 쓸 수 없는 자리, 상한과 순환.
namespace rocks::test {

namespace state_tree_function_compile_tests_file {

namespace {

using namespace state_tree_function_test;
using state_tree_test::TreeLogs;
using Trigger = StateTreeTransitionTrigger;

constexpr Guid EventTag{0x5352346200000000ull, 1};
// 대상 하나가 쓰는 함수 상한이다(SRD78).
constexpr uint32 FunctionLimit = 64;

// Root(task RT·RT2){A(task AT)}다.
struct FunctionTree : DelegateScene {
    FunctionTree() noexcept {
        root = Root("Root");
        first = IdOf<ProbeTask>(*this, Task(root, "RT"));
        second = IdOf<ProbeTask>(*this, Task(root, "RT2"));
        a = Child(root, "A");
        child = IdOf<ProbeTask>(*this, Task(a, "AT"));
        ready = Ready() && first != Guid{} && second != Guid{} && child != Guid{};
    }

    // 빌드가 Error message를 count번만 남기고 code로 실패하는지다.
    bool FailsWith(const char* message, ErrorCode code, uint32 count = 1) noexcept {
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        auto built = scene.Build(tree);
        return !built && built.Error() == code && logs.Count(LogLevel::Error, message) == count &&
               logs.capture.count == count;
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
    ObjectHandle a;
    Guid first;
    Guid second;
    Guid child;
    bool ready = false;
};

// batch가 부르는 함수 이름을 순서대로 이은 글이 expected인지다.
bool FunctionsAre(const StateTreeTemplate& templ, StateTreeIndex16 batch,
                  StringView expected) noexcept {
    if (!batch.IsValid()) {
        return expected.IsEmpty();
    }

    char storage[TraceBytes];
    FixedStringBuilder text{Span<char>(storage)};
    const StateTreeCopyBatch& range = templ.CopyBatches()[batch.value];
    for (uint16 index = range.functionsBegin; index < range.functionsEnd; ++index) {
        if (templ.Node(index).Kind() != StateTreeNodeKind::PropertyFunction) {
            return false;
        }

        text.Append(templ.Node(index).NodeName());
    }

    return text.View() == expected && range.HasFunctions() == !expected.IsEmpty() &&
           (range.functionScopeSize != 0) == range.HasFunctions() &&
           range.functionScopeSize <= templ.MaxFunctionScopeSize();
}

} // namespace

// 함수는 다른 노드 모두의 뒤에 대상 순서로 오고, 쓰이는 함수가 쓰는 함수보다 앞이다. 에셋 배열의
// 순서와 관계없다.
TEST(StateTreeFunctionCompile_NodeOrder) {
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    FunctionTree tree;
    REQUIRE(tree.ready);
    const Guid parameters = AddParameters(tree, tree.a, 1);
    const Guid enter = IdOf<ProbeCondition>(tree, tree.EnterCondition(tree.a, "C", true));
    const Guid p = AddFunction(tree, "p");
    const Guid c = AddFunction(tree, "c");
    const Guid f = AddFunction(tree, "f");
    const Guid h = AddFunction(tree, "h");
    const Guid g = AddFunction(tree, "g");
    const Guid k = AddFunction(tree, "k");
    REQUIRE(UseResult(tree, p, parameters, BagValue()));
    REQUIRE(UseInProbe(tree, c, enter));
    // RT.value ← f(g(k), h)다. binding 순서는 g가 먼저다.
    REQUIRE(UseInProbe(tree, f, tree.first));
    REQUIRE(UseInFunction(tree, g, f, "left"));
    REQUIRE(UseInFunction(tree, h, f, "right"));
    REQUIRE(UseInFunction(tree, k, g, "right"));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(logs.logs.Pump() == 0);
    CHECK(logs.capture.count == 0);

    const StateTreeCompactState& state =
        templ->States()[state_tree_exec_test::StateNamed(*templ, "A").index];
    const StateTreeRuntimeNode& task = state_tree_binding_test::NodeOf(*templ, tree.first);
    const StateTreeRuntimeNode& condition = state_tree_binding_test::NodeOf(*templ, enter);
    CHECK(FunctionsAre(*templ, task.BindingsBatch(), "kghf"));
    CHECK(FunctionsAre(*templ, condition.BindingsBatch(), "c"));
    CHECK(FunctionsAre(*templ, state.parameterBindingsBatch, "p"));
    const Span<const StateTreeCopyBatch> batches = templ->CopyBatches();
    CHECK(batches[task.BindingsBatch().value].functionState ==
          state_tree_exec_test::StateNamed(*templ, "Root"));
    CHECK(batches[condition.BindingsBatch().value].functionState ==
          state_tree_exec_test::StateNamed(*templ, "A"));
    CHECK(batches[state.parameterBindingsBatch.value].functionState ==
          state_tree_exec_test::StateNamed(*templ, "A"));

    // 함수의 입력 묶음은 함수를 다시 부르지 않는다(주인의 범위에 모두 있다).
    const StateTreeRuntimeNode& last = state_tree_binding_test::NodeOf(*templ, f);
    CHECK(FunctionsAre(*templ, last.BindingsBatch(), ""));
    CHECK(last.InstanceDataHandle().source == StateTreeDataSourceType::EvaluationScopeInstanceData);
    CHECK(state_tree_binding_test::NodeOf(*templ, k).NodeIndex() > condition.NodeIndex());
    CHECK(templ->NodeCount() == static_cast<usize>(last.NodeIndex()) + 3);

    // 같은 에셋은 같은 결과를 낸다.
    const SharedPtr<const StateTreeTemplate> again = tree.Build();
    REQUIRE(again.Get() != nullptr);
    CHECK(state_tree_binding_test::NodeOf(*again, f).NodeIndex() == last.NodeIndex());
    CHECK(again->MaxFunctionScopeSize() == templ->MaxFunctionScopeSize());
}

// 함수가 없는 tree에는 함수 범위 요구가 없다.
TEST(StateTreeFunctionCompile_None) {
    FunctionTree tree;
    REQUIRE(tree.ready);
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(templ->MaxFunctionScopeSize() == 0);
}

// 쓰이지 않는 함수는 Warning이고 만들지 않는다. 그 입력만 채우는 함수도 만들지 않는다.
TEST(StateTreeFunctionCompile_Unused) {
    FunctionTree tree;
    REQUIRE(tree.ready);
    const Guid f = AddFunction(tree, "f");
    const Guid g = AddFunction(tree, "g");
    REQUIRE(UseInFunction(tree, g, f, "left"));
    CHECK(tree.Warns(state_tree_test::FunctionUnusedTemplate, 1));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(!templ->FindNode(f).IsValid() && !templ->FindNode(g).IsValid());
}

TEST(StateTreeFunctionCompile_BadList) {
    {
        FunctionTree tree;
        REQUIRE(tree.ready);
        REQUIRE(tree.scene.Add(tree.tree, &StateTree::propertyFunctions, ObjectHandle{}));
        CHECK(tree.FailsWith(state_tree_test::MissingFunctionTemplate, ErrorCode::InvalidArgument));
    }

    {
        FunctionTree tree;
        REQUIRE(tree.ready);
        REQUIRE(AddFunction(tree, "f") != Guid{});
        LastFunction(tree).id = Guid{};
        CHECK(tree.FailsWith(state_tree_test::EmptyIdTemplate, ErrorCode::InvalidArgument));
    }

    {
        FunctionTree tree;
        REQUIRE(tree.ready);
        const Guid f = AddFunction(tree, "f");
        REQUIRE(UseInProbe(tree, f, tree.first) && AddFunction(tree, "g") != Guid{});
        LastFunction(tree).id = f;
        CHECK(tree.FailsWith(state_tree_test::IdTwiceTemplate, ErrorCode::InvalidArgument));
    }

    // 쓰이지 않아 노드가 되지 않은 함수도 다른 종류의 id와 겹치지 않는다. 그 id가 대상인 binding이
    // 조용히 빠지지 않게 한다.
    for (const bool ofParameters : {true, false}) {
        FunctionTree tree;
        REQUIRE(tree.ready);
        const Guid globals = AddGlobals(tree, 3);
        const Guid parameters = AddParameters(tree, tree.a, 1);
        REQUIRE(Link(tree, globals, BagValue(), parameters, BagValue()));
        REQUIRE(AddFunction(tree, "f") != Guid{});
        LastFunction(tree).id = ofParameters ? parameters : tree.first;
        TreeLogs logs(LogLevel::Error);
        LogInstallScope installed(logs.logs);
        auto built = tree.scene.Build(tree.tree);
        CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
        CHECK(logs.Count(LogLevel::Error, state_tree_test::IdTwiceTemplate) == 1);
        CHECK(logs.capture.count == 1);
    }

    FunctionTree tree;
    REQUIRE(tree.ready);
    REQUIRE(UseInProbe(tree, AddFunction(tree, "f"), tree.first));
    tree.scene.Schema(tree.tree)->rejectedNodeType = GeneratedType<StateTreePropertyFunction>::Id();
    CHECK(tree.FailsWith(state_tree_test::NodeNotAllowedTemplate, ErrorCode::InvalidArgument));
}

// 함수 하나는 대상 하나만 쓴다. 같은 대상의 binding 여럿은 나눠 쓴다.
TEST(StateTreeFunctionCompile_OneTarget) {
    {
        FunctionTree tree;
        REQUIRE(tree.ready);
        const Guid f = AddFunction(tree, "f");
        const Guid g = AddFunction(tree, "g");
        REQUIRE(UseInProbe(tree, f, tree.first));
        REQUIRE(UseInFunction(tree, g, f, "left") && UseInFunction(tree, g, f, "right"));
        const SharedPtr<const StateTreeTemplate> templ = tree.Build();
        REQUIRE(templ.Get() != nullptr);
        CHECK(FunctionsAre(
            *templ, state_tree_binding_test::NodeOf(*templ, tree.first).BindingsBatch(), "gf"));
    }

    FunctionTree tree;
    REQUIRE(tree.ready);
    const Guid f = AddFunction(tree, "f");
    REQUIRE(UseInProbe(tree, f, tree.first) && UseInProbe(tree, f, tree.second));
    CHECK(tree.FailsWith(state_tree_test::FunctionTargetsTemplate, ErrorCode::InvalidArgument));
}

// 자기 결과로 되돌아오는 함수마다 Error다.
TEST(StateTreeFunctionCompile_Loop) {
    {
        FunctionTree tree;
        REQUIRE(tree.ready);
        const Guid f = AddFunction(tree, "f");
        REQUIRE(UseInFunction(tree, f, f, "left"));
        CHECK(tree.FailsWith(state_tree_test::FunctionLoopTemplate, ErrorCode::InvalidArgument));
    }

    FunctionTree tree;
    REQUIRE(tree.ready);
    const Guid f = AddFunction(tree, "f");
    const Guid g = AddFunction(tree, "g");
    // 순환에 들어가기만 하는 함수는 알리지 않는다.
    const Guid h = AddFunction(tree, "h");
    REQUIRE(UseInFunction(tree, f, g, "left") && UseInFunction(tree, g, f, "left"));
    REQUIRE(UseInFunction(tree, h, f, "right"));
    CHECK(tree.FailsWith(state_tree_test::FunctionLoopTemplate, ErrorCode::InvalidArgument, 2));
}

TEST(StateTreeFunctionCompile_Limit) {
    for (const uint32 count : {FunctionLimit, FunctionLimit + 1}) {
        FunctionTree tree;
        REQUIRE(tree.ready);
        Guid last = AddFunction(tree, "n");
        const Guid outermost = last;
        REQUIRE(UseInProbe(tree, last, tree.first));
        for (uint32 index = 1; index < count; ++index) {
            const Guid next = AddFunction(tree, "n");
            REQUIRE(UseInFunction(tree, next, last, "left"));
            last = next;
        }

        // 안쪽 끝에서 넘은 뒤 바깥 단계에 남은 형제는 다시 알리지 않는다.
        if (count > FunctionLimit) {
            REQUIRE(UseInFunction(tree, AddFunction(tree, "sibling"), outermost, "right"));
        }

        if (count == FunctionLimit) {
            CHECK(tree.Warns(state_tree_test::FunctionsLimitTemplate, 0));
        } else {
            CHECK(tree.FailsWith(state_tree_test::FunctionsLimitTemplate,
                                 ErrorCode::CapacityExceeded));
        }
    }
}

// 함수의 입력은 뿌리 주인이 보는 것을 본다. 거친 함수의 수와 관계없다.
TEST(StateTreeFunctionCompile_InputSources) {
    enum class Source : uint8 {
        GlobalParameters,
        EarlierTask,
        LaterTask,
        SameTask
    };
    struct Case {
        Source source;
        bool visible;
    };

    for (const Case& test : {Case{Source::GlobalParameters, true}, Case{Source::EarlierTask, true},
                             Case{Source::LaterTask, false}, Case{Source::SameTask, false}}) {
        for (const bool nested : {false, true}) {
            FunctionTree tree;
            REQUIRE(tree.ready);
            const Guid globals = AddGlobals(tree, 5);
            const Guid target = test.source == Source::LaterTask ? tree.first : tree.second;
            const Guid outer = AddFunction(tree, "f");
            REQUIRE(UseInProbe(tree, outer, target));
            const Guid inner = nested ? AddFunction(tree, "g") : outer;
            REQUIRE(!nested || UseInFunction(tree, inner, outer, "left"));
            const Guid source = test.source == Source::GlobalParameters ? globals
                                : test.source == Source::EarlierTask    ? tree.first
                                                                        : tree.second;
            REQUIRE(Link(tree, source,
                         test.source == Source::GlobalParameters ? BagValue()
                                                                 : ProbeField(tree, "value"),
                         inner, FunctionField(tree, "right")));
            if (test.visible) {
                CHECK(tree.Warns(state_tree_test::SourceNotUpdatedTemplate, 0));
            } else {
                CHECK(tree.FailsWith(state_tree_test::SourceNotUpdatedTemplate,
                                     ErrorCode::InvalidArgument));
            }
        }
    }
}

// consideration이 쓰는 함수도 자기 상태의 값을 읽으면 Warning이다(SRD76). 상태 매개변수의 함수는
// 그 매개변수 자신을 보지 못한다.
TEST(StateTreeFunctionCompile_OwnState) {
    {
        FunctionTree tree;
        REQUIRE(tree.ready);
        tree.Get<StateTreeState>(tree.root)->selectionBehavior =
            StateTreeStateSelectionBehavior::TrySelectChildrenWithHighestUtility;
        const Guid parameters = AddParameters(tree, tree.a, 1);
        const Guid score = IdOf<ProbeConsideration>(tree, tree.Consideration(tree.a, "N", 1.0f));
        const Guid f = AddFunction(tree, "f");
        REQUIRE(UseInProbe(tree, f, score));
        REQUIRE(Link(tree, parameters, BagValue(), f, FunctionField(tree, "left")));
        CHECK(tree.Warns(state_tree_test::OwnStateSourceTemplate, 1));
    }

    FunctionTree tree;
    REQUIRE(tree.ready);
    const Guid parameters = AddParameters(tree, tree.a, 1);
    const Guid f = AddFunction(tree, "f");
    REQUIRE(UseResult(tree, f, parameters, BagValue()));
    REQUIRE(Link(tree, parameters, BagValue(), f, FunctionField(tree, "left")));
    CHECK(tree.FailsWith(state_tree_test::SourceNotUpdatedTemplate, ErrorCode::InvalidArgument));
}

// 전환 condition의 함수는 그 전환의 event를 본다.
TEST(StateTreeFunctionCompile_TransitionEvent) {
    for (const bool own : {true, false}) {
        FunctionTree tree;
        REQUIRE(tree.ready);
        const StateTreeEventDesc desc = EventDesc(EventTag, GeneratedType<TestContextValue>::Id());
        const ObjectHandle listened = OnEvent(tree, tree.a, tree.a, desc);
        const ObjectHandle other = OnEvent(tree, tree.a, tree.a, desc);
        const Guid condition =
            IdOf<ProbeCondition>(tree, tree.TransitionCondition(own ? listened : other, "C", true));
        const Guid f = AddFunction(tree, "f");
        REQUIRE(UseInProbe(tree, f, condition));
        REQUIRE(FeedEvent(tree, TransitionId(tree, listened), f, FunctionField(tree, "left")));
        if (own) {
            CHECK(tree.Warns(state_tree_test::SourceNotUpdatedTemplate, 0));
        } else {
            CHECK(tree.FailsWith(state_tree_test::SourceNotUpdatedTemplate,
                                 ErrorCode::InvalidArgument));
        }
    }
}

// 함수의 결과는 복사할 입력에만 묶는다: 출력 멤버·property ref·delegate listener는 안 된다. 함수의
// 출력 binding도 받지 않는다.
TEST(StateTreeFunctionCompile_Targets) {
    {
        FunctionTree tree;
        REQUIRE(tree.ready);
        REQUIRE(UseResult(tree, AddFunction(tree, "f"), tree.first, ProbeField(tree, "result")));
        CHECK(
            tree.FailsWith(state_tree_test::FunctionInputOnlyTemplate, ErrorCode::InvalidArgument));
    }

    {
        FunctionTree tree;
        REQUIRE(tree.ready);
        const PropertyRefData references;
        const Guid task = AddRefTask(tree, tree.root, "Ref", references);
        REQUIRE(UseResult(tree, AddFunction(tree, "f"), task,
                          FieldSegment<PropertyRefData>(tree, "count")));
        CHECK(
            tree.FailsWith(state_tree_test::FunctionInputOnlyTemplate, ErrorCode::InvalidArgument));
    }

    {
        FunctionTree tree;
        REQUIRE(tree.ready);
        const Guid task = tree.Add(tree.root, "Listener");
        REQUIRE(UseResult(tree, AddFunction(tree, "f"), task, tree.Field("listener")));
        CHECK(tree.FailsWith(state_tree_test::DelegateSourceTemplate, ErrorCode::TypeMismatch));
    }

    {
        FunctionTree tree;
        REQUIRE(tree.ready);
        const StateTreeBindingSegment from[] = {FunctionField(tree, "result")};
        REQUIRE(
            tree.HearPath(tree.OnDelegate(tree.a, tree.a), AddFunction(tree, "f"), Segments(from)));
        CHECK(tree.FailsWith(state_tree_test::DelegateSourceTemplate, ErrorCode::TypeMismatch));
    }

    {
        FunctionTree tree;
        REQUIRE(tree.ready);
        const Guid task = tree.Add(tree.root, "Listener");
        REQUIRE(tree.ListenCompletion(AddFunction(tree, "f"),
                                      StateTreeTaskCompletionCondition::Succeeds, task));
        CHECK(tree.FailsWith(state_tree_test::DelegateCompletionTemplate,
                             ErrorCode::InvalidArgument));
    }

    {
        FunctionTree tree;
        REQUIRE(tree.ready);
        const Guid f = AddFunction(tree, "f");
        REQUIRE(UseInProbe(tree, f, tree.second));
        REQUIRE(
            Link(tree, tree.first, ProbeField(tree, "value"), f, FunctionField(tree, "result")));
        CHECK(tree.FailsWith(state_tree_test::OutputOnEvaluationTemplate, ErrorCode::Unsupported));
    }
}

} // namespace state_tree_function_compile_tests_file

} // namespace rocks::test
