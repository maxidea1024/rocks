#include "AnimationGraphLayerRig.h"

#include <EngineAssets/ComponentAssetSlots.h>

#include <Base/InitializerList.h>

// 컴포넌트가 레이어를 바꾼다(Docs/Design/AnimationGraph 19.8절): 고르는 때, 묶음, 거부, 수명, 새
// 판, 레이어 안의 레이어, 관성, 슬롯.
namespace rocks::test {
namespace skeletal_mesh_animation_layer_tests_file {

using namespace graph_component_fixture;

// --- 고르기 ---

// 자료가 올 때까지 옛 레이어가 돌고, 자료가 온 다음 갱신에 바뀐다.
TEST(SkeletalMeshLayer_Changes) {
    LayerRig rig;
    REQUIRE(rig.ready && rig.UseUpper() && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(IdleArm) && rig.Chosen(Upper).IsNull());
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    REQUIRE(rifle && rig.ChooseLayer(Upper, RifleAsset) == ErrorCode::None && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(IdleArm) && rig.Chosen(Upper) == RifleAsset);
    REQUIRE(rig.ApplyLayer(Upper, rifle) == ErrorCode::None);
    CHECK(rig.IsArm(IdleArm));
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.IsArm(RifleArm));

    REQUIRE(rig.ResetLayer(Upper) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(IdleArm) && rig.Chosen(Upper).IsNull());
    // 고른 적이 없는 것을 되돌려도 된다.
    CHECK(rig.ResetLayer(Upper));
}

// 마지막에 고른 것만 남는다. 앞에 고른 것의 자료가 늦게 와도 쓰지 않는다.
TEST(SkeletalMeshLayer_TheLastChoiceWins) {
    LayerRig rig;
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    const MutableGraph sword = rig.NewArm(SwordArm, SwordAsset);
    REQUIRE(rig.ready && rifle && sword && rig.UseUpper());
    REQUIRE(rig.ChooseLayer(Upper, RifleAsset) == ErrorCode::None &&
            rig.ChooseLayer(Upper, SwordAsset) == ErrorCode::None);
    CHECK(rig.ApplyLayer(Upper, rifle) == ErrorCode::InvalidArgument);
    CHECK(rig.ApplyLayer(Upper, sword) == ErrorCode::None);
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.IsArm(SwordArm));

    // 쓰고 있는 것을 다시 고르면 기다리던 것을 취소한다.
    REQUIRE(rig.ChooseLayer(Upper, RifleAsset) == ErrorCode::None &&
            rig.ChooseLayer(Upper, SwordAsset) == ErrorCode::None);
    CHECK(rig.Chosen(Upper) == SwordAsset &&
          rig.ApplyLayer(Upper, rifle) == ErrorCode::InvalidArgument);
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.IsArm(SwordArm));
}

TEST(SkeletalMeshLayer_Errors) {
    LayerRig rig;
    REQUIRE(rig.ready);
    CHECK(rig.ChooseLayer("", RifleAsset) == ErrorCode::InvalidArgument);
    CHECK(rig.ChooseLayer(Upper, RifleAsset) == ErrorCode::NotReady);
    const CallNode calls[] = {{Upper, rig.NewArm(IdleArm, IdleAsset)},
                              {"Fixed", rig.NewArm(IdleArm, IdleAsset), false}};
    REQUIRE(rig.UseGraph(rig.NewCaller(calls)));
    for (const StringView path : {Lower, StringView("Fixed"), StringView("Fixed/In"),
                                  StringView("/Upper"), StringView("Lower/Upper")}) {
        CHECK(rig.ChooseLayer(path, RifleAsset) == ErrorCode::NotFound);
        CHECK(rig.Chosen(path).IsNull());
    }

    const auto rifle = rig.GraphReference(RifleAsset);
    SoftObjectRef<AnimationGraph> part(rig.fixture.allocator);
    REQUIRE(part.TryAssign(RifleAsset, "Part"));
    const Name upper = rig.N(Upper);
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        const AnimationLayerChoice twice[] = {{upper, &rifle}, {upper, nullptr}};
        return ErrorOf(c.SetAnimationLayer(upper, part)) == ErrorCode::InvalidArgument &&
               ErrorOf(c.SetAnimationLayers(twice)) == ErrorCode::InvalidArgument &&
               ErrorOf(c.ApplyLoadedAnimationLayer(upper, RifleAsset, {})) ==
                   ErrorCode::InvalidArgument;
    }));
    CHECK(rig.Chosen(Upper).IsNull());
}

