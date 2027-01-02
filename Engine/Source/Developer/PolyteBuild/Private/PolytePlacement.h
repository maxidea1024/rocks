#pragma once

#include <Core/Math/MathUtility.h>
#include <PolyteBuild/PolyteClusterSet.h>
#include <PolyteData/PolyteAttachmentTransform.h>

// 붙임의 변환을 double로 셈한다(Docs/Design/Polyte 11.3.3절).
namespace rocks::polyte_build {

// 부품 공간과 메시 공간 사이를 오간다. 변환은 IsPolyteAttachmentValid여야 한다.
class Placement {
public:
    Placement() noexcept = default;

    explicit Placement(const PolyteAttachmentTransform& transform) noexcept
        : x_(transform.axisX), y_(transform.axisY), z_(transform.axisZ), origin_(transform.origin),
          determinant_(PolyteAttachmentDeterminant(transform)),
          stretch_(PolyteAttachmentStretch(transform)), yz_(Cross(y_, z_)), zx_(Cross(z_, x_)),
          xy_(Cross(x_, y_)) {
    }

    // 거울처럼 뒤집는다. 삼각형이 도는 방향과 쌍법선의 부호를 바꿔야 한다.
    bool IsMirrored() const noexcept {
        return determinant_ < 0.0;
    }

    float Stretch() const noexcept {
        return stretch_;
    }

    // 넓이가 몇 배가 되는지의 평균이다(세 축을 향한 면의 것).
    double AreaScale() const noexcept {
        return (yz_.Length() + zx_.Length() + xy_.Length()) / 3.0;
    }

    Vec3d Point(const Vec3d& point) const noexcept {
        return Direction(point) + origin_;
    }

    Vec3d Direction(const Vec3d& direction) const noexcept {
        return x_ * direction.x + y_ * direction.y + z_ * direction.z;
    }

    // 표면에 수직인 방향이다. 길이는 맞추지 않는다. 여인수 행렬만 곱하면 거울 변환에서 안쪽을
    // 향한다.
    Vec3d Normal(const Vec3d& normal) const noexcept {
        const Vec3d turned = yz_ * normal.x + zx_ * normal.y + xy_ * normal.z;
        return IsMirrored() ? -turned : turned;
    }

    // 메시 공간의 방향을 부품 공간으로 되돌린다.
    Vec3d InverseDirection(const Vec3d& direction) const noexcept {
        return Vec3d(Dot(yz_, direction), Dot(zx_, direction), Dot(xy_, direction)) / determinant_;
    }

    Vec3d InversePoint(const Vec3d& point) const noexcept {
        return InverseDirection(point - origin_);
    }

    // 메시 공간의 상자(가운데에서 세 축으로 half까지)를 부품 공간으로 되돌려 감싸는 상자의
    // 절반이다. 그 가운데는 InversePoint다.
    Vec3d InverseHalf(const Vec3d& half) const noexcept {
        return Vec3d(Dot(yz_.GetAbs(), half), Dot(zx_.GetAbs(), half), Dot(xy_.GetAbs(), half)) /
               math::Abs(determinant_);
    }

    PolyteSphere Sphere(const PolyteSphere& sphere) const noexcept {
        // 가운데를 float로 옮긴 만큼까지 감싸게 조금 키운다.
        const Vec3d center = Point(Vec3d(sphere.center));
        PolyteSphere placed;
        placed.center = Vec3(center);
        const double radius = static_cast<double>(sphere.radius) * static_cast<double>(stretch_) +
                              (Vec3d(placed.center) - center).Length();
        placed.radius = static_cast<float>(radius * (1.0 + 1.0 / 4194304.0));
        return placed;
    }

    // 옮긴 상자를 감싸는 상자다.
    void Box(const Vec3& boxMin, const Vec3& boxMax, Vec3& placedMin,
             Vec3& placedMax) const noexcept {
        const Vec3d middle = Point((Vec3d(boxMin) + Vec3d(boxMax)) * 0.5);
        const Vec3d half = (Vec3d(boxMax) - Vec3d(boxMin)) * 0.5;
        const Vec3d reach = x_.GetAbs() * half.x + y_.GetAbs() * half.y + z_.GetAbs() * half.z;
        placedMin = Vec3(middle - reach);
        placedMax = Vec3(middle + reach);
    }

    float Length(float length) const noexcept {
        return length * stretch_;
    }

private:
    Vec3d x_ = Vec3d::UnitX();
    Vec3d y_ = Vec3d::UnitY();
    Vec3d z_ = Vec3d::UnitZ();
    Vec3d origin_{};
    double determinant_ = 1.0;
    float stretch_ = 1.0f;
    // 여인수 행렬의 열이다.
    Vec3d yz_ = Vec3d::UnitX();
    Vec3d zx_ = Vec3d::UnitY();
    Vec3d xy_ = Vec3d::UnitZ();
};

} // namespace rocks::polyte_build
