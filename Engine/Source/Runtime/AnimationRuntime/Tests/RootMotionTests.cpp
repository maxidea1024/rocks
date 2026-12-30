#include <Animation/ClipSource.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RootMotion.h>
#include <AnimationRuntime/RootMotionAccumulator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AR3 시험이다(Docs/Design/AnimationRuntime 6.4절): 구간 이동·재생 이동·누적.
namespace rocks::test {
namespace root_motion_tests_file {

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

// 스켈레톤·메시: root → child. 클립: 1 fps, 키 3개(길이 2초), root 트랙 이동 (0, 0, 0) → (10, 0,
// 0) → (30, 0, 0), 회전 항등 → yaw 90 → yaw 90, scale 1 → 2 → 2.
struct RootAssets {
    RootAssets() noexcept
        : names(allocator), mesh(allocator), skeleton(allocator), playback(allocator),
          bones(allocator), binding(allocator) {
        ready = names.Initialize(NamePoolConfig{}).IsOk() && AddBone("root", NoParentBone) &&
                AddBone("child", 0);
        playback.sampleRate = FrameRate::TryCreate(1, 1).Value();
        playback.sampleCount = 3;
        ClipPlaybackTrack track(allocator);
        ready = ready && track.translation.TryPushBack(Vec3::Zero()) &&
                track.translation.TryPushBack(Vec3(10.0f, 0.0f, 0.0f)) &&
                track.translation.TryPushBack(Vec3(30.0f, 0.0f, 0.0f)) &&
                track.rotation.TryPushBack(Quat::Identity()) &&
                track.rotation.TryPushBack(Yaw(90.0f)) && track.rotation.TryPushBack(Yaw(90.0f)) &&
                track.scale.TryPushBack(Vec3::One()) &&
                track.scale.TryPushBack(Vec3::Splat(2.0f)) &&
                track.scale.TryPushBack(Vec3::Splat(2.0f)) && playback.trackToBone.TryPushBack(0) &&
                playback.tracks.TryPushBack(Move(track));
    }

    bool AddBone(StringView text, int32 parent) noexcept {
        auto name = names.TryIntern(text);
        if (!name) {
            return false;
        }

        for (BoneHierarchy* hierarchy : {&mesh.bones, &skeleton.bones}) {
            BoneInfo bone(allocator);
            bone.name = name.Value();
            bone.parentIndex = parent;
            if (!hierarchy->bones.TryPushBack(Move(bone)) ||
                !hierarchy->referencePose.TryPushBack(
                    Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d::One()))) {
                return false;
            }
        }

        return skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation).IsOk();
    }

    bool Bind() noexcept {
        PoseSkeletonReport poseReport(allocator);
        ClipBindingReport report(allocator);
        return BuildPoseSkeleton(mesh, skeleton, bones, poseReport).IsOk() &&
               BuildClipBinding(bones, skeleton, playback, Name{}, binding, report).IsOk();
    }

    SystemAllocator allocator;
    NamePool names;
    SkeletalMesh mesh;
    Skeleton skeleton;
    ClipPlayback playback;
    PoseSkeleton bones;
    ClipBinding binding;
    bool ready = false;
};

// 구간: 손 계산(전진 + 회전 root), 시작 회전 기준 상대.
TEST(RootMotion_Range) {
    RootAssets assets;
    REQUIRE(assets.ready && assets.Bind());
    ClipPoseContext context;
    const Transform3f first =
        ExtractRootMotionFromRange(assets.binding, assets.playback, 0.0, 1.0, context);
    CHECK(NearVector(first.translation, Vec3(10.0f, 0.0f, 0.0f)));
    CHECK(SameRotation(first.rotation, Yaw(90.0f)));
    CHECK(NearVector(first.scale, Vec3::One()));
    // 1 → 2: 시작 회전 yaw 90 기준으로 (20, 0, 0)은 (0, −20, 0).
    const Transform3f second =
        ExtractRootMotionFromRange(assets.binding, assets.playback, 1.0, 2.0, context);
    CHECK(NearVector(second.translation, Vec3(0.0f, -20.0f, 0.0f)));
    CHECK(SameRotation(second.rotation, Quat::Identity()));
    // 정규화 끔: scale 1 → 2.
    context.rootMotion.useNormalizedScale = false;
    const Transform3f scaled =
        ExtractRootMotionFromRange(assets.binding, assets.playback, 0.0, 1.0, context);
    CHECK(NearVector(scaled.scale, Vec3::Splat(2.0f)));
}

