#pragma once

#include <Core/Result.h>
#include <Inspector/InspectorValueEditors.h>

namespace rocks::editor {

// 글 칸 inside 옆에 제안 목록을 여는 단추를 둔 칸이다(FieldHandle::OffersSuggestions가 참인 행).
// 고른 값은 칸에 적은 것과 같은 길로 쓴다. 오류: 할당·배치 실패.
Result<InspectorValueCell> MakeSuggestedValue(const InspectorValueArgs& args,
                                              InspectorValueCell&& inside) noexcept;

} // namespace rocks::editor
