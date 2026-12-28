#include <Animation/ClipSource.h>
#include <AnimationRuntime/AdditiveEvaluation.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/ClipEvaluation.h>
#include <AnimationRuntime/PoseAdditive.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <AnimationRuntime/RootMotion.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AR4b 시험이다(Docs/Design/AnimationRuntime 7.6.5절): additive 클립 유효성·기준 시간·pose·root
// motion.
namespace rocks::test {
namespace additive_evaluation_tests_file {

constexpr float Tolerance = 1.0e-3f;

bool NearVector(const Vec3& a, const Vec3& b) noexcept {
    return Near(a.x, b.x, Tolerance) && Near(a.y, b.y, Tolerance) && Near(a.z, b.z, Tolerance);
}

bool SameRotation(const Quat& a, const Quat& b) noexcept {
    const float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    return Near(math::Abs(dot), 1.0f, 1.0e-4f);
}

bool NearTransform(const Transform3f& a, const Transform3f& b) noexcept {
    return SameRotation(a.rotation, b.rotation) && NearVector(a.translation, b.translation) &&
           NearVector(a.scale, b.scale);
}

Quat Yaw(float degrees) noexcept {
    return Quat::FromUnitAxisAngle(Vec3::Up(), degrees * math::Pi<float> / 180.0f);
}

Quatd Yawd(double degrees) noexcept {
    return Quatd::FromUnitAxisAngle(Vec3d::Up(), degrees * math::Pi<double> / 180.0);
}

// fixture 선택이다.
struct AdditiveOptions {
    // root 기준 회전(메시·스켈레톤 같음)이다.
    double refRootYaw = 0.0;
    // 참이면 메시 기준이 스켈레톤 기준과 다르다: child 메시 기준 이동 (0, 12, 0), 트랙 없는 본
    // extra(root 자식 — 스켈레톤 (3, 0, 0), 메시 (5, 0, 0))를 더한다.
    bool meshDiffers = false;
    BoneTranslationRetarget childMode = BoneTranslationRetarget::Animation;
};

// 스켈레톤·메시: root → child(스켈레톤 기준 child 이동 (0, 10, 0), root 기준 회전 yaw refRootYaw).
//
// 대상 클립(1 fps, 키 3개, 길이 2초): root 이동 (0, 0, 0) → (10, 0, 0) → (30, 0, 0), root scale
// 1 → 2 → 2, child 회전 항등 → yaw 90 → yaw 90, child scale 1 → 2 → 2.
// 기준 클립(1 fps, 키 2개, 길이 1초): root 이동 (0, 0, 0) → (4, 0, 0), child 회전 항등 → yaw 30.
struct AdditiveAssets {
    explicit AdditiveAssets(const AdditiveOptions& options = {}) noexcept
        : names(allocator), mesh(allocator), skeleton(allocator), target(allocator),
          base(allocator), bones(allocator), targetBinding(allocator), baseBinding(allocator),
          required(allocator), local(allocator), component(allocator), baseLocal(allocator) {
        ready = names.Initialize(NamePoolConfig{}).IsOk() &&
                AddBone("root", NoParentBone, Yawd(options.refRootYaw), Vec3d::Zero(),
                        Vec3d::Zero(), BoneTranslationRetarget::Animation) &&
                AddBone("child", 0, Quatd::Identity(), Vec3d(0.0, 10.0, 0.0),
                        Vec3d(0.0, options.meshDiffers ? 12.0 : 10.0, 0.0), options.childMode);
        if (options.meshDiffers) {
            ready = ready && AddBone("extra", 0, Quatd::Identity(), Vec3d(3.0, 0.0, 0.0),
                                     Vec3d(5.0, 0.0, 0.0), BoneTranslationRetarget::Animation);
        }

        target.sampleRate = FrameRate::TryCreate(1, 1).Value();
        target.sampleCount = 3;
        ClipPlaybackTrack targetRoot(allocator);
        ClipPlaybackTrack targetChild(allocator);
        ready = ready && targetRoot.translation.TryPushBack(Vec3::Zero()) &&
                targetRoot.translation.TryPushBack(Vec3(10.0f, 0.0f, 0.0f)) &&
                targetRoot.translation.TryPushBack(Vec3(30.0f, 0.0f, 0.0f)) &&
                targetRoot.rotation.TryPushBack(Quat::Identity()) &&
                targetRoot.scale.TryPushBack(Vec3::One()) &&
                targetRoot.scale.TryPushBack(Vec3::Splat(2.0f)) &&
                targetRoot.scale.TryPushBack(Vec3::Splat(2.0f)) &&
                targetChild.translation.TryPushBack(Vec3(0.0f, 10.0f, 0.0f)) &&
                targetChild.rotation.TryPushBack(Quat::Identity()) &&
                targetChild.rotation.TryPushBack(Yaw(90.0f)) &&
                targetChild.rotation.TryPushBack(Yaw(90.0f)) &&
                targetChild.scale.TryPushBack(Vec3::One()) &&
                targetChild.scale.TryPushBack(Vec3::Splat(2.0f)) &&
                targetChild.scale.TryPushBack(Vec3::Splat(2.0f)) &&
                target.trackToBone.TryPushBack(0) && target.trackToBone.TryPushBack(1) &&
                target.tracks.TryPushBack(Move(targetRoot)) &&
                target.tracks.TryPushBack(Move(targetChild));
        base.sampleRate = FrameRate::TryCreate(1, 1).Value();
        base.sampleCount = 2;
        ClipPlaybackTrack baseRoot(allocator);
        ClipPlaybackTrack baseChild(allocator);
        ready = ready && baseRoot.translation.TryPushBack(Vec3::Zero()) &&
                baseRoot.translation.TryPushBack(Vec3(4.0f, 0.0f, 0.0f)) &&
                baseRoot.rotation.TryPushBack(Quat::Identity()) &&
                baseRoot.scale.TryPushBack(Vec3::One()) &&
                baseChild.translation.TryPushBack(Vec3(0.0f, 10.0f, 0.0f)) &&
                baseChild.rotation.TryPushBack(Quat::Identity()) &&
                baseChild.rotation.TryPushBack(Yaw(30.0f)) &&
                baseChild.scale.TryPushBack(Vec3::One()) && base.trackToBone.TryPushBack(0) &&
                base.trackToBone.TryPushBack(1) && base.tracks.TryPushBack(Move(baseRoot)) &&
                base.tracks.TryPushBack(Move(baseChild));
        ready = ready && Bind();
    }

