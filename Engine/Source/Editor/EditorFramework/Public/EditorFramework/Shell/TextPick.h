#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>

namespace rocks::editor {

// 화면에서 고른 문구와 그때의 화면이다(TextPickerExtension::pick — Docs/Design/Localization 7.10절
// "LZ18c 구현 규칙"·"LZ18d 구현 규칙"). 부르는 동안만 유효하다. 나중에 쓰려면 Text는 Clone하고
// 문맥은 복사한다.
struct TextPick {
    const Text& text;
    // 그 문구를 보인 문맥이다.
    const TextContextSnapshot& context;
    // 문구가 있던 창의 그림이다(RGBA, 위에서 아래, 4 byte/픽셀). 찍지 못했으면 비어 있고 크기가
    // 0이다.
    Span<const uint8> pixels{};
    uint32 width = 0;
    uint32 height = 0;
    // 그 그림에서 문구 레이블의 자리다(픽셀).
    Box2<float> area{};
};

} // namespace rocks::editor
