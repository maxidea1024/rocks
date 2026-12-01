#pragma once

#include "../GalleryParts.h"
#include "../RichText/GalleryRichTextSamples.h"

namespace rocks::ui::gallery {

// Text 탭 "MARKDOWN" 묶음이다(Docs/Design/UiToolkit 28.8절): 제목·강조·코드·목록·작업 목록·인용·표·
// 구분선·링크(https·#조각)·아이콘 그림·모르는 그림·엔티티·HTML 주석·<br>을 담은 견본 문서 하나를
// 높이 제한 ScrollView 안에 둔다(선택·복사 켬). 견본은 samples에 둔다(self-test 230–235).
Result<SharedPtr<Element>> MakeMarkdownSample(GalleryContext& context,
                                              GalleryRichTextSamples& samples) noexcept;

} // namespace rocks::ui::gallery
