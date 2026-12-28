#pragma once

#include <Base/Types.h>
#include <ControlRig/RigControlValue.h>
#include <ControlRig/RigElementKey.h>
#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigValueSlot.h>
#include <ControlRig/RigValueView.h>
#include <Core/Math/Color.h>

// 컨트롤의 값과 핀 사이를 옮긴다(Docs/Design/ControlRig 9.4, 9.9절).
namespace rocks::rig_nodes {

// 핀의 값을 컨트롤의 수 가운데 first부터 넣는다. Bool과 Int는 수 전체를 바꾼다. Transform은 받지
// 않는다.
void PutControlNumbers(const RigValueView& value, uint32 first, RigControlValue& target) noexcept;

// first부터의 수를 핀에 쓴다. Transform은 받지 않는다.
void WriteControlNumbers(RigNodeContext& context, const RigControlValue& value, uint32 first,
                         const RigValueSlot& target) noexcept;

// 모양의 색은 채널마다 1바이트다. 0에서 1 밖의 성분은 자른다. 유한하지 않으면 control의 NotFinite를
// 알리고 거짓이다.
bool ReadShapeColor(RigNodeContext& context, const RigElementKey& control,
                    const RigValueView& value, Color& out) noexcept;

} // namespace rocks::rig_nodes
