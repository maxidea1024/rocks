#pragma once

#include "../GalleryParts.h"
#include "GalleryRichTextSamples.h"

namespace rocks::ui::gallery {

// Text 탭 "RICH TEXT" 묶음이다(Docs/Design/UiToolkit 27.13절): 스타일 섞기, 인라인 아이콘, 인라인
// 버튼 Element, 링크(href·id), 선택·복사 문단, 줄바꿈 문단, 말줄임(End·Middle). 견본은 samples에
// 둔다(self-test 220–229).
Result<SharedPtr<Element>> MakeRichTextTable(GalleryContext& context,
                                             GalleryRichTextSamples& samples) noexcept;

} // namespace rocks::ui::gallery
