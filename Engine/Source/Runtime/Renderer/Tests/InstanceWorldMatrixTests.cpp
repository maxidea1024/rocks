#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Renderer/InstanceWorldMatrix.h>
#include <TestSupport/Test.h>

// 인스턴스 world 행렬 시험이다(Docs/Design/Renderer 55.3절, 55.8절 시험 3). 참조는 UE 5.8
// FRenderTransform::Orthogonalize(RenderTransform.h)를 옮긴 것이다.
using namespace rocks;

namespace instance_world_matrix_tests_file {

using render::InstanceLocalMatrix;
using render::InstanceWorldMatrix;
using render::RenderInstanceMatrix;

RenderInstanceMatrix ToLocal(const Mat4d& matrix) noexcept {
    RenderInstanceMatrix local;
    for (int column = 0; column < 3; ++column) {
        for (int row = 0; row < 4; ++row) {
            local.columns[column][row] = static_cast<float>(matrix.At(row, column));
        }
    }

    return local;
}

Mat4d Placed(const Vec3d& position, const Rotator<double>& rotation, const Vec3d& scale) noexcept {
    return Transform(rotation.ToQuaternion(), position, scale).ToMatrix();
}

// UE 식이다: X는 그대로, Y는 X 성분을 빼고, Z는 X와 새 Y 성분을 뺀다. X나 Y가 0이면 그대로 둔다.
Mat4d OrthogonalizeLikeUnreal(const Mat4d& matrix) noexcept {
    const Vec3d x = matrix.GetScaledAxis(0);
    Vec3d y = matrix.GetScaledAxis(1);
    Vec3d z = matrix.GetScaledAxis(2);
    const double xLength = Dot(x, x);
    if (xLength == 0.0 || Dot(y, y) == 0.0) {
        return matrix;
    }

    y = y - x * (Dot(x, y) / xLength);
    z = z - x * (Dot(x, z) / xLength) - y * (Dot(y, z) / Dot(y, y));
    Mat4d out = matrix;
    const Vec3d rows[3] = {x, y, z};
    for (int row = 0; row < 3; ++row) {
        out.At(row, 0) = rows[row].x;
        out.At(row, 1) = rows[row].y;
        out.At(row, 2) = rows[row].z;
    }

    return out;
}

bool IsNear(const Mat4d& left, const Mat4d& right, double tolerance) noexcept {
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            const double size = math::Max(1.0, math::Abs(right.At(row, column)));
            if (math::Abs(left.At(row, column) - right.At(row, column)) > tolerance * size) {
                return false;
            }
        }
    }

    return true;
}

TEST(InstanceWorldMatrix_MatchesUnrealOrthogonalize) {
    RandomStream random(7);
    const auto value = [&random](double low, double high) noexcept {
        return low + (high - low) * (random.NextUInt32() / 4294967296.0);
    };
    bool same = true;
    bool orthogonal = true;
    bool keepsDeterminant = true;
    for (uint32 index = 0; index < 500; ++index) {
        const auto rotation = [&] {
            return Rotator<double>(value(-90, 90), value(-180, 180), value(-180, 180));
        };
        const auto scale = [&] {
            const Vec3d size(value(0.2, 5), value(0.2, 5), value(0.2, 5));
            // 음수 scale을 섞는다.
            return Vec3d(index % 3 == 0 ? -size.x : size.x, index % 5 == 0 ? -size.y : size.y,
                         size.z);
        };
        const RenderInstanceMatrix local = ToLocal(Placed(
            Vec3d(value(-1e4, 1e4), value(-1e4, 1e4), value(-1e3, 1e3)), rotation(), scale()));
        const Mat4d primitive = Placed(Vec3d(value(-1e7, 1e7), value(-1e7, 1e7), value(-1e5, 1e5)),
                                       rotation(), scale());
        const Mat4d world = InstanceWorldMatrix(local, primitive);
        // 비균일 scale 둘이 서로 다른 방향이라 곱에는 shear가 있다.
        const Mat4d product = InstanceLocalMatrix(local) * primitive;
        same = same && IsNear(world, OrthogonalizeLikeUnreal(product), 1e-9);
        const Vec3d x = world.GetScaledAxis(0);
        const Vec3d y = world.GetScaledAxis(1);
        const Vec3d z = world.GetScaledAxis(2);
        const double size = x.Length() * y.Length() * z.Length();
        orthogonal = orthogonal && math::Abs(Dot(x, y)) < 1e-9 * size + 1e-9 &&
                     math::Abs(Dot(x, z)) < 1e-9 * size + 1e-9 &&
                     math::Abs(Dot(y, z)) < 1e-9 * size + 1e-9;
        keepsDeterminant =
            keepsDeterminant && math::Abs(world.Determinant() - product.Determinant()) <
                                    1e-7 * math::Abs(product.Determinant());
        const bool mirrored = render::IsInstanceMirrored(local) != (primitive.Determinant() < 0.0);
        keepsDeterminant = keepsDeterminant && mirrored == (world.Determinant() < 0.0);
    }

    CHECK(same);
    CHECK(orthogonal);
    CHECK(keepsDeterminant);
}

// 손으로 계산한 값이다: X (1, 0, 0), Y (1, 2, 0), Z (1, 1, 3) → Y (0, 2, 0), Z (0, 0, 3).
TEST(InstanceWorldMatrix_RemovesShear) {
    Mat4d sheared = Mat4d::Identity();
    sheared.At(1, 0) = 1.0;
    sheared.At(1, 1) = 2.0;
    sheared.At(2, 0) = 1.0;
    sheared.At(2, 1) = 1.0;
    sheared.At(2, 2) = 3.0;
    sheared.At(3, 0) = 5.0;
    const Mat4d world = InstanceWorldMatrix(ToLocal(sheared), Mat4d::Translation(Vec3d(10, 0, 0)));
    CHECK(world.GetScaledAxis(0) == Vec3d(1, 0, 0));
    CHECK(world.GetScaledAxis(1) == Vec3d(0, 2, 0));
    CHECK(world.GetScaledAxis(2) == Vec3d(0, 0, 3));
    CHECK(world.GetTranslation() == Vec3d(15, 0, 0));
}

// 길이가 0인 축은 그대로 둔다. X와 나란한 Y가 있어도 유한하다.
TEST(InstanceWorldMatrix_KeepsFlatMatricesFinite) {
    Mat4d flat = Mat4d::Identity();
    flat.At(0, 0) = 0.0;
    flat.At(2, 0) = 1.0;
    const Mat4d zeroX = InstanceWorldMatrix(ToLocal(flat), Mat4d::Identity());
    CHECK(zeroX.GetScaledAxis(0) == Vec3d(0, 0, 0) && zeroX.GetScaledAxis(1) == Vec3d(0, 1, 0));
    CHECK(zeroX.GetScaledAxis(2) == Vec3d(1, 0, 1));
    CHECK(!render::IsInstanceMirrored(ToLocal(flat)));

    Mat4d parallel = Mat4d::Identity();
    parallel.At(1, 0) = 2.0;
    parallel.At(1, 1) = 0.0;
    parallel.At(2, 0) = 4.0;
    const Mat4d world = InstanceWorldMatrix(ToLocal(parallel), Mat4d::Identity());
    CHECK(world.IsFinite());
    CHECK(world.GetScaledAxis(1) == Vec3d(0, 0, 0) && world.GetScaledAxis(2) == Vec3d(0, 0, 1));
}

} // namespace instance_world_matrix_tests_file
