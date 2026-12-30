#include "StateTreeFunctionTestSupport.h"
#include "StateTreeLinkedParameterTestSupport.h"

#include <Base/InitializerList.h>

// 연결 상태의 매개변수 실행 시험이다(Docs/Design/StateTree 10.9절, SR4c2a): Subtree 안의 노드가
// 읽는 값, 고르는 동안의 값, 들어가기·Tick·나가기 복사, 연결 없이 들어간 Subtree, frame을 거친
// 전달.
namespace rocks::test {

namespace state_tree_linked_parameter_tests_file {

namespace {

using namespace state_tree_linked_test;
using state_tree_fixture::ProbeConsideration;
using state_tree_parameter_test::AddGlobals;
using state_tree_parameter_test::MakeValueBag;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

// 서로 달라야 어디서 온 값인지 가린다.
constexpr int32 GlobalValue = 5;
constexpr int32 ChangedValue = 8;
constexpr int32 SubValue = 2;
constexpr int32 OwnValue = 10;
constexpr int32 WrittenValue = 42;
// 점수가 되는 값(백분율)과 Y의 고정 점수다. 높은 값이면 X가, 낮은 값이면 Y가 이긴다.
constexpr int32 HighPercent = 90;
constexpr int32 LowPercent = 10;
constexpr float FixedScore = 0.5f;

constexpr const char* CopyFailedTemplate = "State Tree ({Asset}) copy {Index} failed: {Code}";

bool ChangeGlobals(ExecScene& exec, ExecRun& run, int32 value) noexcept {
    PropertyBag changed;
    return MakeValueBag(exec, value, changed) && run.context.SetGlobalParameters(changed).IsOk();
}

// LinkedTree에 전역 Value와 Sub의 Value를 두고, Sub의 Value를 X의 enter condition XC와 XT가 읽는다.
struct ParameterTree : LinkedTree {
    ParameterTree() noexcept {
        globals = AddGlobals(*this, GlobalValue);
        inner = AddParameters(*this, sub, SubValue);
        condition = EnterCondition(x, "XC", true);
        ready = ready && globals != Guid{} && inner != Guid{} && !condition.IsNull() &&
                FeedNode(*this, inner, IdOf<ProbeCondition>(*this, condition)) &&
                FeedNode(*this, inner, IdOf<ProbeTask>(*this, xt));
    }

    int32 Value(StringView node, TestCall call, uint32 index = 0) const noexcept {
        return log.Find(node, call, index).value;
    }