// 스켈레톤 기준 root가 yaw 90이면 component 공간 이동은 (0, 10, 0)이다.
TEST(RootMotion_RangeRootReference) {
    RootAssets assets;
    REQUIRE(assets.ready);
    assets.skeleton.bones.referencePose[0] = Transform(
        Quatd::FromUnitAxisAngle(Vec3d::Up(), math::Pi<double> / 2.0), Vec3d::Zero(), Vec3d::One());
    REQUIRE(assets.Bind());
    CHECK(SameRotation(assets.binding.RootToComponent().rotation, Yaw(-90.0f)));
    ClipPoseContext context;
    const Transform3f moved =
        ExtractRootMotionFromRange(assets.binding, assets.playback, 0.0, 1.0, context);
    CHECK(NearVector(moved.translation, Vec3(0.0f, 10.0f, 0.0f)));
    CHECK(SameRotation(moved.rotation, Yaw(90.0f)));
}

// 기준 root 뒤에 이으면 root 본의 자리이고, 두 시간의 차이가 구간의 움직임이다.
TEST(RootMotion_RootTransform) {
    for (const bool normalizesScale : {true, false}) {
        RootAssets assets;
        REQUIRE(assets.ready);
        assets.skeleton.bones.referencePose[0] =
            Transform(Quatd::FromUnitAxisAngle(Vec3d::Up(), math::Pi<double> / 2.0),
                      Vec3d(3.0, 4.0, 5.0), Vec3d::One());
        REQUIRE(assets.Bind());
        ClipPoseContext context;
        context.rootMotion.useNormalizedScale = normalizesScale;
        const auto at = [&](double seconds) noexcept {
            return ExtractRootTransform(assets.binding, assets.playback, seconds, context);
        };
        const Transform3f bone =
            Transform3f::MultiplyDiscardShear(assets.binding.RootReference(), at(1.0));
        CHECK(NearVector(bone.translation, Vec3(10.0f, 0.0f, 0.0f)) &&
              SameRotation(bone.rotation, Yaw(90.0f)) &&
              NearVector(bone.scale, normalizesScale ? Vec3::One() : Vec3::Splat(2.0f)));
        CHECK(NearTransform(
            at(2.0).RelativeToDiscardShear(at(0.5)),
            ExtractRootMotionFromRange(assets.binding, assets.playback, 0.5, 2.0, context)));
    }

    // root 트랙이 없으면 움직이지 않은 자리다.
    RootAssets still;
    REQUIRE(still.ready);
    still.playback.trackToBone[0] = 1;
    REQUIRE(still.Bind());
    CHECK(NearTransform(ExtractRootTransform(still.binding, still.playback, 1.5, ClipPoseContext()),
                        Transform3f::Identity()));
}

// root 트랙이 없으면 이동이 없다.
TEST(RootMotion_NoRootTrack) {
    RootAssets assets;
    REQUIRE(assets.ready);
    assets.playback.trackToBone[0] = 1;
    REQUIRE(assets.Bind());
    REQUIRE(assets.binding.RootTrack() == -1);
    ClipPoseContext context;
    CHECK(NearTransform(ExtractRootMotion(assets.binding, assets.playback, context, 1.5, true),
                        Transform3f::Identity()));
}

