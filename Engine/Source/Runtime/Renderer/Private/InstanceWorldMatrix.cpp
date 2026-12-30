#include <Renderer/InstanceWorldMatrix.h>

namespace rocks::render {

namespace {

constexpr int InstanceAxes = 3;

// local 행렬의 행 row(0–2는 축, 3은 이동)다.
Vec3d LocalRow(const RenderInstanceMatrix& local, int row) noexcept {
    return Vec3d(static_cast<double>(local.columns[0][row]),
                 static_cast<double>(local.columns[1][row]),
                 static_cast<double>(local.columns[2][row]));
}

void SetXyz(Mat4d& matrix, int row, const Vec3d& value) noexcept {
    matrix.At(row, 0) = value.x;
    matrix.At(row, 1) = value.y;
    matrix.At(row, 2) = value.z;
}

bool IsZero3(const Vec3d& value) noexcept {
    return value.x == 0.0 && value.y == 0.0 && value.z == 0.0;
}

} // namespace

Mat4d InstanceLocalMatrix(const RenderInstanceMatrix& local) noexcept {
    Mat4d matrix = Mat4d::Identity();
    for (int row = 0; row <= InstanceAxes; ++row) {
        SetXyz(matrix, row, LocalRow(local, row));
    }

    return matrix;
}

Mat4d InstanceWorldMatrix(const RenderInstanceMatrix& local,
                          const Mat4d& primitiveToWorld) noexcept {
    const Vec3d axes[InstanceAxes] = {primitiveToWorld.GetScaledAxis(0),
                                      primitiveToWorld.GetScaledAxis(1),
                                      primitiveToWorld.GetScaledAxis(2)};
    const auto turned = [&axes](const Vec3d& value) noexcept {
        return axes[0] * value.x + axes[1] * value.y + axes[2] * value.z;
    };
    Vec3d x = turned(LocalRow(local, 0));
    Vec3d y = turned(LocalRow(local, 1));
    Vec3d z = turned(LocalRow(local, 2));
    if (!IsZero3(x) && !IsZero3(y)) {
        const double xx = Dot(x, x);
        y = y - x * (Dot(y, x) / xx);
        z = z - x * (Dot(z, x) / xx);
        // Y가 X와 나란하면 남는 것이 없다. UE는 여기서 0으로 나눈다(NaN). 납작한 행렬이라 보이지
        // 않으므로 Z를 그대로 둔다.
        if (const double yy = Dot(y, y); yy > 0.0) {
            z = z - y * (Dot(z, y) / yy);
        }
    }

    Mat4d world = Mat4d::Identity();
    SetXyz(world, 0, x);
    SetXyz(world, 1, y);
    SetXyz(world, 2, z);
    SetXyz(world, InstanceAxes,
           turned(LocalRow(local, InstanceAxes)) + primitiveToWorld.GetTranslation());
    return world;
}

bool IsInstanceMirrored(const RenderInstanceMatrix& local) noexcept {
    const Vec3d x = LocalRow(local, 0);
    const Vec3d y = LocalRow(local, 1);
    const Vec3d z = LocalRow(local, 2);
    return Dot(Cross(x, y), z) < 0.0;
}

} // namespace rocks::render
