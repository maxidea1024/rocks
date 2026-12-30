#include <Animation/ClipSource.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/ClipEvaluation.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// AR2 시험이다(Docs/Design/AnimationRuntime 5.5절): 클립 연결·pose 평가·커브.
namespace rocks::test {
namespace clip_evaluation_tests_file {

constexpr float Tolerance = 1.0e-3f;

// 트랙 번호(쿠킹 트랙은 본 이름 순 — arm, extra, pelvis, root, spine).
constexpr uint32 ArmTrack = 0;
constexpr uint32 ExtraTrack = 1;
constexpr uint32 PelvisTrack = 2;
constexpr uint32 RootTrack = 3;
constexpr uint32 SpineTrack = 4;

// 메시 본 번호.
constexpr uint32 RootBone = 0;
constexpr uint32 PelvisBone = 1;
constexpr uint32 SpineBone = 2;
constexpr uint32 ArmBone = 3;
constexpr uint32 MeshOnlyBone = 4;

struct Fixture {
    Fixture() noexcept : names(allocator) {
        ready = names.Initialize(NamePoolConfig{}).IsOk();
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    SystemAllocator allocator;
    NamePool names;
    bool ready = false;
};

struct BoneSpec {
    StringView name;
    int32 parent = NoParentBone;
    Transform pose;
};

Quatd YawDegrees(double degrees) noexcept {
    return Quatd::FromUnitAxisAngle(Vec3d::Up(), degrees * math::Pi<double> / 180.0);
}

Quat Yaw(float degrees) noexcept {
    return Quat::FromUnitAxisAngle(Vec3::Up(), degrees * math::Pi<float> / 180.0f);
}

Transform At(double x, double y, double z) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, y, z), Vec3d::One());
}

bool AddBones(Fixture& fixture, Span<const BoneSpec> specs, BoneHierarchy& out) noexcept {
    for (const BoneSpec& spec : specs) {
        BoneInfo bone(out.bones.GetAllocator());
        bone.name = fixture.Intern(spec.name);
        bone.parentIndex = spec.parent;
        if (!out.bones.TryPushBack(Move(bone)) || !out.referencePose.TryPushBack(spec.pose)) {
            return false;
        }
    }

    return true;
}

bool NearVector(const Vec3& a, const Vec3& b, float tolerance = Tolerance) noexcept {
    return Near(a.x, b.x, tolerance) && Near(a.y, b.y, tolerance) && Near(a.z, b.z, tolerance);
}

bool SameRotation(const Quat& a, const Quat& b) noexcept {
    const float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    return Near(math::Abs(dot), 1.0f, 1.0e-4f);
}

bool NearTransform(const Transform3f& a, const Transform3f& b) noexcept {
    return SameRotation(a.rotation, b.rotation) && NearVector(a.translation, b.translation) &&
           NearVector(a.scale, b.scale);
}

bool AddTrack(ClipPlayback& playback, uint16 skeletonBone, std::initializer_list<Vec3> translation,
              std::initializer_list<Quat> rotation, std::initializer_list<Vec3> scale) noexcept {
    ClipPlaybackTrack track(playback.tracks.GetAllocator());
    for (const Vec3& value : translation) {
        if (!track.translation.TryPushBack(value)) {
            return false;
        }
    }

    for (const Quat& value : rotation) {
        if (!track.rotation.TryPushBack(value)) {
            return false;
        }
    }

    for (const Vec3& value : scale) {
        if (!track.scale.TryPushBack(value)) {
            return false;
        }
    }

    return playback.trackToBone.TryPushBack(skeletonBone).IsOk() &&
           playback.tracks.TryPushBack(Move(track)).IsOk();
}

