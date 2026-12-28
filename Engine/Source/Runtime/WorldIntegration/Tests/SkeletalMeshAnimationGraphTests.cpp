#include "AnimationGraphComponentRig.h"

#include <Base/InitializerList.h>

// 컴포넌트가 재생하는 그래프의 수명이다(Docs/Design/AnimationGraph 15.2, 15.3, 15.5, 15.10절).
namespace rocks::test {
namespace skeletal_mesh_animation_graph_tests_file {

using namespace graph_component_fixture;

// step(0.25초)이 있는 그래프다. 재생이 이어졌는지 처음부터 다시 하는지를 이벤트로 안다.
GraphSpec Eventful() noexcept {
    GraphSpec spec;
    spec.withEvents = true;
    return spec;
}

// 그래프와 메시 가운데 무엇이 먼저 와도 둘이 모이면 바로 보인다.
TEST(SkeletalMeshGraph_LoadOrder) {
    GraphRig rig;
    REQUIRE(rig.ready && rig.SetGraph());
    CHECK(!rig.IsGraphPlaying() && rig.Loaded() == nullptr && rig.IsReference());
    REQUIRE(rig.Tick(0.25));
    CHECK(rig.IsReference());
    const GraphData graph = rig.NewGraph();
    REQUIRE(rig.ApplyGraphError(graph) == ErrorCode::None);
    CHECK(rig.IsGraphPlaying() && rig.Loaded() == graph.Get() && rig.IsArm(CalmArm));

    REQUIRE(rig.SetMesh({}));
    CHECK(!rig.IsGraphPlaying() && rig.Loaded() == graph.Get());
    REQUIRE(rig.SetMesh(HeroAsset) && rig.Tick(0.25) && rig.ApplyMesh(HeroAsset));
    CHECK(rig.IsGraphPlaying() && rig.IsArm(CalmArm));
}

// useRefPoseOnInitAnim이면 다음 Tick부터 보인다.
TEST(SkeletalMeshGraph_ReferencePoseOnStart) {
    GraphRig rig;
    REQUIRE(rig.ready && rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetUseRefPoseOnInitAnim(true);
        return true;
    }));
    REQUIRE(rig.UseGraph());
    CHECK(rig.IsGraphPlaying() && rig.IsReference());
    REQUIRE(rig.Tick(0.0));
    CHECK(rig.IsArm(CalmArm));
}

TEST(SkeletalMeshGraph_ApplyErrors) {
    GraphRig rig;
    REQUIRE(rig.ready);
    const GraphData graph = rig.NewGraph();
    // 참조가 없다.
    CHECK(rig.ApplyGraphError(graph) == ErrorCode::InvalidArgument);
    REQUIRE(rig.SetGraph());
    CHECK(rig.ApplyGraphError({}) == ErrorCode::InvalidArgument);
    CHECK(rig.ApplyGraphError(graph, OtherGraphAsset) == ErrorCode::InvalidArgument);
    CHECK(rig.ApplyGraphError(graph, AssetId{}) == ErrorCode::InvalidArgument);
    CHECK(rig.Loaded() == nullptr);
    REQUIRE(rig.SetPlayMode(AnimationMode::AnimationSingleNode));
    CHECK(rig.ApplyGraphError(graph) == ErrorCode::InvalidArgument);
}

// 같은 그래프를 다시 넣거나 같은 자료가 다시 와도 이어서 재생한다.
TEST(SkeletalMeshGraph_SameGraphContinues) {
    GraphRig rig;
    REQUIRE(rig.ready);
    const GraphData graph = rig.NewGraph(Eventful());
    REQUIRE(rig.UseGraph(graph) && rig.Tick(0.1875) && rig.UseGraph(graph) && rig.Tick(0.125));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 1);
}

// 다른 그래프는 처음부터 재생하고, 자료가 오기 전에는 앞 그래프를 재생하지 않는다.
TEST(SkeletalMeshGraph_OtherGraph) {
    GraphRig rig;
    REQUIRE(rig.ready && rig.UseGraph(Eventful()) && rig.Tick(0.1875));
    REQUIRE(rig.SetGraph(OtherGraphAsset));
    CHECK(!rig.IsGraphPlaying() && rig.Loaded() == nullptr);
    REQUIRE(rig.Tick(0.125));
    CHECK(rig.IsReference());
    REQUIRE(rig.ApplyGraphError(rig.NewGraph(Eventful()), OtherGraphAsset) == ErrorCode::None &&
            rig.Tick(0.1875));
    CHECK(rig.IsArm(CalmArm) && rig.CountOf(Phase::Triggered, "step") == 0);
    REQUIRE(rig.Tick(0.125));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 1);
}

