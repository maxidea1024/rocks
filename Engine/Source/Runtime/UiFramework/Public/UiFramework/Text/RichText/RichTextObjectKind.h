#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 리치 텍스트 인라인 객체 종류다(Docs/Design/UiToolkit 27.4절 — UE FSlateWidgetRun·FSlateImageRun).
enum class RichTextObjectKind : uint8 {
    // 자식 Element(입력을 받는다).
    Element,
    // SVG 벡터 brush(그리기만).
    Icon,
    // 텍스처 글리프(그리기만 — UiWidget 이미지 데코레이터).
    Image
};

} // namespace rocks::ui
