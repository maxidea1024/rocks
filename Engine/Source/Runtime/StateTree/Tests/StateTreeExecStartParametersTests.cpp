#include "StateTreeExecTestSupport.h"

#include <Core/Text/StringBuilder.h>
#include <StateTree/Execution/StateTreeStartParameters.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>

// StateTree 실행 시험이다(Docs/Design/StateTree 5.7절, SR1c): 시작 인자 — 태그로 시작 상태 찾기
// (너비 우선·frame 뿌리·Includes 사전), 못 찾음·사전 없음 실패, 실패 뒤 실행 상태, 들어가기 전환
// 대상(UE StateTree OverrideStartState).
namespace rocks::test {

namespace state_tree_exec_start_parameters_tests_file {

namespace {

using state_tree_exec_test::CallsAre;
using state_tree_exec_test::ExecRun;
using state_tree_exec_test::ExecScene;
using state_tree_exec_test::StateNamed;
using state_tree_fixture::ProbeTask;
using state_tree_fixture::TestCall;
using Match = StateTreeStateTagMatch;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr const char* NotFoundWarning =
    "State Tree ({Asset}) start state could not be found. The overriding state tag is either "
    "invalid or no state corresponds to that tag.";
constexpr const char* NoDictionaryError =
    "State Tree ({Asset}) needs a tag dictionary to match the start state tag ({Code})";
constexpr const char* SelectError =
    "State Tree ({Asset}) failed to select the initial state. Check that the State Tree logic can "
    "always select a state at start.";

// 시험 태그 id다(MatchesExact는 사전 없이 Guid로 비교한다).
constexpr Guid TagOne{0x5447000000000000ull, 1};
constexpr Guid TagTwo{0x5447000000000000ull, 2};
constexpr Guid TagMissing{0x5447000000000000ull, 99};

// Root{X[XT], A{A1[A1T], A2[A2T]}, B[BT]}, P{P1[P1T]}, 전역 GT다. 인자 없이 시작하면 Root.X다.
struct StartTree {
    explicit StartTree(uint64 id) noexcept : exec(id) {
        root = exec.Root("Root");
        x = exec.Child(root, "X");
        a = exec.Child(root, "A");
        a1 = exec.Child(a, "A1");
        a2 = exec.Child(a, "A2");
        b = exec.Child(root, "B");
        p = exec.Root("P");
        p1 = exec.Child(p, "P1");
        xt = exec.Task(x, "XT");
        p1t = exec.Task(p1, "P1T");
        ready = exec.scene.registered && !p1.IsNull() && !xt.IsNull() && !p1t.IsNull() &&
                !exec.Task(ObjectHandle{}, "GT").IsNull() && !exec.Task(a1, "A1T").IsNull() &&
                !exec.Task(a2, "A2T").IsNull() && !exec.Task(b, "BT").IsNull();
    }

    void Tag(ObjectHandle state, const Guid& id) noexcept {
        exec.Get<StateTreeState>(state)->tag.id = id;
    }

    ExecScene exec;
    ObjectHandle root;
    ObjectHandle x;
    ObjectHandle a;
    ObjectHandle a1;
    ObjectHandle a2;
    ObjectHandle b;
    ObjectHandle p;
    ObjectHandle p1;
    ObjectHandle xt;
    ObjectHandle p1t;
    bool ready = false;
};

StateTreeStartParameters StartAt(const Guid& id, Match match = Match::MatchesExact) noexcept {
    StateTreeStartStateOverride startState;
    startState.tag.id = id;
    startState.match = match;
    StateTreeStartParameters parameters;
    parameters.startState = startState;
    return parameters;
}

// tree를 빌드해 parameters로 시작한 결과가 expected이고 활성 경로가 path인지다(멈추고 블록이
// 남지 않음까지).
bool StartsAt(ExecScene& exec, const StateTreeStartParameters& parameters, Status expected,
              StringView path, const tags::TagDictionary* dictionary = nullptr) noexcept {
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    if (templ.Get() == nullptr) {
        return false;
    }

    state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
    bool matched = false;
    {
        ExecRun run(templ, allocator, dictionary);
        if (!run.ready) {
            return false;
        }

        const Status started = run.context.Start(parameters);
        matched = started == expected && run.ActiveIs(path);
        if (!matched) {
            test::RecordFailure("start result or active path differs", __FILE__, __LINE__);
        }

        static_cast<void>(run.context.Stop());
    }

    return matched && allocator.live == 0;
}

// 이름 사전이다(Game·Game.Mode·Game.Mode.Fight).
struct TestDictionary {
    TestDictionary() noexcept : dictionary(allocator) {
        tags::TagDictionaryBuilder builder(allocator);
        StringBuilder<256> report(allocator);
        built = builder
                    .TryAddText(R"({ tags: [ { name: "Game" }, { name: "Game.Mode" },
                                    { name: "Game.Mode.Fight" } ] })",
                                "Test.json5")
                    .IsOk() &&
                builder.TryBuild(dictionary, report).IsOk();
    }

