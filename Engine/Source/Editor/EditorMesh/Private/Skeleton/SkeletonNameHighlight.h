#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

// name의 일부 part를 보이는 label에서 찾는 글 search와 맞는 곳을 강조한다(UE STextBlock
// HighlightText). 글은 name 전체에서 찾으므로, 나누어 보이는 이름("VB"와 "hand")에서도 경계를 넘는
// 글이 두 레이블에 이어진다. part는 name을 자른 것이어야 한다. search의 양끝 공백은 뺀다. 오류:
// 할당 실패, 레이블의 오류.
//
// 사용 예:
//   ROCKS_RETURN_IF_ERROR(HighlightSkeletonName(allocator, *label, name, name, tree.SearchText()));
Result<void> HighlightSkeletonName(Allocator& allocator, ui::TextLabel& label, StringView name,
                                   StringView part, StringView search) noexcept;

} // namespace rocks::editor