// 고른 레이어마다 로드 자리 하나를 쓴다. 같은 것을 다시 고르거나 되돌린 자리는 세지 않는다.
TEST(SkeletalMeshLayer_SlotsAreLimited) {
    constexpr uint32 Limit = ComponentAnimationLayerAssetSlotCount;
    LayerRig rig;
    REQUIRE(rig.ready && rig.UseUpper());
    const auto rifle = rig.GraphReference(RifleAsset);
    Array<AnimationLayerChoice> choices(rig.fixture.allocator);
    for (uint32 index = 0; index < Limit; ++index) {
        StringBuilder<32> path(rig.fixture.allocator);
        path.AppendFormat("Upper/In{}x", index);
        REQUIRE(choices.TryPushBack(AnimationLayerChoice{rig.N(path.View()), &rifle}));
    }

    const auto choose = [&](Span<const AnimationLayerChoice> chosen) noexcept {
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)rig.With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.SetAnimationLayers(chosen));
            return true;
        });
        return error;
    };
    CHECK(choose(choices.View()) == ErrorCode::None);
    CHECK(choose(choices.View()) == ErrorCode::None);
    CHECK(rig.ChooseLayer(Upper, RifleAsset) == ErrorCode::CapacityExceeded);
    CHECK(rig.Chosen(Upper).IsNull());
    // 앞의 것을 되돌리는 자리에 새것이 들어간다.
    const AnimationLayerChoice swapped[] = {{rig.N(Upper), &rifle}, {choices[0].layer, nullptr}};
    CHECK(choose(swapped) == ErrorCode::None && rig.Chosen(Upper) == RifleAsset);
}

// 한 번에 고른 것은 모두 로드된 뒤 함께 바뀐다.
TEST(SkeletalMeshLayer_GroupsChangeTogether) {
    LayerRig rig;
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    const MutableGraph sword = rig.NewArm(SwordArm, SwordAsset);
    const CallNode calls[] = {{Upper, rig.NewArm(IdleArm, IdleAsset)},
                              {Lower, rig.NewArm(IdleArm, IdleAsset)}};
    REQUIRE(rig.ready && rifle && sword && rig.UseGraph(rig.NewCaller(calls)));
    const auto rifleReference = rig.GraphReference(RifleAsset);
    const auto swordReference = rig.GraphReference(SwordAsset);
    const AnimationLayerChoice both[] = {{rig.N(Upper), &rifleReference},
                                         {rig.N(Lower), &swordReference}};
    const auto chooseBoth = [&]() noexcept {
        return rig.With(
            [&](SkeletalMeshComponent& c) noexcept { return c.SetAnimationLayers(both).IsOk(); });
    };
    REQUIRE(chooseBoth() && rig.ApplyLayer(Upper, rifle) == ErrorCode::None &&
            rig.Tick(ShortFrame));
    CHECK(rig.IsArm(IdleArm));
    REQUIRE(rig.ApplyLayer(Lower, sword) == ErrorCode::None && rig.Tick(ShortFrame));
    CHECK(rig.IsArm((RifleArm + SwordArm) * 0.5f));

    // 하나를 따로 다시 고르면 그것만 묶음에서 빠지고 나머지는 기다리지 않는다.
    REQUIRE(rig.ResetLayer(Upper) && rig.ResetLayer(Lower) && rig.Tick(ShortFrame) &&
            rig.IsArm(IdleArm) && chooseBoth() && rig.ApplyLayer(Upper, rifle) == ErrorCode::None &&
            rig.ResetLayer(Lower) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm((RifleArm + IdleArm) * 0.5f));
}

// --- 거부 ---

