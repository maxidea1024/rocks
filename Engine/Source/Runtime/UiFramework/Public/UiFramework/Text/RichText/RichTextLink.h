#pragma once

#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

// 리치 텍스트 링크 하나의 값이다(Docs/Design/UiToolkit 27.7절 — UE FSlateHyperlinkRun의 메타데이터
// 맵). 링크 태그의 속성 전체(이름·이스케이프를 푼 값)를 빌려 보는 보기라 그것을 준 호출(클릭 콜백,
// RichText::Link) 동안만 유효하다 — 그 사이 마크업을 바꾸면(SetText·Refresh) 더 읽지 않는다.
//
// 사용 예(클릭 콜백):
//   rich->SetOnLinkClicked(RichText::LinkClickedHandler::CreateLambda(
//       [&](const RichTextLink& link) noexcept {
//           if (link.Id() == "settings") { OpenSettings(); return true; }
//           return false;   // href가 있으면 LinkService로 연다
//       }));
class ROCKS_UIFRAMEWORK_API RichTextLink {
public:
    // data 안 속성 하나의 위치다.
    struct Field {
        usize nameOffset = 0;
        usize nameLength = 0;
        usize valueOffset = 0;
        usize valueLength = 0;
    };

    RichTextLink(usize index, StringView data, Span<const Field> fields) noexcept;

    // 문서 순서 번호(0부터)다.
    usize Index() const noexcept;
    // href 속성이다. 없으면 빈 값이다.
    StringView Href() const noexcept;
    // id 속성이다. 없으면 빈 값이다.
    StringView Id() const noexcept;
    usize AttributeCount() const noexcept;
    StringView AttributeName(usize index) const noexcept;
    StringView AttributeValue(usize index) const noexcept;
    // 같은 이름이 여럿이면 앞의 것이다.
    Optional<StringView> Attribute(StringView name) const noexcept;

private:
    usize index_ = 0;
    StringView data_{};
    Span<const Field> fields_{};
};

} // namespace rocks::ui
