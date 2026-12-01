#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiCore/PaintList.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Text/RichText/RichTextObjectKind.h>
#include <UiFramework/Text/RichText/RichTextRunStyle.h>

namespace rocks::ui {

// 데코레이터 결과다(Docs/Design/UiToolkit 27.4절). object가 거짓이면 스타일 run(style을 바깥
// 스타일에 덮는다), 참이면 인라인 객체 하나(범위 태그의 내용은 버린다).
//
// link(스타일 run만 — 27.7절): 참이면 내용이 링크다. 링크 값은 그 태그의 속성 전체(href·id 등)이고,
// 스타일은 바깥 ⊕ 스타일 집합 Hyperlink ⊕ style 속성의 집합 스타일 ⊕ style이다. 보통 점선,
// hover·초점 실선 밑줄이다.
//
// 객체 값:
//   - Element: element(자식이 된다 — 크기는 그 원하는 크기).
//   - Icon: icon 키, size(UI 단위 px), color(비면 그 자리 글자색).
//   - Image: image(텍스처 글리프 — resource·uv·tint), size.
//   - baselineOffset: 기준선에서 객체 아래까지(UE FSlateImageRun Baseline — 0이면 객체 아래가
//     기준선). 비면 글자 상자 가운데다(아이콘 기본 — 27.5절).
//   - alt: 복사·접근 글자(호출 동안만 유효 — RichText가 복사한다).
struct RichTextDecoration {
    bool object = false;
    bool link = false;
    RichTextRunStyle style{};
    RichTextObjectKind kind = RichTextObjectKind::Element;
    SharedPtr<Element> element{};
    VectorImageKey icon{};
    Optional<ColorRef> color{};
    PaintGlyph image{};
    Vec2 size{};
    Optional<float> baselineOffset{};
    StringView alt = {};
};

} // namespace rocks::ui
