#include "StateTreeComponentAssetTestSupport.h"

// 다시 저장된 State Tree 에셋을 컴포넌트가 쓰는 때의 시험이다(Docs/Design/StateTree 12.7절).
using namespace rocks;
using namespace rocks::gameplay_state_tree_test;

namespace {

constexpr TreeVersion Refreshable{.refreshable = true};
// 기본값 1로도 High에 들어가는 판이다.
constexpr TreeVersion LowBar{.highValue = 0};
constexpr TreeVersion Unreadable{.emptyArcher = true};

} // namespace

TEST(StateTreeRefresh_NextStartUsesTheNewVersion) {
    AssetBrainScene scene(Refreshable);
    REQUIRE(scene.Open());
    CookedTrees next(scene.tags, LowBar);
    REQUIRE(scene.SpawnTree(ArcherTree) && scene.Settle());
    scene.Start();
    REQUIRE(scene.Settle());
    CHECK(scene.Running() && scene.PathIs("Bow.Low"));

    // 도는 tree는 바뀌지 않는다.
    REQUIRE(scene.Refresh(next, ArcherTree));
    CHECK(scene.Running() && !scene.Pending() && scene.PathIs("Bow.Low"));

    scene.Stop();
    scene.Start();
    REQUIRE(scene.Settle());
    CHECK(scene.Running() && scene.PathIs("Bow.High"));
}

TEST(StateTreeRefresh_UnreadableVersionKeepsTheTree) {
    AssetBrainScene scene(Refreshable);
    REQUIRE(scene.Open());
    CookedTrees broken(scene.tags, Unreadable);
    CookedTrees repaired(scene.tags, LowBar);
    REQUIRE(scene.SpawnTree(ArcherTree) && scene.Settle());
    REQUIRE(scene.Refresh(broken, ArcherTree));
    scene.Start();
    REQUIRE(scene.Settle());
    CHECK(scene.Running() && scene.PathIs("Bow.Low"));

    // 고쳐 저장하면 다시 새 판을 쓴다.
    REQUIRE(scene.Refresh(repaired, ArcherTree));
    scene.Stop();
    scene.Start();
    REQUIRE(scene.Settle());
    CHECK(scene.Running() && scene.PathIs("Bow.High"));
}

TEST(StateTreeRefresh_OverridesUseTheNewVersion) {
    AssetBrainScene scene(Refreshable);
    REQUIRE(scene.Open());
    CookedTrees next(scene.tags, LowBar);
    REQUIRE(scene.SpawnTree(CallerTree) && scene.Override("Game.Mode.Fight", ArcherTree) &&
            scene.Settle());
    scene.Start();
    REQUIRE(scene.Settle());
    CHECK(scene.PathIs("Root.Call.Bow.Low"));

    REQUIRE(scene.Refresh(next, ArcherTree));
    CHECK(scene.Running() && scene.PathIs("Root.Call.Bow.Low"));

    scene.Stop();
    scene.Start();
    REQUIRE(scene.Settle());
    CHECK(scene.Running() && scene.PathIs("Root.Call.Bow.High"));
}