// 맞지 않는 그래프는 한 번 알리고 버린다. 옛 레이어가 계속 돈다.
TEST(SkeletalMeshLayer_RejectedGraphsKeepTheOldOne) {
    GraphLogCapture capture;
    LayerRig rig;
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    const MutableGraph foreign = rig.NewArm(SwordArm, SwordAsset);
    REQUIRE(capture.ready && rig.ready && rifle && foreign && rig.UseUpper() &&
            rig.UseLayer(Upper, rifle) && rig.Tick(ShortFrame));
    foreign->skeleton = ForeignSkeleton;
    REQUIRE(rig.UseLayer(Upper, foreign) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(RifleArm) && rig.Chosen(Upper) == RifleAsset);
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(capture.Pumped().layerRejected == 1 && capture.Pumped().foreignLayer == 1);
}

// 그래프를 로드하기 전에 고른 없는 레이어는 시작할 때 알리고 버린다.
TEST(SkeletalMeshLayer_UnknownPathsAreDroppedAtTheStart) {
    GraphLogCapture capture;
    LayerRig rig;
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    REQUIRE(capture.ready && rig.ready && rifle && rig.SetGraph() && rig.UseLayer(Lower, rifle));
    CHECK(capture.Pumped().layerRejected == 0 && rig.Chosen(Lower) == RifleAsset);
    REQUIRE(rig.UseUpper());
    CHECK(rig.IsArm(IdleArm) && rig.Chosen(Lower).IsNull());
    CHECK(capture.Pumped().layerRejected == 1);
}

// --- 수명 ---

// 로드하기 전에 고르면 처음부터 그 레이어로 시작한다. 바꾼 것이 아니므로 잇지도 않는다.
TEST(SkeletalMeshLayer_ChosenBeforeTheStart) {
    LayerRig rig;
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    REQUIRE(rig.ready && rifle && rig.SetGraph() && rig.UseLayer(Upper, rifle) &&
            rig.UseUpper(SwitchSeconds));
    CHECK(rig.IsArm(RifleArm));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsArm(RifleArm));
}

// 메시를 바꾸면 그대로 이어지고, 방식을 바꾸면 자료만 놓는다. 다른 그래프를 넣으면 버린다.
TEST(SkeletalMeshLayer_Lifetime) {
    LayerRig rig;
    const MutableGraph main =
        rig.NewCaller(CallNode{Upper, rig.NewArm(IdleArm, IdleAsset)}, GraphAsset);
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    REQUIRE(rig.ready && main && rifle && rig.UseGraph(main) && rig.UseLayer(Upper, rifle) &&
            rig.Tick(ShortFrame));
    REQUIRE(rig.ApplyMesh(HeroAsset));
    CHECK(rig.IsArm(RifleArm));

    REQUIRE(rig.SetPlayMode(AnimationMode::AnimationSingleNode));
    CHECK(rig.Chosen(Upper) == RifleAsset);
    REQUIRE(rig.SetPlayMode(AnimationMode::AnimationGraph) &&
            rig.ApplyGraphError(main) == ErrorCode::None);
    // World에 loader가 없으므로 자료가 다시 올 때까지 기본 레이어다.
    CHECK(rig.IsArm(IdleArm));
    REQUIRE(rig.ApplyLayer(Upper, rifle) == ErrorCode::None && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(RifleArm));

    REQUIRE(rig.UseGraph(main, OtherGraphAsset));
    CHECK(rig.Chosen(Upper).IsNull() && rig.IsArm(IdleArm));
}

// 주 그래프의 새 판에서도 고른 레이어로 시작한다.
TEST(SkeletalMeshLayer_NewMainVersion) {
    GraphLogCapture capture;
    LayerRig rig;
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    REQUIRE(capture.ready && rig.ready && rifle && rig.UseUpper() && rig.UseLayer(Upper, rifle) &&
            rig.Tick(ShortFrame) && rig.UseUpper());
    CHECK(rig.IsArm(RifleArm) && capture.Pumped().layerRejected == 0);
    // 새 판에 레이어가 없으면 한 번 알리고 기억해 둔다.
    REQUIRE(rig.ApplyGraphError(rig.NewArm(IdleArm, GraphAsset)) == ErrorCode::None &&
            rig.Tick(ShortFrame));
    CHECK(rig.IsArm(IdleArm) && rig.Chosen(Upper) == RifleAsset);
    CHECK(capture.Pumped().layerRejected == 1);
    REQUIRE(rig.UseUpper());
    CHECK(rig.IsArm(RifleArm) && capture.Pumped().layerRejected == 1);
}

