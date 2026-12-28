#include "ClipRetargetScene.h"

#include <PoseRetarget/Tests/RetargetAllSteps.h>
#include <PoseRetarget/Tests/RetargetAssetScene.h>
#include <PoseRetarget/Tests/RetargetProbeStep.h>

#include <Base/InitializerList.h>
#include <Core/CancelToken.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/RandomStream.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/RetargetRunner.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 클립 하나를 옮기는 계산의 시험이다(Docs/Design/PoseRetarget 6.2절, 6.6절).
namespace rocks::test {
namespace clip_retarget_tests_file {

using namespace clip_retarget_test;
using namespace retarget_test;

constexpr uint64 Seed = 0x434c4950;
constexpr double PoseAngle = 0.6;
constexpr double PoseDistance = 12.0;
constexpr float PositionTolerance = 5.0e-3f;
constexpr float RotationTolerance = 1.0e-6f;
constexpr float ScaleTolerance = 2.0e-5f;

bool NearLocal(const Transform3f& left, const Transform3f& right) noexcept {
    return (left.translation - right.translation).GetAbs().MaxComponent() <= PositionTolerance &&
           math::Abs(Dot(left.rotation, right.rotation)) >= 1.0f - RotationTolerance &&
           (left.scale - right.scale).GetAbs().MaxComponent() <= ScaleTolerance;
}

bool SameLocal(const Transform3f& left, const Transform3f& right) noexcept {
    return left.translation == right.translation && left.scale == right.scale &&
           (left.rotation == right.rotation ||
            left.rotation ==
                Quat(-right.rotation.x, -right.rotation.y, -right.rotation.z, -right.rotation.w));
}

bool NearPoses(Span<const Transform3f> left, Span<const Transform3f> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize bone = 0; bone < left.Size(); ++bone) {
        if (!NearLocal(left[bone], right[bone])) {
            return false;
        }
    }

    return true;
}

// 골반과 사슬만 옮기는 두 사람이다. 목을 빼고 손가락에 사슬을 더해 모든 본이 사슬에 든다.
void FillPlainBody(RetargetScene& body, float targetSize) noexcept {
    const BodyShape source{.neckBones = 0};
    const BodyShape target{.size = targetSize, .neckBones = 0};
    FillBody(body.source, source);
    FillBody(body.target, target);
    AddBodyChains(body, source, target);
    for (const StringView finger : {StringView("finger_l"), StringView("finger_r")}) {
        body.AddChain(RetargetSide::Source, finger, finger, finger);
        body.AddChain(RetargetSide::Target, finger, finger, finger);
        body.Map(finger, finger);
    }

    body.AddPelvis();
    body.AddChains();
}

void AddRandomKeys(ClipRetargetScene& scene, RandomStream& random, uint32 count) noexcept {
    for (uint32 key = 0; key < count; ++key) {
        scene.body.source.ResetPose();
        PoseBody(scene.body.source, random, PoseAngle, PoseDistance);
        scene.AddKey();
    }
}

// 모든 step을 넣은 에셋과 그 클립이다.
struct AllStepsClip {
    AllStepsClip() noexcept : steps(assets), scene(assets.body) {
        scene.Build(steps.ready ? assets.Build() : SharedPtr<const RetargetTemplate>());
    }

    RetargetAssetScene assets;
    AllRetargetSteps steps;
    ClipRetargetScene scene;
};

} // namespace clip_retarget_tests_file

// 같은 뼈대끼리는 키마다 원본과 같다. 나누어떨어지지 않는 비율에서도 앞뒤 키를 읽지 않는다.
TEST(RetargetClip_KeepsTheKeysOfTheSameSkeleton) {
    using namespace clip_retarget_tests_file;
    constexpr uint32 Keys = 40;
    const FrameRate rates[] = {
        FrameRate::TryCreate(30, 1).Value(), FrameRate::TryCreate(30000, 1001).Value(),
        FrameRate::TryCreate(1000, 1).Value(), FrameRate::TryCreate(1, 3).Value()};
    for (const FrameRate& rate : rates) {
        RetargetScene body;
        FillPlainBody(body, 1.0f);
        ClipRetargetScene scene(body, rate);
        scene.Build(body.retarget);
        RandomStream random(Seed);
        AddRandomKeys(scene, random, Keys);
        const RetargetedClip clip = scene.Retarget();
        REQUIRE(scene.ready);
        CHECK(clip.source.frameRate == rate && clip.source.KeyCount() == Keys);
        CHECK(clip.source.tracks.Size() == body.target.Count());
        const uint32 bones = body.source.Count();
        for (uint32 key = 0; key < Keys; ++key) {
            CHECK(NearPoses(scene.TargetLocal(clip, key).View(),
                            scene.poses.View().Slice(key * bones, bones)));
        }
    }
}

