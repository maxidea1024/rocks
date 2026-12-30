#pragma once

#include <Base/Types.h>
#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigValueType.h>

namespace rocks::rig_nodes {

// from 타입의 값을 저절로 to로 바꾸는지다. 핀을 이을 때와 같다(Docs/Design/ControlRig 3.1절). 같은
// 타입도 참이고, 열거형은 정수로 읽는다.
bool CanConvertValue(RigValueType from, RigValueType to) noexcept;

// source의 값 count개를 바꿔 target에 쓴다. CanConvertValue가 참이어야 한다. 각도로 바꿀 수 없는
// 회전은 NotFinite를 알리고 그 자리의 값을 그대로 둔다.
void ConvertValues(RigNodeContext& context, RigValueType from, const void* source, RigValueType to,
                   void* target, uint32 count) noexcept;

} // namespace rocks::rig_nodes