    bool AddBone(StringView text, int32 parent, const Quatd& rotation,
                 const Vec3d& skeletonTranslation, const Vec3d& meshTranslation,
                 BoneTranslationRetarget mode) noexcept {
        auto name = names.TryIntern(text);
        if (!name) {
            return false;
        }

        for (BoneHierarchy* hierarchy : {&mesh.bones, &skeleton.bones}) {
            BoneInfo bone(allocator);
            bone.name = name.Value();
            bone.parentIndex = parent;
            if (!hierarchy->bones.TryPushBack(Move(bone)) ||
                !hierarchy->referencePose.TryPushBack(Transform(
                    rotation, hierarchy == &mesh.bones ? meshTranslation : skeletonTranslation,
                    Vec3d::One()))) {
                return false;
            }
        }

        return skeleton.retargetModes.TryPushBack(mode).IsOk();
    }

    bool Bind() noexcept {
        PoseSkeletonReport poseReport(allocator);
        ClipBindingReport targetReport(allocator);
        ClipBindingReport baseReport(allocator);
        if (!BuildPoseSkeleton(mesh, skeleton, bones, poseReport).IsOk() ||
            !BuildClipBinding(bones, skeleton, target, Name{}, targetBinding, targetReport)
                 .IsOk() ||
            !BuildClipBinding(bones, skeleton, base, Name{}, baseBinding, baseReport).IsOk()) {
            return false;
        }

        const bool all = bones.BoneCount() == 2 ? Require({0, 1}) : Require({0, 1, 2});
        return all && local.TryResize(bones.BoneCount()) &&
               component.TryResize(bones.BoneCount()) && baseLocal.TryResize(bones.BoneCount());
    }

