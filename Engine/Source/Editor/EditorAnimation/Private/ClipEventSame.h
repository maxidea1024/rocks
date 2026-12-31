#pragma once

#include <Animation/AnimationClip.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>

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

// IsSameClipEvent가 견주는 모든 값의 해시다. 같은 이벤트면 해시도 같다. 이 실행 안에서만 쓴다.
// 설정을 바이트로 만들지 못했으면(할당 실패) 비어 있다. scratch와 스레드는 위와 같다.
Optional<ContentHash> HashClipEvent(EditorPackageSet& packages, const ClipEvent& event,
                                    Allocator& scratch) noexcept;

} // namespace rocks::editor
