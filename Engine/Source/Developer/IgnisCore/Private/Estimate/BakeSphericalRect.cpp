#include "BakeSphericalRect.h"

#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>

namespace rocks::ignis {

namespace BakeSphericalRect_cpp {

// 이 입체각 이하면 면을 균일하게 고른다(UE SPHERICAL_RECT_MIN_SOLIDANGLE).
constexpr double MinimumSolidAngle = 1e-3;

double SafeAsin(double value) noexcept {
    return deterministic::Asin(math::Min(math::Max(value, -1.0), 1.0));
}

// value / sqrt(value² + other²)다. 둘 다 0이면 0이다.
double SineOf(double value, double other) noexcept {
    const double lengthSquared = value * value + other * other;
    return lengthSquared > 0.0 ? value / math::Sqrt(lengthSquared) : 0.0;
}

} // namespace BakeSphericalRect_cpp

BakeSphericalRect MakeBakeSphericalRect(const Vec3d& center, const Vec3d& axisX, const Vec3d& axisY,
                                        const Vec3d& axisZ, double extentX,
                                        double extentY) noexcept {
    using namespace BakeSphericalRect_cpp;
    const Vec3d local(Dot(axisX, center), Dot(axisY, center), Dot(axisZ, center));
    BakeSphericalRect rect;
    rect.axisX = axisX;
    rect.axisY = axisY;
    rect.axisZ = local.z > 0.0 ? -axisZ : axisZ;
    rect.x0 = local.x - extentX;
    rect.x1 = local.x + extentX;
    rect.y0 = local.y - extentY;
    rect.y1 = local.y + extentY;
    rect.z0 = -math::Abs(local.z);
    // 네 변이 이루는 면의 법선에서 z 성분만 남는다(사각형이 축에 맞춰져 있으므로).
    const double n0 = SineOf(-rect.y0, rect.z0);
    const double n1 = SineOf(rect.x1, rect.z0);
    const double n2 = SineOf(rect.y1, rect.z0);
    const double n3 = SineOf(-rect.x0, rect.z0);
    rect.b0 = n0;
    rect.b1 = n2;
    rect.k = SafeAsin(n2 * n3) + SafeAsin(n3 * n0);
    rect.solidAngle = SafeAsin(n0 * n1) + SafeAsin(n1 * n2) + rect.k;
    return rect;
}

Vec3d SampleBakeSphericalRect(const BakeSphericalRect& rect, double u, double v) noexcept {
    using namespace BakeSphericalRect_cpp;
    double x = rect.x0 + (rect.x1 - rect.x0) * u;
    double y = rect.y0 + (rect.y1 - rect.y0) * v;
    if (rect.solidAngle > MinimumSolidAngle) {
        const double angle = u * rect.solidAngle - rect.k;
        const double sine = deterministic::Sin(angle);
        // sin이 0이면 f가 무한대라 cu의 극한이 0이다.
        double cu = 0.0;
        if (sine != 0.0) {
            const double f = (deterministic::Cos(angle) * rect.b0 + rect.b1) / sine;
            const double length = math::Sqrt(f * f + rect.b0 * rect.b0);
            cu = length > 0.0 ? (f > 0.0 ? 1.0 : -1.0) / length : 0.0;
            cu = math::Min(math::Max(cu, -1.0), 1.0);
        }

        const double rest = 1.0 - cu * cu;
        x = rest > 0.0 ? -(cu * rect.z0) / math::Sqrt(rest) : (cu > 0.0 ? rect.x1 : rect.x0);
        x = math::Min(math::Max(x, rect.x0), rect.x1);
        const double planeSquared = x * x + rect.z0 * rect.z0;
        const double plane = math::Sqrt(planeSquared);
        const double h0 = SineOf(rect.y0, plane);
        const double h1 = SineOf(rect.y1, plane);
        const double h = h0 + v * (h1 - h0);
        const double remaining = 1.0 - h * h;
        y = remaining > 0.0 ? h * plane / math::Sqrt(remaining) : rect.y1;
        y = math::Min(math::Max(y, rect.y0), rect.y1);
    }

    return rect.axisX * x + rect.axisY * y + rect.axisZ * rect.z0;
}

double BakeSphericalRectInversePdf(const BakeSphericalRect& rect, const Vec3d& direction,
                                   double distanceSquared) noexcept {
    using namespace BakeSphericalRect_cpp;
    if (rect.solidAngle > MinimumSolidAngle) {
        return rect.solidAngle;
    }

    const double area = (rect.x1 - rect.x0) * (rect.y1 - rect.y0);
    return area * math::Abs(Dot(direction, rect.axisZ)) / distanceSquared;
}

} // namespace rocks::ignis
