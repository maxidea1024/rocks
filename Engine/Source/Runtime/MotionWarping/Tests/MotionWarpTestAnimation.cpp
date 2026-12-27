#include "MotionWarpTestAnimation.h"

#include <TestSupport/Test.h>

namespace rocks::motion_warp_test {

void TestAnimation::Add(float time, const Vec3d& position,
                        const Rotator<double>& rotation) noexcept {
    REQUIRE(count_ < MaxKeys && (count_ == 0 || double{time} > times_[count_ - 1]));
    times_[count_] = double{time};
    positions_[count_] = position;
    rotations_[count_] = rotation.ToQuaternion();
    ++count_;
}

Transform3d TestAnimation::RootAt(double time) const noexcept {
    uint32 next = 0;
    while (next < count_ && times_[next] <= time) {
        ++next;
    }

    if (next == 0 || next == count_) {
        const uint32 key = next == 0 ? 0 : count_ - 1;
        return Transform3d(rotations_[key], positions_[key], Vec3d::One());
    }

    const double t = (time - times_[next - 1]) / (times_[next] - times_[next - 1]);
    return Transform3d(Slerp(rotations_[next - 1], rotations_[next], t),
                       Lerp(positions_[next - 1], positions_[next], t), Vec3d::One());
}

Transform3f TestAnimation::ExtractMotion(float begin, float end) const noexcept {
    const Transform3d from = RootAt(double{begin});
    const Transform3d to = RootAt(double{end});
    return Transform3f(Quat(from.rotation.Conjugate() * to.rotation),
                       Vec3(from.rotation.UnrotateVector(to.translation - from.translation)),
                       Vec3::One());
}

Transform3f TestAnimation::RootTransform(float time) const noexcept {
    const Transform3d root = RootAt(double{time});
    return Transform3f(Quat(root.rotation), Vec3(root.translation), Vec3::One());
}

Optional<Transform3f> TestAnimation::BoneTransform(Name bone, float time) const noexcept {
    if (bone != hand) {
        return {};
    }

    const Transform3d root = RootAt(double{time});
    return Transform3f(
        Quat(root.rotation * handFromRoot.rotation),
        Vec3(root.translation + root.rotation.RotateVector(handFromRoot.translation)), Vec3::One());
}

} // namespace rocks::motion_warp_test
