#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 원점을 지나는 거울 면과 옮기는 방향이다(Docs/Design/MeshModeling 7.5절).
struct MeshMirrorPlane {
    // 면에 수직인 축이다. 0이 X, 1이 Y, 2가 Z다.
    uint32 axis = 0;
    // 참이면 양수 쪽에서 음수 쪽으로 옮긴다.
    bool towardNegative = true;

    double Along(const Vec3d& point) const noexcept {
        return axis == 0 ? point.x : axis == 1 ? point.y : point.z;
    }
    Vec3d Reflect(const Vec3d& point) const noexcept {
        return Vec3d(axis == 0 ? -point.x : point.x, axis == 1 ? -point.y : point.y,
                     axis == 2 ? -point.z : point.z);
    }
    // 가중치를 받는 쪽인가다. 면 위의 점은 아니다.
    bool IsTarget(const Vec3d& point) const noexcept {
        return towardNegative ? Along(point) < 0.0 : Along(point) > 0.0;
    }

    friend constexpr bool operator==(const MeshMirrorPlane&,
                                     const MeshMirrorPlane&) noexcept = default;
};

} // namespace rocks