// 스켈레톤: root(0) → pelvis(1) → spine(2) → arm(3), root → extra(4, 메시에 없음).
// 메시: root → pelvis → spine(기준 회전 yaw 90) → arm, spine → meshOnly(스켈레톤에 없음).
// 방식: root Animation, pelvis AnimationScaled, spine AnimationRelative, arm OrientAndScale, extra
// Skeleton. 클립: 1 fps, 키 3개(길이 2초).
struct ClipAssets {
    explicit ClipAssets(Fixture& fixture) noexcept
        : mesh(fixture.allocator), skeleton(fixture.allocator), playback(fixture.allocator),
          bones(fixture.allocator), report(fixture.allocator) {
        const BoneSpec skeletonBones[] = {{"root", NoParentBone, At(0.0, 0.0, 0.0)},
                                          {"pelvis", 0, At(0.0, 0.0, 100.0)},
                                          {"spine", 1, At(0.0, 0.0, 20.0)},
                                          {"arm", 2, At(10.0, 0.0, 0.0)},
                                          {"extra", 0, At(5.0, 0.0, 0.0)}};
        const BoneSpec meshBones[] = {
            {"root", NoParentBone, At(1.0, 2.0, 3.0)},
            {"pelvis", 0, At(0.0, 0.0, 90.0)},
            {"spine", 1, Transform(YawDegrees(90.0), Vec3d(0.0, 0.0, 40.0), Vec3d::One())},
            {"arm", 2, At(0.0, 10.0, 0.0)},
            {"meshOnly", 2, At(0.0, 0.0, 5.0)}};
        ready = AddBones(fixture, skeletonBones, skeleton.bones) &&
                AddBones(fixture, meshBones, mesh.bones);
        const BoneTranslationRetarget modes[] = {
            BoneTranslationRetarget::Animation, BoneTranslationRetarget::AnimationScaled,
            BoneTranslationRetarget::AnimationRelative, BoneTranslationRetarget::OrientAndScale,
            BoneTranslationRetarget::Skeleton};
        for (const BoneTranslationRetarget mode : modes) {
            ready = ready && skeleton.retargetModes.TryPushBack(mode);
        }

        playback.sampleRate = FrameRate::TryCreate(1, 1).Value();
        playback.sampleCount = 3;
        const Quat identity = Quat::Identity();
        const Vec3 one = Vec3::One();
        ready =
            ready &&
            AddTrack(playback, 3,
                     {Vec3(10.0f, 0.0f, 0.0f), Vec3(20.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 10.0f)},
                     {identity}, {one}) &&
            AddTrack(playback, 4, {Vec3(50.0f, 0.0f, 0.0f)}, {identity}, {one}) &&
            AddTrack(playback, 1, {Vec3(0.0f, 0.0f, 200.0f)}, {identity}, {one}) &&
            AddTrack(playback, 0, {Vec3::Zero(), Vec3(10.0f, 0.0f, 0.0f), Vec3(20.0f, 0.0f, 0.0f)},
                     {identity}, {one}) &&
            AddTrack(playback, 2, {Vec3(0.0f, 0.0f, 25.0f)}, {Yaw(30.0f)}, {one});
    }

    bool Build() noexcept {
        return BuildPoseSkeleton(mesh, skeleton, bones, report).IsOk();
    }

    SkeletalMesh mesh;
    Skeleton skeleton;
    ClipPlayback playback;
    PoseSkeleton bones;
    PoseSkeletonReport report;
    bool ready = false;
};

// 모든 본을 평가하는 필요 본이다.
bool AllBones(const PoseSkeleton& bones, RequiredBones& out, Span<uint16> storage) noexcept {
    for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
        storage[bone] = static_cast<uint16>(bone);
    }

    RequiredBonesInput input;
    input.lodRequiredBones = storage.Left(bones.BoneCount());
    return BuildRequiredBones(bones, input, out).IsOk();
}

// 평가 한 번(pose는 기준 local에서 시작)이다.
struct Evaluation {
    explicit Evaluation(Fixture& fixture) noexcept
        : pose(fixture.allocator), component(fixture.allocator) {
    }

    bool Run(const ClipAssets& assets, const ClipBinding& binding, const RequiredBones& required,
             const ClipPoseContext& context) noexcept {
        if (!pose.Reset(assets.bones) || !component.TryResize(assets.bones.BoneCount())) {
            return false;
        }

        EvaluateClipPose(assets.bones, binding, assets.playback, required, context, pose.Local(),
                         component.View());
        return true;
    }

    Pose pose;
    Array<Transform3f> component;
};

