#include "StateTreeRunParallelTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SharedPtr.h>

// 다른 실행을 host로 두는 실행의 시험이다(Docs/Design/StateTree 11.16절, SR5c2): 함께 쓰는 것,
// 비우지 않는 것, 거부.
namespace rocks::test {

namespace state_tree_host_tests_file {

namespace {

using namespace state_tree_run_parallel_test;
using state_tree_event_test::TagOf;
using Status = StateTreeRunStatus;

// 부모 실행 하나와, 그 문맥 아래에 준비한 자식 실행 하나다.
struct HostRun {
    explicit HostRun(ParallelTree& tree) noexcept
        : parent(AssetTemplates(tree), tree, tree.scene.env.allocator),
          child(tree.scene.env.allocator) {
        ready = parent.ready && child.Initialize(parent.asset, parent.context).IsOk();
    }

    AssetRun parent;
    StateTreeInstanceData child;
    bool ready = false;
};

// 나란히 돌리는 task를 끈 장면이다. 시험이 직접 자식을 돌린다.
bool Prepare(ParallelTree& tree) noexcept {
    if (!tree.ready) {
        return false;
    }

    tree.Get<ParallelTask>(tree.p)->taskEnabled = false;
    return true;
}

} // namespace

// 대기열은 맨 위의 것이고, 자식의 Start·Tick·Stop·Reset은 비우지 않는다.
TEST(StateTreeHost_SharesEvents) {
    ParallelTree tree;
    REQUIRE(Prepare(tree));
    HostRun run(tree);
    REQUIRE(run.ready && run.parent.Starts());
    StateTreeInstanceData grandchild(tree.scene.env.allocator);
    StateTreeExecutionContext context(run.parent.context, run.child);
    REQUIRE(grandchild.Initialize(run.parent.asset, context));
    StateTreeExecutionContext inner(context, grandchild);
    CHECK(&run.child.Events() == &run.parent.data.Events());
    CHECK(&grandchild.Events() == &run.parent.data.Events());

    REQUIRE(run.parent.context.SendEvent(TagOf(tree.mode)));
    REQUIRE(context.Start() == Status::Running && inner.Start() == Status::Running);
    REQUIRE(inner.SendEvent(TagOf(tree.other)));
    CHECK(run.child.Events().Size() == 2);
    CHECK(context.Tick(Step) == Status::Running);
    CHECK(inner.Tick(Step) == Status::Running);
    CHECK(context.Stop() == Status::Stopped);
    grandchild.Reset();
    CHECK(run.parent.data.Events().Size() == 2);
    // Reset은 host도 놓는다.
    CHECK(&grandchild.Events() != &run.parent.data.Events());

    // 비우는 것은 맨 위의 판정이다.
    CHECK(run.parent.Ticks("Root.A"));
    CHECK(!run.child.Events().HasEvents());
    CHECK(run.parent.Stops());
}

// 연결 template과 override 표는 맨 위의 것을 읽는다. 자식에는 넣을 수 없다.
TEST(StateTreeHost_SharesTemplates) {
    ParallelTree tree;
    REQUIRE(Prepare(tree));
    tree.third = tree.scene.Tree(3);
    tree.Use(tree.third);
    REQUIRE(!tree.Task(tree.Root("Bow"), "BW").IsNull());
    tree.Use(tree.asset);
    const ObjectHandle call = tree.CallAsset(tree.x, "Call", tree.third);
    REQUIRE(!call.IsNull());
    tree.Get<StateTreeState>(call)->tag.id = tree.fight;
    tree.Use(tree.host);
    HostRun run(tree);
    REQUIRE(run.ready && run.parent.Starts());
    const auto added = run.child.AddLinkedTemplate(run.parent.asset);
    REQUIRE(!added);
    CHECK(added.Error() == ErrorCode::InvalidArgument);
    const auto set = run.child.SetLinkedOverrides(tree.scene.registry.Types(), {});
    REQUIRE(!set);
    CHECK(set.Error() == ErrorCode::InvalidArgument);

    StateTreeExecutionContext context(run.parent.context, run.child);
    REQUIRE(context.Start() == Status::Running);
    CHECK(tree.log.Count("BW", TestCall::EnterState) == 1);
    CHECK(context.Stop() == Status::Stopped);

    // 표를 바꾸면 자식에도 바로 보인다.
    StateTreeLinkedOverride entry;
    entry.stateTag.id = tree.fight;
    REQUIRE(run.parent.data.SetLinkedOverrides(tree.scene.registry.Types(), {&entry, 1}));
    REQUIRE(context.Start() == Status::Running);
    CHECK(tree.log.Count("BW", TestCall::EnterState) == 1);
    CHECK(context.Stop() == Status::Stopped && run.parent.Stops());
}

// 자기 위의 실행은 자기 아래에 둘 수 없다. 거부하면 돌던 실행을 그대로 둔다.
TEST(StateTreeHost_Rejects) {
    ParallelTree tree;
    REQUIRE(Prepare(tree));
    HostRun run(tree);
    REQUIRE(run.ready && run.parent.Starts());
    StateTreeExecutionContext context(run.parent.context, run.child);
    REQUIRE(context.Start() == Status::Running);
    for (StateTreeInstanceData* const data : {&run.parent.data, &run.child}) {
        const auto made = data->Initialize(run.parent.asset, context);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(run.parent.ActiveIs("Root.A") && context.RunStatus() == Status::Running);
    const auto empty =
        run.child.Initialize(SharedPtr<const StateTreeTemplate>(), run.parent.context);
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::InvalidArgument);

    StateTreeInstanceData bare(tree.scene.env.allocator);
    const StateTreeExecutionContext nothing(bare);
    const auto early = run.child.Initialize(run.parent.asset, nothing);
    REQUIRE(!early);
    CHECK(early.Error() == ErrorCode::NotReady);
    CHECK(run.parent.Stops());
}

} // namespace state_tree_host_tests_file

} // namespace rocks::test
