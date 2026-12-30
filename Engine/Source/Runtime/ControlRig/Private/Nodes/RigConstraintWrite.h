#pragma once

#include <Base/Types.h>
#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigRotationOrder.h>
#include <Core/Math/Transform.h>

// 구속한 결과를 자식에 쓴다(Docs/Design/ControlRig 13.4절).
namespace rocks::rig_nodes {

// 따르는 축이다.
struct RigFollowedAxes {
    bool x = false;
    bool y = false;
    bool z = false;

    constexpr bool HasAll() const noexcept {
        return x && y && z;
    }

    constexpr bool IsEmpty() const noexcept {
        return !x && !y && !z;
    }
};

struct RigConstraintWrite {
    // 자식의 부모를 기준으로 갈 곳이다(RigHierarchy::PlacedLocal의 공간).
    Transform3d target;
    // 따르지 않는 축은 지금 값을 둔다. 축이 하나도 없는 성분은 target을 보지 않는다.
    RigFollowedAxes translation;
    RigFollowedAxes rotation;
    RigFollowedAxes scale;
    // 회전의 축을 나누는 각도의 차례다.
    RigRotationOrder rotationOrder = RigRotationOrder::XZY;
    double weight = 1.0;
    RigChildMotion children = RigChildMotion::Follow;
};

// 지금 자리에서 weight만큼 간 것을 쓴다. 쓸 수 없는 target이면 NotFinite를 알린다.
void WriteConstrained(RigExecutionContext& context, uint32 child,
                      const RigConstraintWrite& write) noexcept;

} // namespace rocks::rig_nodes
