#pragma once

#include <UiFramework/Text/RichText/RichTextDecorator.h>

namespace rocks::ui {

// 기본 아이콘 데코레이터다(Docs/Design/UiToolkit 27.4절 — UE FSlateImageRun에 SVG 벡터 brush).
// <icon src="Common/Settings" size="16" color="Primary" alt="Settings"/>:
//   - src: VectorImageKey 경로(필수). 등록 여부는 그릴 때 벡터 이미지 해석기가 판정한다.
//   - size: UI 단위 px(양의 유한수). 없으면 그 자리 글꼴 크기의 em(96 DPI 포인트 × 4/3)이다.
//   - color: 테마 슬롯 이름(ThemeSlotName — "Primary") 또는 #RGB·#RRGGBB·#RRGGBBAA(sRGB). 없으면 그
//     자리 글자색이다.
//   - alt: 복사·접근 글자.
// 범위 태그(<icon …>내용</>)도 아이콘 하나다(내용은 버린다). 값이 잘못되면 InvalidArgument다.
class ROCKS_UIFRAMEWORK_API RichTextIconDecorator final : public RichTextDecorator {
public:
    bool Supports(const RichTextTagView& tag) const noexcept override;
    Result<RichTextDecoration> Decorate(Allocator& allocator, const RichTextTagView& tag,
                                        const FontStyle& font) noexcept override;
};

} // namespace rocks::ui
