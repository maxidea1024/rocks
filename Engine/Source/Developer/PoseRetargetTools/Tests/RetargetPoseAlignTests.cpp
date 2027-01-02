#include "../../../Runtime/IkRig/Tests/IkTestRig.h"
#include "RetargetAlignBench.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <PoseRetargetTools/RetargetPoseAlign.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 리타깃 pose를 저절로 맞추는 계산의 시험이다(Docs/Design/PoseRetarget 7.4절).
namespace rocks {
namespace retarget_pose_align_tests_file {

using namespace retarget_test;
using Issue = RetargetAlignIssue::Kind;

constexpr uint64 AlignSeed = 7401;
constexpr uint32 AlignRounds = 8;
// 본의 변환이 float라 생기는 오차다.
constexpr double DirectionError = 1.0e-4;
constexpr double AngleError = 2.0e-3;

RetargetSide Other(RetargetSide side) noexcept {
    return side == RetargetSide::Source ? RetargetSide::Target : RetargetSide::Source;
}

Quatd Degrees(const Vec3d& axis, double degrees) noexcept {
    return Quatd::FromUnitAxisAngle(axis, degrees * math::Pi<double> / 180.0);
}

// 축과 길이가 저마다 다른 두 사람이다. 상대는 pose로도 돌아 있다.
void FillRandom(AlignBench& bench, RandomStream& random, RetargetSide aligned) noexcept {
    BodyShape source;
    source.axes = &random;
    source.lengths = &random;
    BodyShape target = source;
    target.size = 0.6f;
    target.armDrop = 0.7;
    FillBody(bench.scene.source, source);
    FillBody(bench.scene.target, target);
    AddBodyChains(bench.scene, source, target);
    bench.TurnAll(Other(aligned), random, 0.6);
}

Vec3d PointOn(const Array<Transform3d>& stood, const RetargetChain& chain, double ratio) noexcept {
    const RetargetChainPoint point = chain.PointAt(ratio);
    const Vec3d before = stood[chain.Bones()[point.link]].translation;
    return point.alpha <= 0.0
               ? before
               : Lerp(before, stood[chain.Bones()[point.link + 1]].translation, point.alpha);
}

bool AreParallel(const Vec3d& left, const Vec3d& right) noexcept {
    return Dot(left.NormalizedOr(Vec3d::Zero()), right.NormalizedOr(Vec3d::Zero())) >
           1.0 - DirectionError;
}

// 짝지은 사슬마다 visit(맞춘 쪽 사슬, 상대 사슬)을 부른다.
template <class Visit>
void VisitPairs(AlignBench& bench, RetargetSide side, Visit&& visit) noexcept {
    for (const RetargetChainPair& pair : bench.scene.binding->ChainPairs()) {
        const RetargetChain& source = bench.Bound(RetargetSide::Source).Chains()[pair.source];
        const RetargetChain& target = bench.Bound(RetargetSide::Target).Chains()[pair.target];
        visit(side == RetargetSide::Source ? source : target,
              side == RetargetSide::Source ? target : source);
    }
}

bool SameRows(const RetargetPose& left, const RetargetPose& right) noexcept {
    bool isSame = left.rotations.Size() == right.rotations.Size();
    for (usize row = 0; isSame && row < left.rotations.Size(); ++row) {
        isSame = left.rotations[row].bone == right.rotations[row].bone &&
                 left.rotations[row].rotation == right.rotations[row].rotation;
    }

    return isSame;
}

} // namespace retarget_pose_align_tests_file

using namespace retarget_pose_align_tests_file;

// 본마다 앞으로 가는 방향이 상대의 같은 비율의 것과 같아진다.
TEST(RetargetPoseAlign_Directions) {
    RandomStream random(AlignSeed);
    for (uint32 round = 0; round < AlignRounds; ++round) {
        const RetargetSide side = round % 2 == 0 ? RetargetSide::Target : RetargetSide::Source;
        AlignBench bench;
        FillRandom(bench, random, side);
        REQUIRE(bench.scene.Bind());
        REQUIRE(bench.Align(RetargetAlignMethod::Direction, side));
        CHECK(bench.issues.IsEmpty());
        const Array<Transform3d> stood = bench.Stand(side);
        const Array<Transform3d> other = bench.Stand(Other(side));
        uint32 measured = 0;
        VisitPairs(
            bench, side, [&](const RetargetChain& chain, const RetargetChain& match) noexcept {
                for (usize link = 0; link + 1 < chain.Bones().Size(); ++link) {
                    // 재는 구간이 다음 본을 넘으면, 다음 본을 돌릴 때 이 본의 방향도 달라진다.
                    const double start = chain.Ratios()[link];
                    const double end = math::Min(start + 0.1, 1.0);
                    if (end > chain.Ratios()[link + 1]) {
                        continue;
                    }

                    ++measured;
                    CHECK(AreParallel(PointOn(stood, chain, end) - PointOn(stood, chain, start),
                                      PointOn(other, match, end) - PointOn(other, match, start)));
                }
            });
        CHECK(measured > 8 && bench.scene.ready);
    }
}

// 기준 축이 서로 다른 뼈대에서, 부모에서 본 회전과 component 회전이 상대의 본과 같아진다.
TEST(RetargetPoseAlign_RotationAxes) {
    RandomStream random(AlignSeed + 1);
    for (uint32 round = 0; round < AlignRounds; ++round) {
        const RetargetSide side = round % 2 == 0 ? RetargetSide::Target : RetargetSide::Source;
        const bool isLocal = round % 4 < 2;
        AlignBench bench;
        FillRandom(bench, random, side);
        REQUIRE(bench.scene.Bind());
        // 있던 회전은 버린다.
        bench.TurnAll(side, random, 0.5);
        REQUIRE(bench.Align(
            isLocal ? RetargetAlignMethod::LocalAxes : RetargetAlignMethod::GlobalAxes, side));
        const Array<Transform3d> stood = bench.Stand(side);
        const Array<Transform3d> other = bench.Stand(Other(side));
        const Array<Transform3f>& alignLocal = bench.Skeleton(side).pose;
        const Array<Transform3f>& matchLocal = bench.Skeleton(Other(side)).pose;
        VisitPairs(
            bench, side, [&](const RetargetChain& chain, const RetargetChain& match) noexcept {
                for (uint32 link = 0; link < chain.Bones().Size(); ++link) {
                    const uint32 bone = chain.Bones()[link];
                    const uint32 matched = match.Bones()[chain.NearestIn(match, link)];
                    if (isLocal) {
                        CHECK(AngularDistance(Quatd(alignLocal[bone].rotation),
                                              Quatd(matchLocal[matched].rotation)) < AngleError);
                    } else {
                        CHECK(AngularDistance(stood[bone].rotation, other[matched].rotation) <
                              AngleError);
                    }
                }
            });
        CHECK(bench.scene.ready);
    }
}

// 골반은 척추로 맞춘다. 척추가 한쪽에서만 Spine이어도 되고, 이름이 비슷한 손가락은 보지 않는다.
TEST(RetargetPoseAlign_PelvisFollowsTheSpine) {
    AlignBench bench;
    RetargetScene& scene = bench.scene;
    for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
        TestSkeleton& skeleton = bench.Skeleton(side);
        const uint32 root = skeleton.Add("root", -1, Vec3::Zero());
        const uint32 pelvis =
            skeleton.Add("pelvis", static_cast<int32>(root), Vec3(0.0f, 0.0f, 100.0f));
        const uint32 pinky =
            skeleton.Add("pinky_0", static_cast<int32>(pelvis), Vec3(0.0f, 20.0f, 0.0f));
        (void)skeleton.Add("pinky_1", static_cast<int32>(pinky), Vec3(0.0f, 10.0f, 0.0f));
        const uint32 spine =
            skeleton.Add("spine_0", static_cast<int32>(pelvis), Vec3(0.0f, 0.0f, 10.0f));
        (void)skeleton.Add("spine_1", static_cast<int32>(spine), Vec3(0.0f, 0.0f, 20.0f));
        scene.Rig(side).pelvisBone = scene.Intern("pelvis");
        scene.Rig(side).rootBone = scene.Intern("root");
        scene.AddChain(side, "Pinky", "pinky_0", "pinky_1");
        scene.AddChain(side, side == RetargetSide::Source ? "MySPINEChain" : "Torso", "spine_0",
                       "spine_1");
    }

