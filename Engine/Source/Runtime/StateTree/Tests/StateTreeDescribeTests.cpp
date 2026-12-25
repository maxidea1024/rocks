#include "StateTreeLinkedAssetTestSupport.h"

#include <StateTree/Execution/DescribeStateTree.h>

#include <cstdio>

// 실행 하나를 글로 적는 DescribeStateTree의 시험이다(Docs/Design/GameplayDebugger 4.2절).
namespace rocks::test {

namespace state_tree_describe_tests_file {

namespace {

using namespace state_tree_linked_asset_test;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;
using Type = StateTreeTransitionType;

// data의 글이 format의 {}에 args를 넣은 것과 같은지다. 다르면 글을 출력한다.
template <class... Args>
bool Describes(const StateTreeInstanceData& data, StringView format, const Args&... args) noexcept {
    SystemAllocator allocator;
    StringBuilder<> expected(allocator);
    expected.AppendFormat(format, args...);
    StringBuilder<> found(allocator);
    DescribeStateTree(data, found);
    const bool same = found.Status() && found.View() == expected.View();
    if (!same) {
        printf("%.*s\n", static_cast<int>(found.View().ByteCount()), found.View().Data());
    }

    return same;
}

} // namespace

// 부른 에셋은 부른 상태보다 한 단계 안에 전역 노드부터 나온다.
TEST(StateTreeDescribe_ShowsTheActivePath) {
    AssetTree tree;
    REQUIRE(tree.ready);
    AssetRun run(tree);
    REQUIRE(run.started && run.ActiveIs("Root.Call.Fight.X"));
    CHECK(Describes(run.data,
                    "Status: Running\n"
                    "State tree: {}\n"
                    "  global task: GT\n"
                    "[Root]\n"
                    "  task: RT\n"
                    "  [Call]\n"
                    "    task: CT\n"
                    "    State tree: {}\n"
                    "      evaluator: AE\n"
                    "      global task: AG\n"
                    "    [Fight]\n"
                    "      task: FT\n"
                    "      [X]\n"
                    "        task: XT\n",
                    run.data.Template()->AssetName(), run.asset->AssetName()));
    CHECK(run.Stops());
    CHECK(Describes(run.data, "Status: Not running\nState tree: {}\n",
                    run.data.Template()->AssetName()));
}

// 같은 에셋의 Subtree를 부르면 머리 줄이 새로 나오지 않는다. 꺼진 task는 빠진다.
TEST(StateTreeDescribe_SkipsDisabledTasks) {
    ExecScene scene(1);
    const ObjectHandle root = scene.Root("Root");
    const ObjectHandle shared = scene.Subtree(ObjectHandle{}, "Shared");
    const ObjectHandle call = scene.Linked(root, "Call", shared);
    const ObjectHandle off = scene.Task(root, "Off");
    const ObjectHandle globalOff = scene.Task(ObjectHandle{}, "GlobalOff");
    REQUIRE(!call.IsNull() && !off.IsNull() && !globalOff.IsNull());
    REQUIRE(!scene.Task(root, "On").IsNull() && !scene.Task(shared, "Inside").IsNull());
    scene.Get<ProbeTask>(off)->taskEnabled = false;
    scene.Get<ProbeTask>(globalOff)->taskEnabled = false;
    ExecRun run(scene.Build(), scene.scene.env.allocator);
    REQUIRE(run.ready && run.context.Start() == Status::Running);
    CHECK(Describes(run.data,
                    "Status: Running\n"
                    "State tree: {}\n"
                    "[Root]\n"
                    "  task: On\n"
                    "  [Call]\n"
                    "    [Shared]\n"
                    "      task: Inside\n",
                    run.data.Template()->AssetName()));
    CHECK(run.context.Stop() == Status::Stopped);
}

// 스스로 끝난 tree는 결과가 남고, 준비하지 않은 data는 tree가 없다.
TEST(StateTreeDescribe_ShowsTheResult) {
    ExecScene scene(1);
    const ObjectHandle root = scene.Root("Root");
    const ObjectHandle task = scene.Task(root, "T");
    REQUIRE(!task.IsNull());
    REQUIRE(!scene.Link(root, Trigger::OnStateSucceeded, Type::Succeeded).IsNull());
    scene.Get<ProbeTask>(task)->tickResult = Status::Succeeded;
    StateTreeInstanceData empty(scene.scene.env.allocator);
    CHECK(Describes(empty, "State tree: none\n"));
    ExecRun run(scene.Build(), scene.scene.env.allocator);
    REQUIRE(run.ready);
    CHECK(Describes(run.data, "Status: Not running\nState tree: {}\n",
                    run.data.Template()->AssetName()));
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(run.context.Tick(0.1f) == Status::Succeeded);
    CHECK(Describes(run.data, "Status: Succeeded\nState tree: {}\n",
                    run.data.Template()->AssetName()));
}

} // namespace state_tree_describe_tests_file

} // namespace rocks::test
