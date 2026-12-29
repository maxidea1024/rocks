#include "AnimationGraphPlayTestScene.h"

#include <Animation/BranchFilter.generated.h>
#include <Animation/BranchFilter.h>
#include <AnimationGraph/Nodes/AnimationLayeredBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayeredBlendProperties.h>
#include <AnimationGraph/Nodes/AnimationPoseLayer.generated.h>
#include <AnimationGraph/Nodes/AnimationPoseLayer.h>
#include <AnimationRuntime/BoneMask.h>
#include <AnimationRuntime/PerBoneBlendScratch.h>
#include <AnimationRuntime/PoseBlendPerBone.h>

// 본별 섞기다(Docs/Design/AnimationGraph 14.8절).
namespace animation_graph_layer_tests {

using namespace animation_graph_play_test;

// 층 하나의 설정이다. 둘 가운데 하나를 쓴다.
struct Layer {
    StringView branch;
    StringView mask;
};

struct LayerOptions {
    bool meshSpaceRotation = false;
    bool rootSpaceRotation = false;
    bool meshSpaceScale = false;
    AnimationLayerCurveBlend curveBlend = AnimationLayerCurveBlend::Override;
};

// 바탕은 클립 0, 층은 클립 1부터다. 층마다 가중 파라미터가 하나 있다.
struct LayerScene : PlayScene {
    LayerScene() noexcept : weights(Memory()) {
    }

    bool Build(std::initializer_list<Layer> layers, const LayerOptions& options = {}) noexcept {
        Array<Array<uint8>> records(Memory());
        bool usesMasks = false;
        for (const Layer& layer : layers) {
            usesMasks = usesMasks || !layer.mask.IsEmpty();
            CHECK(records.TryPushBack(LayerRecord(layer)));
            CHECK(weights.TryPushBack(Float(LayerNames[weights.Size()], 1.0f)));
        }

        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(AnimationLayeredBlendNodeKey, {});
        // 층의 수만큼 입력을 넣는다. 바탕이 처음이다.
        AnimationProgramPose& node = t.tables.poses.Last();
        node.poses = {static_cast<uint32>(t.tables.poseInputs.Size()),
                      static_cast<uint32>(layers.size()) + 1};
        for (uint32 input = 0; input < node.poses.count; ++input) {
            CHECK(t.tables.poseInputs.TryPushBack(2 + input));
        }

        node.inputs = {static_cast<uint32>(t.tables.valueInputs.Size()),
                       static_cast<uint32>(layers.size())};
        CHECK(t.tables.valueInputs.TryAppend(weights.View()));
        Properties<AnimationLayeredBlendProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteRecordArray("layers", GeneratedType<AnimationPoseLayer>::Schema(),
                                           records.View()) &&
                   writer.WriteEnum("mode", usesMasks ? AnimationLayerMode::Mask
                                                      : AnimationLayerMode::Branch) &&
                   writer.WriteBool("meshSpaceRotation", options.meshSpaceRotation) &&
                   writer.WriteBool("rootSpaceRotation", options.rootSpaceRotation) &&
                   writer.WriteBool("meshSpaceScale", options.meshSpaceScale) &&
                   writer.WriteEnum("curveBlend", options.curveBlend);
        });
        for (uint32 clip = 0; clip <= layers.size(); ++clip) {
            (void)PlayClip(clip);
        }