    Guid Id(StringView name) const noexcept {
        return dictionary.IdOf(dictionary.Find(name));
    }

    SystemAllocator allocator;
    tags::TagDictionary dictionary;
    bool built = false;
};

} // namespace

TEST(StateTreeExec_StartParameters_TagSelectsState) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);

    // 인자 없음은 Root다.
    {
        StartTree tree(900);
        REQUIRE(tree.ready);
        CHECK(StartsAt(tree.exec, StateTreeStartParameters{}, Status::Running, "Root.X"));
    }

    // 가운데 상태 태그는 그 경로와 그 아래 첫 자식이다. 잎 태그는 그 잎이다.
    {
        StartTree tree(901);
        REQUIRE(tree.ready);
        tree.Tag(tree.a, TagOne);
        tree.Tag(tree.a2, TagTwo);
        CHECK(StartsAt(tree.exec, StartAt(TagOne), Status::Running, "Root.A.A1"));
        CHECK(StartsAt(tree.exec, StartAt(TagTwo), Status::Running, "Root.A.A2"));
    }

    // 같은 태그가 둘이면 너비 우선의 얕은 쪽이다(배열 앞의 깊은 A2보다 뒤의 얕은 B).
    {
        StartTree tree(902);
        REQUIRE(tree.ready);
        tree.Tag(tree.a2, TagOne);
        tree.Tag(tree.b, TagOne);
        CHECK(StartsAt(tree.exec, StartAt(TagOne), Status::Running, "Root.B"));
    }

    // 맨 위 둘째 상태 P의 잎 태그는 frame 뿌리 P에서 시작한다.
    {
        StartTree tree(903);
        REQUIRE(tree.ready);
        tree.Tag(tree.p1, TagOne);
        tree.Tag(tree.x, TagOne);
        // 깊이 1의 X·P1 중 X가 배열 앞이다 — 같은 깊이는 배열 순서다.
        CHECK(StartsAt(tree.exec, StartAt(TagOne), Status::Running, "Root.X"));
        tree.Tag(tree.x, Guid{});
        CHECK(StartsAt(tree.exec, StartAt(TagOne), Status::Running, "P.P1"));
    }
}

