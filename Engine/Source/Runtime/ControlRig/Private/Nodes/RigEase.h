#pragma once

#include <ControlRig/RigEaseType.h>
#include <ControlRig/RigNodeContext.h>

namespace rocks::rig_nodes {

// value를 type의 모양으로 휜다. 0에서 1 밖은 자르고, 끝은 어느 모양이나 0과 1이다. Back과
// Elastic은 사이에서 0과 1을 벗어난다.
double EaseRatio(RigEaseType type, double value) noexcept;

// minimum에서 maximum까지 ratio만큼 간 정도를 다시 휜 것이다. Linear는 자르지 않아 1보다 크거나
// 음수인 정도도 그대로다.
double EaseBetween(RigEaseType type, double minimum, double maximum, double ratio) noexcept;

// 모양을 고르는 핀이다. 거짓이면 모르는 번호라 InvalidValue를 알렸다.
bool ReadEase(RigNodeContext& context, const RigValueView& value, RigEaseType& out) noexcept;

} // namespace rocks::rig_nodes
