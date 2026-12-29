#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 공개 에셋 칸(InspectorObjectEntryBox·InspectorAssetEntryBox)의 current가 준 값의 상태다. 값
// 하나로 말할 수 없는 상태를 칸에 알린다. Value가 아니면 current를 묻지 않고, 무엇을 고르거나
// 비워도(None이어도) onChanged를 부른다.
//
// 사용 예:
//   .status = Delegate<InspectorEntryStatus()>::CreateLambda([this]() noexcept {
//       return HasSameTexture() ? InspectorEntryStatus::Value : InspectorEntryStatus::Mixed; })
enum class InspectorEntryStatus : uint8 {
    // current가 값이다(null은 None).
    Value,
    // 대상마다 값이 다르다. "Multiple Values"로 보인다.
    Mixed,
    // 값은 있지만 에셋을 찾을 수 없다. "Missing Asset"으로 보인다.
    Missing
};

} // namespace rocks::editor
