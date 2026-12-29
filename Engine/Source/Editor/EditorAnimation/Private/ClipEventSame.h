#pragma once

#include <Animation/AnimationClip.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 두 이벤트의 저장하는 값이 설정까지 모두 같은지다. 실수는 비트로 견준다. 편집이 실제로 바꾼 것이
// 있는지 볼 때 쓴다. scratch는 설정을 견줄 때만 쓰고, 할당하지 못했거나 견줄 수 없는 설정이면
// 다르다고 답한다. ClipEvent에 필드를 더하면 구현에도 더한다(EditorAnimation_ClipEventSame이
// 알린다). packages의 소유 스레드에서 부른다.
bool IsSameClipEvent(EditorPackageSet& packages, const ClipEvent& a, const ClipEvent& b,
                     Allocator& scratch) noexcept;

} // namespace rocks::editor
