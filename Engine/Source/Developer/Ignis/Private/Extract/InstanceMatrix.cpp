#include "InstanceMatrix.h"

namespace rocks::bake_extract {

namespace InstanceMatrix_cpp {

namespace {

// 3 × 3 부분의 행을 수정 Gram-Schmidt로 직교화해 shear를 없앤다(행 길이·X 방향은 둔다 — UE
// FRenderTransform::Orthogonalize, RenderTransform.h:223–242). X나 Y가 0 벡터면 그대로다.
Mat4d RemoveShear(const Mat4d& matrix) noexcept {
    const Vec3d x = matrix.Row(0).Xyz();
    Vec3d y = matrix.Row(1).Xyz();
    Vec3d z = matrix.Row(2).Xyz();
    const double xx = Dot(x, x);
    if (xx == 0.0 || y.LengthSquared() == 0.0) {
        return matrix;
    }

    y = y - x * (Dot(y, x) / xx);
    z = z - x * (Dot(z, x) / xx);
    const double yy = Dot(y, y);
    if (yy != 0.0) {
        z = z - y * (Dot(z, y) / yy);
    }

    Mat4d result = matrix;
    result.SetRow(1, Vec4d(y.x, y.y, y.z, matrix.Row(1).w));
    result.SetRow(2, Vec4d(z.x, z.y, z.z, matrix.Row(2).w));
    return result;
}

} // namespace

} // namespace InstanceMatrix_cpp

Mat4d InstanceMatrix(const Transform& local, const Mat4d& component) noexcept {
    return InstanceMatrix_cpp::RemoveShear(local.ToMatrix() * component);
}

} // namespace rocks::bake_extract