    bool Require(std::initializer_list<uint16> list) noexcept {
        lod.Clear();
        for (const uint16 bone : list) {
            if (!lod.TryPushBack(bone)) {
                return false;
            }
        }

        RequiredBonesInput input;
        input.lodRequiredBones = lod.View();
        return BuildRequiredBones(bones, input, required).IsOk();
    }

    AdditiveClipInput Input(AdditiveType type, AdditiveBasePose basePose,
                            int32 frame = 0) const noexcept {
        AdditiveClipInput input;
        input.type = type;
        input.basePose = basePose;
        input.basePoseFrame = frame;
        input.baseBinding = &baseBinding;
        input.basePlayback = &base;
        return input;
    }

    bool Evaluate(const AdditiveClipInput& input, double seconds) noexcept {
        ClipPoseContext context;
        context.seconds = seconds;
        return EvaluateAdditiveClipPose(bones, targetBinding, target, required, context, input,
                                        local.View(), component.View(), baseLocal.View());
    }

    SystemAllocator allocator;
    NamePool names;
    SkeletalMesh mesh;
    Skeleton skeleton;
    ClipPlayback target;
    ClipPlayback base;
    PoseSkeleton bones;
    ClipBinding targetBinding;
    ClipBinding baseBinding;
    RequiredBones required;
    Array<uint16> lod{allocator};
    Array<Transform3f> local;
    Array<Transform3f> component;
    Array<Transform3f> baseLocal;
    bool ready = false;
};

// 유효성: basePose 다섯 가지, 기준 클립 유무, frame 음수.
TEST(AdditiveClip_Validity) {
    AdditiveAssets assets;
    REQUIRE(assets.ready);
    const AdditiveType local = AdditiveType::LocalSpace;
    CHECK(!IsValidAdditive(assets.Input(AdditiveType::None, AdditiveBasePose::RefPose)));
    CHECK(!IsValidAdditive(assets.Input(local, AdditiveBasePose::None)));
    CHECK(IsValidAdditive(assets.Input(local, AdditiveBasePose::RefPose)));
    CHECK(IsValidAdditive(assets.Input(local, AdditiveBasePose::Scaled)));
    CHECK(IsValidAdditive(assets.Input(local, AdditiveBasePose::Frame)));
    CHECK(IsValidAdditive(assets.Input(local, AdditiveBasePose::LocalFrame)));
    CHECK(!IsValidAdditive(assets.Input(local, AdditiveBasePose::Frame, -1)));
    CHECK(!IsValidAdditive(assets.Input(local, AdditiveBasePose::LocalFrame, -1)));

    AdditiveClipInput missing = assets.Input(local, AdditiveBasePose::Scaled);
    missing.basePlayback = nullptr;
    CHECK(!IsValidAdditive(missing));
    missing.basePose = AdditiveBasePose::Frame;
    CHECK(!IsValidAdditive(missing));
    // RefPose·LocalFrame은 기준 클립을 보지 않는다.
    missing.basePose = AdditiveBasePose::RefPose;
    CHECK(IsValidAdditive(missing));
    missing.basePose = AdditiveBasePose::LocalFrame;
    CHECK(IsValidAdditive(missing));
}

// RefPose 기준: 대상(t = 1) − 메시 기준 pose.
TEST(AdditiveClip_RefPose) {
    AdditiveAssets assets;
    REQUIRE(assets.ready);
    REQUIRE(
        assets.Evaluate(assets.Input(AdditiveType::LocalSpace, AdditiveBasePose::RefPose), 1.0));
    CHECK(NearTransform(assets.local[0],
                        Transform3f(Quat::Identity(), Vec3(10.0f, 0.0f, 0.0f), Vec3::One())));
    CHECK(NearTransform(assets.local[1], Transform3f(Yaw(90.0f), Vec3::Zero(), Vec3::One())));
}

// Frame 기준: 기준 시간 = 길이 1 × frame 1 / 키 2 = 0.5초(root (2, 0, 0), child yaw 15). 범위 밖
// frame은 끝(1초)으로 자른다.
TEST(AdditiveClip_FrameBase) {
    AdditiveAssets assets;
    REQUIRE(assets.ready);
    REQUIRE(
        assets.Evaluate(assets.Input(AdditiveType::LocalSpace, AdditiveBasePose::Frame, 1), 1.0));
    CHECK(NearVector(assets.local[0].translation, Vec3(8.0f, 0.0f, 0.0f)));
    CHECK(SameRotation(assets.local[1].rotation, Yaw(75.0f)));
    CHECK(NearVector(assets.local[1].scale, Vec3::One()));
    CHECK(NearVector(assets.local[1].translation, Vec3::Zero()));

    REQUIRE(
        assets.Evaluate(assets.Input(AdditiveType::LocalSpace, AdditiveBasePose::Frame, 9), 1.0));
    CHECK(NearVector(assets.local[0].translation, Vec3(6.0f, 0.0f, 0.0f)));
    CHECK(SameRotation(assets.local[1].rotation, Yaw(60.0f)));
}

// LocalFrame 기준: 이 클립의 frame 1 = 길이 2 × 1 / 키 3 = 2/3초(root 20/3, child 회전은 항등 →
// yaw 90의 2/3 nlerp, scale 5/3).
TEST(AdditiveClip_LocalFrameBase) {
    AdditiveAssets assets;
    REQUIRE(assets.ready);
    AdditiveClipInput input =
        assets.Input(AdditiveType::LocalSpace, AdditiveBasePose::LocalFrame, 1);
    input.baseBinding = nullptr;
    input.basePlayback = nullptr;
    REQUIRE(assets.Evaluate(input, 2.0));
    CHECK(NearVector(assets.local[0].translation, Vec3(30.0f - 20.0f / 3.0f, 0.0f, 0.0f)));
    const Quat yaw90 = Yaw(90.0f);
    constexpr float Alpha = 2.0f / 3.0f;
    const Quat blended(yaw90.x * Alpha, yaw90.y * Alpha, yaw90.z * Alpha,
                       (1.0f - Alpha) + yaw90.w * Alpha);
    const float inverse = 1.0f / math::Sqrt(blended.LengthSquared());
    const Quat baseRotation(blended.x * inverse, blended.y * inverse, blended.z * inverse,
                            blended.w * inverse);
    CHECK(SameRotation(assets.local[1].rotation, yaw90 * baseRotation.Conjugate()));
    CHECK(NearVector(assets.local[1].scale, Vec3::Splat(2.0f / (5.0f / 3.0f) - 1.0f)));
}

// Scaled 기준: 대상 시간 비율로 기준 클립을 읽는다(t = 1 → 0.5초, t = 2 → 1초).
TEST(AdditiveClip_ScaledBase) {
    AdditiveAssets assets;
    REQUIRE(assets.ready);
    const AdditiveClipInput input =
        assets.Input(AdditiveType::LocalSpace, AdditiveBasePose::Scaled);
    REQUIRE(assets.Evaluate(input, 1.0));
    CHECK(NearVector(assets.local[0].translation, Vec3(8.0f, 0.0f, 0.0f)));
    CHECK(SameRotation(assets.local[1].rotation, Yaw(75.0f)));
    REQUIRE(assets.Evaluate(input, 2.0));
    CHECK(NearVector(assets.local[0].translation, Vec3(26.0f, 0.0f, 0.0f)));
    CHECK(SameRotation(assets.local[1].rotation, Yaw(60.0f)));
    // 범위 밖 대상 시간은 비율 1로 자른다.
    REQUIRE(assets.Evaluate(input, 5.0));
    CHECK(NearVector(assets.local[0].translation, Vec3(26.0f, 0.0f, 0.0f)));
}

// 대상 길이가 0이면 Scaled 비율은 0이다(기준 클립 시작).
TEST(AdditiveClip_ScaledZeroLengthTarget) {
    AdditiveAssets assets;
    REQUIRE(assets.ready);
    assets.target.sampleCount = 1;
    // 성분마다 첫 키만 남긴다.
    for (ClipPlaybackTrack& track : assets.target.tracks) {
        while (track.translation.Size() > 1) {
            (void)track.translation.TryPopBack();
        }

        while (track.rotation.Size() > 1) {
            (void)track.rotation.TryPopBack();
        }

        while (track.scale.Size() > 1) {
            (void)track.scale.TryPopBack();
        }
    }

    REQUIRE(assets.target.tracks[0].translation.Size() == 1);
    REQUIRE(assets.Evaluate(assets.Input(AdditiveType::LocalSpace, AdditiveBasePose::Scaled), 0.0));
    CHECK(NearVector(assets.local[0].translation, Vec3::Zero()));
    CHECK(SameRotation(assets.local[1].rotation, Quat::Identity()));
}

// mesh 공간: root 기준 회전 yaw 90이면 child의 mesh 회전 차이는 항등이고 local 차이는 yaw 90이다.
TEST(AdditiveClip_MeshSpace) {
    AdditiveAssets assets({.refRootYaw = 90.0});
    REQUIRE(assets.ready);
    REQUIRE(assets.Evaluate(
        assets.Input(AdditiveType::MeshSpaceRotation, AdditiveBasePose::RefPose), 1.0));
    CHECK(SameRotation(assets.local[0].rotation, Yaw(-90.0f)));
    CHECK(SameRotation(assets.local[1].rotation, Quat::Identity()));
    REQUIRE(
        assets.Evaluate(assets.Input(AdditiveType::LocalSpace, AdditiveBasePose::RefPose), 1.0));
    CHECK(SameRotation(assets.local[1].rotation, Yaw(90.0f)));
}

// 적용 왕복: 기준 pose에 전체 가중으로 더하면 대상 pose다(local·mesh 공간).
TEST(AdditiveClip_ApplyRoundTrip) {
    AdditiveAssets assets({.refRootYaw = 90.0});
    REQUIRE(assets.ready);
    Array<Transform3f> expected(assets.allocator);
    REQUIRE(expected.TryResize(assets.bones.BoneCount()));
    ClipPoseContext context;
    context.seconds = 1.0;
    EvaluateClipPose(assets.bones, assets.targetBinding, assets.target, assets.required, context,
                     expected.View(), assets.component.View());
    for (const AdditiveType type : {AdditiveType::LocalSpace, AdditiveType::MeshSpaceRotation}) {
        REQUIRE(assets.Evaluate(assets.Input(type, AdditiveBasePose::RefPose), 1.0));
        Transform3f pose[] = {assets.bones.ReferenceLocal()[0], assets.bones.ReferenceLocal()[1]};
        AccumulateAdditive(assets.bones, pose, assets.local.View(), 1.0f, type,
                           assets.required.Evaluate());
        CHECK(NearTransform(pose[0], expected[0]));
        CHECK(NearTransform(pose[1], expected[1]));
    }
}

// 유효하지 않으면 평가 목록 칸을 additive 항등으로 쓰고 거짓이다. 목록 밖 칸은 그대로다.
TEST(AdditiveClip_InvalidWritesIdentity) {
    AdditiveAssets assets;
    REQUIRE(assets.ready);
    REQUIRE(assets.Require({0}));
    const Transform3f sentinel(Yaw(10.0f), Vec3(1.0f, 2.0f, 3.0f), Vec3::One());
    assets.local[0] = sentinel;
    assets.local[1] = sentinel;
    AdditiveClipInput input = assets.Input(AdditiveType::LocalSpace, AdditiveBasePose::Scaled);
    input.basePlayback = nullptr;
    CHECK(!assets.Evaluate(input, 1.0));
    CHECK(SameRotation(assets.local[0].rotation, Quat::Identity()));
    CHECK(NearVector(assets.local[0].translation, Vec3::Zero()));
    CHECK(NearVector(assets.local[0].scale, Vec3::Zero()));
    CHECK(NearTransform(assets.local[1], sentinel));
}

// root motion: Scaled 기준이면 기준 root도 움직여 차이 이동은 (10 − 2, 0, 0)이다. 정규화를 끄면
// additive scale에 1을 더한다(시작 0 + 1, 끝 1 + 1 → 상대 2). 유효하지 않으면 additive가 아닌
// 값이다.
TEST(AdditiveClip_RootMotion) {
    AdditiveAssets assets;
    REQUIRE(assets.ready);
    ClipPoseContext context;
    const AdditiveClipInput scaled =
        assets.Input(AdditiveType::LocalSpace, AdditiveBasePose::Scaled);
    const Transform3f moved =
        ExtractRootMotionFromRange(assets.targetBinding, assets.target, 0.0, 1.0, context, &scaled);
    CHECK(NearVector(moved.translation, Vec3(8.0f, 0.0f, 0.0f)));
    CHECK(NearVector(moved.scale, Vec3::One()));

    context.rootMotion.useNormalizedScale = false;
    const AdditiveClipInput refPose =
        assets.Input(AdditiveType::LocalSpace, AdditiveBasePose::RefPose);
    const Transform3f scaledMotion = ExtractRootMotionFromRange(assets.targetBinding, assets.target,
                                                                0.0, 1.0, context, &refPose);
    CHECK(NearVector(scaledMotion.scale, Vec3::Splat(2.0f)));
    CHECK(NearVector(scaledMotion.translation, Vec3(10.0f, 0.0f, 0.0f)));

    AdditiveClipInput invalid = scaled;
    invalid.basePlayback = nullptr;
    const Transform3f plain =
        ExtractRootMotionFromRange(assets.targetBinding, assets.target, 0.0, 1.0, context);
    const Transform3f fallback = ExtractRootMotionFromRange(assets.targetBinding, assets.target,
                                                            0.0, 1.0, context, &invalid);
    CHECK(NearTransform(plain, fallback));

    // 재생 이동도 같은 additive로 조각을 누적한다.
    context.rootMotion.useNormalizedScale = true;
    context.seconds = 0.0;
    const Transform3f played =
        ExtractRootMotion(assets.targetBinding, assets.target, context, 1.0, false, &scaled);
    CHECK(NearVector(played.translation, Vec3(8.0f, 0.0f, 0.0f)));
}

// 메시 기준 ≠ 스켈레톤 기준: 차이는 스켈레톤 기준에 대한 것이고(UE 쿠킹 bake), 트랙 없는 본의
// 차이는 0이다.
TEST(AdditiveClip_SkeletonReference) {
    AdditiveAssets assets({.meshDiffers = true});
    REQUIRE(assets.ready);
    REQUIRE(assets.bones.BoneCount() == 3);
    CHECK(
        NearVector(assets.bones.SkeletonReferenceLocal()[1].translation, Vec3(0.0f, 10.0f, 0.0f)));
    CHECK(NearVector(assets.bones.SkeletonReferenceLocal()[2].translation, Vec3(3.0f, 0.0f, 0.0f)));
    REQUIRE(
        assets.Evaluate(assets.Input(AdditiveType::LocalSpace, AdditiveBasePose::RefPose), 1.0));
    CHECK(NearVector(assets.local[1].translation, Vec3::Zero()));
    CHECK(
        NearTransform(assets.local[2], Transform3f(Quat::Identity(), Vec3::Zero(), Vec3::Zero())));
    // 기준 클립도 bake 평가라 트랙 없는 본은 스켈레톤 기준끼리 빼 0이다.
    REQUIRE(
        assets.Evaluate(assets.Input(AdditiveType::LocalSpace, AdditiveBasePose::Frame, 1), 1.0));
    CHECK(NearVector(assets.local[2].translation, Vec3::Zero()));
}

// 가상 본의 기준도 스켈레톤의 비율로 구한다. 움직이지 않는 순간의 차이는 0이다.
TEST(AdditiveClip_SkeletonReferenceVirtualBone) {
    constexpr uint16 ChildToExtra = 3;
    constexpr uint16 ExtraToVirtual = 4;
    AdditiveAssets assets({.meshDiffers = true});
    REQUIRE(assets.ready);
    const auto addVirtualBone = [&](StringView source, StringView target,
                                    StringView text) noexcept {
        VirtualBone bone;
        bone.sourceBone = assets.names.TryIntern(source).Value();
        bone.targetBone = assets.names.TryIntern(target).Value();
        bone.name = assets.names.TryIntern(text).Value();
        return assets.skeleton.virtualBones.TryPushBack(bone).IsOk();
    };
    REQUIRE(addVirtualBone("child", "extra", "VB child_extra") &&
            addVirtualBone("root", "VB child_extra", "VB root_extra") && assets.Bind());
    REQUIRE(assets.bones.BoneCount() == ExtraToVirtual + 1u);
    const Span<const Transform3f> reference = assets.bones.SkeletonReferenceLocal();
    CHECK(NearVector(reference[ChildToExtra].translation, Vec3(3.0f, -10.0f, 0.0f)));
    CHECK(NearVector(reference[ExtraToVirtual].translation, Vec3(3.0f, 0.0f, 0.0f)));
    CHECK(NearVector(assets.bones.ReferenceLocal()[ChildToExtra].translation,
                     Vec3(5.0f, -12.0f, 0.0f)));

    const Transform3f none(Quat::Identity(), Vec3::Zero(), Vec3::Zero());
    for (const AdditiveType type : {AdditiveType::LocalSpace, AdditiveType::MeshSpaceRotation}) {
        REQUIRE(assets.Evaluate(assets.Input(type, AdditiveBasePose::RefPose), 0.0));
        REQUIRE(assets.required.Contains(ChildToExtra) && assets.required.Contains(ExtraToVirtual));
        CHECK(NearTransform(assets.local[ChildToExtra], none));
        CHECK(NearTransform(assets.local[ExtraToVirtual], none));
    }
}

// 리타깃: OrientAndScale은 additive에 하지 않고, AnimationScaled는 차이 이동에 길이 비(메시 12 ÷
// 스켈레톤 10)를 곱한다. child 트랙 이동 (0, 15, 0) − 스켈레톤 기준 (0, 10, 0) = (0, 5, 0).
TEST(AdditiveClip_Retarget) {
    for (const BoneTranslationRetarget mode :
         {BoneTranslationRetarget::OrientAndScale, BoneTranslationRetarget::AnimationScaled}) {
        AdditiveAssets assets({.meshDiffers = true, .childMode = mode});
        REQUIRE(assets.ready);
        assets.target.tracks[1].translation[0] = Vec3(0.0f, 15.0f, 0.0f);
        REQUIRE(assets.Evaluate(assets.Input(AdditiveType::LocalSpace, AdditiveBasePose::RefPose),
                                1.0));
        const float expected = mode == BoneTranslationRetarget::AnimationScaled ? 6.0f : 5.0f;
        CHECK(NearVector(assets.local[1].translation, Vec3(0.0f, expected, 0.0f)));
    }
}

// AnimationScaled 비는 대상 클립에 트랙이 없는 본에도 곱한다: child 트랙을 지우고 기준 클립 child
// 이동을 (0, 14, 0)으로 두면 차이 (0, 10 − 14, 0) × 1.2 = (0, −4.8, 0).
TEST(AdditiveClip_ScaledUntrackedBone) {
    AdditiveAssets assets(
        {.meshDiffers = true, .childMode = BoneTranslationRetarget::AnimationScaled});
    REQUIRE(assets.ready);
    (void)assets.target.tracks.TryPopBack();
    (void)assets.target.trackToBone.TryPopBack();
    REQUIRE(assets.Bind());
    CHECK(Near(assets.targetBinding.ScaledTranslationRatio(1), 1.2f, Tolerance));
    CHECK(Near(assets.targetBinding.ScaledTranslationRatio(0), 1.0f, Tolerance));
    assets.base.tracks[1].translation[0] = Vec3(0.0f, 14.0f, 0.0f);
    REQUIRE(
        assets.Evaluate(assets.Input(AdditiveType::LocalSpace, AdditiveBasePose::Frame, 0), 1.0));
    CHECK(NearVector(assets.local[1].translation, Vec3(0.0f, -4.8f, 0.0f)));
}

// root 고정(UE additive 고정): Zero는 additive 항등, RefPose는 메시 기준 root − scale 1,
// FirstFrame은 시간 0 차이값 root(Frame 기준 root (2, 0, 0)이면 (−2, 0, 0) — 시간과 상관없음).
TEST(AdditiveClip_RootLock) {
    AdditiveAssets assets({.refRootYaw = 90.0});
    REQUIRE(assets.ready);
    ClipPoseContext context;
    context.seconds = 1.0;
    context.extractRootMotion = true;
    context.rootMotion.enable = true;
    const AdditiveClipInput refPose =
        assets.Input(AdditiveType::LocalSpace, AdditiveBasePose::RefPose);
    const AdditiveClipInput frame =
        assets.Input(AdditiveType::LocalSpace, AdditiveBasePose::Frame, 1);
    auto run = [&](const AdditiveClipInput& input) noexcept {
        return EvaluateAdditiveClipPose(assets.bones, assets.targetBinding, assets.target,
                                        assets.required, context, input, assets.local.View(),
                                        assets.component.View(), assets.baseLocal.View());
    };

    context.rootMotion.rootLock = RootMotionRootLock::Zero;
    REQUIRE(run(refPose));
    CHECK(
        NearTransform(assets.local[0], Transform3f(Quat::Identity(), Vec3::Zero(), Vec3::Zero())));

    context.rootMotion.rootLock = RootMotionRootLock::RefPose;
    REQUIRE(run(frame));
    CHECK(NearTransform(assets.local[0], Transform3f(Yaw(90.0f), Vec3::Zero(), Vec3::Zero())));

    context.rootMotion.rootLock = RootMotionRootLock::FirstFrame;
    for (const double seconds : {1.0, 2.0}) {
        context.seconds = seconds;
        REQUIRE(run(frame));
        CHECK(NearVector(assets.local[0].translation, Vec3(-2.0f, 0.0f, 0.0f)));
        CHECK(NearVector(assets.local[0].scale, Vec3::Zero()));
    }

    // 고정하지 않으면(뽑지 않는 재생) 차이값 root가 시간을 따른다.
    context.extractRootMotion = false;
    context.seconds = 1.0;
    REQUIRE(run(frame));
    CHECK(NearVector(assets.local[0].translation, Vec3(8.0f, 0.0f, 0.0f)));
}

} // namespace additive_evaluation_tests_file
} // namespace rocks::test
