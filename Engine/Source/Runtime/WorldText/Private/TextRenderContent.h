#pragma once

#include "TextRenderGeometry.h"

#include <Core/Text/String.h>

namespace rocks::detail {

// TextRenderComponent가 지금 값으로 놓은 글이다.
struct TextRenderContent {
    explicit TextRenderContent(Allocator& allocator) noexcept
        : resolved(allocator), layout(allocator), runs(allocator) {
    }

    // 언어를 풀어 layout에 쓴 글이다.
    String resolved;
    PrebakedTextLayout layout;
    Array<TextRenderRun> runs;
    // 글의 지역 상자다(TextRenderBounds). 놓은 줄이 없으면 빈 상자다.
    Box<double> bounds = Box<double>::Empty();
};

} // namespace rocks::detail