// 트랙 → 메시 본, root 트랙, 방식별 미리 계산 값(손 계산).
TEST(ClipBinding_TracksAndRetargetData) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ClipAssets assets(fixture);
    REQUIRE(assets.ready && assets.Build());
    ClipBinding binding(fixture.allocator);
    ClipBindingReport report(fixture.allocator);
    REQUIRE(
        BuildClipBinding(assets.bones, assets.skeleton, assets.playback, Name{}, binding, report));
    CHECK(report.warnings.IsEmpty());
    REQUIRE(binding.TrackCount() == 5);
    CHECK(binding.RootTrack() == static_cast<int32>(RootTrack));
    CHECK(binding.BoneCount() == 5);
    CHECK(binding.Track(ExtraTrack).bone == -1);
    CHECK(binding.Track(RootTrack).bone == static_cast<int32>(RootBone));
    CHECK(!binding.Track(RootTrack).retarget);
    // pelvis: |90| / |100|.
    const ClipTrackBinding& pelvis = binding.Track(PelvisTrack);
    CHECK(pelvis.bone == static_cast<int32>(PelvisBone) && pelvis.retarget);
    CHECK(pelvis.mode == BoneTranslationRetarget::AnimationScaled);
    CHECK(Near(pelvis.translationScale, 0.9f, 1.0e-6f));
    // spine: 원본 회전 항등 → delta = yaw 90, 이동 차 (0, 0, 20), scale 비 1.
    const ClipTrackBinding& spine = binding.Track(SpineTrack);
    CHECK(spine.mode == BoneTranslationRetarget::AnimationRelative && spine.retarget);
    CHECK(SameRotation(spine.rotationDelta, Yaw(90.0f)));
    CHECK(NearVector(spine.translationDelta, Vec3(0.0f, 0.0f, 20.0f)));
    CHECK(NearVector(spine.scaleFactor, Vec3::One()));
    // arm: (10, 0, 0) → (0, 10, 0) — yaw 90, 길이 비 1.
    const ClipTrackBinding& arm = binding.Track(ArmTrack);
    CHECK(arm.mode == BoneTranslationRetarget::OrientAndScale && arm.retarget);
    CHECK(SameRotation(arm.orientRotation, Yaw(90.0f)));
    CHECK(Near(arm.translationScale, 1.0f, 1.0e-6f));
    CHECK(NearVector(arm.sourceTranslation, Vec3(10.0f, 0.0f, 0.0f)));
    CHECK(NearVector(arm.targetTranslation, Vec3(0.0f, 10.0f, 0.0f)));
}

// OrientAndScale: 같은 이동(0.001 안)·0 길이는 리타깃 없음.
TEST(ClipBinding_OrientAndScaleSkipped) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ClipAssets assets(fixture);
    REQUIRE(assets.ready);
    assets.mesh.bones.referencePose[ArmBone] = At(10.0005, 0.0, 0.0);
    REQUIRE(assets.Build());
    ClipBinding binding(fixture.allocator);
    ClipBindingReport report(fixture.allocator);
    REQUIRE(
        BuildClipBinding(assets.bones, assets.skeleton, assets.playback, Name{}, binding, report));
    CHECK(!binding.Track(ArmTrack).retarget);

    ClipAssets zero(fixture);
    REQUIRE(zero.ready);
    zero.mesh.bones.referencePose[ArmBone] = At(0.0, 0.0, 0.0);
    REQUIRE(zero.Build());
    REQUIRE(BuildClipBinding(zero.bones, zero.skeleton, zero.playback, Name{}, binding, report));
    CHECK(!binding.Track(ArmTrack).retarget);
}

// 리타깃 원본 이름: 있으면 그 pose, 없으면 경고 + 기준 pose, 짧은 pose는 본마다 경고.
TEST(ClipBinding_RetargetSource) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ClipAssets assets(fixture);
    REQUIRE(assets.ready && assets.Build());
    NamedReferencePose shortPose(fixture.allocator);
    shortPose.name = fixture.Intern("short");
    REQUIRE(shortPose.pose.TryPushBack(At(0.0, 0.0, 0.0)));
    REQUIRE(shortPose.pose.TryPushBack(At(0.0, 0.0, 50.0)));
    REQUIRE(assets.skeleton.retargetSources.TryPushBack(Move(shortPose)));
    ClipBinding binding(fixture.allocator);
    ClipBindingReport report(fixture.allocator);
    REQUIRE(BuildClipBinding(assets.bones, assets.skeleton, assets.playback,
                             fixture.Intern("short"), binding, report));
    CHECK(Near(binding.Track(PelvisTrack).translationScale, 1.8f, 1.0e-6f));
    CHECK(!binding.Track(ArmTrack).retarget && !binding.Track(SpineTrack).retarget);
    REQUIRE(report.warnings.Size() == 2);
    CHECK(report.warnings[0].kind == ClipBindingWarningKind::RetargetPoseMissingBone);
    CHECK(report.warnings[0].index == 3 && report.warnings[1].index == 2);

    REQUIRE(BuildClipBinding(assets.bones, assets.skeleton, assets.playback, fixture.Intern("nope"),
                             binding, report));
    REQUIRE(report.warnings.Size() == 1);
    CHECK(report.warnings[0].kind == ClipBindingWarningKind::RetargetSourceMissing);
    CHECK(Near(binding.Track(PelvisTrack).translationScale, 0.9f, 1.0e-6f));
    CHECK(StringView(ClipBindingWarningName(ClipBindingWarningKind::RetargetSourceMissing)) ==
          StringView("RetargetSourceMissing"));
}

