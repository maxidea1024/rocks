#pragma once

#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Text/RichText/RichTextDecoration.h>
#include <UiFramework/Text/RichText/RichTextTagView.h>

namespace rocks::ui {

// 태그 하나를 스타일 run이나 인라인 객체로 바꾼다(Docs/Design/UiToolkit 27.4절 — UE
// ITextDecorator). RichText는 앱 데코레이터(등록 순서) → 기본 데코레이터 → 스타일 집합 이름 순으로
// 고른다.
//
// 사용 예(앱 버튼):
//   class ButtonDecorator final : public RichTextDecorator {
//       bool Supports(const RichTextTagView& tag) const noexcept override {
//           return tag.Name() == "widget" && tag.Attribute("id") == Optional<StringView>("save");
//       }
//       Result<RichTextDecoration> Decorate(Allocator& allocator, const RichTextTagView&,
//                                           const FontStyle&) noexcept override {
//           ... return RichTextDecoration{.object = true, .element = button, .baselineOffset =
//           0.0f};
//       }
//   };
class ROCKS_UIFRAMEWORK_API RichTextDecorator {
public:
    virtual ~RichTextDecorator() noexcept = default;

    virtual bool Supports(const RichTextTagView& tag) const noexcept = 0;
    // font는 그 자리의 글꼴(바깥 스타일을 합성한 것 — 기본 크기용)이다. 실패하면 RichText가 경고
    // 로그를 남기고 그 태그를 알 수 없는 태그처럼 둔다.
    virtual Result<RichTextDecoration> Decorate(Allocator& allocator, const RichTextTagView& tag,
                                                const FontStyle& font) noexcept = 0;
};

} // namespace rocks::ui
