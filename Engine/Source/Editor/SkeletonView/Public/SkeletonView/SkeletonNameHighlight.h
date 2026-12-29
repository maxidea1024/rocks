#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

// name의 일부 part에서 찾는 글 search와 맞는 구간(part의 byte)을 앞에서부터 ranges 끝에 더한다.
// 규칙은 HighlightSkeletonName과 같다. 오류: 할당 실패.
ROCKS_SKELETONVIEW_API Result<void>
FindSkeletonNameHighlights(StringView name, StringView part, StringView search,
                           Array<ui::TextByteRange>& ranges) noexcept;

// name의 일부 part를 보이는 label에서 찾는 글 search와 맞는 곳을 강조한다(UE STextBlock
// HighlightText). 글은 name 전체에서 찾으므로, 나누어 보이는 이름("VB"와 "hand")에서도 경계를 넘는
// 글이 두 레이블에 이어진다. part는 name을 자른 것이어야 한다. search의 양끝 공백은 뺀다. 오류:
// 할당 실패, 레이블의 오류.
//
// 사용 예:
//   ROCKS_RETURN_IF_ERROR(HighlightSkeletonName(allocator, *label, name, name, tree.SearchText()));
ROCKS_SKELETONVIEW_API Result<void> HighlightSkeletonName(Allocator& allocator,
                                                          ui::TextLabel& label, StringView name,
                                                          StringView part,
                                                          StringView search) noexcept;

} // namespace rocks::editor