// 게임에서 프레임마다 돌린 것과 모든 키가 bit까지 같다. 발 고정과 필터의 기억도 이어진다.
TEST(RetargetClip_MatchesTheGame) {
    using namespace clip_retarget_tests_file;
    constexpr uint32 Keys = 24;
    AllStepsClip all;
    ClipRetargetScene& scene = all.scene;
    REQUIRE(scene.ready);
    RandomStream random(Seed);
    AddRandomKeys(scene, random, Keys);
    scene.AddCurve("speed_l", 0.0f, 0.0f);
    const RetargetedClip clip = scene.Retarget();
    REQUIRE(scene.ready);
    CHECK(clip.issues.missingCurve.IsNone());
    CHECK(clip.issues.rejectedStep == RetargetResult::None);

    RetargetScene& body = scene.body;
    RetargetRunner runner(body.allocator);
    RetargetRunner restarted(body.allocator);
    Array<Transform3f> local(body.allocator);
    Array<Transform3f> fresh(body.allocator);
    REQUIRE(runner.Bind(scene.rig->Binding()) && restarted.Bind(scene.rig->Binding()));
    REQUIRE(local.TryResize(body.target.Count()) && fresh.TryResize(body.target.Count()));
    const RetargetCurve curves[] = {{body.Intern("speed_l"), 0.0f}};
    uint32 remembered = 0;
    for (uint32 key = 0; key < Keys; ++key) {
        const Array<Transform3f> component = scene.SourceComponent(key);
        RetargetInput input;
        input.source = component.View();
        input.deltaSeconds = key == 0 ? 0.0 : scene.source.frameRate.AsInterval();
        input.curves = curves;
        (void)runner.Run(input, local.View());
        restarted.Forget();
        (void)restarted.Run(input, fresh.View());
        for (uint32 bone = 0; bone < body.target.Count(); ++bone) {
            const ClipTrack* track = FindTrack(clip.source, body.target.boneNames[bone]);
            REQUIRE(track != nullptr);
            // 접히지 않은 성분은 그대로다.
            CHECK(track->rotation.Size() == 1 ||
                  SameLocal(Transform3f(track->rotation[key], Vec3::Zero(), Vec3::One()),
                            Transform3f(local[bone].rotation, Vec3::Zero(), Vec3::One())));
            CHECK(track->translation.Size() == 1 ||
                  track->translation[key] == local[bone].translation);
            CHECK(track->scale.Size() == 1 || track->scale[key] == local[bone].scale);
            remembered += SameLocal(local[bone], fresh[bone]) ? 0 : 1;
        }

        CHECK(NearPoses(scene.TargetLocal(clip, key).View(), local.View()));
    }

    // 기억이 있어야 뜻이 있는 시험이다.
    CHECK(remembered != 0);
}

// 첫 키는 시간이 흐르지 않은 것이고 그 뒤는 키의 간격이다.
TEST(RetargetClip_StepsByTheKeyInterval) {
    using namespace clip_retarget_tests_file;
    const FrameRate rate = FrameRate::TryCreate(24, 1).Value();
    for (uint32 keys = 1; keys <= 3; ++keys) {
        RetargetScene body;
        ProbeLog log;
        FillPlainBody(body, 0.5f);
        body.AddStep(ProbeStep::Make(log, body.allocator));
        ClipRetargetScene scene(body, rate);
        scene.Build(body.retarget);
        for (uint32 key = 0; key < keys; ++key) {
            scene.AddKey();
        }

        const RetargetedClip clip = scene.Retarget();
        REQUIRE(scene.ready);
        CHECK(clip.source.frameCount == keys - 1);
        CHECK(log.runs == keys);
        CHECK(log.deltaSeconds == (keys == 1 ? 0.0 : rate.AsInterval()));
    }
}

