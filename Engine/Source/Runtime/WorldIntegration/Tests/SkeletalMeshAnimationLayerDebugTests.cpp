#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationPostProcessRig.h"

#include <Base/InitializerList.h>
#include <WorldIntegration/Components/AnimationLayerState.h>

// 편집기에 답하는 레이어의 상태 시험이다(Docs/Design/AnimationGraph 27.4절).
namespace rocks::test {
namespace skeletal_mesh_animation_layer_debug_tests_file {

using namespace graph_component_fixture;
using Placement = AnimationLayerPlacement;

constexpr StringView PostLayer = "PostProcess/Style";
constexpr uint8 RifleVersion = 7;

struct LayerDebugRig : PostRig {
    AnimationLayerState StateOf(StringView layer) noexcept {
        const Name path = N(layer);
        AnimationLayerState state;
        CHECK(With([&](SkeletalMeshComponent& c) noexcept {
            state = c.DebugAnimationLayer(path);
            return true;
        }));
        return state;
    }

    bool Is(StringView layer, Placement placement, AssetId playing) noexcept {
        const AnimationLayerState state = StateOf(layer);
        return state.placement == placement && state.playing == playing;
    }

    bool IsRejected(StringView layer, AnimationLayerStatus status, AssetId playing) noexcept {
        const AnimationLayerState state = StateOf(layer);
        return state.placement == Placement::Rejected && state.status == status &&
               state.error == ErrorCode::None && state.playing == playing;
    }

    MutableGraph NewForeign(AssetId asset) noexcept {
        MutableGraph graph = NewArm(SwordArm, asset);
        if (graph) {
            graph->skeleton = ForeignSkeleton;
        }

        return graph;
    }
};

// 고르고, 로드하고, 갱신한 뒤에 돈다. 되돌리면 기본 그래프다.
TEST(SkeletalMeshLayerDebug_Placements) {
    LayerDebugRig rig;
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    REQUIRE(rig.ready && rifle);
    rifle->programHash.bytes[0] = RifleVersion;
    CHECK(rig.Is(Upper, Placement::Default, AssetId{}));
    REQUIRE(rig.UseUpper() && rig.Tick(ShortFrame));
    CHECK(rig.Is(Upper, Placement::Default, IdleAsset));
    CHECK(rig.Is(Lower, Placement::NoSuchLayer, AssetId{}));

    REQUIRE(rig.ChooseLayer(Upper, RifleAsset) == ErrorCode::None);
    CHECK(rig.Is(Upper, Placement::Pending, IdleAsset));
    // 자료가 와도 다음 갱신까지는 옛 것이 돈다.
    REQUIRE(rig.ApplyLayer(Upper, rifle) == ErrorCode::None);
    CHECK(rig.Is(Upper, Placement::Pending, IdleAsset));
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.Is(Upper, Placement::Playing, RifleAsset));
    CHECK(rig.StateOf(Upper).program == rifle->programHash);