        return Start();
    }

    Array<uint8> LayerRecord(const Layer& layer) noexcept {
        Array<Array<uint8>> branches(Memory());
        if (!layer.branch.IsEmpty()) {
            CHECK(
                branches.TryPushBack(Record<BranchFilter>([&](NodePropertyWriter& writer) noexcept {
                    return writer.WriteText("boneName", layer.branch).IsOk();
                })));
        }

        return Record<AnimationPoseLayer>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteRecordArray("branches", GeneratedType<BranchFilter>::Schema(),
                                           branches.View()) &&
                   writer.WriteText("mask", layer.mask);
        });
    }

    // tip의 이동이 늘 (x, 10, 0)인 클립이다.
    bool AddTipHold(float x) noexcept {
        const Vec3 at(x, 10.0f, 0.0f);
        return clips.AddClip(FrameRate::TryCreate(1, 1).Value(), Tip, at, at);
    }

    // 클립에 tip의 이동을 더한다.
    bool MoveTip(uint32 clip, float x) noexcept {
        const Vec3 at(x, 10.0f, 0.0f);
        ClipPlaybackTrack track(Memory());
        ClipPlayback& playback = clips.Clip(clip).playback;
        return track.translation.TryPushBack(at) && track.translation.TryPushBack(at) &&
               track.rotation.TryPushBack(Quat::Identity()) &&
               track.rotation.TryPushBack(Quat::Identity()) &&
               track.scale.TryPushBack(Vec3::One()) && playback.trackToBone.TryPushBack(Tip) &&
               playback.tracks.TryPushBack(Move(track));
    }

    bool AddMask(StringView name, StringView bone, float scale) noexcept {
        AnimationBoneMask mask(Memory());
        mask.name = N(name);
        return mask.entries.TryPushBack(BlendMaskEntry{N(bone), scale}) &&
               masks.TryPushBack(Move(mask));
    }

    bool LinkCurve(StringView curve, uint16 bone) noexcept {
        return boneCurves.TryPushBack(AnimationBoneCurve{N(curve), bone}).IsOk();
    }

    float Curve(StringView name) noexcept {
        return poseChannels.curves.Get(N(name), -1.0f);
    }

    static constexpr StringView LayerNames[] = {"First", "Second", "Third"};
    Array<AnimationValueRef> weights;
};

TEST(AnimationGraphLayer_CoversTheBranch) {
    LayerScene scene;
    REQUIRE(scene.ready && scene.AddHold(2.0f) && scene.AddTipHold(6.0f) &&
            scene.Build({{"tip", {}}}));
    CHECK(scene.Slide(0.1) == 2.0f && Near(scene.X(Tip), 6.0f, PlayTolerance));
    scene.Set(scene.weights[0], 0.5f);
    CHECK(scene.Slide(0.1) == 2.0f && Near(scene.X(Tip), 3.0f, PlayTolerance));
    // 층을 쓰지 않으면 바탕이 그대로 지나간다.
    scene.Set(scene.weights[0], 0.0f);
    CHECK(scene.Slide(0.1) == 2.0f && scene.X(Tip) == 0.0f);
    // 가중은 0에서 1로 자른다.
    scene.Set(scene.weights[0], 9.0f);
    CHECK(scene.Slide(0.1) == 2.0f && Near(scene.X(Tip), 6.0f, PlayTolerance));
    CHECK(scene.BuffersAreFree() && scene.binding->Warnings().IsEmpty());
}

TEST(AnimationGraphLayer_TheLastLayerWins) {
    LayerScene scene;
    // 앞의 층은 tip도 5로 움직인다.
    REQUIRE(scene.ready && scene.AddHold(2.0f) && scene.AddHold(4.0f) && scene.MoveTip(1, 5.0f) &&
            scene.AddTipHold(6.0f) && scene.Build({{"child", {}}, {"tip", {}}}));
    CHECK(Near(scene.Slide(0.1), 4.0f, PlayTolerance) && Near(scene.X(Tip), 6.0f, PlayTolerance));
    // 뒤의 층을 꺼도 그 본을 앞의 층에 주지 않는다.
    scene.Set(scene.weights[1], 0.0f);
    CHECK(Near(scene.Slide(0.1), 4.0f, PlayTolerance) && Near(scene.X(Tip), 0.0f, PlayTolerance));
    scene.Set(scene.weights[0], 0.0f);
    scene.Set(scene.weights[1], 1.0f);
    CHECK(Near(scene.Slide(0.1), 2.0f, PlayTolerance) && Near(scene.X(Tip), 6.0f, PlayTolerance));
}

TEST(AnimationGraphLayer_UsesTheMask) {
    LayerScene scene;
    REQUIRE(scene.ready && scene.AddHold(2.0f) && scene.AddHold(10.0f) &&
            scene.AddMask("Half", "child", 0.5f) && scene.Build({{{}, "Half"}}));
    CHECK(Near(scene.Slide(0.1), 6.0f, PlayTolerance));
    scene.Set(scene.weights[0], 0.5f);
    CHECK(Near(scene.Slide(0.1), 4.0f, PlayTolerance));
    CHECK(scene.binding->Warnings().IsEmpty());
}