// 새 판에서 사라진 레이어도 되돌릴 수 있다. 함께 고른 것도 바뀐다.
TEST(SkeletalMeshLayer_MissingLayersCanBeReset) {
    LayerRig rig;
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    const MutableGraph sword = rig.NewArm(SwordArm, SwordAsset);
    REQUIRE(rig.ready && rifle && sword && rig.UseUpper() && rig.UseLayer(Upper, rifle) &&
            rig.Tick(ShortFrame) &&
            rig.ApplyGraphError(rig.NewCaller(CallNode{Lower, rig.NewArm(IdleArm, IdleAsset)})) ==
                ErrorCode::None);
    CHECK(rig.Chosen(Upper) == RifleAsset);
    const auto swordReference = rig.GraphReference(SwordAsset);
    const AnimationLayerChoice both[] = {{rig.N(Upper), nullptr}, {rig.N(Lower), &swordReference}};
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetAnimationLayers(both).IsOk();
    }) && rig.ApplyLayer(Lower, sword) == ErrorCode::None &&
            rig.Tick(ShortFrame));
    CHECK(rig.IsArm(SwordArm) && rig.Chosen(Upper).IsNull());
    CHECK(rig.ChooseLayer(Upper, AssetId{}) == ErrorCode::NotFound);
    REQUIRE(rig.UseUpper());
    CHECK(rig.IsArm(IdleArm));
}

// 거부됐지만 기억하는 레이어는 방식을 바꿨다가 돌아와도 남는다. 다시 알리지도 않는다.
TEST(SkeletalMeshLayer_RememberedAcrossModes) {
    GraphLogCapture capture;
    LayerRig rig;
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    const MutableGraph without = rig.NewArm(IdleArm, GraphAsset);
    REQUIRE(capture.ready && rig.ready && rifle && without && rig.UseUpper() &&
            rig.UseLayer(Upper, rifle) && rig.Tick(ShortFrame) &&
            rig.ApplyGraphError(without) == ErrorCode::None);
    CHECK(capture.Pumped().layerRejected == 1);
    REQUIRE(rig.SetPlayMode(AnimationMode::AnimationSingleNode) &&
            rig.SetPlayMode(AnimationMode::AnimationGraph) &&
            rig.ApplyGraphError(without) == ErrorCode::None &&
            rig.ApplyLayer(Upper, rifle) == ErrorCode::None && rig.Tick(ShortFrame));
    CHECK(rig.Chosen(Upper) == RifleAsset && capture.Pumped().layerRejected == 1);
    REQUIRE(rig.UseUpper());
    CHECK(rig.IsArm(RifleArm));
}

// 레이어의 새 판이 주 그래프의 새 판보다 먼저 와도, 둘 다 온 뒤에는 새 판이 돈다.
TEST(SkeletalMeshLayer_VersionsComeInAnyOrder) {
    GraphLogCapture capture;
    LayerRig rig;
    const MutableGraph next = rig.NewArm(RifleArm, RifleAsset);
    REQUIRE(capture.ready && rig.ready && next &&
            rig.UseGraph(
                rig.NewCaller(CallNode{Upper, rig.NewNamed({}, IdleAsset), true, 0.0f, true})) &&
            rig.UseLayer(Upper, rig.NewNamed({}, RifleAsset)) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(FastestArm));
    // 새 판에는 노드가 주는 Speed가 없다.
    REQUIRE(rig.ApplyLayer(Upper, next) == ErrorCode::None && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(FastestArm) && capture.Pumped().layerRejected == 1);
    REQUIRE(rig.UseUpper());
    CHECK(rig.IsArm(RifleArm) && capture.Pumped().layerRejected == 1);
}

