#pragma once

#include <Base/Types.h>
#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigValueSlot.h>
#include <ControlRig/RigValueView.h>
#include <Core/Math/Transform.h>

// 시간에 따라 바뀌는 노드가 타입마다 나누지 않고 계산하게 한다(Docs/Design/ControlRig 14.3절).
namespace rocks::rig_nodes {

// 수와 벡터를 변환의 어디에 담을지다.
enum class RigTimedRole : uint8 {
    // 더하고 직선으로 섞는 값이다. 이동에 담는다.
    Amount,
    // 곱하는 값이다. 크기에 담는다.
    Factor
};

// Float, Vec2, Vec3, Quaternion, Transform을 변환 하나로 읽는다. 없는 부분은 항등이고 회전의 길이는
// 1이다. 거짓이면 유한하지 않거나 회전의 길이가 0이라 알렸다.
bool ReadTimed(RigNodeContext& context, const RigValueView& value, RigTimedRole role,
               Transform3d& out) noexcept;

// ReadTimed를 되돌린다.
void WriteTimed(RigNodeContext& context, const Transform3d& value, RigTimedRole role,
                const RigValueSlot& target) noexcept;

// from에서 to로 ratio만큼 간 것이다. 이동과 크기는 직선이고 회전은 짧은 쪽이다.
Transform3d MixTimed(const Transform3d& from, const Transform3d& to, double ratio) noexcept;

// next가 유한하면 state에 적는다. 아니면 NotFinite를 알리고 state는 그대로다. 한 번 넘친 값이
// 기억에 남아 다음 프레임까지 망치지 않게 한다.
bool KeepTimed(RigNodeContext& context, const Transform3d& next, Transform3d& state) noexcept;

} // namespace rocks::rig_nodes