TEST(AnimationGraphLayer_WarnsAboutMissingNames) {
    LayerScene masked;
    REQUIRE(masked.ready && masked.AddHold(2.0f) && masked.AddHold(10.0f) &&
            masked.Build({{{}, "Nothing"}}));
    CHECK(Near(masked.Slide(0.1), 2.0f, PlayTolerance));
    const Span<const AnimationGraphWarning> masks = masked.binding->Warnings();
    REQUIRE(masks.Size() == 1);
    CHECK(masks[0].kind == AnimationGraphWarningKind::MissingMask && masks[0].index == 1 &&
          masks[0].name == masked.N("Nothing"));

    LayerScene branched;
    REQUIRE(branched.ready && branched.AddHold(2.0f) && branched.AddHold(10.0f) &&
            branched.Build({{"tail", {}}}));
    CHECK(Near(branched.Slide(0.1), 2.0f, PlayTolerance));
    const Span<const AnimationGraphWarning> bones = branched.binding->Warnings();
    REQUIRE(bones.Size() == 1);
    CHECK(bones[0].kind == AnimationGraphWarningKind::MissingBone && bones[0].index == 1 &&
          bones[0].name == branched.N("tail"));
}

// 바탕에서는 root가, 층에서는 child가 돈다. 부른 함수와 bit까지 같다.
void CheckSpace(const LayerOptions& options, PerBoneBlendFlags flags) noexcept {
    LayerScene scene;
    const FrameRate rate = FrameRate::TryCreate(1, 1).Value();
    REQUIRE(scene.ready &&
            scene.clips.AddClip(rate, Root, Vec3::Zero(), Vec3(1.0f, 2.0f, 3.0f),
                                Quat(0.0f, 0.0f, 0.70710678f, 0.70710678f)) &&
            scene.clips.AddClip(rate, Child, Vec3(0.0f, 10.0f, 0.0f), Vec3(4.0f, 0.0f, 0.0f),
                                Quat(0.6f, 0.0f, 0.0f, 0.8f)) &&
            scene.Build({{"child", {}}}, options));
    constexpr float Weights[] = {0.75f};
    scene.Set(scene.weights[0], Weights[0]);
    REQUIRE(scene.Update(0.5) && scene.Evaluate());

    Array<Transform3f> base(scene.Memory());
    Array<Transform3f> layer(scene.Memory());
    Array<Transform3f> expected(scene.Memory());
    scene.EvaluateClip(0, 0.5, base);
    scene.EvaluateClip(1, 0.5, layer);
    REQUIRE(expected.TryResize(PlayBoneCount));
    BranchFilter branch;
    branch.boneName = scene.N("child");
    const Span<const BranchFilter> branches[] = {Span<const BranchFilter>(&branch, 1)};
    Array<BoneMaskWeight> skeletonWeights(scene.Memory());
    REQUIRE(CreateBranchMaskWeights(*scene.skeletonBones, branches, skeletonWeights));
    BoneMaskWeight mapped[PlayBoneCount];
    BoneMaskWeight desired[PlayBoneCount];
    MapMaskWeightsToPose(*scene.skeletonBones, scene.clips.bones, skeletonWeights.View(), mapped);
    UpdateDesiredBoneWeights(mapped, Weights, desired);
    const Span<const Transform3f> layers[] = {layer.View()};
    float maxWeights[] = {0.0f};
    PerBoneBlendScratch scratch(scene.Memory());
    REQUIRE(BlendPosesPerBoneFilter(scene.clips.bones, base.View(), layers, desired, flags,
                                    scene.clips.required.Evaluate(), expected.View(), maxWeights,
                                    scratch));
    CHECK(scene.SameNormalized(expected));
}

TEST(AnimationGraphLayer_BlendSpaces) {
    LayerOptions options;
    CheckSpace(options, PerBoneBlendFlags::None);
    // 메시 공간을 켜야 듣는다.
    options.rootSpaceRotation = true;
    CheckSpace(options, PerBoneBlendFlags::None);
    options.meshSpaceRotation = true;
    CheckSpace(options, PerBoneBlendFlags::RootSpaceRotation);
    options.rootSpaceRotation = false;
    CheckSpace(options, PerBoneBlendFlags::MeshSpaceRotation);
    options.meshSpaceScale = true;
    CheckSpace(options, PerBoneBlendFlags::MeshSpaceRotation | PerBoneBlendFlags::MeshSpaceScale);
}

