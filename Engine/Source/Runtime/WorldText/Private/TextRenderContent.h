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
};

} // namespace rocks::detail
