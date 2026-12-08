#pragma once

#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Text/RichText/RichTextDecoration.h>
#include <UiFramework/Text/RichText/RichTextTagView.h>

namespace rocks::ui {

// 태그 하나를 스타일 run이나 인라인 객체로 바꾼다(Docs/Design/UiToolkit 27.4절 — UE
// ITextDecorator). RichText는 앱 데코레이터(등록 순서) → 기본 데코레이터 → 스타일 집합 이름 순으로
// 고른다.
//
// 같은 데코레이터가 다른 소유자를 위해 다시 불릴 수 있다(말줄임 전체 글자 툴팁 사본 — 27.4·27.9절).
// Decorate는 부를 때마다 새 Element를 돌려주고(부모가 있는 Element는 붙지 못한다) 소유자 전용
// 부수효과를 두지 않는다. 사본도 데코레이터를 공유 소유한다.
//
// 사용 예(앱 버튼 — 부를 때마다 새로 만든다):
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