    REQUIRE(rig.ResetLayer(Upper) && rig.Tick(ShortFrame));
    CHECK(rig.Is(Upper, Placement::Default, IdleAsset));
}

// 부르기만 하는 노드는 레이어가 아니다.
TEST(SkeletalMeshLayerDebug_CallsAreNotLayers) {
    LayerDebugRig rig;
    REQUIRE(rig.ready &&
            rig.UseGraph(rig.NewCaller(CallNode{Upper, rig.NewArm(IdleArm, IdleAsset), false})) &&
            rig.Tick(ShortFrame));
    CHECK(rig.Is(Upper, Placement::NoSuchLayer, AssetId{}));
}

// 받아들인 적 없이 버린 것의 까닭도 다시 고를 때까지 남는다.
TEST(SkeletalMeshLayerDebug_DroppedChoices) {
    LayerDebugRig rig;
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    const MutableGraph foreign = rig.NewForeign(SwordAsset);
    REQUIRE(rig.ready && rifle && foreign && rig.UseUpper() && rig.UseLayer(Upper, rifle) &&
            rig.Tick(ShortFrame) && rig.UseLayer(Upper, foreign) && rig.Tick(ShortFrame));
    CHECK(rig.IsRejected(Upper, AnimationLayerStatus::Skeleton, RifleAsset));
    CHECK(rig.Chosen(Upper) == RifleAsset);
    // 주 그래프의 새 판이 옛 것을 다시 받아들여도 버린 것의 까닭은 남는다.
    REQUIRE(rig.UseUpper() && rig.Tick(ShortFrame));
    CHECK(rig.IsRejected(Upper, AnimationLayerStatus::Skeleton, RifleAsset));

    REQUIRE(rig.UseLayer(Upper, rifle) && rig.Tick(ShortFrame));
    CHECK(rig.Is(Upper, Placement::Playing, RifleAsset));
    REQUIRE(rig.UseLayer(Upper, foreign) && rig.ResetLayer(Upper) && rig.Tick(ShortFrame));
    CHECK(rig.Is(Upper, Placement::Default, IdleAsset));

    // 다른 주 그래프를 넣으면 잊는다.
    REQUIRE(rig.UseLayer(Upper, foreign));
    CHECK(rig.IsRejected(Upper, AnimationLayerStatus::Skeleton, IdleAsset));
    REQUIRE(rig.UseGraph(rig.NewCaller(CallNode{Upper, rig.NewArm(IdleArm, IdleAsset)}),
                         OtherGraphAsset) &&
            rig.Tick(ShortFrame));
    CHECK(rig.Is(Upper, Placement::Default, IdleAsset));
}

// 받아들인 것의 새 판이 맞지 않으면 옛 판이 돌며 까닭을 답한다. AnimationLayer로는 알 수 없다.
TEST(SkeletalMeshLayerDebug_RejectedVersions) {
    LayerDebugRig rig;
    const MutableGraph next = rig.NewArm(RifleArm, RifleAsset);
    REQUIRE(rig.ready && next);
    next->programHash.bytes[0] = RifleVersion;
    REQUIRE(rig.UseGraph(
                rig.NewCaller(CallNode{Upper, rig.NewNamed({}, IdleAsset), true, 0.0f, true})) &&
            rig.UseLayer(Upper, rig.NewNamed({}, RifleAsset)) && rig.Tick(ShortFrame));
    CHECK(rig.Is(Upper, Placement::Playing, RifleAsset));
    // 새 판에는 노드가 주는 Speed가 없다.
    REQUIRE(rig.ApplyLayer(Upper, next) == ErrorCode::None && rig.Tick(ShortFrame));
    CHECK(rig.IsRejected(Upper, AnimationLayerStatus::MissingParameter, RifleAsset));
    CHECK(rig.StateOf(Upper).name == rig.N("Speed"));
    CHECK(rig.Chosen(Upper) == RifleAsset);
    CHECK(!(rig.StateOf(Upper).program == next->programHash));

    // 주 그래프를 고치면 받아 두었던 새 판이 들어간다.
    REQUIRE(rig.UseUpper() && rig.Tick(ShortFrame));
    CHECK(rig.Is(Upper, Placement::Playing, RifleAsset));
    CHECK(rig.StateOf(Upper).program == next->programHash);
    // 새 주 그래프에 노드가 없다.
    REQUIRE(rig.ApplyGraphError(rig.NewArm(IdleArm, GraphAsset)) == ErrorCode::None &&
            rig.Tick(ShortFrame));
    CHECK(rig.Is(Upper, Placement::NoSuchLayer, AssetId{}));
    REQUIRE(rig.UseUpper() && rig.Tick(ShortFrame));
    CHECK(rig.Is(Upper, Placement::Playing, RifleAsset));
}

TEST(SkeletalMeshLayerDebug_InnerLayers) {
    LayerDebugRig rig;
    const MutableGraph nest =
        rig.NewCaller(CallNode{Inner, rig.NewArm(IdleArm, IdleAsset)}, NestAsset);
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    REQUIRE(rig.ready && nest && rifle && rig.UseUpper() && rig.UseLayer(UpperInner, rifle) &&
            rig.Tick(ShortFrame));
    CHECK(rig.Is(UpperInner, Placement::NoSuchLayer, AssetId{}));
    REQUIRE(rig.UseLayer(Upper, nest) && rig.Tick(ShortFrame));
    CHECK(rig.Is(UpperInner, Placement::Playing, RifleAsset));
    REQUIRE(rig.ResetLayer(Upper) && rig.Tick(ShortFrame));
    CHECK(rig.Is(UpperInner, Placement::NoSuchLayer, AssetId{}));
}

TEST(SkeletalMeshLayerDebug_PostProcess) {
    LayerDebugRig rig;
    PostSpec layered;
    layered.hasLayer = true;
    const MutableGraph post = rig.NewPost(layered);
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    REQUIRE(rig.ready && post && rifle && rig.UseUpper() && rig.Tick(ShortFrame));
    CHECK(rig.Is(PostLayer, Placement::NoSuchLayer, AssetId{}));
    REQUIRE(rig.UsePost(post) && rig.UseLayer(PostLayer, rifle) && rig.Tick(ShortFrame));
    CHECK(rig.Is(PostLayer, Placement::Playing, RifleAsset));
    CHECK(rig.Is(Upper, Placement::Default, IdleAsset));
    REQUIRE(rig.UseLayer(PostLayer, rig.NewForeign(SwordAsset)) && rig.Tick(ShortFrame));
    CHECK(rig.IsRejected(PostLayer, AnimationLayerStatus::Skeleton, RifleAsset));
}

} // namespace skeletal_mesh_animation_layer_debug_tests_file
} // namespace rocks::test

#endif // ROCKS_WITH_EDITOR_DATA
