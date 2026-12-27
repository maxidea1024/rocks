#include "MeshBuildInternal.h"

// 빌드 결과의 bounds다(Docs/Design/MeshAnimationAssets 5.2절 12단계). 빌드와 LOD 축소가 함께 쓴다.
namespace rocks::mesh_build {

// 렌더 정점 위치의 상자와 상자 중심 구(UE BuildVertexBuffer 끝 부분), 그다음 bounds 확장(UE
// UStaticMesh::CalculateExtendedBounds — 확장이 있으면 구 반지름 = 상자 반대각선). 넘침 없이
// double로 계산한다.
MeshBuildBounds ComputeBounds(Span<const Vec3> positions, const Vec3d& positiveExtension,
                              const Vec3d& negativeExtension) noexcept {
    MeshBuildBounds bounds;
    if (!positions.IsEmpty()) {
        Vec3d minimum(positions[0]);
        Vec3d maximum(positions[0]);
        for (const Vec3& position : positions) {
            const Vec3d value(position);
            minimum = ComponentMin(minimum, value);
            maximum = ComponentMax(maximum, value);
        }

        const Vec3d center = (minimum + maximum) * 0.5;
        double radiusSquared = 0.0;
        for (const Vec3& position : positions) {
            const Vec3d offset = Vec3d(position) - center;
            radiusSquared = math::Max(radiusSquared, offset.x * offset.x + offset.y * offset.y +
                                                         offset.z * offset.z);
        }

        bounds.boxMin = minimum;
        bounds.boxMax = maximum;
        bounds.sphereRadius = math::Sqrt(radiusSquared);
    }

    const bool extended = !(positiveExtension == Vec3d(0.0, 0.0, 0.0)) ||
                          !(negativeExtension == Vec3d(0.0, 0.0, 0.0));
    if (extended) {
        bounds.boxMin = bounds.boxMin - negativeExtension;
        bounds.boxMax = bounds.boxMax + positiveExtension;
        const Vec3d extent = (bounds.boxMax - bounds.boxMin) * 0.5;
        bounds.sphereRadius =
            math::Sqrt(extent.x * extent.x + extent.y * extent.y + extent.z * extent.z);
    }

    return bounds;
}

MeshBuildBounds MergeBounds(const MeshBuildBounds& left, const MeshBuildBounds& right) noexcept {
    MeshBuildBounds merged;
    merged.boxMin = ComponentMin(left.boxMin, right.boxMin);
    merged.boxMax = ComponentMax(left.boxMax, right.boxMax);
    const Vec3d center = (merged.boxMin + merged.boxMax) * 0.5;
    const auto reach = [&](const MeshBuildBounds& bounds) noexcept {
        return ((bounds.boxMin + bounds.boxMax) * 0.5 - center).Length() + bounds.sphereRadius;
    };
    const double corner = ((merged.boxMax - merged.boxMin) * 0.5).Length();
    merged.sphereRadius = math::Min(corner, math::Max(reach(left), reach(right)));
    return merged;
}

} // namespace rocks::mesh_build
