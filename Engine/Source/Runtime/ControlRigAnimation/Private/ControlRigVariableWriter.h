#pragma once

#include <ControlRig/RigValueSlot.h>
#include <ControlRig/RigValueView.h>
#include <Core/Result.h>

namespace rocks::detail {

// 유한하지 않은 수가 없는지다. 배열이면 원소를 모두 본다.
bool IsUsableRigValue(const RigValueView& value) noexcept;

// from을 변수의 자리에 옮긴다. 오류(to는 그대로다): 타입이나 배열인지가 다르면 TypeMismatch,
// 유한하지 않은 수가 있으면 InvalidArgument, OutOfMemory.
Result<void> WriteRigVariable(const RigValueView& from, const RigValueSlot& to) noexcept;

} // namespace rocks::detail
