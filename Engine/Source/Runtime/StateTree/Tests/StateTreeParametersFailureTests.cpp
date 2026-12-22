#include "StateTreeParameterTestSupport.h"

// 매개변수 실행의 할당 실패 시험이다(Docs/Design/StateTree 8.5·8.6·8.8절, SR2c2): 전역 사본과 임시
// 자리 만들기, 선택 때 복사, Tick 복사.
namespace rocks::test {

namespace state_tree_parameters_failure_tests_file {

namespace {

using namespace state_tree_parameter_test;
using state_tree_fixture::TestCall;
using Status = StateTreeRunStatus;

constexpr const char* NotMadeTemplate =
    "State Tree ({Asset}) state ({State}) parameters can't be made: {Code}";
constexpr const char* NotStartedTemplate = "State Tree ({Asset}) can't be started: {Code}";
constexpr const char* CopyFailedTemplate = "State Tree ({Asset}) copy {Index} failed: {Code}";

constexpr int32 GlobalValue = 5;
constexpr int32 StateDefault = 2;

// 문자열 멤버 묶음이다. 기본 글은 짧은 문자열 버퍼를 넘고, 바꾼 글은 기본 글 용량도 넘어 복사가
// 반드시 할당한다.
constexpr StringView TextName = "Text";
constexpr StringView GlobalText =
    "global parameter text that is longer than any inline string buffer in the engine";
constexpr StringView ChangedText =
    "changed global parameter text that is much longer than the first text, so that the copy into "
    "the active slot can not reuse the capacity that the first copy has left there and has to ask "
    "the allocator for a larger block; the padding goes on for a while to stay clear of growth "
    "rounding rules";

bool MakeTextBag(ExecScene& exec, StringView text, PropertyBag& out) noexcept {
    const BagMember members[] = {{"Text", PropertyBagPropertyType::String}};
    return MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, members, out) &&
           out.SetString(TextName, text).IsOk();
}

// Root 아래 A(전역 글을 받는 매개변수, enter condition AC, task AT)와 매개변수 없는 B(task BT)다.
struct TextTree {
    TextTree() noexcept : exec(1) {
        StateTree* tree = exec.Get<StateTree>(exec.tree);
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle first = exec.Child(root, "A");
        const ObjectHandle second = exec.Child(root, "B");
        StateTreeState* state = exec.Get<StateTreeState>(first);
        if (tree == nullptr || state == nullptr ||
            !MakeTextBag(exec, GlobalText, tree->parameters) ||
            !MakeTextBag(exec, StringView(), state->parameters)) {
            return;
        }

        tree->parametersId = exec.scene.NextId();
        state->parametersId = exec.scene.NextId();
        state->copyParameterBindingsOnTick = true;
        ready = exec.scene.registered && !exec.EnterCondition(first, "AC", true).IsNull() &&
                !exec.Task(first, "AT").IsNull() && !exec.Task(second, "BT").IsNull() &&
                FeedParameters(exec, tree->parametersId, state->parametersId);
    }

    ExecScene exec;
    bool ready = false;
};

} // namespace

// 할당이 실패하는 자리마다: 전역 사본 실패는 시작 실패, 임시 자리 실패는 Error와 Failed이고 누수가
// 없다.
TEST(StateTreeParameters_FailureSlots) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const Guid globals = AddGlobals(exec, GlobalValue);
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle child = exec.Child(root, "A");
    const Guid rootParameters = AddParameters(exec, root, StateDefault);
    const Guid childParameters = AddParameters(exec, child, StateDefault);
    REQUIRE(globals != Guid{} && rootParameters != Guid{} && childParameters != Guid{});
    REQUIRE(!exec.Task(child, "AT").IsNull());
    REQUIRE(FeedParameters(exec, globals, rootParameters));
    REQUIRE(FeedParameters(exec, rootParameters, childParameters));
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator live(exec.scene.env.allocator);
    uint64 needed = 0;
    {
        ExecRun run(templ, live);
        REQUIRE(run.ready);
        live.FailFrom(0);
        REQUIRE(run.context.Start() == Status::Running);
        needed = live.attempts;
        REQUIRE(run.context.Stop() == Status::Stopped);
    }