// 고른 그래프의 새 판은 바로 바뀌고, 맞지 않으면 옛 판으로 계속 돈다.
TEST(SkeletalMeshLayer_NewVersions) {
    GraphLogCapture capture;
    LayerRig rig;
    REQUIRE(capture.ready && rig.ready && rig.UseUpper() &&
            rig.UseLayer(Upper, rig.NewArm(RifleArm, RifleAsset)) && rig.Tick(ShortFrame));
    REQUIRE(rig.ApplyLayer(Upper, rig.NewArm(SwordArm, RifleAsset)) == ErrorCode::None &&
            rig.Tick(ShortFrame));
    CHECK(rig.IsArm(SwordArm) && capture.Pumped().layerRejected == 0);

    const MutableGraph foreign = rig.NewArm(IdleArm, RifleAsset);
    REQUIRE(foreign);
    foreign->skeleton = ForeignSkeleton;
    REQUIRE(rig.ApplyLayer(Upper, foreign) == ErrorCode::None && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(SwordArm) && rig.Chosen(Upper) == RifleAsset);
    CHECK(capture.Pumped().layerRejected == 1);
    // 메시를 바꿔 다시 시작해도 옛 판이다.
    REQUIRE(rig.ApplyMesh(HeroAsset));
    CHECK(rig.IsArm(SwordArm) && capture.Pumped().layerRejected == 1);
}

// --- 레이어 안의 레이어 ---

// 지금 없는 안쪽 레이어도 기억했다가, 바깥 레이어가 바뀌어 생길 때마다 넣는다.
TEST(SkeletalMeshLayer_InnerLayersAreRemembered) {
    GraphLogCapture capture;
    LayerRig rig;
    const MutableGraph nest =
        rig.NewCaller(CallNode{Inner, rig.NewArm(IdleArm, IdleAsset)}, NestAsset);
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    const MutableGraph sword = rig.NewArm(SwordArm, SwordAsset);
    REQUIRE(capture.ready && rig.ready && nest && rifle && sword && rig.UseUpper() &&
            rig.UseLayer(UpperInner, rifle) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(IdleArm) && rig.Chosen(UpperInner) == RifleAsset);
    REQUIRE(rig.UseLayer(Upper, nest) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(RifleArm));

    REQUIRE(rig.UseLayer(Upper, sword) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(SwordArm));
    REQUIRE(rig.UseLayer(Upper, nest) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(RifleArm));
    REQUIRE(rig.ResetLayer(UpperInner) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(IdleArm) && capture.Pumped().layerRejected == 0);
}

// 시작할 때는 고른 순서와 상관없이 바깥부터 넣는다.
TEST(SkeletalMeshLayer_OuterLayersStartFirst) {
    LayerRig rig;
    const MutableGraph nest =
        rig.NewCaller(CallNode{Inner, rig.NewArm(IdleArm, IdleAsset)}, NestAsset);
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    REQUIRE(rig.ready && nest && rifle && rig.SetGraph() && rig.UseLayer(UpperInner, rifle) &&
            rig.UseLayer(Upper, nest) && rig.UseUpper());
    CHECK(rig.IsArm(RifleArm));
}

// 바깥 레이어를 로드하는 동안에는 안쪽의 것도 기다린다. 옛 바깥 레이어에 넣었다가 거부되지 않는다.
TEST(SkeletalMeshLayer_InnerLayersWaitForTheOuter) {
    GraphLogCapture capture;
    LayerRig rig;
    const MutableGraph strict =
        rig.NewCaller(CallNode{Inner, rig.NewNamed({}, IdleAsset), true, 0.0f, true}, NestAsset);
    const MutableGraph open =
        rig.NewCaller(CallNode{Inner, rig.NewArm(IdleArm, IdleAsset)}, SwordAsset);
    // strict의 안쪽에는 넣을 수 없다. Speed가 없다.
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    REQUIRE(capture.ready && rig.ready && strict && open && rifle && rig.UseUpper() &&
            rig.UseLayer(Upper, strict) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(FastestArm));
    REQUIRE(rig.ChooseLayer(Upper, SwordAsset) == ErrorCode::None &&
            rig.UseLayer(UpperInner, rifle) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(FastestArm) && rig.Chosen(UpperInner) == RifleAsset);
    REQUIRE(rig.ApplyLayer(Upper, open) == ErrorCode::None && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(RifleArm) && capture.Pumped().layerRejected == 0);
}

