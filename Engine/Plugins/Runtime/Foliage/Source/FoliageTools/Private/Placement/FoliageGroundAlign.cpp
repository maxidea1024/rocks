#include "FoliageGroundAlign.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Foliage/Cells/FoliageInstance.h>
#include <FoliageTools/Placement/FoliagePaintType.h>
#include <FoliageTools/Placement/FoliagePlacementRules.h>
#include <FoliageTools/Surface/FoliageSurfaceTracer.h>

namespace rocks {

Quatd FoliageNormalRotation(const Vec3d& normal, float maxAngle) noexcept {
    Rotator<double> align = Rotator<double>::FromDirection(normal);
    // 메시는 X가 아니라 위쪽 축을 따라 만들어져 있다.
    align.pitch = Rotator<double>::NormalizeAxis(align.pitch - 90.0);
    if (maxAngle > 0.0f) {
        const double limit = static_cast<double>(maxAngle);
        align.pitch = math::Clamp(align.pitch, -limit, limit);
    }

    return align.ToQuaternion();
}

Result<Vec3d> FoliageGroundNormal(const FoliagePaintType& type, FoliageSurfaceTracer& tracer,
                                  const FoliageSurfaceQuery& query, const FoliageSurfaceHit& hit,
                                  FoliageSurfaceVisitor* visitor) noexcept {
    if (!type.AveragesNormal()) {
        return Result<Vec3d>::Success(hit.normal);
    }

    FoliageNormalSampling sampling = type.NormalSampling();
    // 식생 가까이에서 시작한 광선이라 늘리지 않으면 비탈에서 둘레가 모두 빗나간다.
    sampling.extension = sampling.radius * 2.0;
    return tracer.AverageNormal(query, hit, sampling, visitor);
}

void AlignFoliageToNormal(const FoliagePlacementRules& rules, const Transform& cell,
                          const Vec3d& normal, FoliageInstance& instance) noexcept {
    // 법선은 월드의 것이고 회전은 칸 공간의 것이다.
    const Quatd turn = cell.rotation;
    const Quaternion<float> upright(turn * Quatd(instance.preAlignRotation));
    auto local = (turn.Conjugate() * Quatd(rules.AlignedRotation(upright, normal))).TryNormalize();
    if (local) {
        instance.rotation = Quaternion<float>(local.Value());
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