// 움직이지 않은 성분은 키 하나이고, 기준 pose에 있는 본은 뺄 수 있다. 뺀 것을 틀어도 같다.
TEST(RetargetClip_LeavesOutTheBonesThatDoNotMove) {
    using namespace clip_retarget_tests_file;
    RetargetScene body;
    FillPlainBody(body, 0.5f);
    ClipRetargetScene scene(body);
    scene.Build(body.retarget);
    REQUIRE(scene.ready);
    const uint32 forearm = body.source.Find("lowerarm_l");
    constexpr uint32 Keys = 5;
    for (uint32 key = 0; key < Keys; ++key) {
        scene.AddKey();
        body.source.Turn(forearm, Quatd::FromUnitAxisAngle(Vec3d::Up(), 0.1));
    }

    const RetargetedClip every = scene.Retarget(false);
    const RetargetedClip moved = scene.Retarget(true);
    REQUIRE(scene.ready);
    CHECK(every.source.tracks.Size() == body.target.Count());
    REQUIRE(moved.source.tracks.Size() == 1);
    CHECK(moved.source.tracks[0].bone == body.Intern("lowerarm_l"));
    CHECK(moved.source.tracks[0].rotation.Size() == Keys);
    CHECK(moved.source.tracks[0].translation.Size() == 1);
    CHECK(moved.source.tracks[0].scale.Size() == 1);
    for (const ClipTrack& track : every.source.tracks) {
        const bool turns = track.bone == body.Intern("lowerarm_l");
        CHECK(track.rotation.Size() == (turns ? Keys : 1));
        CHECK(track.translation.Size() == 1 && track.scale.Size() == 1);
    }

    for (uint32 key = 0; key < Keys; ++key) {
        CHECK(
            NearPoses(scene.TargetLocal(every, key).View(), scene.TargetLocal(moved, key).View()));
    }
}

// 모든 키에서 똑같이 기준 pose를 벗어난 본은 빼지 않는다.
TEST(RetargetClip_KeepsTheBonesThatHoldAnotherPose) {
    using namespace clip_retarget_tests_file;
    RetargetScene body;
    FillPlainBody(body, 0.5f);
    ClipRetargetScene scene(body);
    scene.Build(body.retarget);
    REQUIRE(scene.ready);
    body.source.Turn(body.source.Find("calf_r"), Quatd::FromUnitAxisAngle(Vec3d::Up(), 0.4));
    body.source.pose[body.source.Find("pelvis")].translation.z -= 10.0f;
    scene.AddKey();
    scene.AddKey();
    const RetargetedClip clip = scene.Retarget(true);
    REQUIRE(scene.ready);
    REQUIRE(clip.source.tracks.Size() == 2);
    const ClipTrack* calf = FindTrack(clip.source, body.Intern("calf_r"));
    const ClipTrack* pelvis = FindTrack(clip.source, body.Intern("pelvis"));
    REQUIRE(calf != nullptr && pelvis != nullptr);
    CHECK(calf->rotation.Size() == 1 && pelvis->translation.Size() == 1);
    // 절반 크기의 대상은 절반만 내려간다.
    const float height = body.target.reference[body.target.Find("pelvis")].translation.z;
    CHECK(math::Abs(height - 5.0f - pelvis->translation[0].z) <= PositionTolerance);
}

// 루트가 옮겨 간 것이 pose에 남는다.
TEST(RetargetClip_KeepsTheRootMotion) {
    using namespace clip_retarget_tests_file;
    AllStepsClip all;
    ClipRetargetScene& scene = all.scene;
    REQUIRE(scene.ready);
    constexpr uint32 Keys = 4;
    constexpr float Stride = 25.0f;
    RetargetScene& body = scene.body;
    const uint32 root = body.source.Find("root");
    for (uint32 key = 0; key < Keys; ++key) {
        body.source.pose[root].translation.x = Stride * static_cast<float>(key);
        scene.AddKey();
    }

    const RetargetedClip clip = scene.Retarget(true);
    REQUIRE(scene.ready);
    const ClipTrack* track = FindTrack(clip.source, body.Intern("root"));
    REQUIRE(track != nullptr && track->translation.Size() == Keys);
    const float step = track->translation[1].x - track->translation[0].x;
    CHECK(step > 1.0f);
    for (uint32 key = 1; key < Keys; ++key) {
        const float moved = track->translation[key].x - track->translation[key - 1].x;
        CHECK(math::Abs(moved - step) <= PositionTolerance);
    }
}

