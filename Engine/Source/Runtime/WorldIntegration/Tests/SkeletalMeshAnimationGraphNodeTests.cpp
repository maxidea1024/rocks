#include "AnimationGraphLogTestSupport.h"
#include "AnimationGraphNodeRig.h"

#include <Base/InitializerList.h>

// 컴포넌트가 그래프의 노드에 주는 LOD와 난수의 시드다(Docs/Design/AnimationGraph 17.7, 17.8절).
namespace rocks::test {
namespace skeletal_mesh_animation_graph_node_tests_file {

using namespace graph_component_fixture;

bool SameClips(Span<const uint32> left, Span<const uint32> right) noexcept {
    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

TEST(SkeletalMeshGraphNode_MaxLodUsesThePredictedLod) {
    NodeRig rig;
    REQUIRE(rig.ready && rig.UseLods() && rig.UseGraph(rig.NewLodGraph()));
    CHECK(rig.TickAtLod(DetailedLod) && rig.IsArm(FastestArm));
    CHECK(rig.TickAtLod(CoarseLod) && rig.IsArm(CalmArm));
    CHECK(rig.TickAtLod(DetailedLod) && rig.IsArm(FastestArm));
}

TEST(SkeletalMeshGraphNode_RandomSeed) {
    uint32 orders[3][OrderLength] = {};
    const uint32 seeds[] = {5, 5, 6};
    for (uint32 index = 0; index < 3; ++index) {
        NodeRig rig;
        REQUIRE(rig.ready && rig.SetSeed(seeds[index]) && rig.UseGraph(rig.NewRandomGraph()));
        rig.ReadOrder(orders[index]);
    }

    CHECK(SameClips(orders[0], orders[1]));
    CHECK(!SameClips(orders[0], orders[2]));
}

// 마커의 순서가 달라 비율로 맞추는 재생은 그룹마다 한 번만 알린다.
TEST(SkeletalMeshGraphNode_SyncMarkerWarning) {
    for (const bool isMismatched : {false, true}) {
        GraphLogCapture capture;
        NodeRig rig;
        REQUIRE(capture.ready && rig.ready && rig.UseGraph(rig.NewSyncGraph(isMismatched)));
        // 시작하는 갱신이 이미 알린다. 그 뒤로는 다시 알리지 않는다.
        CHECK(capture.Pumped().syncMismatch == (isMismatched ? 1u : 0u));
        for (uint32 frame = 0; frame < 4; ++frame) {
            REQUIRE(rig.Tick(0.125));
        }

        CHECK(capture.Pumped().syncMismatch == (isMismatched ? 1u : 0u));
    }
}

// 시드가 0이면 두 컴포넌트가 서로 다른 순서로 재생한다.
TEST(SkeletalMeshGraphNode_ComponentsDifferWithoutASeed) {
    NodeRig rig;
    REQUIRE(rig.ready);
    uint32 orders[2][OrderLength] = {};
    REQUIRE(rig.UseGraph(rig.NewRandomGraph()));
    rig.ReadOrder(orders[0]);
    rig.component = rig.fixture.AddMesh();
    REQUIRE(!rig.component.IsNull() && rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset) &&
            rig.UseGraph(rig.NewRandomGraph()));
    rig.ReadOrder(orders[1]);
    CHECK(!SameClips(orders[0], orders[1]));
}

// 재생하는 동안 바꾼 시드는 다음에 시작할 때부터 쓴다.
TEST(SkeletalMeshGraphNode_SeedIsReadAtTheStart) {
    uint32 expected[OrderLength] = {};
    uint32 played[OrderLength] = {};
    NodeRig steady;
    REQUIRE(steady.ready && steady.SetSeed(5) && steady.UseGraph(steady.NewRandomGraph()));
    steady.ReadOrder(expected);
    NodeRig changed;
    REQUIRE(changed.ready && changed.SetSeed(5) && changed.UseGraph(changed.NewRandomGraph()) &&
            changed.SetSeed(6));
    changed.ReadOrder(played);
    CHECK(SameClips(expected, played));
    REQUIRE(changed.UseGraph(changed.NewRandomGraph(), OtherGraphAsset));
    changed.ReadOrder(played);
    CHECK(!SameClips(expected, played));
}

} // namespace skeletal_mesh_animation_graph_node_tests_file
} // namespace rocks::test