// 검사 실패는 InvalidArgument이고 out은 그대로다.
TEST(ClipBinding_InvalidInput) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ClipAssets assets(fixture);
    REQUIRE(assets.ready && assets.Build());
    ClipBinding binding(fixture.allocator);
    ClipBindingReport report(fixture.allocator);
    REQUIRE(
        BuildClipBinding(assets.bones, assets.skeleton, assets.playback, Name{}, binding, report));

    assets.playback.trackToBone[ExtraTrack] = 99;
    auto outOfRange =
        BuildClipBinding(assets.bones, assets.skeleton, assets.playback, Name{}, binding, report);
    CHECK(!outOfRange && outOfRange.Error() == ErrorCode::InvalidArgument);
    CHECK(binding.TrackCount() == 5);
    assets.playback.trackToBone[ExtraTrack] = 4;

    REQUIRE(assets.playback.trackToBone.TryPushBack(0));
    auto mismatch =
        BuildClipBinding(assets.bones, assets.skeleton, assets.playback, Name{}, binding, report);
    CHECK(!mismatch && mismatch.Error() == ErrorCode::InvalidArgument);
    (void)assets.playback.trackToBone.TryPopBack();

    const BoneSpec more[] = {{"more", 0, At(0.0, 0.0, 0.0)}};
    REQUIRE(AddBones(fixture, more, assets.skeleton.bones));
    auto skeletonCount =
        BuildClipBinding(assets.bones, assets.skeleton, assets.playback, Name{}, binding, report);
    CHECK(!skeletonCount && skeletonCount.Error() == ErrorCode::InvalidArgument);
    CHECK(binding.TrackCount() == 5 && binding.RootTrack() == static_cast<int32>(RootTrack));
}

// 할당 실패는 그 오류이고 out은 그대로다.
TEST(ClipBinding_AllocationFailure) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ClipAssets assets(fixture);
    REQUIRE(assets.ready && assets.Build());
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        NFailAllocator failing(fixture.allocator);
        ClipBinding binding(failing);
        ClipBindingReport report(failing);
        failing.FailOnAttempt(attempt);
        auto built = BuildClipBinding(assets.bones, assets.skeleton, assets.playback,
                                      fixture.Intern("nope"), binding, report);
        if (built) {
            CHECK(binding.TrackCount() == 5);
            break;
        }

        CHECK(built.Error() == ErrorCode::OutOfMemory);
        CHECK(binding.TrackCount() == 0);
        ++failures;
    }

    CHECK(failures >= 2);
}