    scene.Map("Pinky", "Pinky");
    scene.Map("Torso", "MySPINEChain");
    REQUIRE(scene.Bind());
    bench.Turn(RetargetSide::Source, "pelvis", Degrees(Vec3d(0.0, 1.0, 0.0), 30.0));
    bench.Turn(RetargetSide::Source, "pinky_0", Degrees(Vec3d(1.0, 0.0, 0.0), 50.0));
    const Name pelvis = scene.Intern("pelvis");
    REQUIRE(bench.Align(RetargetAlignMethod::Direction, RetargetSide::Target,
                        Span<const Name>(&pelvis, 1)));
    CHECK(bench.issues.IsEmpty());
    CHECK(bench.targetPose.rotations.Size() == 1);
    CHECK(AngularDistance(bench.RowOf(RetargetSide::Target, "pelvis"),
                          Degrees(Vec3d(0.0, 1.0, 0.0), 30.0)) < AngleError);

    // 척추가 없으면 알리고 골반만 건너뛴다.
    AlignBench bare;
    FillBody(bare.scene.source, {});
    FillBody(bare.scene.target, {});
    for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
        bare.scene.Rig(side).pelvisBone = bare.scene.Intern("pelvis");
        bare.scene.AddChain(side, "arm_l", "clavicle_l", "hand_l");
    }

    bare.scene.Map("arm_l", "arm_l");
    REQUIRE(bare.scene.Bind());
    bare.Turn(RetargetSide::Source, "upperarm_l", Degrees(Vec3d(1.0, 0.0, 0.0), 40.0));
    REQUIRE(bare.Align(RetargetAlignMethod::LocalAxes));
    CHECK(bare.issues.Size() == 1 && bare.HasIssue(Issue::NoSpine, "pelvis"));
    CHECK(bare.targetPose.rotations.Size() == 1);
    CHECK(AngularDistance(bare.RowOf(RetargetSide::Target, "upperarm_l"),
                          Degrees(Vec3d(1.0, 0.0, 0.0), 40.0)) < AngleError);
}