// 빈 참조는 그래프를 멈추고 바로 참조 pose를 보인다. 방식은 그대로다.
TEST(SkeletalMeshGraph_EmptyReference) {
    GraphRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.SetGraph(AssetId{}));
    CHECK(!rig.IsGraphPlaying() && rig.IsReference());
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        return c.AnimationMode() == AnimationMode::AnimationGraph &&
               c.GetAnimationGraph().IsNull() && !c.IsAnimationGraphLoadPending() &&
               c.IsReadyToStart();
    }));
}

// 단일 재생과 그래프는 하나만 재생한다. SetAnimationGraph는 방식까지 바꾼다.
TEST(SkeletalMeshGraph_Modes) {
    GraphRig rig;
    REQUIRE(rig.ready && rig.PlayEventClip() && rig.Tick(0.0));
    CHECK(rig.IsArm(ReferenceArm) && rig.IsPlaying());
    REQUIRE(rig.UseGraph());
    CHECK(rig.IsGraphPlaying() && !rig.IsPlaying() && rig.IsArm(CalmArm));
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        return c.AnimationMode() == AnimationMode::AnimationGraph;
    }));

    REQUIRE(rig.PlayEventClip() && rig.Tick(0.5));
    CHECK(!rig.IsGraphPlaying() && rig.Loaded() == nullptr && rig.IsArm(25.0f));
    // 참조는 남으므로 방식만 되돌려도 다시 로드한다.
    REQUIRE(rig.SetPlayMode(AnimationMode::AnimationGraph));
    CHECK(rig.IsReference());
    REQUIRE(rig.ApplyGraphError(rig.NewGraph()) == ErrorCode::None);
    CHECK(rig.IsArm(CalmArm));
}

// 꺼도 멈춘 채 남고, 켜면 이어진다.
TEST(SkeletalMeshGraph_Disable) {
    GraphRig rig;
    REQUIRE(rig.ready && rig.UseGraph(Eventful()) && rig.Tick(0.1875) && rig.Enable(false) &&
            rig.Tick(0.5));
    CHECK(rig.IsGraphPlaying() && rig.recorder.seen.IsEmpty());
    REQUIRE(rig.Enable(true) && rig.Tick(0.125));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 1);
}

// 꺼진 동안 그래프, 메시, 방식을 바꾸면 켤 때 새것을 재생한다.
TEST(SkeletalMeshGraph_ChangeWhileDisabled) {
    GraphRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Enable(false));
    REQUIRE(rig.UseGraph(rig.NewGraph(), OtherGraphAsset) && rig.Set("Speed", 1.0f));
    CHECK(!rig.IsGraphPlaying() && rig.Loaded() != nullptr);
    REQUIRE(rig.Enable(true));
    CHECK(rig.IsGraphPlaying() && rig.IsArm(FastestArm));

    REQUIRE(rig.Enable(false) && rig.ApplyMesh(HeroAsset));
    CHECK(!rig.IsGraphPlaying());
    REQUIRE(rig.Enable(true));
    CHECK(rig.IsGraphPlaying() && rig.IsArm(FastestArm));

    // SetAnimationMode는 꺼져 있으면 바꾸지 않는다. SetAnimationGraph는 방식까지 바꾼다.
    REQUIRE(rig.SetPlayMode(AnimationMode::AnimationSingleNode) && rig.Enable(false) &&
            rig.UseGraph());
    CHECK(!rig.IsGraphPlaying());
    REQUIRE(rig.Enable(true));
    CHECK(rig.IsGraphPlaying() && rig.IsArm(CalmArm));
}

// leader를 따르는 동안에는 시간이 흐르지 않고, 풀면 이어진다.
TEST(SkeletalMeshGraph_LeaderPose) {
    GraphRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Set("Speed", 1.0f) && rig.Tick(0.0));
    const ObjectHandle leader = rig.component;
    rig.component = rig.fixture.AddMesh();
    REQUIRE(!rig.component.IsNull() && rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset) &&
            rig.With([&](SkeletalMeshComponent& c) noexcept { return rig.recorder.Attach(c); }));
    REQUIRE(rig.UseGraph(Eventful()) && rig.Tick(0.1875));
    const auto follow = [&](ObjectHandle target) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetLeaderPoseComponent(target).IsOk();
        });
    };
    REQUIRE(follow(leader) && rig.Tick(0.5));
    CHECK(rig.IsGraphPlaying() && rig.IsArm(FastestArm) && rig.recorder.seen.IsEmpty());
    REQUIRE(follow({}) && rig.Tick(0.125));
    CHECK(rig.IsArm(CalmArm) && rig.CountOf(Phase::Triggered, "step") == 1);
}

