#include "StateTreeLinkedAssetTestSupport.h"

// 연결 template 목록을 통째로 바꾸는 시험이다(Docs/Design/StateTree 12.7절, SR6c).
namespace rocks::test {

namespace state_tree_linked_templates_tests_file {

namespace {

using namespace state_tree_linked_asset_test;
using Templates = Array<SharedPtr<const StateTreeTemplate>>;

// templ을 붙들고 있는 것이 있는지다.
bool Held(const WeakPtr<const StateTreeTemplate>& templ) noexcept {
    return templ.Lock().Get() != nullptr;
}

} // namespace

// 빠진 에셋의 template은 놓고, 남은 것으로 부른다.
TEST(StateTreeLinkedTemplates_Replaces) {
    AssetTree tree;
    REQUIRE(tree.ready);
    tree.third = tree.scene.Tree(3);
    tree.Use(tree.third);
    REQUIRE(!tree.Task(tree.Root("Extra"), "ET").IsNull());
    tree.Use(tree.host);
    AssetTemplates made(tree);
    REQUIRE(made.ready);
    const WeakPtr<const StateTreeTemplate> asset(made.asset);
    const WeakPtr<const StateTreeTemplate> third(made.third);
    Allocator& allocator = tree.scene.env.allocator;
    Templates both(allocator);
    Templates one(allocator);
    REQUIRE(both.TryPushBack(made.asset) && both.TryPushBack(made.third));
    REQUIRE(one.TryPushBack(made.asset));
    ExecRun run(made.host, allocator, &tree.names.dictionary);
    REQUIRE(run.ready && run.data.SetLinkedTemplates(both.View()));
    both.Empty();
    made.third = {};
    CHECK(Held(third));
    CHECK(run.data.SetLinkedTemplates(one.View()));
    CHECK(!Held(third));
    CHECK(run.context.Start() == StateTreeRunStatus::Running);
    CHECK(run.context.ActiveStates().Num() == 4);

    // 도는 것은 옛 template을 계속 쓴다. 멈추면 놓는다.
    CHECK(run.data.SetLinkedTemplates({}));
    one.Empty();
    made.asset = {};
    CHECK(Held(asset) && run.context.Tick(Step) == StateTreeRunStatus::Running);
    CHECK(run.context.Stop() == StateTreeRunStatus::Stopped);
    CHECK(!Held(asset));
}

// 오류면 앞의 목록 그대로다.
TEST(StateTreeLinkedTemplates_KeepsTheListOnFailure) {
    AssetTree tree;
    REQUIRE(tree.ready);
    const AssetTemplates made(tree);
    REQUIRE(made.ready);
    TreeLiveAllocator live(tree.scene.env.allocator);
    Templates list(tree.scene.env.allocator);
    REQUIRE(list.TryPushBack(made.asset));
    {
        StateTreeInstanceData data(live);
        CHECK(data.SetLinkedTemplates(list.View()).Error() == ErrorCode::NotReady);
        ExecRun run(made.host, live, &tree.names.dictionary);
        REQUIRE(run.ready && run.data.SetLinkedTemplates(list.View()));
        REQUIRE(list.TryPushBack({}));
        CHECK(run.data.SetLinkedTemplates(list.View()).Error() == ErrorCode::InvalidArgument);
        REQUIRE(list.TryPopBack());
        live.FailFrom(1);
        CHECK(run.data.SetLinkedTemplates(list.View()).Error() == ErrorCode::OutOfMemory);
        live.FailFrom(0);
        CHECK(run.context.Start() == StateTreeRunStatus::Running);
        CHECK(run.context.ActiveStates().Num() == 4);
        CHECK(run.context.Stop() == StateTreeRunStatus::Stopped);
    }

    CHECK(live.live == 0);
}

} // namespace state_tree_linked_templates_tests_file

} // namespace rocks::test