TEST(AnimationGraphLayer_LinkedCurvesFollowTheBone) {
    LayerScene scene;
    REQUIRE(scene.ready && scene.AddHold(0.0f) && scene.AddHold(0.0f) &&
            scene.clips.AddCurve(0, "Tip", 1.0f, 1.0f) &&
            scene.clips.AddCurve(0, "Free", 2.0f, 2.0f) &&
            scene.clips.AddCurve(0, "Shared", 3.0f, 3.0f) &&
            scene.clips.AddCurve(1, "Shared", 5.0f, 5.0f) && scene.LinkCurve("Tip", Tip) &&
            scene.LinkCurve("Shared", Root) && scene.LinkCurve("Shared", Tip) &&
            scene.Build({{"child", {}}}));
    REQUIRE(scene.Update(0.1) && scene.Evaluate());
    // tip은 층의 것이고 층에는 그 커브가 없다.
    CHECK(scene.Curve("Tip") == -1.0f);
    CHECK(Near(scene.Curve("Free"), 2.0f, PlayTolerance));
    // 가중이 있는 첫 본의 층이 갖는다.
    CHECK(Near(scene.Curve("Shared"), 5.0f, PlayTolerance));
    // 층을 쓰지 않는 동안에는 바탕의 것이다.
    scene.Set(scene.weights[0], 0.0f);
    REQUIRE(scene.Update(0.1) && scene.Evaluate());
    CHECK(scene.Curve("Tip") == 1.0f && scene.Curve("Shared") == 3.0f);
}

TEST(AnimationGraphLayer_OnlyOneLayerIsOff) {
    LayerScene scene;
    REQUIRE(scene.ready && scene.AddHold(0.0f) && scene.AddHold(0.0f) && scene.AddHold(0.0f) &&
            scene.clips.AddCurve(0, "Tip", 1.0f, 1.0f) &&
            scene.clips.AddCurve(1, "Tip", 2.0f, 2.0f) &&
            scene.clips.AddCurve(2, "Tip", 3.0f, 3.0f) && scene.LinkCurve("Tip", Tip) &&
            scene.Build({{"child", {}}, {"tip", {}}}));
    REQUIRE(scene.Update(0.1) && scene.Evaluate());
    CHECK(Near(scene.Curve("Tip"), 3.0f, PlayTolerance));
    scene.Set(scene.weights[0], 0.0f);
    REQUIRE(scene.Update(0.1) && scene.Evaluate());
    CHECK(Near(scene.Curve("Tip"), 3.0f, PlayTolerance));
    // tip을 덮은 층이 꺼지면 앞의 층이 아니라 바탕의 것이다.
    scene.Set(scene.weights[0], 1.0f);
    scene.Set(scene.weights[1], 0.0f);
    REQUIRE(scene.Update(0.1) && scene.Evaluate());
    CHECK(Near(scene.Curve("Tip"), 1.0f, PlayTolerance));
}

TEST(AnimationGraphLayer_TooManyLayersAreRefused) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(0.0f));
    constexpr uint32 TooMany = 65;
    Array<Array<uint8>> layers(scene.Memory());
    for (uint32 layer = 0; layer < TooMany; ++layer) {
        REQUIRE(layers.TryPushBack(
            scene.Record<AnimationPoseLayer>([](NodePropertyWriter&) noexcept { return true; })));
    }

    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.t.Pose(AnimationLayeredBlendNodeKey, {2});
    scene.Properties<AnimationLayeredBlendProperties>([&](NodePropertyWriter& writer) noexcept {
        return writer.WriteRecordArray("layers", GeneratedType<AnimationPoseLayer>::Schema(),
                                       layers.View());
    });
    (void)scene.PlayClip(0);
    const auto bound = scene.Bind(scene.Memory());
    CHECK(!bound && bound.Error() == ErrorCode::CorruptData);
}

TEST(AnimationGraphLayer_CurveBlendOption) {
    LayerOptions options;
    options.curveBlend = AnimationLayerCurveBlend::UseBasePose;
    LayerScene scene;
    REQUIRE(scene.ready && scene.AddHold(0.0f) && scene.AddHold(0.0f) &&
            scene.clips.AddCurve(0, "Smile", 1.0f, 1.0f) &&
            scene.clips.AddCurve(1, "Smile", 3.0f, 3.0f) && scene.Build({{"tip", {}}}, options));
    REQUIRE(scene.Update(0.1) && scene.Evaluate());
    CHECK(Near(scene.Curve("Smile"), 1.0f, PlayTolerance));
}

} // namespace animation_graph_layer_tests