// 키 1(1초): 방식 넷의 결과, 트랙 없는 본은 기준, 메시에 없는 트랙은 무시.
TEST(ClipPose_RetargetModes) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ClipAssets assets(fixture);
    REQUIRE(assets.ready && assets.Build());
    ClipBinding binding(fixture.allocator);
    ClipBindingReport report(fixture.allocator);
    REQUIRE(
        BuildClipBinding(assets.bones, assets.skeleton, assets.playback, Name{}, binding, report));
    uint16 storage[8];
    RequiredBones required(fixture.allocator);
    REQUIRE(AllBones(assets.bones, required, storage));
    Evaluation evaluation(fixture);
    ClipPoseContext context;
    context.seconds = 1.0;
    REQUIRE(evaluation.Run(assets, binding, required, context));
    const Span<Transform3f> local = evaluation.pose.Local();
    CHECK(NearVector(local[RootBone].translation, Vec3(10.0f, 0.0f, 0.0f)));
    // pelvis: 200 × 0.9.
    CHECK(NearVector(local[PelvisBone].translation, Vec3(0.0f, 0.0f, 180.0f)));
    // spine: 회전 yaw 30 × delta yaw 90 = yaw 120, 이동 25 + 20.
    CHECK(SameRotation(local[SpineBone].rotation, Yaw(120.0f)));
    CHECK(NearVector(local[SpineBone].translation, Vec3(0.0f, 0.0f, 45.0f)));
    CHECK(NearVector(local[SpineBone].scale, Vec3::One()));
    // arm: (20, 0, 0)을 yaw 90으로 → (0, 20, 0).
    CHECK(NearVector(local[ArmBone].translation, Vec3(0.0f, 20.0f, 0.0f)));
    CHECK(NearTransform(local[MeshOnlyBone], assets.bones.ReferenceLocal()[MeshOnlyBone]));

    // 키 0: arm 이동이 원본 기준 이동과 같아 대상 이동, 키 2: 방향을 돌린 (0, 0, 10).
    context.seconds = 0.0;
    REQUIRE(evaluation.Run(assets, binding, required, context));
    CHECK(NearVector(evaluation.pose.Local()[ArmBone].translation, Vec3(0.0f, 10.0f, 0.0f)));
    context.seconds = 2.0;
    REQUIRE(evaluation.Run(assets, binding, required, context));
    CHECK(NearVector(evaluation.pose.Local()[ArmBone].translation, Vec3(0.0f, 0.0f, 10.0f)));
}

// Skeleton 방식은 기준 이동을 남기고 회전·scale은 트랙이다.
TEST(ClipPose_SkeletonModeKeepsTranslation) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ClipAssets assets(fixture);
    REQUIRE(assets.ready);
    assets.skeleton.retargetModes[0] = BoneTranslationRetarget::Skeleton;
    assets.playback.tracks[RootTrack].rotation[0] = Yaw(45.0f);
    REQUIRE(assets.Build());
    ClipBinding binding(fixture.allocator);
    ClipBindingReport report(fixture.allocator);
    REQUIRE(
        BuildClipBinding(assets.bones, assets.skeleton, assets.playback, Name{}, binding, report));
    uint16 storage[8];
    RequiredBones required(fixture.allocator);
    REQUIRE(AllBones(assets.bones, required, storage));
    Evaluation evaluation(fixture);
    ClipPoseContext context;
    context.seconds = 1.0;
    REQUIRE(evaluation.Run(assets, binding, required, context));
    CHECK(NearVector(evaluation.pose.Local()[RootBone].translation, Vec3(1.0f, 2.0f, 3.0f)));
    CHECK(SameRotation(evaluation.pose.Local()[RootBone].rotation, Yaw(45.0f)));
}

// 보간: Linear는 키 사이, Step은 앞 키. 시간 경계: 음수는 첫 키, 길이 넘음은 마지막 키.
TEST(ClipPose_InterpolationAndTimeBounds) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ClipAssets assets(fixture);
    REQUIRE(assets.ready && assets.Build());
    ClipBinding binding(fixture.allocator);
    ClipBindingReport report(fixture.allocator);
    REQUIRE(
        BuildClipBinding(assets.bones, assets.skeleton, assets.playback, Name{}, binding, report));
    uint16 storage[8];
    RequiredBones required(fixture.allocator);
    REQUIRE(AllBones(assets.bones, required, storage));
    Evaluation evaluation(fixture);
    ClipPoseContext context;
    context.seconds = 0.5;
    REQUIRE(evaluation.Run(assets, binding, required, context));
    CHECK(NearVector(evaluation.pose.Local()[RootBone].translation, Vec3(5.0f, 0.0f, 0.0f)));
    // arm (15, 0, 0)은 원본과 달라 yaw 90 → (0, 15, 0).
    CHECK(NearVector(evaluation.pose.Local()[ArmBone].translation, Vec3(0.0f, 15.0f, 0.0f)));
    context.interpolation = ClipInterpolation::Step;
    REQUIRE(evaluation.Run(assets, binding, required, context));
    CHECK(NearVector(evaluation.pose.Local()[RootBone].translation, Vec3::Zero()));
    context.interpolation = ClipInterpolation::Linear;
    context.seconds = -1.0;
    REQUIRE(evaluation.Run(assets, binding, required, context));
    CHECK(NearVector(evaluation.pose.Local()[RootBone].translation, Vec3::Zero()));
    context.seconds = 5.0;
    REQUIRE(evaluation.Run(assets, binding, required, context));
    CHECK(NearVector(evaluation.pose.Local()[RootBone].translation, Vec3(20.0f, 0.0f, 0.0f)));
}

