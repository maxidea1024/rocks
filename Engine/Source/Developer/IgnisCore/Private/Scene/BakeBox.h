#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <IgnisCore/Estimate/BakeGeometry.h>
#include <IgnisCore/Scene/BakeMesh.h>
#include <IgnisCore/Scene/BakeTransform.h>

namespace rocks::ignis {

// 축에 나란한 상자다. 점을 하나도 더하지 않았으면 비어 있다.
struct BakeBox {
    void Add(const Vec3d& point) noexcept {
        low = isEmpty ? point
                      : Vec3d(math::Min(low.x, point.x), math::Min(low.y, point.y),
                              math::Min(low.z, point.z));
        high = isEmpty ? point
                       : Vec3d(math::Max(high.x, point.x), math::Max(high.y, point.y),
                               math::Max(high.z, point.z));
        isEmpty = false;
    }

    // 꼭짓점이다. index의 bit 0–2가 x·y·z의 높은 쪽이다.
    Vec3d CornerAt(uint32 index) const noexcept {
        return Vec3d((index & 1u) != 0 ? high.x : low.x, (index & 2u) != 0 ? high.y : low.y,
                     (index & 4u) != 0 ? high.z : low.z);
    }

    static constexpr uint32 CornerCount = 8;

    Vec3d low;
    Vec3d high;
    bool isEmpty = true;
};

// 메시의 지역 상자다.
inline BakeBox BakeMeshBox(const BakeMesh& mesh) noexcept {
    BakeBox out;
    for (const Vec3& position : mesh.positions) {
        out.Add(Vec3d(position));
    }

    return out;
}

// 지역 상자를 옮겨 감싼 장면 상자다.
inline BakeBox TransformBakeBox(const BakeTransform& transform, const BakeBox& local) noexcept {
    BakeBox out;
    for (uint32 corner = 0; corner < BakeBox::CornerCount && !local.isEmpty; ++corner) {
        out.Add(Vec3d(TransformBakePoint(transform, Vec3(local.CornerAt(corner)))));
    }

    return out;
}

} // namespace rocks::ignis
