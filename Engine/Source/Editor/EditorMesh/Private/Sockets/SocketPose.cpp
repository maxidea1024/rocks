#include "SocketPose.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>

namespace rocks::editor {

namespace socket_pose_file {

namespace {

// 두 방향이 나란하다고 보는 사이각의 sin 값이다.
constexpr double ParallelSine = 1.0e-4;

// 각 next를 돌림은 같고 from에 가장 가까운 값으로 바꾼다.
double Nearest(double from, double next) noexcept {
    return from + Rotator<double>::NormalizeAxis(next - from);
}

} // namespace

} // namespace socket_pose_file

using namespace socket_pose_file;

Optional<Rotator<double>> TurnSocket(const SocketPose& pose, const Quatd& turn) noexcept {
    const Rotator<double>& from = pose.rotation;
    const auto next = Rotator<double>::TryFromQuaternion(turn * from.ToQuaternion());
    if (!next) {
        return {};
    }

    return Rotator<double>(Nearest(from.pitch, next.Value().pitch),
                           Nearest(from.yaw, next.Value().yaw),
                           Nearest(from.roll, next.Value().roll));
}

Optional<Rotator<double>> SocketRotationOnSurface(const Vec3d& normal,
                                                  const Vec3d& tangent) noexcept {
    const auto up = normal.TryNormalize();
    if (!up) {
        return {};
    }

    const Vec3d y = up.Value();
    auto x = Cross(y, tangent.NormalizedOr(Vec3d())).TryNormalize(ParallelSine);
    if (!x) {
        // normal과 가장 덜 나란한 축으로 대신한다.
        const Vec3d other = math::Abs(y.z) < 0.9 ? Vec3d::UnitZ() : Vec3d::UnitX();
        x = Cross(y, other).TryNormalize();
    }

    if (!x) {
        return {};
    }

    const Vec3d z = Cross(x.Value(), y);
    // 행이 축이다.
    Mat4d axes = Mat4d::Identity();
    const Vec3d rows[] = {x.Value(), y, z};
    for (usize row = 0; row < 3; ++row) {
        axes.At(row, 0) = rows[row].x;
        axes.At(row, 1) = rows[row].y;
        axes.At(row, 2) = rows[row].z;
    }

    const auto turned = Quatd::TryFromRotationMatrix(axes);
    const auto rotation = turned ? Rotator<double>::TryFromQuaternion(turned.Value())
                                 : Result<Rotator<double>>::Failure(turned.Error());
    return rotation ? Optional<Rotator<double>>(rotation.Value()) : Optional<Rotator<double>>();
}

} // namespace rocks::editor