// 평가 목록 밖 칸은 쓰지 않는다(칸 계약).
TEST(ClipPose_OutsideEvaluateUntouched) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ClipAssets assets(fixture);
    REQUIRE(assets.ready && assets.Build());
    ClipBinding binding(fixture.allocator);
    ClipBindingReport report(fixture.allocator);
    REQUIRE(
        BuildClipBinding(assets.bones, assets.skeleton, assets.playback, Name{}, binding, report));
    const uint16 lod[] = {SpineBone};
    RequiredBonesInput input;
    input.lodRequiredBones = lod;
    RequiredBones required(fixture.allocator);
    REQUIRE(BuildRequiredBones(assets.bones, input, required));
    Pose pose(fixture.allocator);
    REQUIRE(pose.Reset(assets.bones));
    const Transform3f marker(Quat::Identity(), Vec3::Splat(99.0f), Vec3::One());
    pose.Local()[ArmBone] = marker;
    Array<Transform3f> component(fixture.allocator);
    REQUIRE(component.TryResize(assets.bones.BoneCount()));
    ClipPoseContext context;
    context.seconds = 1.0;
    EvaluateClipPose(assets.bones, binding, assets.playback, required, context, pose.Local(),
                     component.View());
    CHECK(NearTransform(pose.Local()[ArmBone], marker));
    CHECK(NearVector(pose.Local()[PelvisBone].translation, Vec3(0.0f, 0.0f, 180.0f)));
}

// root 고정: 방식 셋, extract·force 조합, root 트랙 없는 FirstFrame.
TEST(ClipPose_RootLock) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ClipAssets assets(fixture);
    REQUIRE(assets.ready && assets.Build());
    ClipBinding binding(fixture.allocator);
    ClipBindingReport report(fixture.allocator);
    REQUIRE(
        BuildClipBinding(assets.bones, assets.skeleton, assets.playback, Name{}, binding, report));
    uint16 storage[8];
    RequiredBones required(fixture.allocator);
    REQUIRE(AllBones(assets.bones, required, storage));
    Evaluation evaluation(fixture);
    ClipPoseContext context;
    context.seconds = 1.0;
    context.rootMotion.enable = true;
    // enable만으로는 고정하지 않는다.
    REQUIRE(evaluation.Run(assets, binding, required, context));
    CHECK(NearVector(evaluation.pose.Local()[RootBone].translation, Vec3(10.0f, 0.0f, 0.0f)));
    context.extractRootMotion = true;
    context.rootMotion.rootLock = RootMotionRootLock::RefPose;
    REQUIRE(evaluation.Run(assets, binding, required, context));
    CHECK(NearVector(evaluation.pose.Local()[RootBone].translation, Vec3(1.0f, 2.0f, 3.0f)));
    context.rootMotion.rootLock = RootMotionRootLock::FirstFrame;
    REQUIRE(evaluation.Run(assets, binding, required, context));
    CHECK(NearVector(evaluation.pose.Local()[RootBone].translation, Vec3::Zero()));
    context.rootMotion.rootLock = RootMotionRootLock::Zero;
    context.extractRootMotion = false;
    context.rootMotion.enable = false;
    context.rootMotion.forceRootLock = true;
    REQUIRE(evaluation.Run(assets, binding, required, context));
    CHECK(NearTransform(evaluation.pose.Local()[RootBone], Transform3f::Identity()));
    // 다른 본은 고정과 무관하다.
    CHECK(NearVector(evaluation.pose.Local()[PelvisBone].translation, Vec3(0.0f, 0.0f, 180.0f)));

    // root 트랙이 없으면 FirstFrame은 기준 local이다.
    assets.playback.trackToBone[RootTrack] = 4;
    REQUIRE(
        BuildClipBinding(assets.bones, assets.skeleton, assets.playback, Name{}, binding, report));
    CHECK(binding.RootTrack() == -1);
    context.rootMotion.rootLock = RootMotionRootLock::FirstFrame;
    REQUIRE(evaluation.Run(assets, binding, required, context));
    CHECK(NearVector(evaluation.pose.Local()[RootBone].translation, Vec3(1.0f, 2.0f, 3.0f)));
}

