#pragma once

#include <UiFramework/Controls/Button.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/Markdown/MarkdownView.h>
#include <UiFramework/Text/RichText/RichText.h>

namespace rocks::ui::gallery {

// Text 탭 리치 텍스트 견본이다(Docs/Design/UiToolkit 27.13절 — self-test 접근자). 견본을 만들면
// 채운다.
struct GalleryRichTextSamples {
    // 굵게·기울임·크기·색·Code 바탕·밑줄·취소선 섞기(한 줄 기준선).
    SharedPtr<RichText> styles{};
    // 인라인 아이콘.
    SharedPtr<RichText> icons{};
    // 인라인 버튼 Element와 그 버튼(누른 횟수는 clicks).
    SharedPtr<RichText> element{};
    SharedPtr<Button> button{};
    uint32 clicks = 0;
    // 링크(27.7절): 0번 href(https — 누르면 브라우저), 1번 id(누르면 linkClicks가 오르고 글자의
    // 횟수가 바뀐다 — 콜백 안에서 SetText).
    SharedPtr<RichText> links{};
    uint32 linkClicks = 0;
    // 선택·복사를 켠 문단(27.8절 — 아이콘은 alt로 복사된다).
    SharedPtr<RichText> selectable{};
    // 마크다운 견본과 그것을 담은 높이 제한 ScrollView(28.8절 — self-test 230–235)다.
    SharedPtr<MarkdownView> markdown{};
    SharedPtr<ScrollView> markdownScroll{};
};

} // namespace rocks::ui::gallery
