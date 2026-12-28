#include "BakeBoxTriangle.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>

namespace rocks::ignis {

namespace BakeBoxTriangle_cpp {

// 축 하나에서 떨어져 있는지다. 꼭짓점은 상자 가운데를 원점으로 한 것이다.
bool IsApart(const Vec3d& axis, const Vec3d& a, const Vec3d& b, const Vec3d& c,
             const Vec3d& half) noexcept {
    const double reach =
        half.x * math::Abs(axis.x) + half.y * math::Abs(axis.y) + half.z * math::Abs(axis.z);
    const double onA = Dot(axis, a);
    const double onB = Dot(axis, b);
    const double onC = Dot(axis, c);
    return math::Min(onA, math::Min(onB, onC)) > reach ||
           math::Max(onA, math::Max(onB, onC)) < -reach;
}

} // namespace BakeBoxTriangle_cpp

bool DoesBakeTriangleReachBox(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& center,
                              const Vec3d& half) noexcept {
    using namespace BakeBoxTriangle_cpp;
    const Vec3d localA = a - center;
    const Vec3d localB = b - center;
    const Vec3d localC = c - center;
    const Vec3d edges[] = {localB - localA, localC - localB, localA - localC};
    const Vec3d boxAxes[] = {Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), Vec3d(0.0, 0.0, 1.0)};
    for (const Vec3d& axis : boxAxes) {
        if (IsApart(axis, localA, localB, localC, half)) {
            return false;
        }
    }

    if (IsApart(Cross(edges[0], edges[1]), localA, localB, localC, half)) {
        return false;
    }

    for (const Vec3d& axis : boxAxes) {
        for (const Vec3d& edge : edges) {
            if (IsApart(Cross(axis, edge), localA, localB, localC, half)) {
                return false;
            }
        }
    }

    return true;
}

} // namespace rocks::ignis