// 묶음 둘이 서로의 바깥 레이어를 가져도, 모두 로드되면 바깥부터 들어간다.
TEST(SkeletalMeshLayer_CrossedGroups) {
    GraphLogCapture capture;
    LayerRig rig;
    constexpr AssetId OtherNest{Guid{0x4752415048000000ull, 15}};
    const MutableGraph upperNest =
        rig.NewCaller(CallNode{Inner, rig.NewArm(IdleArm, IdleAsset)}, NestAsset);
    const MutableGraph lowerNest =
        rig.NewCaller(CallNode{Inner, rig.NewArm(IdleArm, IdleAsset)}, OtherNest);
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    const MutableGraph sword = rig.NewArm(SwordArm, SwordAsset);
    const CallNode calls[] = {{Upper, rig.NewArm(IdleArm, IdleAsset)},
                              {Lower, rig.NewArm(IdleArm, IdleAsset)}};
    REQUIRE(capture.ready && rig.ready && upperNest && lowerNest && rifle && sword &&
            rig.UseGraph(rig.NewCaller(calls)));
    const auto choose = [&](StringView outer, AssetId nest, StringView inner,
                            AssetId weapon) noexcept {
        const auto outerGraph = rig.GraphReference(nest);
        const auto innerGraph = rig.GraphReference(weapon);
        const AnimationLayerChoice both[] = {{rig.N(outer), &outerGraph},
                                             {rig.N(inner), &innerGraph}};
        return rig.With(
            [&](SkeletalMeshComponent& c) noexcept { return c.SetAnimationLayers(both).IsOk(); });
    };
    REQUIRE(choose(Upper, NestAsset, "Lower/In", RifleAsset) &&
            choose(Lower, OtherNest, UpperInner, SwordAsset));
    REQUIRE(rig.ApplyLayer(Upper, upperNest) == ErrorCode::None &&
            rig.ApplyLayer("Lower/In", rifle) == ErrorCode::None &&
            rig.ApplyLayer(UpperInner, sword) == ErrorCode::None && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(IdleArm));
    REQUIRE(rig.ApplyLayer(Lower, lowerNest) == ErrorCode::None && rig.Tick(ShortFrame));
    CHECK(rig.IsArm((RifleArm + SwordArm) * 0.5f) && capture.Pumped().layerRejected == 0);
}

// 없는 이름을 쓰는 그래프의 경고는 넣을 곳이 생겼을 때 한 번만 나온다.
TEST(SkeletalMeshLayer_BindingWarningsAreNotRepeated) {
    GraphLogCapture capture;
    LayerRig rig;
    GraphSpec spec;
    spec.slot = "Nowhere";
    const MutableGraph rifle = rig.NewNamed(spec, RifleAsset);
    const MutableGraph sword = rig.NewArm(SwordArm, SwordAsset);
    const MutableGraph nest =
        rig.NewCaller(CallNode{Inner, rig.NewArm(IdleArm, IdleAsset)}, NestAsset);
    REQUIRE(capture.ready && rig.ready && rifle && sword && nest && rig.UseUpper() &&
            rig.UseLayer(UpperInner, rifle) && rig.Tick(ShortFrame));
    CHECK(capture.Pumped().missingName == 0);
    REQUIRE(rig.UseLayer(Upper, nest) && rig.Tick(ShortFrame));
    CHECK(capture.Pumped().missingName == 1);
    REQUIRE(rig.UseLayer(Upper, sword) && rig.Tick(ShortFrame) && rig.UseLayer(Upper, nest) &&
            rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm) && capture.Pumped().missingName == 1);
}

