#pragma once

#include <Base/Types.h>
#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigTargetKind.h>
#include <ControlRig/RigValueView.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>

// 축을 목표로 돌리는 계산이다(Docs/Design/ControlRig 13.5절).
namespace rocks::rig_nodes {

// 겨눌 자리나 방향이다. rig의 공간이다.
struct RigAimGoal {
    Vec3d value;
    RigTargetKind kind = RigTargetKind::Position;

    // space를 기준으로 적은 것을 rig의 공간으로 옮긴다. 크기는 쓰지 않는다.
    RigAimGoal PlacedIn(const Transform3d& space) const noexcept;

    // place에서 본 방향이다. 자리면 길이는 거리다.
    Vec3d DirectionFrom(const Vec3d& place) const noexcept {
        return kind == RigTargetKind::Position ? value - place : value;
    }
};

// 돌릴 축이다. 요소를 기준으로 한 단위 벡터다. 가중이 0이면 그 축은 돌리지 않는다.
struct RigAimAxes {
    Vec3d primary;
    Vec3d secondary;
    double primaryWeight = 1.0;
    double secondaryWeight = 1.0;
};

// 축 핀이다. 거짓이면 축이 0이거나 유한하지 않아 InvalidValue나 NotFinite를 알렸다.
bool ReadAimAxis(RigNodeContext& context, const RigValueView& value, Vec3d& out) noexcept;

// 축 핀 둘이다. 둘째가 0이면 굴리지 않게 한다. 규칙은 ReadAimAxis와 같다.
bool ReadAimAxes(RigNodeContext& context, const RigValueView& primary,
                 const RigValueView& secondary, RigAimAxes& out) noexcept;

// 값 핀이다. 거짓이면 NotFinite를 알렸다.
bool ReadAimGoal(RigNodeContext& context, const RigValueView& value, RigTargetKind kind,
                 RigAimGoal& out) noexcept;

// place에 있는 rotation의 첫째 축을 target으로 돌린 뒤, 첫째 축을 축으로 굴려 둘째 축을 up에 맞춘
// 회전이다. 목표가 place에 있으면 첫 번째를, 위쪽이 첫째 축과 나란하면 두 번째를 건너뛴다.
Quatd AimRotation(const Quatd& rotation, const Vec3d& place, const RigAimAxes& axes,
                  const RigAimGoal& target, const RigAimGoal& up) noexcept;

// X축이 앞이고 Z축이 위인 틀에 오른쪽에서 곱하면, 첫째 축이 앞으로 가고 둘째 축이 위쪽으로 가는
// 회전이다. 틀이 어디를 보든 같으므로 틀이 이어지면 결과도 이어진다.
Quatd TurnFromFrame(const RigAimAxes& axes) noexcept;

} // namespace rocks::rig_nodes
