#include "../../../Runtime/IkRig/Tests/IkTestRig.h"
#include "../../../Runtime/PoseRetarget/Tests/RetargetProfileScene.h"
#include "RetargetAlignBench.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetargetTools/RetargetPoseCapture.h>
#include <PoseRetargetTools/RetargetPoseEdit.h>
#include <TestSupport/Test.h>

// 클립의 한 프레임에서 리타깃 pose를 만드는 시험이다(Docs/Design/PoseRetarget 7.3절).
namespace rocks {
namespace retarget_pose_capture_tests_file {

using namespace retarget_test;

constexpr uint64 CaptureSeed = 7501;

} // namespace retarget_pose_capture_tests_file

using namespace retarget_pose_capture_tests_file;

// 루트가 돌고 움직인 프레임이어도, 만든 pose로 서면 골반과 그 아래가 프레임과 같다.
TEST(RetargetPoseCapture_StandsLikeTheFrame) {
    RandomStream random(CaptureSeed);
    AlignBench bench;
    BodyShape shape;
    shape.axes = &random;
    FillBody(bench.scene.source, shape);
    FillBody(bench.scene.target, shape);
    AddBodyChains(bench.scene, shape, shape);
    REQUIRE(bench.scene.Bind());
    TestSkeleton& skeleton = bench.scene.source;
    PoseBody(skeleton, random, 0.8, 15.0);
    const uint32 root = skeleton.Find("root");
    skeleton.Turn(root, Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), 1.2));
    skeleton.pose[root].translation = Vec3(30.0f, -20.0f, 5.0f);
    Array<Transform3f> frame(bench.scene.allocator);
    REQUIRE(frame.TryAppend(skeleton.pose.View()));
    const Array<Transform3d> wanted = skeleton.ComponentOf(frame.View());

    RetargetProfileScene asset;
    REQUIRE(asset.ready);
    PoseRetarget& retarget = asset.Retarget();
    auto made = CaptureRetargetPose(retarget, RetargetSide::Source, "Frame",
                                    bench.Input(RetargetSide::Source).align, frame.View(),
                                    bench.scene.names);
    REQUIRE(made && retarget.sourcePose == made.Value() && retarget.sourcePoses.Size() == 1);
    const RetargetPose& pose = retarget.sourcePoses[0];
    for (const RetargetBoneRotation& row : pose.rotations) {
        CHECK(row.bone != skeleton.boneNames[root]);
    }

    bench.sourcePose.pelvisOffset = pose.pelvisOffset;
    REQUIRE(bench.sourcePose.rotations.TryAppend(pose.rotations.View()));
    const Array<Transform3d> stood = bench.Stand(RetargetSide::Source);
    for (uint32 bone = 1; bone < skeleton.Count(); ++bone) {
        CHECK(ik_test::NearPoint(stood[bone].translation, wanted[bone].translation, 0.05));
        CHECK(ik_test::NearRotation(stood[bone].rotation, wanted[bone].rotation, 2.0e-3));
    }

    CHECK(bench.scene.ready);
}

// 기준 pose와 같은 본은 적지 않는다. 잘못된 프레임이면 에셋이 그대로다.
TEST(RetargetPoseCapture_RejectsBadFrames) {
    AlignBench bench;
    FillBody(bench.scene.source, {});
    FillBody(bench.scene.target, {});
    AddBodyChains(bench.scene, {}, {});
    REQUIRE(bench.scene.Bind());
    TestSkeleton& skeleton = bench.scene.source;
    const uint32 hand = skeleton.Find("hand_l");
    skeleton.Turn(hand, Quatd::FromUnitAxisAngle(Vec3d(1.0, 0.0, 0.0), 0.5));
    Array<Transform3f> frame(bench.scene.allocator);
    REQUIRE(frame.TryAppend(skeleton.pose.View()));

    RetargetProfileScene asset;
    REQUIRE(asset.ready);
    PoseRetarget& retarget = asset.Retarget();
    NamePool& names = bench.scene.names;
    const RetargetAlignSide reference = bench.Input(RetargetSide::Source).align;
    auto made = CaptureRetargetPose(retarget, RetargetSide::Source, "Frame", reference,
                                    frame.View(), names);
    REQUIRE(made && retarget.sourcePoses[0].rotations.Size() == 1);
    CHECK(retarget.sourcePoses[0].rotations[0].bone == skeleton.boneNames[hand]);
    CHECK(retarget.sourcePoses[0].pelvisOffset == Vec3::Zero());

    auto wrong = CaptureRetargetPose(retarget, RetargetSide::Source, "Frame", reference,
                                     frame.View().Left(frame.Size() - 1), names);
    CHECK(!wrong && wrong.Error() == ErrorCode::InvalidArgument);
    CHECK(!CaptureRetargetPose(retarget, RetargetSide::Source, "", reference, frame.View(), names));
    frame[hand].translation.x = platform::PlatformMath::QuietNaN<float>();
    wrong = CaptureRetargetPose(retarget, RetargetSide::Source, "Frame", reference, frame.View(),
                                names);
    CHECK(!wrong && wrong.Error() == ErrorCode::InvalidArgument);
    CHECK(retarget.sourcePoses.Size() == 1);
}

} // namespace rocks