    REQUIRE(needed > 0 && live.live == 0);
    uint32 notStarted = 0;
    uint32 rootNotMade = 0;
    uint32 childNotMade = 0;
    for (uint64 attempt = 1; attempt <= needed; ++attempt) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        {
            ExecRun run(templ, live);
            REQUIRE(run.ready);
            live.FailFrom(attempt);
            CHECK(run.context.Start() == Status::Failed);
            notStarted += logs.Count(LogLevel::Error, NotStartedTemplate);
            rootNotMade += logs.CountContaining(LogLevel::Error, "state (Root) parameters can't");
            childNotMade += logs.CountContaining(LogLevel::Error, "state (A) parameters can't");
            static_cast<void>(run.context.Stop());
            CHECK(run.data.GlobalParameters().IsEmpty());
            CHECK(run.data.ActiveSlotCount() == 0);
        }

        live.FailFrom(0);
        CHECK(live.live == 0);
    }

    // 전역 사본과 상태 둘의 임시 자리가 각각 실패한다.
    CHECK(notStarted >= 1);
    CHECK(rootNotMade >= 1 && childNotMade >= 1);
}

// 선택 때 복사의 할당 하나만 실패해도 그 후보를 고르지 않는다: enter condition을 부르지 않고 뒤
// 형제로 가며, tree는 Failed로 끝난다(8.6절 4 — 무효 소스로 빠진 복사와 다르다).
TEST(StateTreeParameters_FailureSelectionCopy) {
    TextTree tree;
    REQUIRE(tree.ready);
    const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator live(tree.exec.scene.env.allocator);
    uint64 needed = 0;
    {
        ExecRun run(templ, live);
        REQUIRE(run.ready);
        live.FailFrom(0);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(run.ActiveIs("Root.A"));
        needed = live.attempts;
        REQUIRE(run.context.Stop() == Status::Stopped);
    }

    REQUIRE(needed > 0 && live.live == 0);
    uint32 copyFailed = 0;
    uint32 notMade = 0;
    for (uint64 attempt = 1; attempt <= needed; ++attempt) {
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        {
            ExecRun run(templ, live);
            REQUIRE(run.ready);
            tree.exec.log.Clear();
            live.FailOnce(attempt);
            CHECK(run.context.Start() == Status::Failed);
            const uint32 copies = logs.Count(LogLevel::Error, CopyFailedTemplate);
            const uint32 slots = logs.Count(LogLevel::Error, NotMadeTemplate);
            if (copies + slots != 0) {
                CHECK(copies + slots == 1);
                CHECK(tree.exec.log.Count("AC", TestCall::TestCondition) == 0);
                CHECK(tree.exec.log.Count("AT", TestCall::EnterState) == 0);
                CHECK(tree.exec.log.Count("BT", TestCall::EnterState) == 1);
            }

            copyFailed += copies;
            notMade += slots;
        }

        live.FailFrom(0);
        CHECK(live.live == 0);
    }

    CHECK(copyFailed >= 1);
    CHECK(notMade >= 1);
}

// Tick 복사의 할당 실패도 Error 뒤 tree를 Failed로 멈춘다.
TEST(StateTreeParameters_FailureTickCopy) {
    TextTree tree;
    REQUIRE(tree.ready);
    PropertyBag changed;
    REQUIRE(MakeTextBag(tree.exec, ChangedText, changed));
    const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    state_tree_test::TreeLiveAllocator live(tree.exec.scene.env.allocator);
    {
        ExecRun run(templ, live);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(run.ActiveIs("Root.A"));
        REQUIRE(run.context.SetGlobalParameters(changed));

        // Tick의 첫 할당이 매개변수 글 복사다.
        live.FailOnce(1);
        CHECK(run.context.Tick(0.1f) == Status::Failed);
        CHECK(logs.Count(LogLevel::Error, CopyFailedTemplate) == 1);
        live.FailFrom(0);
    }

    CHECK(live.live == 0);
}

} // namespace state_tree_parameters_failure_tests_file

} // namespace rocks::test
