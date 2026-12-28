#pragma once

#include <Base/Types.h>
#include <ControlRig/RigSplineType.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>

namespace rocks::rig_nodes {

// 조절점으로 만드는 곡선이다(Docs/Design/ControlRig 15.3절). 조절점 사이마다 구간 하나이고, 닫힌
// 곡선은 마지막 점과 첫 점 사이가 하나 더 있다.
struct RigPointCurve {
    static constexpr uint32 MinOpenPoints = 2;
    static constexpr uint32 MinClosedPoints = 3;

    // 열린 곡선은 MinOpenPoints개, 닫힌 곡선은 MinClosedPoints개부터다. 회전의 길이는 1이다.
    Span<const Transform3d> points;
    RigSplineType type = RigSplineType::Hermite;
    bool isClosed = false;

    uint32 SegmentCount() const noexcept {
        const uint32 count = static_cast<uint32>(points.Size());
        return isClosed ? count : count - 1;
    }

    // 구간의 part(0에서 1)에서의 자리다. slope는 곡선이 가는 쪽이고 길이에는 뜻이 없다.
    Vec3d At(uint32 segment, double part, Vec3d& slope) const noexcept;

    // 구간의 두 조절점의 변환을 섞은 것이다. 자리는 곡선의 것이 아니다.
    Transform3d Blended(uint32 segment, double part) const noexcept;

private:
    // 닫힌 곡선에서 양쪽으로 넘어간 번호도 받는다.
    const Vec3d& Place(int64 index) const noexcept;
    // Hermite의 접선이다.
    Vec3d SlopeAt(int64 point) const noexcept;

    Vec3d OnHermite(uint32 segment, double part, Vec3d& slope) const noexcept;
    Vec3d OnClosedBSpline(uint32 segment, double part, Vec3d& slope) const noexcept;
    Vec3d OnOpenBSpline(double ratio, Vec3d& slope) const noexcept;
};

} // namespace rocks::rig_nodes
