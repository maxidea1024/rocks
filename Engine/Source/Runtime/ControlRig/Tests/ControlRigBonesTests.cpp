#include "RigTestHierarchy.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <ControlRig/ControlRigBones.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
using namespace rocks::rig_test;

namespace control_rig_bones_tests_file {

namespace {

Result<SharedPtr<const ControlRigBones>> Make(RigScene& scene, Span<const ControlRigBone> bones,
                                              Span<const Name> curves = {}) noexcept {
    return ControlRigBones::Create(bones, curves, scene.allocator);
}

ErrorCode ErrorOf(RigScene& scene, Span<const ControlRigBone> bones) noexcept {
    const auto made = Make(scene, bones);
    CHECK(!made);
    return made ? ErrorCode::NotReady : made.Error();
}

} // namespace

TEST(ControlRigBones_KeepTheMeshOrder) {
    RigScene scene;
    const Name root = scene.Text("root");
    const Name hand = scene.Text("hand");
    const Name grip = scene.Text("grip");
    const ControlRigBone list[] = {
        {root, -1, Turned(0.0, 90.0, 0.0, 1.0), false},
        {hand, 0, At(10.0, 0.0, 0.0), false},
        {grip, 1, At(0.0, 0.0, 5.0), true},
        // 이름이 비었거나 겹치는 소켓과 빈 커브는 뺀다.
        {hand, 0, At(1.0, 0.0, 0.0), true},
        {Name(), 0, At(1.0, 0.0, 0.0), true},
        {scene.Text("tip"), 1, At(0.0, 0.0, 6.0), true},
    };
    const Name curves[] = {scene.Text("blink"), Name(), scene.Text("smile")};
    const auto made = Make(scene, list, curves);
    REQUIRE(made);
    const ControlRigBones& bones = *made.Value();
    CHECK(bones.Bones().Size() == 4 && bones.PoseBoneCount() == 2);
    CHECK(bones.Curves().Size() == 2 && bones.Curves()[1] == curves[2]);
    CHECK(bones.Find(root) == 0 && bones.Find(hand) == 1 && bones.Find(grip) == 2);
    CHECK(bones.Find(list[5].name) == 3 && bones.Bones()[3].isSocket);
    CHECK(bones.Find(Name()) == ControlRigBones::NoBone);
    CHECK(bones.Find(curves[0]) == ControlRigBones::NoBone);
    CHECK(NearTransform(
        Transform3d(Quatd::Identity(), bones.ComponentPose()[1].translation, Vec3d::One()),
        At(1.0, 10.0, 0.0)));
    CHECK(NearTransform(
        Transform3d(Quatd::Identity(), bones.ComponentPose()[2].translation, Vec3d::One()),
        At(1.0, 10.0, 5.0)));
    CHECK(NearRotation(bones.ComponentPose()[2].rotation, list[0].local.rotation));

    const auto empty = Make(scene, {});
    CHECK(empty && empty.Value()->PoseBoneCount() == 0 &&
          empty.Value()->Find(root) == ControlRigBones::NoBone);
}

TEST(ControlRigBones_RejectBrokenSkeletons) {
    RigScene scene;
    const Name root = scene.Text("root");
    const Name hand = scene.Text("hand");
    const Transform3d still = Transform3d::Identity();
    const ControlRigBone unnamed[] = {{Name(), -1, still, false}};
    CHECK(ErrorOf(scene, unnamed) == ErrorCode::InvalidArgument);
    const ControlRigBone repeated[] = {{root, -1, still, false}, {root, 0, still, false}};
    CHECK(ErrorOf(scene, repeated) == ErrorCode::InvalidArgument);
    for (const int32 parent :
         {1, 2, -2, NumericLimits<int32>::Max(), NumericLimits<int32>::Min()}) {
        const ControlRigBone list[] = {{root, -1, still, false}, {hand, parent, still, false}};
        CHECK(ErrorOf(scene, list) == ErrorCode::InvalidArgument);
    }

    const ControlRigBone late[] = {
        {root, -1, still, false}, {scene.Text("grip"), 0, still, true}, {hand, 0, still, false}};
    CHECK(ErrorOf(scene, late) == ErrorCode::InvalidArgument);
    const double infinity = platform::PlatformMath::Infinity<double>();
    for (const bool isSocket : {false, true}) {
        const ControlRigBone list[] = {{root, -1, still, false},
                                       {hand, 0, At(infinity, 0.0, 0.0), isSocket}};
        CHECK(ErrorOf(scene, list) == ErrorCode::InvalidArgument);
    }
}

TEST(ControlRigBones_FailedAllocationsAreReported) {
    RigScene scene;
    const ControlRigBone list[] = {{scene.Text("root"), -1, At(1.0, 0.0, 0.0), false},
                                   {scene.Text("grip"), 0, At(1.0, 0.0, 0.0), true}};
    const Name curves[] = {scene.Text("blink")};
    test::NFailAllocator failing(scene.allocator);
    uint64 attempt = 1;
    for (;; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto made = ControlRigBones::Create(list, curves, failing);
        if (made) {
            break;
        }

        CHECK(made.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(attempt > 4);
}

} // namespace control_rig_bones_tests_file