// 원본의 크기 설정은 적는 값에 들지 않는다.
TEST(RetargetPoseAlign_IgnoresTheSourceScale) {
    RetargetPose* poses[2] = {};
    AlignBench benches[2];
    for (usize index = 0; index < 2; ++index) {
        AlignBench& bench = benches[index];
        RandomStream random(AlignSeed + 2);
        FillRandom(bench, random, RetargetSide::Source);
        bench.sourcePose.pelvisOffset = Vec3(3.0f, 4.0f, -5.0f);
        bench.scene.retarget->sourceScale.scale = index == 0 ? 1.0f : 100.0f;
        REQUIRE(bench.scene.Bind());
        const RetargetAlignInput input = bench.Input(RetargetSide::Source);
        auto height = RetargetPelvisHeight(input.align, bench.scene.allocator);
        auto snapped = SnapRetargetPoseToGround(input, bench.scene.Intern("toe_l"), bench.issues,
                                                bench.scene.allocator);
        REQUIRE(height && snapped);
        const double real =
            bench.Stand(RetargetSide::Source)[bench.scene.source.Find("pelvis")].translation.z;
        CHECK(math::Abs(height.Value() - real * (index == 0 ? 1.0 : 100.0)) < 0.05);
        CHECK(ik_test::NearPoint(Vec3d(snapped.Value()), Vec3d(3.0, 4.0, 0.0), 1.0e-3));
        REQUIRE(bench.Align(RetargetAlignMethod::Direction, RetargetSide::Source));
        poses[index] = &bench.sourcePose;
    }

    REQUIRE(!poses[0]->rotations.IsEmpty());
    REQUIRE(poses[0]->rotations.Size() == poses[1]->rotations.Size());
    for (usize row = 0; row < poses[0]->rotations.Size(); ++row) {
        CHECK(AngularDistance(poses[0]->rotations[row].rotation,
                              poses[1]->rotations[row].rotation) < AngleError);
    }
}