// 재생: delta 0, 앞·역재생, 끝 넘김(반복 끔·켬), 여러 번 넘김, 길이 0.
TEST(RootMotion_Playback) {
    RootAssets assets;
    REQUIRE(assets.ready && assets.Bind());
    const ClipBinding& binding = assets.binding;
    const ClipPlayback& playback = assets.playback;
    ClipPoseContext context;
    CHECK(NearTransform(ExtractRootMotion(binding, playback, context, 0.0, true),
                        Transform3f::Identity()));
    CHECK(NearTransform(ExtractRootMotion(binding, playback, context, 1.0, false),
                        ExtractRootMotionFromRange(binding, playback, 0.0, 1.0, context)));
    // 역재생 2 → 1: 시작 회전 yaw 90 기준으로 (−20, 0, 0)은 (0, 20, 0).
    context.seconds = 2.0;
    const Transform3f backwards = ExtractRootMotion(binding, playback, context, -1.0, false);
    CHECK(NearVector(backwards.translation, Vec3(0.0f, 20.0f, 0.0f)));

    // 1.5에서 1.0: 반복 끔은 끝에서 멈추고, 켬은 0 → 0.5를 이어 누적한다.
    context.seconds = 1.5;
    const Transform3f tail = ExtractRootMotionFromRange(binding, playback, 1.5, 2.0, context);
    CHECK(NearTransform(ExtractRootMotion(binding, playback, context, 1.0, false), tail));
    RootMotionAccumulator expected;
    expected.Accumulate(tail);
    expected.Accumulate(ExtractRootMotionFromRange(binding, playback, 0.0, 0.5, context));
    CHECK(NearTransform(ExtractRootMotion(binding, playback, context, 1.0, true),
                        expected.Transform()));

    // 0에서 5: 0 → 2, 0 → 2, 0 → 1.
    context.seconds = 0.0;
    const Transform3f whole = ExtractRootMotionFromRange(binding, playback, 0.0, 2.0, context);
    RootMotionAccumulator wraps;
    wraps.Accumulate(whole);
    wraps.Accumulate(whole);
    wraps.Accumulate(ExtractRootMotionFromRange(binding, playback, 0.0, 1.0, context));
    CHECK(
        NearTransform(ExtractRootMotion(binding, playback, context, 5.0, true), wraps.Transform()));

    // 역재생 넘김: 0.5에서 −1 → 0.5 → 0, 2 → 1.5.
    context.seconds = 0.5;
    RootMotionAccumulator reverse;
    reverse.Accumulate(ExtractRootMotionFromRange(binding, playback, 0.5, 0.0, context));
    reverse.Accumulate(ExtractRootMotionFromRange(binding, playback, 2.0, 1.5, context));
    CHECK(NearTransform(ExtractRootMotion(binding, playback, context, -1.0, true),
                        reverse.Transform()));

    // 키 하나(길이 0)는 반복이어도 항등이다.
    assets.playback.sampleCount = 1;
    CHECK(NearTransform(ExtractRootMotion(binding, playback, context, 1.0, true),
                        Transform3f::Identity()));
}

// 범위 밖 시작 위치는 먼저 자른다(앞: −10 → 0, 역: 10 → 2). 반복이어도 끝난다.
TEST(RootMotion_StartOutsideRange) {
    RootAssets assets;
    REQUIRE(assets.ready && assets.Bind());
    const ClipBinding& binding = assets.binding;
    const ClipPlayback& playback = assets.playback;
    ClipPoseContext context;
    context.seconds = -10.0;
    CHECK(NearTransform(ExtractRootMotion(binding, playback, context, 1.0, true),
                        ExtractRootMotionFromRange(binding, playback, 0.0, 1.0, context)));
    context.seconds = 10.0;
    CHECK(NearTransform(ExtractRootMotion(binding, playback, context, -1.0, true),
                        ExtractRootMotionFromRange(binding, playback, 2.0, 1.0, context)));
}

// 기준 root 역: scale 2·이동 (0, 0, 10) → scale 0.5·이동 (0, 0, −5). scale 0 → 항등.
TEST(RootMotion_RootToComponentScale) {
    RootAssets assets;
    REQUIRE(assets.ready);
    assets.skeleton.bones.referencePose[0] =
        Transform(Quatd::Identity(), Vec3d(0.0, 0.0, 10.0), Vec3d(2.0, 2.0, 2.0));
    REQUIRE(assets.Bind());
    const Transform3f& inverse = assets.binding.RootToComponent();
    CHECK(NearVector(inverse.scale, Vec3::Splat(0.5f)));
    CHECK(NearVector(inverse.translation, Vec3(0.0f, 0.0f, -5.0f)));

    RootAssets zero;
    REQUIRE(zero.ready);
    zero.skeleton.bones.referencePose[0] =
        Transform(Quatd::Identity(), Vec3d(0.0, 0.0, 10.0), Vec3d::Zero());
    REQUIRE(zero.Bind());
    CHECK(NearTransform(zero.binding.RootToComponent(), Transform3f::Identity()));
}

// 누적: 첫 조각 그대로, 둘째는 새 조각을 먼저(비가환), scale은 늘 1.
TEST(RootMotion_Accumulator) {
    RootMotionAccumulator motion;
    CHECK(!motion.HasRootMotion());
    CHECK(NearTransform(motion.Transform(), Transform3f::Identity()));
    const Transform3f forward(Quat::Identity(), Vec3(10.0f, 0.0f, 0.0f), Vec3::Splat(2.0f));
    const Transform3f turn(Yaw(90.0f), Vec3::Zero(), Vec3::One());
    motion.Accumulate(forward);
    CHECK(motion.HasRootMotion());
    CHECK(NearVector(motion.Transform().scale, Vec3::One()));
    motion.Accumulate(turn);
    CHECK(NearVector(motion.Transform().translation, Vec3(10.0f, 0.0f, 0.0f)));
    CHECK(SameRotation(motion.Transform().rotation, Yaw(90.0f)));
    motion.Reset();
    CHECK(!motion.HasRootMotion());
}

} // namespace root_motion_tests_file
} // namespace rocks::test
