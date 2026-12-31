#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 페이지에서 글자 사이에 비우는 화소 수다(UE XPadding·YPadding — Docs/Design/Font 5.2절).
ROCKS_STRUCT()
struct FontPagePadding {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Padding", Min = 0, Max = 256) int32 x = 1;
    ROCKS_PROPERTY(Edit, Category = "Padding", Min = 0, Max = 256) int32 y = 1;

    friend bool operator==(const FontPagePadding&, const FontPagePadding&) noexcept = default;
};

} // namespace rocks
