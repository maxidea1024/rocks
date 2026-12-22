#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// 한 점에서 본 사각형이다(UE RectLight.ush FSphericalRect — Ureña 2013). 좌표는 사각형 틀이고
// 원점은 보는 점이다. 넓은 사각형은 입체각을, 입체각이 1e-3 이하면 면을 균일하게 고른다.
struct BakeSphericalRect {
    // 사각형의 두 변 방향과, 보는 점 쪽 법선의 반대가 아닌 쪽(z0 < 0)의 셋째 축이다.
    Vec3d axisX;
    Vec3d axisY;
    Vec3d axisZ;
    double x0 = 0.0;
    double x1 = 0.0;
    double y0 = 0.0;
    double y1 = 0.0;
    // 0 이하다.
    double z0 = 0.0;
    double b0 = 0.0;
    double b1 = 0.0;
    double k = 0.0;
    double solidAngle = 0.0;
};

// center는 보는 점에서 사각형 중심까지의 벡터, extentX·extentY는 반 크기다. 축은 서로 직교하는 단위
// 벡터다.
BakeSphericalRect MakeBakeSphericalRect(const Vec3d& center, const Vec3d& axisX, const Vec3d& axisY,
                                        const Vec3d& axisZ, double extentX,
                                        double extentY) noexcept;

// 사각형 위 한 점까지의 벡터다(보는 점 기준, 정규화하지 않음).
Vec3d SampleBakeSphericalRect(const BakeSphericalRect& rect, double u, double v) noexcept;

// 사각형을 지나는 단위 벡터 direction의 1 / pdf다. distanceSquared는 그 점까지의 거리 제곱이다.
double BakeSphericalRectInversePdf(const BakeSphericalRect& rect, const Vec3d& direction,
                                   double distanceSquared) noexcept;

} // namespace rocks::ignis