// 애니메이션된 가상 본: component = 대상 component(균일 scale), 사슬 가상 본.
TEST(ClipPose_VirtualBones) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ClipAssets assets(fixture);
    REQUIRE(assets.ready);
    VirtualBone first;
    first.sourceBone = fixture.Intern("spine");
    first.targetBone = fixture.Intern("arm");
    first.name = fixture.Intern("VB spine_arm");
    VirtualBone chained;
    chained.sourceBone = first.name;
    chained.targetBone = fixture.Intern("root");
    chained.name = fixture.Intern("VB chain");
    REQUIRE(assets.skeleton.virtualBones.TryPushBack(first));
    REQUIRE(assets.skeleton.virtualBones.TryPushBack(chained));
    REQUIRE(assets.Build());
    REQUIRE(assets.bones.BoneCount() == 7);
    ClipBinding binding(fixture.allocator);
    ClipBindingReport report(fixture.allocator);
    REQUIRE(
        BuildClipBinding(assets.bones, assets.skeleton, assets.playback, Name{}, binding, report));
    const uint16 lod[] = {PelvisBone};
    RequiredBonesInput input;
    input.lodRequiredBones = lod;
    RequiredBones required(fixture.allocator);
    REQUIRE(BuildRequiredBones(assets.bones, input, required));
    Evaluation evaluation(fixture);
    ClipPoseContext context;
    context.seconds = 0.5;
    REQUIRE(evaluation.Run(assets, binding, required, context));
    Array<Transform3f> expected(fixture.allocator);
    REQUIRE(expected.TryResize(7));
    FillComponentSpace(assets.bones, evaluation.pose.Local(), required.Evaluate(), expected.View());
    CHECK(NearTransform(expected[5], expected[ArmBone]));
    CHECK(NearTransform(expected[6], expected[RootBone]));
    CHECK(NearTransform(evaluation.component[5], expected[5]));
    CHECK(NearTransform(evaluation.component[6], expected[6]));
    // 원본 본 component도 남는다.
    CHECK(NearTransform(evaluation.component[SpineBone], expected[SpineBone]));
}

// AnimationRelative: 곱 순서(회전 × 원본⁻¹ × 대상 — 비가환), scale 비와 원본 scale 0의 역수 0.
// OrientAndScale: 길이 비 2.
TEST(ClipPose_RelativeOrderAndScale) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ClipAssets assets(fixture);
    REQUIRE(assets.ready);
    const Quatd roll90 = Quatd::FromUnitAxisAngle(Vec3d::Forward(), math::Pi<double> / 2.0);
    assets.skeleton.bones.referencePose[SpineBone] =
        Transform(roll90, Vec3d(0.0, 0.0, 20.0), Vec3d(2.0, 0.0, 1.0));
    assets.mesh.bones.referencePose[ArmBone] = At(0.0, 20.0, 0.0);
    REQUIRE(assets.Build());
    ClipBinding binding(fixture.allocator);
    ClipBindingReport report(fixture.allocator);
    REQUIRE(
        BuildClipBinding(assets.bones, assets.skeleton, assets.playback, Name{}, binding, report));
    CHECK(NearVector(binding.Track(SpineTrack).scaleFactor, Vec3(0.5f, 0.0f, 1.0f)));
    CHECK(Near(binding.Track(ArmTrack).translationScale, 2.0f, 1.0e-6f));
    uint16 storage[8];
    RequiredBones required(fixture.allocator);
    REQUIRE(AllBones(assets.bones, required, storage));
    Evaluation evaluation(fixture);
    ClipPoseContext context;
    context.seconds = 1.0;
    REQUIRE(evaluation.Run(assets, binding, required, context));
    const Quat roll = Quat::FromUnitAxisAngle(Vec3::Forward(), math::Pi<float> / 2.0f);
    const Quat delta = roll.Conjugate() * Yaw(90.0f);
    const Quat spineRotation = evaluation.pose.Local()[SpineBone].rotation;
    CHECK(SameRotation(spineRotation, Yaw(30.0f) * delta));
    CHECK(!SameRotation(spineRotation, delta * Yaw(30.0f)));
    CHECK(NearVector(evaluation.pose.Local()[SpineBone].scale, Vec3(0.5f, 0.0f, 1.0f)));
    // arm: (20, 0, 0)을 yaw 90 → (0, 20, 0), 길이 비 2 → (0, 40, 0).
    CHECK(NearVector(evaluation.pose.Local()[ArmBone].translation, Vec3(0.0f, 40.0f, 0.0f)));
}