// 시작하기 전이나 끼우기를 기다리는 동안 온 전이 요청은 고른 레이어에 닿는다.
TEST(SkeletalMeshLayer_RequestsReachTheChosenLayer) {
    for (const bool isPlaying : {false, true}) {
        LayerRig rig;
        StateGraphSpec spec;
        spec.takesRequests = true;
        const MutableGraph states = rig.NewStateGraph(spec);
        REQUIRE(rig.ready && states);
        states->asset = RifleAsset;
        REQUIRE(rig.SetGraph() && (!isPlaying || (rig.UseUpper() && rig.Tick(ShortFrame))) &&
                rig.UseLayer(Upper, states) && rig.Request("Go") && (isPlaying || rig.UseUpper()) &&
                rig.Tick(ShortFrame));
        CHECK(rig.IsArm(FastestArm));
    }
}

// --- 관성과 슬롯 ---

// 그래프에 관성 노드가 없으면 컴포넌트가 앞의 자세와 잇는다.
TEST(SkeletalMeshLayer_BlendsWithInertia) {
    LayerRig rig;
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    REQUIRE(rig.ready && rifle && rig.UseUpper(SwitchSeconds) && rig.Tick(HalfBlend) &&
            rig.Tick(HalfBlend) && rig.UseLayer(Upper, rifle) && rig.Tick(HalfBlend));
    CHECK(rig.IsArm(Blended(IdleArm, RifleArm)));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsArm(RifleArm));
}

// 첫 레이어에 관성이 없어도, 바꾼 레이어의 관성은 컴포넌트가 잇는다.
TEST(SkeletalMeshLayer_NewLayersCanNeedInertia) {
    LayerRig rig;
    GraphSpec switching;
    switching.switches = true;
    const MutableGraph layer = rig.NewNamed(switching, RifleAsset);
    REQUIRE(rig.ready && layer && rig.UseUpper() && rig.Tick(HalfBlend) &&
            rig.UseLayer(Upper, layer) && rig.Tick(HalfBlend) && rig.Tick(HalfBlend) &&
            rig.Tick(HalfBlend) && rig.IsArm(CalmArm));
    REQUIRE(rig.Set("Upper/Flag", true) && rig.Tick(HalfBlend));
    CHECK(rig.IsArm(Blended(CalmArm, FastestArm)));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsArm(FastestArm));
}

// 새 레이어의 슬롯은 끼운 뒤에 본다.
TEST(SkeletalMeshLayer_SlotsAreCheckedAfterTheChange) {
    constexpr float PlayedArm = 80.0f;
    GraphLogCapture capture;
    LayerRig rig;
    const MutableGraph withSlot = rig.NewNamed({}, RifleAsset);
    const MutableGraph without = rig.NewArm(SwordArm, SwordAsset);
    const MutableComposition attack = rig.Pose("DefaultGroup", "DefaultSlot", 0.0f, PlayedArm);
    REQUIRE(attack);
    // 시작하자마자 온전히 보인다.
    attack->blendIn.time = 0.0f;
    REQUIRE(capture.ready && rig.ready && withSlot && without && rig.UseUpper() &&
            rig.Tick(ShortFrame) && rig.Apply(Attack, attack));
    REQUIRE(rig.UseLayer(Upper, withSlot) && !rig.Play(Attack).IsNull() && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(PlayedArm) && capture.Pumped().noSlotNode == 0);
    REQUIRE(rig.UseLayer(Upper, without));
    CHECK(capture.Pumped().noSlotNode == 0);
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.IsArm(SwordArm) && capture.Pumped().noSlotNode == 1);

    // 슬롯이 없는 레이어끼리 바꾸면 되풀이하지 않는다. 보였다가 사라지면 다시 알린다.
    REQUIRE(rig.ResetLayer(Upper) && rig.Tick(ShortFrame) && rig.UseLayer(Upper, without) &&
            rig.Tick(ShortFrame));
    CHECK(capture.Pumped().noSlotNode == 1);
    REQUIRE(rig.UseLayer(Upper, withSlot) && rig.Tick(ShortFrame) && rig.UseLayer(Upper, without) &&
            rig.Tick(ShortFrame));
    CHECK(capture.Pumped().noSlotNode == 2);
}

} // namespace skeletal_mesh_animation_layer_tests_file
} // namespace rocks::test
