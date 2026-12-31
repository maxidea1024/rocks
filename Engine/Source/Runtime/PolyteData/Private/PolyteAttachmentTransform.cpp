#include <PolyteData/PolyteAttachmentTransform.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

namespace polyte_attachment_transform {

// value보다 작지 않은 가장 작은 float다.
float RoundUp(double value) noexcept {
    const auto rounded = static_cast<float>(value);
    return static_cast<double>(rounded) >= value
               ? rounded
               : static_cast<float>(value * (1.0 + 1.0 / 8388608.0));
}

} // namespace polyte_attachment_transform

} // namespace

double PolyteAttachmentDeterminant(const PolyteAttachmentTransform& transform) noexcept {
    return Dot(Cross(Vec3d(transform.axisX), Vec3d(transform.axisY)), Vec3d(transform.axisZ));
}

float PolyteAttachmentStretch(const PolyteAttachmentTransform& transform) noexcept {
    using namespace polyte_attachment_transform;
    const Vec3d x(transform.axisX);
    const Vec3d y(transform.axisY);
    const Vec3d z(transform.axisZ);
    // 최대 특잇값의 제곱은 (선형 부분)ᵀ(선형 부분)의 최대 고윳값이고, 줄마다 절댓값을 더한 것의
    // 최댓값보다 크지 않다.
    const double xy = math::Abs(Dot(x, y));
    const double yz = math::Abs(Dot(y, z));
    const double zx = math::Abs(Dot(z, x));
    const double largest =
        math::Max(x.LengthSquared() + xy + zx,
                  math::Max(y.LengthSquared() + xy + yz, z.LengthSquared() + yz + zx));
    return RoundUp(math::Sqrt(largest));
}

bool IsPolyteAttachmentValid(const PolyteAttachmentTransform& transform) noexcept {
    const Vec3* const columns[] = {&transform.axisX, &transform.axisY, &transform.axisZ,
                                   &transform.origin};
    for (const Vec3* column : columns) {
        if (!math::IsFinite(column->x) || !math::IsFinite(column->y) ||
            !math::IsFinite(column->z)) {
            return false;
        }
    }

    // 배율이 아주 작아도 되지만, 되돌린 변환을 float 범위에서 셈할 수 있어야 한다.
    const float stretch = PolyteAttachmentStretch(transform);
    const double determinant = math::Abs(PolyteAttachmentDeterminant(transform));
    const auto cubed =
        static_cast<double>(stretch) * static_cast<double>(stretch) * static_cast<double>(stretch);
    return math::IsFinite(stretch) && stretch > 0.0f && determinant > cubed * 1.0e-9;
}

} // namespace rocks