TEST(StateTreeExec_StartParameters_FrameRootAndEnterTransition) {
    state_tree_test::TreeLogs logs;
    LogInstallScope installed(logs.logs);
    StartTree tree(910);
    REQUIRE(tree.ready);
    tree.Tag(tree.p1, TagOne);
    tree.Tag(tree.a2, TagTwo);
    // P1이 끝나면 뿌리 되돌림은 frame 뿌리 P가 아니라 Root로 간다(새 뿌리 전환 — UE 6312).
    tree.exec.Get<ProbeTask>(tree.p1t)->tickResult = Status::Succeeded;
    const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    const StateTreeStateHandle rootHandle = StateNamed(*templ, "Root");
    const StateTreeStateHandle pHandle = StateNamed(*templ, "P");
    state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);

        // 들어가기 전환의 targetState는 고른 상태가 아니라 frame 뿌리다(UE 1599).
        REQUIRE(run.context.Start(StartAt(TagTwo)) == Status::Running);
        CHECK(run.ActiveIs("Root.A.A2"));
        // 전역 시작 전환은 대상이 없다(UE StartTemporaryEvaluatorsAndGlobalTasks).
        CHECK(!tree.exec.log.Find("GT", TestCall::EnterState).target.IsValid());
        CHECK(tree.exec.log.Find("A2T", TestCall::EnterState).target == rootHandle);

        tree.exec.log.Clear();
        REQUIRE(run.context.Start(StartAt(TagOne)) == Status::Running);
        CHECK(run.ActiveIs("P.P1"));
        CHECK(!tree.exec.log.Find("GT", TestCall::EnterState).target.IsValid());
        CHECK(tree.exec.log.Find("P1T", TestCall::EnterState).target == pHandle);

        tree.exec.log.Clear();
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(run.ActiveIs("Root.X"));
        // 다른 뿌리 전환은 전역을 둔다(SRD22).
        CHECK(CallsAre(tree.exec.log, "P1T.Exit+ XT.Enter+",
                       state_tree_exec_test::Calls(TestCall::EnterState, TestCall::ExitState)));
        static_cast<void>(run.context.Stop());
    }

    CHECK(allocator.live == 0);
}

TEST(StateTreeExec_StartParameters_Includes) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    TestDictionary names;
    REQUIRE(names.built);
    const Guid game = names.Id("Game");
    const Guid mode = names.Id("Game.Mode");
    const Guid fight = names.Id("Game.Mode.Fight");
    REQUIRE(game != Guid{} && mode != Guid{} && fight != Guid{});

    // 부모 태그 Game.Mode로 하위 태그 Game.Mode.Fight 상태를 찾는다. MatchesExact는 못 찾는다.
    {
        StartTree tree(920);
        REQUIRE(tree.ready);
        tree.Tag(tree.a2, fight);
        CHECK(StartsAt(tree.exec, StartAt(mode, Match::Includes), Status::Running, "Root.A.A2",
                       &names.dictionary));
        CHECK(StartsAt(tree.exec, StartAt(game, Match::Includes), Status::Running, "Root.A.A2",
                       &names.dictionary));
        CHECK(StartsAt(tree.exec, StartAt(mode, Match::MatchesExact), Status::Failed, "",
                       &names.dictionary));
        CHECK(StartsAt(tree.exec, StartAt(fight, Match::MatchesExact), Status::Running, "Root.A.A2",
                       &names.dictionary));
        // Includes는 같은 태그도 맞는다.
        CHECK(StartsAt(tree.exec, StartAt(fight, Match::Includes), Status::Running, "Root.A.A2",
                       &names.dictionary));
    }

    // 하위 태그로 부모 태그 상태를 못 찾는다. 사전에 없는 Guid도 못 찾는다.
    {
        StartTree tree(921);
        REQUIRE(tree.ready);
        tree.Tag(tree.a, mode);
        CHECK(StartsAt(tree.exec, StartAt(fight, Match::Includes), Status::Failed, "",
                       &names.dictionary));
        CHECK(StartsAt(tree.exec, StartAt(TagMissing, Match::Includes), Status::Failed, "",
                       &names.dictionary));
        tree.Tag(tree.a, TagMissing);
        CHECK(StartsAt(tree.exec, StartAt(TagMissing, Match::Includes), Status::Failed, "",
                       &names.dictionary));
        CHECK(logs.Count(LogLevel::Warning, NotFoundWarning) == 4);
    }

    // Includes인데 사전이 없으면 Error(NotReady) 뒤 Failed다. 상태 노드는 불리지 않는다.
    {
        StartTree tree(922);
        REQUIRE(tree.ready);
        tree.Tag(tree.a, mode);
        const uint32 before = logs.Count(LogLevel::Error, NoDictionaryError);
        CHECK(StartsAt(tree.exec, StartAt(mode, Match::Includes), Status::Failed, ""));
        CHECK(logs.Count(LogLevel::Error, NoDictionaryError) == before + 1);
        CHECK(tree.exec.log.Size() == 0);
    }

    // 빈 태그는 사전 판정보다 먼저 못 찾음 Warning이다(사전 없음 Error가 아니다).
    {
        StartTree tree(923);
        REQUIRE(tree.ready);
        const uint32 errors = logs.Count(LogLevel::Error, NoDictionaryError);
        const uint32 warnings = logs.Count(LogLevel::Warning, NotFoundWarning);
        CHECK(StartsAt(tree.exec, StartAt(Guid{}, Match::Includes), Status::Failed, ""));
        CHECK(StartsAt(tree.exec, StartAt(Guid{}, Match::MatchesExact), Status::Failed, ""));
        CHECK(logs.Count(LogLevel::Error, NoDictionaryError) == errors);
        CHECK(logs.Count(LogLevel::Warning, NotFoundWarning) == warnings + 2);
    }
}