// 진행 시간에는 globalAnimRateScale을 곱한다. pauseAnims면 갱신하지 않고 마지막 자세를 보인다.
TEST(SkeletalMeshGraph_RateAndPause) {
    GraphRig rig;
    REQUIRE(rig.ready && rig.UseGraph(Eventful()));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetPauseAnims(true);
        return c.SetGlobalAnimRateScale(2.0f).IsOk();
    }));
    REQUIRE(rig.Set("Speed", 1.0f) && rig.Tick(0.5));
    CHECK(rig.IsArm(CalmArm) && rig.recorder.seen.IsEmpty());
    REQUIRE(rig.Set("Speed", 0.0f) && rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetPauseAnims(false);
        return true;
    }) && rig.Tick(0.09375));
    CHECK(rig.recorder.seen.IsEmpty());
    REQUIRE(rig.Tick(0.0625));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 1);
    REQUIRE(rig.Set("Speed", 1.0f) && rig.Tick(0.0));
    CHECK(rig.IsArm(FastestArm));
}

// 같은 그래프와 메시를 쓰는 둘은 연결 하나를 함께 쓴다. 둘 다 놓으면 사라진다.
TEST(SkeletalMeshGraph_SharesBinding) {
    GraphRig rig;
    REQUIRE(rig.ready);
    const GraphData graph = rig.NewGraph();
    const auto mesh = rig.assets.ReadWithLods(rig.fixture.allocator, 1, 0, SkeletonAsset);
    const ObjectHandle first = rig.component;
    const ObjectHandle second = rig.fixture.AddMesh();
    REQUIRE(graph && mesh && !second.IsNull());
    for (const ObjectHandle component : {first, second}) {
        rig.component = component;
        REQUIRE(rig.SetMesh(HeroAsset) && rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.ApplyLoadedSkinnedMesh(HeroAsset, mesh).IsOk();
        }) && rig.UseGraph(graph));
        CHECK(rig.IsArm(CalmArm) && graph->bindings.Size() == 1);
    }

    CHECK(graph->bindings.Find(mesh->generation));
    // 파라미터는 따로다.
    REQUIRE(rig.Set("Speed", 1.0f) && rig.Tick(0.0));
    CHECK(rig.IsArm(FastestArm));
    rig.component = first;
    REQUIRE(rig.Tick(0.0));
    CHECK(rig.IsArm(CalmArm));

    REQUIRE(rig.SetGraph(AssetId{}));
    CHECK(graph->bindings.Find(mesh->generation));
    rig.component = second;
    REQUIRE(rig.SetGraph(AssetId{}));
    CHECK(!graph->bindings.Find(mesh->generation));
    // 사라진 항목은 새 연결을 넣을 때 치운다.
    REQUIRE(rig.ApplyMesh(HeroAsset) && rig.UseGraph(graph));
    CHECK(graph->bindings.Size() == 1);
}

// 스켈레톤이 다르면 한 번 알리고 참조 pose로 둔다. 그래프나 메시가 바뀌면 다시 시도한다. 그동안의
// 컴포지션은 slotLayers로 덮는다.
TEST(SkeletalMeshGraph_CannotStart) {
    GraphLogCapture capture;
    GraphRig rig;
    GraphSpec foreign;
    foreign.skeleton = ForeignSkeleton;
    REQUIRE(capture.ready && rig.ready && rig.SetGraph());
    const GraphData broken = rig.NewGraph(foreign);
    REQUIRE(rig.ApplyGraphError(broken) == ErrorCode::None);
    CHECK(!rig.IsGraphPlaying() && rig.Loaded() == broken.Get() && rig.IsReference());
    REQUIRE(rig.Tick(0.25) && rig.Tick(0.25) && rig.Enable(false) && rig.Enable(true));
    CHECK(capture.Pumped().notPlayed == 1);
    // 자료가 있으므로 파라미터는 확인한다.
    CHECK(rig.SetError("Missing", 1.0f) == ErrorCode::NotFound && rig.Set("Speed", 1.0f));

    REQUIRE(rig.Apply(Attack, rig.Pose("DefaultGroup", "DefaultSlot", 0.0f, 30.0f)));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsArm(30.0f));

    REQUIRE(rig.ApplyMesh(HeroAsset));
    CHECK(capture.Pumped().notPlayed == 2);
    REQUIRE(rig.ApplyGraphError(rig.NewGraph()) == ErrorCode::None && rig.Tick(0.0));
    CHECK(rig.IsGraphPlaying() && capture.Pumped().notPlayed == 2 && rig.HasFloat("Speed", 1.0f));
}

} // namespace skeletal_mesh_animation_graph_tests_file
} // namespace rocks::test
