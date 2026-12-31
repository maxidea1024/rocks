#pragma once

#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigValueView.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>

// Print 노드가 값을 글로 옮긴다(Docs/Design/ControlRig 9.11절). 사람이 읽는 글이라 다시 값으로 읽지
// 못한다. out이 넘치면 뒤가 잘린다.
namespace rocks::rig_nodes {

// 빈 이름은 None이다.
void AppendDebugName(RigNodeContext& context, Name name, StringBuilderBase& out) noexcept;

// 모든 값 타입이다. 배열은 아니다. 열거형은 번호다. 회전은 도다.
void AppendDebugValue(RigNodeContext& context, const RigValueView& value,
                      StringBuilderBase& out) noexcept;

} // namespace rocks::rig_nodes