// 고른 본만 바꾼다. 상대가 없거나 방향이 없는 본은 알린다.
TEST(RetargetPoseAlign_ChosenBones) {
    RandomStream random(AlignSeed + 3);
    AlignBench bench;
    FillRandom(bench, random, RetargetSide::Target);
    bench.TurnAll(RetargetSide::Target, random, 0.4);
    bench.targetPose.pelvisOffset = Vec3(1.0f, 2.0f, 3.0f);
    // 메시에 없는 본의 줄은 끝에 남는다.
    bench.Turn(RetargetSide::Target, "ghost", Degrees(Vec3d(1.0, 0.0, 0.0), 12.0));
    REQUIRE(bench.scene.Bind());
    RetargetPose before(bench.scene.allocator);
    REQUIRE(before.rotations.TryAppend(bench.targetPose.rotations.View()));
    const Name chosen[] = {bench.scene.Intern("lowerarm_l"), bench.scene.Intern("hand_l"),
                           bench.scene.Intern("finger_l"), bench.scene.Intern("nothing")};
    REQUIRE(bench.Align(RetargetAlignMethod::Direction, RetargetSide::Target, chosen));
    CHECK(bench.issues.Size() == 3);
    CHECK(bench.HasIssue(Issue::ChainEnd, "hand_l") &&
          bench.HasIssue(Issue::UnmappedBone, "finger_l") &&
          bench.HasIssue(Issue::MissingBone, "nothing"));
    REQUIRE(bench.targetPose.rotations.Size() == before.rotations.Size());
    CHECK(bench.targetPose.pelvisOffset == Vec3(1.0f, 2.0f, 3.0f));
    for (usize row = 0; row < before.rotations.Size(); ++row) {
        const bool isChosen = before.rotations[row].bone == chosen[0];
        CHECK(bench.targetPose.rotations[row].bone == before.rotations[row].bone);
        CHECK((bench.targetPose.rotations[row].rotation == before.rotations[row].rotation) !=
              isChosen);
    }

    // 모두 맞추기는 이동과 다른 줄을 비우고 시작한다. 두 번 해도 같다.
    REQUIRE(bench.Align(RetargetAlignMethod::Direction));
    CHECK(bench.issues.IsEmpty() && bench.targetPose.pelvisOffset == Vec3::Zero());
    CHECK(bench.RowOf(RetargetSide::Target, "ghost") == Quatd::Identity() &&
          bench.RowOf(RetargetSide::Target, "finger_l") == Quatd::Identity());
    before.rotations.Clear();
    REQUIRE(before.rotations.TryAppend(bench.targetPose.rotations.View()));
    REQUIRE(bench.Align(RetargetAlignMethod::Direction));
    CHECK(SameRows(before, bench.targetPose));
}

// 길이가 없는 사슬은 방향이 없다. 본이 하나인 사슬은 끝 본뿐이다.
TEST(RetargetPoseAlign_ChainsWithoutLength) {
    AlignBench bench;
    RetargetScene& scene = bench.scene;
    for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
        TestSkeleton& skeleton = bench.Skeleton(side);
        const uint32 root = skeleton.Add("root", -1, Vec3::Zero());
        const uint32 start =
            skeleton.Add("start", static_cast<int32>(root), Vec3(0.0f, 0.0f, 50.0f));
        (void)skeleton.Add("end", static_cast<int32>(start),
                           side == RetargetSide::Source ? Vec3::Zero() : Vec3(0.0f, 0.0f, 10.0f));
        scene.AddChain(side, "flat", "start", "end");
        scene.AddChain(side, "single", "root", "root");
    }

    scene.Map("flat", "flat");
    scene.Map("single", "single");
    REQUIRE(scene.Bind());
    REQUIRE(bench.Align(RetargetAlignMethod::Direction));
    CHECK(bench.issues.Size() == 1 &&
          bench.HasIssue(Issue::NoDirection, "start", RetargetSide::Source));
    CHECK(bench.targetPose.rotations.IsEmpty());
    REQUIRE(bench.Align(RetargetAlignMethod::Direction, RetargetSide::Source));
    CHECK(bench.issues.Size() == 1 &&
          bench.HasIssue(Issue::NoDirection, "start", RetargetSide::Source));
}