TEST(StateTreeExec_StartParameters_FailureState) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    StartTree tree(930);
    REQUIRE(tree.ready);
    tree.Tag(tree.a, TagOne);
    tree.Tag(tree.b, TagTwo);
    tree.exec.Get<StateTreeState>(tree.b)->enabled = false;
    tree.exec.Get<ProbeTask>(tree.xt)->tickResult = Status::Succeeded;
    REQUIRE(!tree.exec.Link(tree.x, Trigger::OnStateSucceeded, StateTreeTransitionType::Succeeded)
                 .IsNull());
    const SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(tree.exec.scene.env.allocator);
    {
        ExecRun run(templ, allocator);
        REQUIRE(run.ready);

        // 완료로 끝난 실행 뒤 못 찾음·사전 없음은 Failed이고 실행 상태는 시작 전이다.
        REQUIRE(run.context.Start() == Status::Running);
        REQUIRE(run.context.Tick(0.1f) == Status::Succeeded);
        CHECK(run.context.RunStatus() == Status::Succeeded);
        CHECK(run.context.Start(StartAt(TagMissing)) == Status::Failed);
        CHECK(run.context.RunStatus() == Status::Unset);
        CHECK(run.context.ActiveStates().IsEmpty());
        REQUIRE(run.context.Start() == Status::Running);
        REQUIRE(run.context.Tick(0.1f) == Status::Succeeded);
        CHECK(run.context.Start(StartAt(TagOne, Match::Includes)) == Status::Failed);
        CHECK(run.context.RunStatus() == Status::Unset);
        CHECK(run.context.ActiveStates().IsEmpty());
        CHECK(run.data.GlobalSlotCount() == 0 && run.data.ActiveSlotCount() == 0);

        // 인자 시작이 실패한 뒤 Start()는 Root에서 시작한다(OverrideStartState).
        CHECK(run.context.Start() == Status::Running);
        CHECK(run.ActiveIs("Root.X"));

        // Running 중 인자 시작은 먼저 Stop한다.
        tree.exec.log.Clear();
        CHECK(run.context.Start(StartAt(TagOne)) == Status::Running);
        CHECK(run.ActiveIs("Root.A.A1"));
        CHECK(CallsAre(tree.exec.log, "XT.Exit+ GT.Exit+ GT.Enter+ A1T.Enter+",
                       state_tree_exec_test::Calls(TestCall::EnterState, TestCall::ExitState)));

        // 꺼진 상태의 태그는 찾지만 처음 선택이 거부한다(UE 그대로 — 선택 실패 Error).
        tree.exec.log.Clear();
        CHECK(run.context.Start(StartAt(TagTwo)) == Status::Failed);
        CHECK(logs.Count(LogLevel::Error, SelectError) == 1);
        CHECK(run.context.ActiveStates().IsEmpty());
        CHECK(tree.exec.log.Count("BT", TestCall::EnterState) == 0);
        CHECK(tree.exec.log.Find("GT", TestCall::ExitState, 1).status == Status::Failed);
        static_cast<void>(run.context.Stop());
    }

    CHECK(logs.Count(LogLevel::Warning, NotFoundWarning) == 1);
    CHECK(logs.Count(LogLevel::Error, NoDictionaryError) == 1);
    CHECK(allocator.live == 0);
}

} // namespace state_tree_exec_start_parameters_tests_file

} // namespace rocks::test