// 가상 본: 대상이 숨김 제거로 빠지면 기준 local이고, 사슬 가상 본은 그 component를 쓴다. root
// 고정 뒤에 계산한다(대상이 root면 고정된 root 기준).
TEST(ClipPose_VirtualBoneHiddenTargetAndRootLock) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ClipAssets assets(fixture);
    REQUIRE(assets.ready);
    VirtualBone first;
    first.sourceBone = fixture.Intern("spine");
    first.targetBone = fixture.Intern("arm");
    first.name = fixture.Intern("VB spine_arm");
    VirtualBone chained;
    chained.sourceBone = first.name;
    chained.targetBone = fixture.Intern("root");
    chained.name = fixture.Intern("VB chain");
    REQUIRE(assets.skeleton.virtualBones.TryPushBack(first));
    REQUIRE(assets.skeleton.virtualBones.TryPushBack(chained));
    REQUIRE(assets.Build());
    ClipBinding binding(fixture.allocator);
    ClipBindingReport report(fixture.allocator);
    REQUIRE(
        BuildClipBinding(assets.bones, assets.skeleton, assets.playback, Name{}, binding, report));
    const uint16 lod[] = {PelvisBone};
    const uint16 excluded[] = {ArmBone};
    RequiredBonesInput input;
    input.lodRequiredBones = lod;
    input.excludedBones = excluded;
    RequiredBones required(fixture.allocator);
    REQUIRE(BuildRequiredBones(assets.bones, input, required));
    REQUIRE(!required.Contains(ArmBone) && required.Contains(5) && required.Contains(6));
    Evaluation evaluation(fixture);
    ClipPoseContext context;
    context.seconds = 1.0;
    context.rootMotion.forceRootLock = true;
    context.rootMotion.rootLock = RootMotionRootLock::Zero;
    REQUIRE(evaluation.Run(assets, binding, required, context));
    const Span<Transform3f> local = evaluation.pose.Local();
    CHECK(NearTransform(local[5], assets.bones.ReferenceLocal()[5]));
    Array<Transform3f> expected(fixture.allocator);
    REQUIRE(expected.TryResize(7));
    FillComponentSpace(assets.bones, local, required.Evaluate(), expected.View());
    CHECK(NearTransform(evaluation.component[5], expected[5]));
    // 사슬: 대상 root는 고정된 항등이므로 component = 항등.
    CHECK(NearTransform(expected[6], Transform3f::Identity()));
    CHECK(NearTransform(evaluation.component[6], Transform3f::Identity()));
}

// 커브: 시간별 값, 표시와 무관, 빈 목록.
TEST(ClipCurves_Evaluate) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    ClipPlayback playback(fixture.allocator);
    for (uint32 index = 0; index < 2; ++index) {
        ClipCurve curve(fixture.allocator);
        curve.name = fixture.Intern(index == 0 ? "a" : "b");
        curve.disabled = index == 1;
        curve.metadata = index == 1;
        REQUIRE(curve.curve.TryAddKey(0.0f, 0.0f));
        REQUIRE(curve.curve.TryAddKey(2.0f, index == 0 ? 10.0f : -4.0f));
        REQUIRE(playback.curves.TryPushBack(Move(curve)));
    }

    float values[2] = {};
    EvaluateClipCurves(playback, 1.0, values);
    CHECK(values[0] > 0.0f && values[0] < 10.0f);
    CHECK(values[1] < 0.0f && values[1] > -4.0f);
    CHECK(Near(values[0], playback.curves[0].curve.Evaluate(1.0f), 1.0e-6f));
    EvaluateClipCurves(playback, 3.0, values);
    CHECK(Near(values[0], 10.0f, 1.0e-6f) && Near(values[1], -4.0f, 1.0e-6f));
    ClipPlayback empty(fixture.allocator);
    EvaluateClipCurves(empty, 1.0, Span<float>());
}

} // namespace clip_evaluation_tests_file
} // namespace rocks::test
