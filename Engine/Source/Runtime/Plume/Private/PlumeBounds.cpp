#include <Core/Math/MathUtility.h>
#include <Plume/PlumeBounds.h>

namespace rocks {

namespace {

constexpr double BoundsHalf = 0.5;
// 행 벡터 규약 행렬의 축 행·이동 행이다(m[row * 4 + column]).
constexpr int32 BoundsXRow = 0;
constexpr int32 BoundsYRow = 1;
constexpr int32 BoundsZRow = 2;
constexpr int32 BoundsTranslationRow = 3;

// UE FMath::Min·Max(a <= b ? a : b) — NaN 차례가 UE와 같도록 platform min·max를 쓰지 않는다.
double BoundsMin(double a, double b) noexcept {
    return a <= b ? a : b;
}

double BoundsMax(double a, double b) noexcept {
    return a >= b ? a : b;
}

bool BoundsFinite(const Vec3d& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z);
}

// e.x·m0 같은 성분 곱의 절댓값이다(UE VectorAbs(VectorMultiply)).
Vec3d BoundsAbsRow(double scale, const Mat4d& matrix, int32 row) noexcept {
    return Vec3d(math::Abs(scale * matrix.At(row, 0)), math::Abs(scale * matrix.At(row, 1)),
                 math::Abs(scale * matrix.At(row, 2)));
}

Vec3d BoundsScaledRow(double scale, const Mat4d& matrix, int32 row) noexcept {
    return Vec3d(scale * matrix.At(row, 0), scale * matrix.At(row, 1), scale * matrix.At(row, 2));
}

} // namespace

PlumeBounds PlumeBounds::FromMinMax(const Vec3d& minValue, const Vec3d& maxValue) noexcept {
    PlumeBounds bounds;
    bounds.min = minValue;
    bounds.max = maxValue;
    bounds.valid = true;
    return bounds;
}

bool PlumeBounds::IsWellFormed() const noexcept {
    if (!valid) {
        return true;
    }

    return BoundsFinite(min) && BoundsFinite(max) && min.x <= max.x && min.y <= max.y &&
           min.z <= max.z;
}

void PlumeBounds::Merge(const PlumeBounds& other) noexcept {
    if (!other.valid) {
        return;
    }

    if (!valid) {
        *this = other;
        return;
    }

    min = Vec3d(BoundsMin(min.x, other.min.x), BoundsMin(min.y, other.min.y),
                BoundsMin(min.z, other.min.z));
    max = Vec3d(BoundsMax(max.x, other.max.x), BoundsMax(max.y, other.max.y),
                BoundsMax(max.z, other.max.z));
}

PlumeBounds PlumeBounds::ExpandedBy(double amount) const noexcept {
    if (!valid) {
        return *this;
    }

    const Vec3d offset(amount, amount, amount);
    return FromMinMax(min - offset, max + offset);
}

Vec3d PlumeBounds::Center() const noexcept {
    return (min + max) * BoundsHalf;
}

Vec3d PlumeBounds::Extent() const noexcept {
    return (max - min) * BoundsHalf;
}

PlumeBounds PlumeBounds::TransformedBy(const Mat4d& matrix) const noexcept {
    if (!valid) {
        return *this;
    }

    const Vec3d origin = Center();
    const Vec3d extent = Extent();
    Vec3d newOrigin = BoundsScaledRow(origin.x, matrix, BoundsXRow);
    newOrigin = newOrigin + BoundsScaledRow(origin.y, matrix, BoundsYRow);
    newOrigin = newOrigin + BoundsScaledRow(origin.z, matrix, BoundsZRow);
    newOrigin = newOrigin + BoundsScaledRow(1.0, matrix, BoundsTranslationRow);
    Vec3d newExtent = BoundsAbsRow(extent.x, matrix, BoundsXRow);
    newExtent = newExtent + BoundsAbsRow(extent.y, matrix, BoundsYRow);
    newExtent = newExtent + BoundsAbsRow(extent.z, matrix, BoundsZRow);
    return FromMinMax(newOrigin - newExtent, newOrigin + newExtent);
}

} // namespace rocks