// 고른 본이 기준 pose의 높이로 돌아온다. 두 번 해도 같다.
TEST(RetargetPoseAlign_SnapsToTheGround) {
    AlignBench bench;
    FillBody(bench.scene.source, {});
    FillBody(bench.scene.target, {});
    AddBodyChains(bench.scene, {}, {});
    REQUIRE(bench.scene.Bind());
    TestSkeleton& skeleton = bench.scene.target;
    const uint32 toe = skeleton.Find("toe_l");
    const double rest = skeleton.ComponentOf(skeleton.reference.View())[toe].translation.z;
    bench.Turn(RetargetSide::Target, "thigh_l", Degrees(Vec3d(0.0, 1.0, 0.0), 40.0));
    bench.Turn(RetargetSide::Target, "calf_r", Degrees(Vec3d(0.0, 1.0, 0.0), 70.0));
    bench.targetPose.pelvisOffset = Vec3(2.0f, 3.0f, 4.0f);
    // 빈 이름이면 지금 가장 낮은 본이다. 두 다리를 모두 굽혔고 왼발이 더 낮다.
    for (const Name bone : {bench.scene.Intern("toe_l"), Name{}}) {
        for (uint32 time = 0; time < 2; ++time) {
            auto moved = SnapRetargetPoseToGround(bench.Input(RetargetSide::Target), bone,
                                                  bench.issues, bench.scene.allocator);
            REQUIRE(moved);
            CHECK(moved.Value().x == 2.0f && moved.Value().y == 3.0f);
            bench.targetPose.pelvisOffset = moved.Value();
            CHECK(math::Abs(bench.Stand(RetargetSide::Target)[toe].translation.z - rest) < 1.0e-3);
        }
    }

    CHECK(bench.issues.IsEmpty());
    const Vec3 kept = bench.targetPose.pelvisOffset;
    auto still =
        SnapRetargetPoseToGround(bench.Input(RetargetSide::Target), bench.scene.Intern("root"),
                                 bench.issues, bench.scene.allocator);
    CHECK(still && still.Value() == kept && bench.HasIssue(Issue::NotUnderPelvis, "root"));
    still =
        SnapRetargetPoseToGround(bench.Input(RetargetSide::Target), bench.scene.Intern("nothing"),
                                 bench.issues, bench.scene.allocator);
    CHECK(still && still.Value() == kept && bench.HasIssue(Issue::MissingBone, "nothing"));
    CHECK(LiftRetargetPelvis(Vec3(1.0f, 2.0f, -9.0f), -88.0) == Vec3(1.0f, 2.0f, 88.0f));
}

TEST(RetargetPoseAlign_Errors) {
    AlignBench bench;
    FillBody(bench.scene.source, {});
    FillBody(bench.scene.target, {});
    AddBodyChains(bench.scene, {}, {});
    bench.Turn(RetargetSide::Source, "upperarm_l", Degrees(Vec3d(1.0, 0.0, 0.0), 40.0));
    REQUIRE(bench.scene.Bind());
    RetargetAlignInput input = bench.Input(RetargetSide::Target);
    input.match.referenceLocal = input.match.referenceLocal.Left(3);
    auto wrong = AlignRetargetPose(input, RetargetAlignMethod::Direction, {}, bench.scene.names,
                                   bench.issues, bench.scene.allocator);
    CHECK(!wrong && wrong.Error() == ErrorCode::InvalidArgument);
    input.align.skeleton = nullptr;
    auto height = RetargetPelvisHeight(input.align, bench.scene.allocator);
    CHECK(!height && height.Error() == ErrorCode::InvalidArgument);

    // 메모리가 어디에서 모자라도 오류로 끝난다.
    test::NFailAllocator failing(bench.scene.allocator);
    constexpr uint64 MaxAttempts = 500;
    bool isDone = false;
    uint64 attempt = 1;
    for (; !isDone && attempt < MaxAttempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto made =
            AlignRetargetPose(bench.Input(RetargetSide::Target), RetargetAlignMethod::GlobalAxes,
                              {}, bench.scene.names, bench.issues, failing);
        const bool hasFailed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        isDone = !hasFailed;
        CHECK(made ? !hasFailed : made.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(isDone && attempt > 2);
}

} // namespace rocks