    ObjectHandle condition;
    Guid globals;
    Guid inner;
};

// 짧은 문자열 버퍼를 넘어 복사가 반드시 할당하는 글이다.
constexpr StringView LongText =
    "linked state parameter text that is longer than any inline string buffer in the engine";

// 글 멤버 하나짜리 묶음이다. 멤버 경로는 int32 묶음과 같다(BagValue).
bool MakeTextBag(ExecScene& exec, StringView text, PropertyBag& out) noexcept {
    const BagMember members[] = {{"Value", PropertyBagPropertyType::String}};
    return MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, members, out) &&
           out.SetString(state_tree_parameter_test::ValueName, text).IsOk();
}

} // namespace

// Subtree 안의 노드는 부른 상태의 값을 읽는다: 기본값, override, binding(override도 덮는다).
TEST(StateTreeLinkedParameter_Sources) {
    enum class Case : uint8 {
        Default,
        Override,
        Binding
    };

    for (const Case item : {Case::Default, Case::Override, Case::Binding}) {
        ParameterTree tree;
        REQUIRE(tree.ready);
        if (item != Case::Default) {
            const Guid own = AddParameters(tree, tree.call, OwnValue);
            REQUIRE(own != Guid{} && Override(tree, tree.call, ValueId));
            REQUIRE(item != Case::Binding || FeedParameters(tree, tree.globals, own));
        }

        const int32 expected = item == Case::Default    ? SubValue
                               : item == Case::Override ? OwnValue
                                                        : GlobalValue;
        DelegateRun run(tree);
        REQUIRE(run.started && run.ActiveIs("Root.Call.Sub.X"));
        CHECK(tree.Value("XC", TestCall::TestCondition) == expected);
        CHECK(tree.Value("XT", TestCall::EnterState) == expected);
        CHECK(ActiveValue(run, "Call") == expected && ActiveValue(run, "Sub") == expected);
        CHECK(run.Stops());
    }
}

// 같은 Subtree를 부르는 두 상태는 저마다의 값을 준다. 새 상태를 고르는 동안의 condition도 새 값을
// 읽는다.
TEST(StateTreeLinkedParameter_TwoCallers) {
    ParameterTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle other = tree.Linked(tree.root, "Other", tree.sub);
    REQUIRE(AddParameters(tree, tree.call, OwnValue) != Guid{});
    REQUIRE(Override(tree, tree.call, ValueId));
    const Guid second = AddParametersId(tree, other);
    REQUIRE(second != Guid{} && FeedParameters(tree, tree.globals, second));
    REQUIRE(!tree.Goto(tree.call, Trigger::OnTick, other).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.Other.Sub.X"));
    CHECK(tree.Value("XC", TestCall::TestCondition) == OwnValue);
    CHECK(tree.Value("XT", TestCall::EnterState) == OwnValue);
    CHECK(tree.Value("XT", TestCall::ExitState) == OwnValue);
    CHECK(tree.Value("XC", TestCall::TestCondition, 1) == GlobalValue);
    CHECK(tree.Value("XT", TestCall::EnterState, 1) == GlobalValue);
    CHECK(run.Stops());
}

// 앞 상태의 task가 들어가며 정한 값을 아래 frame이 본다: 고를 때는 그 task가 없어 기본값이고,
// 들어갈 때 다시 복사한다. 나가기 처음에도 다시 복사한다.
TEST(StateTreeLinkedParameter_CopiesOnEnterAndExit) {
    ParameterTree tree;
    REQUIRE(tree.ready);
    const Guid own = AddParametersId(tree, tree.call);
    const Guid rootTask = IdOf<ProbeTask>(tree, tree.rt);
    const StateTreeBindingSegment from[] = {ProbeField(tree, "value")};
    const StateTreeBindingSegment to[] = {state_tree_parameter_test::BagValue()};
    REQUIRE(own != Guid{} && FeedNode(tree, tree.globals, rootTask));
    REQUIRE(BindPath(tree, rootTask, Segments(from), own, Segments(to)));
    tree.Get<ProbeCondition>(tree.condition)->stateChangeEvents = true;
    DelegateRun run(tree);
    REQUIRE(run.started && run.ActiveIs("Root.Call.Sub.X"));
    CHECK(tree.Value("XC", TestCall::TestCondition) == SubValue);
    CHECK(tree.Value("XC", TestCall::EnterState) == GlobalValue);
    CHECK(tree.Value("XT", TestCall::EnterState) == GlobalValue);
    REQUIRE(ChangeGlobals(tree, run, ChangedValue));
    CHECK(run.Stops());
    CHECK(tree.Value("XT", TestCall::ExitState) == ChangedValue);
    CHECK(tree.Value("XC", TestCall::ExitState) == ChangedValue);
}

// Tick 복사는 copyParameterBindingsOnTick을 따른다. probe task는 Tick마다 받은 값에 1을 더해
// 적는다.
TEST(StateTreeLinkedParameter_CopiesOnTick) {
    for (const bool copies : {false, true}) {
        ParameterTree tree;
        REQUIRE(tree.ready);
        const Guid own = AddParametersId(tree, tree.call);
        REQUIRE(own != Guid{} && FeedParameters(tree, tree.globals, own));
        tree.Get<StateTreeState>(tree.call)->copyParameterBindingsOnTick = copies;
        DelegateRun run(tree);
        REQUIRE(run.started && ChangeGlobals(tree, run, ChangedValue));
        CHECK(run.Ticks("Root.Call.Sub.X"));
        CHECK(tree.Value("XT", TestCall::Tick) == (copies ? ChangedValue : GlobalValue) + 1);
        CHECK(run.Stops());
    }
}

// 연결 상태를 유지한 채 다시 고르면 활성 값을 갱신하고 아래 frame이 새 값을 읽는다.
TEST(StateTreeLinkedParameter_Reselect) {
    ParameterTree tree;
    REQUIRE(tree.ready);
    const Guid own = AddParametersId(tree, tree.call);
    REQUIRE(own != Guid{} && FeedParameters(tree, tree.globals, own));
    REQUIRE(!tree.Goto(tree.call, Trigger::OnTick, tree.call).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started && ChangeGlobals(tree, run, ChangedValue));
    CHECK(run.Ticks("Root.Call.Sub.X"));
    CHECK(tree.Value("XC", TestCall::TestCondition, 1) == ChangedValue);
    CHECK(tree.Value("XT", TestCall::EnterState, 1) == ChangedValue);
    CHECK(run.Stops());
}

// 연결 없이 들어간 Subtree는 자기 기본값을 쓴다. 그 뒤 연결 상태로 들어가면 그 상태의 값이다.
TEST(StateTreeLinkedParameter_WithoutCaller) {
    ParameterTree tree;
    REQUIRE(tree.ready);
    REQUIRE(AddParameters(tree, tree.call, OwnValue) != Guid{});
    REQUIRE(Override(tree, tree.call, ValueId));
    DelegateRun run(tree);
    REQUIRE(run.started);
    const StateTreeTemplate& templ = *run.data.Template();
    run.context.RequestTransition(state_tree_exec_test::StateNamed(templ, "Sub"));
    CHECK(run.Ticks("Sub.X"));
    CHECK(FrameCount(run) == 1 && ActiveValue(run, "Sub") == SubValue);
    CHECK(tree.Value("XC", TestCall::TestCondition, 1) == SubValue);
    CHECK(tree.Value("XT", TestCall::EnterState, 1) == SubValue);
    run.context.RequestTransition(state_tree_exec_test::StateNamed(templ, "Root"));
    CHECK(run.Ticks("Root.Call.Sub.X"));
    CHECK(ActiveValue(run, "Sub") == OwnValue);
    CHECK(tree.Value("XT", TestCall::EnterState, 2) == OwnValue);
    CHECK(run.Stops());
}

// 연결 상태의 값은 자기가 든 Subtree의 매개변수에서 올 수 있다(세 frame).
TEST(StateTreeLinkedParameter_Nested) {
    ParameterTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle deep = tree.Subtree(ObjectHandle{}, "Deep");
    const ObjectHandle deepTask = tree.Task(deep, "DT");
    const ObjectHandle toDeep = tree.Linked(tree.sub, "ToDeep", deep);
    const Guid deepParameters = AddParameters(tree, deep, SubValue);
    const Guid own = AddParametersId(tree, tree.call);
    const Guid nested = AddParametersId(tree, toDeep);
    REQUIRE(!deepTask.IsNull() && deepParameters != Guid{} && own != Guid{} && nested != Guid{});
    REQUIRE(FeedParameters(tree, tree.globals, own));
    REQUIRE(FeedParameters(tree, tree.inner, nested));
    REQUIRE(FeedNode(tree, deepParameters, IdOf<ProbeTask>(tree, deepTask)));
    REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, toDeep).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.Call.Sub.ToDeep.Deep"));
    CHECK(tree.Value("DT", TestCall::EnterState) == GlobalValue);
    CHECK(ActiveValue(run, "Deep") == GlobalValue && ActiveValue(run, "ToDeep") == GlobalValue);
    CHECK(run.Stops());
}

// Subtree 안에서 property ref로 쓴 값은 부른 상태의 묶음에 남는다.
TEST(StateTreeLinkedParameter_ReferenceWrites) {
    ParameterTree tree;
    REQUIRE(tree.ready);
    uint32 writes = 0;
    CallbackOf write([&writes](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                               TestCall call) noexcept {
        PropertyRefData* refs = context.InstanceDataAs<PropertyRefData>(node);
        if (call == TestCall::EnterState && refs != nullptr &&
            refs->count.TryWrite(context, WrittenValue)) {
            ++writes;
        }
    });
    const PropertyRefData values;
    const Guid writer = AddRefTask(tree, tree.sub, "Writer", values, &write);
    const StateTreeBindingSegment from[] = {state_tree_parameter_test::BagValue()};
    const StateTreeBindingSegment to[] = {FieldSegment<PropertyRefData>(tree, "count")};
    REQUIRE(writer != Guid{});
    REQUIRE(BindPath(tree, tree.inner, Segments(from), writer, Segments(to)));
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(writes == 1);
    CHECK(ActiveValue(run, "Call") == WrittenValue && ActiveValue(run, "Sub") == WrittenValue);
    CHECK(tree.Value("XT", TestCall::EnterState) == WrittenValue);
    CHECK(run.Stops());
}

// Subtree 자식의 점수도 부른 상태의 값을 읽는다: 새로 놓이는 frame은 고르는 중인 값, 유지되는
// frame은 활성 값이다.
TEST(StateTreeLinkedParameter_Consideration) {
    ParameterTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle other = tree.Linked(tree.root, "Other", tree.sub);
    tree.Get<StateTreeState>(tree.sub)->selectionBehavior =
        StateTreeStateSelectionBehavior::TrySelectChildrenWithHighestUtility;
    const ObjectHandle score = tree.Consideration(tree.x, "XS", 1.0f);
    REQUIRE(!score.IsNull() && !tree.Consideration(tree.y, "YS", FixedScore).IsNull());
    tree.Get<ProbeConsideration>(score)->scoreFromValue = true;
    REQUIRE(FeedNode(tree, tree.inner, IdOf<ProbeConsideration>(tree, score)));
    REQUIRE(AddParameters(tree, tree.call, HighPercent) != Guid{});
    REQUIRE(AddParameters(tree, other, LowPercent) != Guid{});
    REQUIRE(Override(tree, tree.call, ValueId) && Override(tree, other, ValueId));
    REQUIRE(!tree.Goto(tree.call, Trigger::OnTick, other).IsNull());
    REQUIRE(!tree.Goto(tree.y, Trigger::OnTick, tree.sub).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started && run.ActiveIs("Root.Call.Sub.X"));
    CHECK(run.Ticks("Root.Other.Sub.Y"));
    CHECK(run.Ticks("Root.Other.Sub.Y"));
    CHECK(tree.log.Count("XS", TestCall::Score) == 3);
    CHECK(tree.Value("XS", TestCall::Score) == HighPercent);
    CHECK(tree.Value("XS", TestCall::Score, 1) == LowPercent);
    CHECK(tree.Value("XS", TestCall::Score, 2) == LowPercent);
    CHECK(run.Stops());
}

// Subtree 안 노드의 출력은 부른 상태의 묶음에 쓰인다.
TEST(StateTreeLinkedParameter_OutputWrites) {
    ParameterTree tree;
    REQUIRE(tree.ready);
    const StateTreeBindingSegment from[] = {state_tree_parameter_test::BagValue()};
    const StateTreeBindingSegment to[] = {ProbeField(tree, "result")};
    REQUIRE(
        BindPath(tree, tree.inner, Segments(from), IdOf<ProbeTask>(tree, tree.st), Segments(to)));
    DelegateRun run(tree);
    REQUIRE(run.started);
    constexpr int32 entered = state_tree_fixture::TestOutputOffset;
    CHECK(ActiveValue(run, "Call") == entered && ActiveValue(run, "Sub") == entered);
    CHECK(tree.Value("XT", TestCall::EnterState) == entered);
    CHECK(run.Ticks("Root.Call.Sub.X"));
    CHECK(ActiveValue(run, "Call") == entered + 1);
    CHECK(run.Stops());
}

// 연결 상태의 매개변수는 property function의 결과를 받을 수 있다. 고르는 동안에도 받는다.
TEST(StateTreeLinkedParameter_Function) {
    ParameterTree tree;
    REQUIRE(tree.ready);
    const Guid own = AddParametersId(tree, tree.call);
    const Guid function = state_tree_function_test::AddFunction(tree, "F", OwnValue);
    REQUIRE(own != Guid{});
    REQUIRE(state_tree_function_test::UseResult(tree, function, own,
                                                state_tree_parameter_test::BagValue()));
    DelegateRun run(tree);
    REQUIRE(run.started && run.ActiveIs("Root.Call.Sub.X"));
    constexpr int32 expected = OwnValue * state_tree_fixture::ProbeFunctionScale;
    CHECK(tree.Value("XC", TestCall::TestCondition) == expected);
    CHECK(tree.Value("XT", TestCall::EnterState) == expected);
    CHECK(ActiveValue(run, "Call") == expected);
    CHECK(run.Stops());
}

// 연결 상태로 글을 복사하다 할당이 실패하면 tree는 Failed로 끝난다. 고르는 중의 실패면 그 상태를
// 고르지 않고 다음 형제로 가고(8.6절 4와 같다), 들어가는 중의 실패면 이미 고른 상태에
// 들어간다(7.9절).
TEST(StateTreeLinkedParameter_CopyFailure) {
    LinkedTree tree;
    REQUIRE(tree.ready);
    StateTree* const asset = tree.Get<StateTree>(tree.tree);
    StateTreeState* const sub = tree.Get<StateTreeState>(tree.sub);
    const Guid own = AddParametersId(tree, tree.call);
    REQUIRE(own != Guid{} && MakeTextBag(tree, LongText, asset->parameters));
    REQUIRE(MakeTextBag(tree, StringView(), sub->parameters));
    asset->parametersId = tree.scene.NextId();
    sub->parametersId = tree.scene.NextId();
    REQUIRE(FeedParameters(tree, asset->parametersId, own));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(tree.scene.env.allocator);
    uint64 needed = 0;
    {
        ExecRun run(templ, allocator, &tree.names.dictionary);
        REQUIRE(run.ready);
        allocator.FailFrom(0);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(run.ActiveIs("Root.Call.Sub.X"));
        needed = allocator.attempts;
        REQUIRE(run.context.Stop() == Status::Stopped);
    }

    REQUIRE(needed > 0 && allocator.live == 0);
    uint32 selectionFailed = 0;
    uint32 entryFailed = 0;
    for (uint64 attempt = 1; attempt <= needed; ++attempt) {
        state_tree_test::TreeLogs logs(LogLevel::Error);
        LogInstallScope installed(logs.logs);
        {
            allocator.FailFrom(0);
            ExecRun run(templ, allocator, &tree.names.dictionary);
            REQUIRE(run.ready);
            tree.log.Clear();
            allocator.FailOnce(attempt);
            CHECK(run.context.Start() == Status::Failed);
            const uint32 copies = logs.Count(LogLevel::Error, CopyFailedTemplate);
            if (copies != 0) {
                const uint32 linked = tree.log.Count("ST", TestCall::EnterState);
                CHECK(copies == 1 && linked <= 1);
                CHECK(tree.log.Count("BT", TestCall::EnterState) == 1 - linked);
                selectionFailed += 1 - linked;
                entryFailed += linked;
            }
        }

        CHECK(allocator.live == 0);
    }

    CHECK(selectionFailed >= 1);
    CHECK(entryFailed >= 1);
}

// 어느 할당이 실패해도 남는 자리와 블록이 없다.
TEST(StateTreeLinkedParameter_AllocationFailure) {
    ParameterTree tree;
    REQUIRE(tree.ready);
    const Guid own = AddParametersId(tree, tree.call);
    REQUIRE(own != Guid{} && FeedParameters(tree, tree.globals, own));
    REQUIRE(!tree.Goto(tree.call, Trigger::OnTick, tree.b).IsNull());
    REQUIRE(!tree.Goto(tree.b, Trigger::OnTick, tree.sub).IsNull());
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(tree.scene.env.allocator);
    const auto runAll = [&](uint64 failFrom) noexcept {
        tree.log.Clear();
        // 앞 시도의 실패 설정이 남아 있으면 실행 상태도 만들지 못해 아무것도 보지 않는다.
        allocator.FailFrom(0);
        ExecRun run(templ, allocator, &tree.names.dictionary);
        CHECK(run.ready);
        allocator.FailFrom(failFrom);
        static_cast<void>(run.context.Start());
        static_cast<void>(run.context.Tick(Step));
        static_cast<void>(run.context.Tick(Step));
        const bool reached = run.ActiveIs("Sub.X");
        static_cast<void>(run.context.Stop());
        CHECK(run.data.ActiveSlotCount() == 0 && run.data.GlobalSlotCount() == 0);
        return reached;
    };
    REQUIRE(runAll(0));
    const uint64 needed = allocator.attempts;
    REQUIRE(needed > 0 && allocator.live == 0);
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    for (uint64 attempt = 1; attempt <= needed; ++attempt) {
        CHECK(!runAll(attempt));
        CHECK(allocator.live == 0);
    }
}

} // namespace state_tree_linked_parameter_tests_file

} // namespace rocks::test