// 이웃한 키의 회전은 같은 쪽 사원수다.
TEST(RetargetClip_KeepsNeighbouringRotationsOnOneSide) {
    using namespace clip_retarget_tests_file;
    RetargetScene body;
    FillPlainBody(body, 1.0f);
    ClipRetargetScene scene(body);
    scene.Build(body.retarget);
    REQUIRE(scene.ready);
    const uint32 forearm = body.source.Find("lowerarm_l");
    constexpr uint32 Keys = 30;
    for (uint32 key = 0; key < Keys; ++key) {
        scene.AddKey();
        body.source.Turn(forearm, Quatd::FromUnitAxisAngle(Vec3d::Up(), 0.5));
        // 원본은 키마다 다른 쪽이어도 된다.
        Quat& rotation = body.source.pose[forearm].rotation;
        rotation = Quat(-rotation.x, -rotation.y, -rotation.z, -rotation.w);
    }

    const RetargetedClip clip = scene.Retarget();
    REQUIRE(scene.ready);
    const ClipTrack* track = FindTrack(clip.source, body.Intern("lowerarm_l"));
    REQUIRE(track != nullptr && track->rotation.Size() == Keys);
    for (uint32 key = 1; key < Keys; ++key) {
        CHECK(Dot(track->rotation[key - 1], track->rotation[key]) > 0.0f);
    }
}

// 클립에 없는 커브와 옮기지 못한 step을 알린다.
TEST(RetargetClip_ReportsWhatWentWrong) {
    using namespace clip_retarget_tests_file;
    AllStepsClip all;
    REQUIRE(all.scene.ready);
    all.scene.AddKey();
    const RetargetedClip clip = all.scene.Retarget();
    REQUIRE(all.scene.ready);
    CHECK(clip.issues.missingCurve == all.scene.body.Intern("speed_l"));

    RetargetScene body;
    ProbeLog log;
    log.succeeds = false;
    FillPlainBody(body, 0.5f);
    body.AddStep(ProbeStep::Make(log, body.allocator));
    ClipRetargetScene scene(body);
    scene.Build(body.retarget);
    scene.AddKey();
    scene.AddKey();
    const RetargetedClip rejected = scene.Retarget();
    REQUIRE(scene.ready);
    CHECK(rejected.issues.rejectedStep == 2);
    CHECK(rejected.issues.missingCurve.IsNone());
}

// 뼈대에 없는 본은 틀 때 쓰이지 않으므로 적지 않는다.
TEST(RetargetClip_LeavesOutTheBonesOfTheMeshAlone) {
    using namespace clip_retarget_tests_file;
    RetargetScene body;
    FillPlainBody(body, 0.5f);
    const uint32 extra = body.target.Add("extra", 0, Vec3(1.0f, 2.0f, 3.0f));
    ClipRetargetScene scene(body);
    REQUIRE(scene.sourceMesh.Fill(body.source));
    REQUIRE(scene.targetMesh.Fill(body.target, 1));
    auto rig = ClipRetargetRig::Build(body.retarget, scene.sourceMesh.Input(),
                                      scene.targetMesh.Input(), body.allocator);
    REQUIRE(rig);
    CHECK(rig.Value()->Target().MeshToSkeleton(extra) < 0);
    scene.rig = Move(rig).Value();
    scene.ready = true;
    scene.AddKey();
    const RetargetedClip clip = scene.Retarget();
    REQUIRE(scene.ready);
    CHECK(clip.source.tracks.Size() == body.target.Count() - 1);
    CHECK(FindTrack(clip.source, body.Intern("extra")) == nullptr);
}

TEST(RetargetClip_StopsWhenCancelled) {
    using namespace clip_retarget_tests_file;
    RetargetScene body;
    FillPlainBody(body, 0.5f);
    ClipRetargetScene scene(body);
    scene.Build(body.retarget);
    scene.AddKey();
    REQUIRE(scene.Prepare());
    auto source = CancelSource::Create(body.allocator);
    REQUIRE(source);
    ClipRetargetInput input = scene.Input();
    input.cancel = source.Value().Token();
    RetargetedClip clip(body.allocator);
    REQUIRE(RetargetClip(input, body.allocator, clip));
    const usize tracks = clip.source.tracks.Size();
    source.Value().Cancel();
    const auto stopped = RetargetClip(input, body.allocator, clip);
    CHECK(!stopped && stopped.Error() == ErrorCode::Cancelled);
    CHECK(clip.source.tracks.Size() == tracks);
}

