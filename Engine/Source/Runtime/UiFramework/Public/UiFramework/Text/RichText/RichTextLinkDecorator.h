#pragma once

#include <UiFramework/Text/RichText/RichTextDecorator.h>

namespace rocks::ui {

// 기본 링크 데코레이터다(Docs/Design/UiToolkit 27.7절 — UE FHyperlinkDecorator `<a>`).
// <a href="https://…" id="name" style="Bold">글자</>:
//   - href·id 중 하나 이상(빈 값 아님)이 있어야 한다. 그 밖의 속성도 링크 값에 남는다.
//   - style: 스타일 집합 이름(링크 글자에 덮는다 — RichText가 푼다).
// 결과는 link가 참인 스타일 run이다. 자체 닫힘(<a …/>)은 내용이 없어 실패(InvalidArgument)다.
// RichText는 앱 데코레이터 → 아이콘 → 이 데코레이터 → 스타일 집합 순으로 본다.
class ROCKS_UIFRAMEWORK_API RichTextLinkDecorator final : public RichTextDecorator {
public:
    bool Supports(const RichTextTagView& tag) const noexcept override;
    Result<RichTextDecoration> Decorate(Allocator& allocator, const RichTextTagView& tag,
                                        const FontStyle& font) noexcept override;
};

} // namespace rocks::ui
