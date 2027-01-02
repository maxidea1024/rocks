#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonSocketMotion.h"
#include "../Private/Skeleton/SkeletonSocketValues.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/NamePool.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 소켓 gizmo의 움직임과 여러 소켓이 함께 가진 값의 순수 시험이다(Docs/Design/MeshEditor 17.8절).
using namespace rocks;

namespace skeleton_socket_motion_tests_file {

using editor::EditorViewportGizmoDelta;
using editor::MoveBoneOffset;
using editor::MoveBoneSocket;
using editor::ShareBoneSocketValues;
using editor::SocketField;

namespace {

constexpr double MotionTolerance = 1.0e-6;

Quatd TurnAbout(const Vec3d& axis, double degrees) noexcept {
    return Quatd::FromUnitAxisAngle(axis, math::DegreesToRadians(degrees));
}

Vec3d Scaled(const Vec3d& value, const Vec3d& scale) noexcept {
    return Vec3d(value.x * scale.x, value.y * scale.y, value.z * scale.z);
}

// joint의 공간의 방향을 메시 공간으로 옮긴 것이다.
Vec3d OutOf(const Transform& joint, const Vec3d& direction) noexcept {
    return Quatd(joint.rotation).RotateVector(Scaled(direction, joint.scale));
}

BoneSocket StartSocket() noexcept {
    BoneSocket socket;
    socket.relativeLocation = Vec3d(1.0, 2.0, 3.0);
    socket.relativeRotation = Rotator<double>(10.0, 350.0, -20.0);
    socket.relativeScale = Vec3d(1.0, 2.0, -3.0);
    return socket;
}

} // namespace

// 부모 관절이 돌거나 커지거나 뒤집혀 있어도 소켓은 메시 공간에서 끈 만큼 움직인다.
TEST(SkeletonSocketMotion_MovesInMeshSpace) {
    const Vec3d scales[] = {Vec3d(1.0, 1.0, 1.0), Vec3d(2.0, 0.5, 4.0), Vec3d(-1.0, 2.0, -3.0)};
    const Vec3d wanted(7.0, -4.0, 5.0);
    for (const Vec3d& scale : scales) {
        const Transform joint(TurnAbout(Vec3d(0.6, 0.0, 0.8), 70.0), Vec3d(5.0, 6.0, 7.0), scale);
        const BoneSocket start = StartSocket();
        const BoneSocket moved = MoveBoneSocket(start, joint, {.translation = wanted});
        CHECK(OutOf(joint, moved.relativeLocation - start.relativeLocation)
                  .Equals(wanted, MotionTolerance));
        CHECK(moved.relativeRotation == start.relativeRotation &&
              moved.relativeScale == start.relativeScale);
    }

    // 배율이 0인 축으로는 움직이지 않는다.
    const Transform flat(Quatd::Identity(), Vec3d(), Vec3d(1.0, 0.0, 1.0));
    CHECK(MoveBoneSocket(StartSocket(), flat, {.translation = wanted})
              .relativeLocation.Equals(Vec3d(8.0, 2.0, 8.0), MotionTolerance));
}

// 회전은 메시 공간의 축으로 돈다. 거울인 관절에서도 보이는 방향이 같고, 자리는 그대로다.
TEST(SkeletonSocketMotion_TurnsInMeshSpace) {
    const Vec3d scales[] = {Vec3d(1.0, 1.0, 1.0), Vec3d(-1.0, 1.0, 1.0), Vec3d(1.0, -1.0, -1.0),
                            Vec3d(-1.0, -1.0, -1.0)};
    const Quatd turn = TurnAbout(Vec3d(0.0, 0.6, 0.8), 40.0);
    for (const Vec3d& scale : scales) {
        const Transform joint(TurnAbout(Vec3d(0.6, 0.0, 0.8), 70.0), Vec3d(5.0, 6.0, 7.0), scale);
        const BoneSocket start = StartSocket();
        const BoneSocket moved = MoveBoneSocket(start, joint, {.rotation = turn});
        const Quatd before = start.relativeRotation.ToQuaternion();
        const Quatd after = moved.relativeRotation.ToQuaternion();
        CHECK(OutOf(joint, after.GetAxisX())
                  .Equals(turn.RotateVector(OutOf(joint, before.GetAxisX())), MotionTolerance));
        CHECK(OutOf(joint, after.GetAxisZ())
                  .Equals(turn.RotateVector(OutOf(joint, before.GetAxisZ())), MotionTolerance));
        CHECK(moved.relativeLocation.Equals(start.relativeLocation, MotionTolerance));
    }

    // 각은 시작한 각에 이어진다.
    BoneSocket turned;
    turned.relativeRotation = Rotator<double>(0.0, 350.0, 0.0);
    const BoneSocket next =
        MoveBoneSocket(turned, Transform(), {.rotation = TurnAbout(Vec3d::UnitZ(), 90.0)});
    CHECK(math::Abs(next.relativeRotation.yaw - 440.0) <= MotionTolerance);
}

// 크기는 소켓의 축마다 비를 곱하고 부모 관절의 배율과 상관없다.
TEST(SkeletonSocketMotion_Scales) {
    const Transform joint(TurnAbout(Vec3d::UnitX(), 30.0), Vec3d(1.0, 1.0, 1.0),
                          Vec3d(5.0, 5.0, 5.0));
    const BoneSocket start = StartSocket();
    const BoneSocket moved = MoveBoneSocket(start, joint, {.scale = Vec3d(2.0, -1.0, 0.5)});
    CHECK(moved.relativeScale.Equals(Vec3d(2.0, -2.0, -1.5), MotionTolerance));
    CHECK(moved.relativeLocation == start.relativeLocation &&
          moved.relativeRotation == start.relativeRotation);
}

// 본에 더한 자세도 메시 공간에서 끈 만큼 움직이고 돈다. base가 돌거나 커지거나 뒤집혀 있어도
// 같다. 크기는 본의 축마다 비를 곱한다.
TEST(SkeletonBoneMotion_MovesInMeshSpace) {
    const Vec3d scales[] = {Vec3d(1.0, 1.0, 1.0), Vec3d(2.0, 0.5, 4.0), Vec3d(-1.0, 2.0, -3.0)};
    const Vec3d wanted(7.0, -4.0, 5.0);
    const Transform start(TurnAbout(Vec3d(0.8, 0.6, 0.0), 25.0), Vec3d(1.0, 2.0, 3.0),
                          Vec3d(1.0, 2.0, -3.0));
    for (const Vec3d& scale : scales) {
        const Transform base(TurnAbout(Vec3d(0.6, 0.0, 0.8), 70.0), Vec3d(5.0, 6.0, 7.0), scale);
        const Transform moved = MoveBoneOffset(start, base, {.translation = wanted});
        CHECK(OutOf(base, moved.translation - start.translation).Equals(wanted, MotionTolerance));
        CHECK(moved.rotation == start.rotation && moved.scale == start.scale);
        const Transform sized = MoveBoneOffset(start, base, {.scale = Vec3d(2.0, -1.0, 0.5)});
        CHECK(sized.scale.Equals(Vec3d(2.0, -2.0, -1.5), MotionTolerance) &&
              sized.translation == start.translation && sized.rotation == start.rotation);
    }

    // 배율이 0인 축으로는 움직이지 않는다.
    const Transform flat(Quatd::Identity(), Vec3d(), Vec3d(1.0, 0.0, 1.0));
    CHECK(MoveBoneOffset(start, flat, {.translation = wanted})
              .translation.Equals(Vec3d(8.0, 2.0, 8.0), MotionTolerance));

    const Vec3d mirrors[] = {Vec3d(1.0, 1.0, 1.0), Vec3d(-1.0, 1.0, 1.0), Vec3d(1.0, -1.0, -1.0),
                             Vec3d(-1.0, -1.0, -1.0)};
    const Quatd turn = TurnAbout(Vec3d(0.0, 0.6, 0.8), 40.0);
    for (const Vec3d& scale : mirrors) {
        const Transform base(TurnAbout(Vec3d(0.6, 0.0, 0.8), 70.0), Vec3d(5.0, 6.0, 7.0), scale);
        const Transform turned = MoveBoneOffset(start, base, {.rotation = turn});
        CHECK(OutOf(base, turned.rotation.GetAxisX())
                  .Equals(turn.RotateVector(OutOf(base, start.rotation.GetAxisX())),
                          MotionTolerance));
        CHECK(OutOf(base, turned.rotation.GetAxisZ())
                  .Equals(turn.RotateVector(OutOf(base, start.rotation.GetAxisZ())),
                          MotionTolerance));
        CHECK(turned.translation == start.translation && turned.scale == start.scale);
    }
}

// 같은 값만 남고 다른 값은 빈다. 하나라도 기본값이 아니면 되돌릴 수 있다.
TEST(SkeletonSocketValues_Share) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize(NamePoolConfig{}));
    const auto grip = names.TryIntern("Grip");
    const auto back = names.TryIntern("Back");
    REQUIRE(grip && back);
    const editor::SharedBoneSocketValues none = ShareBoneSocketValues({});
    CHECK(!none.name.HasValue() && !none.alwaysAnimated.HasValue() &&
          !none.components[0][0].HasValue() && !none.changed[0]);

    BoneSocket sockets[3];
    sockets[0].name = grip.Value();
    sockets[0].boneName = back.Value();
    sockets[0].relativeLocation = Vec3d(1.0, 0.0, 0.0);
    sockets[1] = sockets[0];
    sockets[1].name = back.Value();
    sockets[1].relativeRotation.yaw = 30.0;
    // 셋째가 첫째와 같아도 갈린 값은 비어 있다.
    sockets[2] = sockets[0];
    sockets[2].forceAlwaysAnimated = false;

    const auto one = ShareBoneSocketValues(Span<const BoneSocket>(sockets, 1));
    CHECK(one.name.HasValue() && one.name.Value() == grip.Value() &&
          one.alwaysAnimated == Optional<bool>(true) && !one.alwaysAnimatedChanged);

    constexpr usize Location = static_cast<usize>(SocketField::Location);
    constexpr usize Rotation = static_cast<usize>(SocketField::Rotation);
    constexpr usize Scale = static_cast<usize>(SocketField::Scale);
    const auto all = ShareBoneSocketValues(sockets);
    CHECK(!all.name.HasValue() && all.bone.HasValue() && all.bone.Value() == back.Value());
    CHECK(all.components[Location][0] == Optional<double>(1.0) && all.changed[Location]);
    CHECK(all.changed[Rotation] && !all.changed[Scale]);
    usize differing = 0;
    for (const Optional<double>& angle : all.components[Rotation]) {
        differing += angle.HasValue() ? 0u : 1u;
    }

    CHECK(differing == 1u && all.components[Scale][2] == Optional<double>(1.0));
    CHECK(!all.alwaysAnimated.HasValue() && all.alwaysAnimatedChanged);
}

} // namespace skeleton_socket_motion_tests_file

#endif