TEST(RetargetClip_RejectsWrongInput) {
    using namespace clip_retarget_tests_file;
    RetargetScene body;
    FillPlainBody(body, 0.5f);
    ClipRetargetScene scene(body);
    scene.Build(body.retarget);
    scene.AddKey();
    REQUIRE(scene.Prepare());
    RetargetedClip clip(body.allocator);
    const auto rejects = [&](const ClipRetargetInput& input) noexcept {
        const auto done = RetargetClip(input, body.allocator, clip);
        return !done && done.Error() == ErrorCode::InvalidArgument;
    };
    ClipRetargetInput input = scene.Input();
    input.rig = nullptr;
    CHECK(rejects(input));
    input = scene.Input();
    input.playback = nullptr;
    CHECK(rejects(input));
    input = scene.Input();
    input.binding = nullptr;
    CHECK(rejects(input));

    // 다른 클립의 것이다.
    const ClipBinding empty(body.allocator);
    input = scene.Input();
    input.binding = &empty;
    CHECK(rejects(input));
    ClipPlayback other(body.allocator);
    input = scene.Input();
    input.playback = &other;
    CHECK(rejects(input));
    scene.playback.sampleCount = 0;
    CHECK(rejects(scene.Input()));
}

TEST(RetargetClip_FailsCleanlyWithoutMemory) {
    using namespace clip_retarget_tests_file;
    RetargetScene body;
    FillPlainBody(body, 0.5f);
    ClipRetargetScene scene(body);
    scene.Build(body.retarget);
    scene.AddCurve("curve", 0.0f, 1.0f);
    RandomStream random(Seed);
    AddRandomKeys(scene, random, 2);
    REQUIRE(scene.Prepare());
    test::NFailAllocator failing(body.allocator);
    uint32 attempt = 1;
    bool done = false;
    for (; !done; ++attempt) {
        failing.FailOnAttempt(attempt);
        RetargetedClip clip(failing);
        const auto made = RetargetClip(scene.Input(), failing, clip);
        done = made.IsOk();
        CHECK(done || (made.Error() == ErrorCode::OutOfMemory && clip.source.tracks.IsEmpty()));
        failing.DisableFailure();
    }

    CHECK(attempt > body.target.Count());
}

// 메시와 뼈대가 맞지 않거나 빈 인자다. 리타깃에서 쓰지 못한 것은 연결의 까닭에 있다.
TEST(ClipRetargetRig_ChecksTheMeshes) {
    using namespace clip_retarget_tests_file;
    RetargetScene body;
    FillPlainBody(body, 0.5f);
    body.AddChain(RetargetSide::Target, "tail", "tail_01", "tail_02");
    ClipRetargetScene scene(body);
    scene.Build(body.retarget);
    REQUIRE(scene.ready);
    CHECK(scene.rig->Source().BoneCount() == body.source.Count());
    CHECK(scene.rig->SourceBones().Component().Size() == body.source.Count());
    bool reportsTail = false;
    for (const RetargetBindIssue& issue : scene.rig->Binding()->Issues()) {
        reportsTail = reportsTail || issue.name == body.Intern("tail_01");
    }

    CHECK(reportsTail);

    const ClipRetargetMesh source = scene.sourceMesh.Input();
    const ClipRetargetMesh target = scene.targetMesh.Input();
    const auto fails = [&](SharedPtr<const RetargetTemplate> retarget, const ClipRetargetMesh& from,
                           const ClipRetargetMesh& to) noexcept {
        const auto made = ClipRetargetRig::Build(Move(retarget), from, to, body.allocator);
        return !made && made.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(fails({}, source, target));
    CHECK(fails(body.retarget, {nullptr, source.skeleton}, target));
    CHECK(fails(body.retarget, {source.mesh, nullptr}, target));
    CHECK(fails(body.retarget, source, {nullptr, target.skeleton}));
    CHECK(fails(body.retarget, source, {target.mesh, nullptr}));
    const Skeleton empty(body.allocator);
    CHECK(fails(body.retarget, {source.mesh, &empty}, target));
    CHECK(fails(body.retarget, source, {target.mesh, &empty}));
}

} // namespace rocks::test
