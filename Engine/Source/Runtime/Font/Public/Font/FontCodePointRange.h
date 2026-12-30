#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 문자 구간이다(양 끝을 포함한다 — Docs/Design/Font 4.3.1절). 예: 한글 음절은 {0xAC00, 0xD7A3}이다.
// 바른 값은 first ≤ last ≤ 0x10FFFF다. 바른지는 ValidateFont가 본다.
ROCKS_STRUCT()
struct FontCodePointRange {
    ROCKS_GENERATED_BODY()

    FontCodePointRange() noexcept = default;

    constexpr FontCodePointRange(uint32 firstCodePoint, uint32 lastCodePoint) noexcept
        : first(firstCodePoint), last(lastCodePoint) {
    }

    ROCKS_PROPERTY(Edit, Category = "Range", Max = 1114111) uint32 first = 0;
    ROCKS_PROPERTY(Edit, Category = "Range", Max = 1114111) uint32 last = 0;

    friend bool operator==(const FontCodePointRange&, const FontCodePointRange&) noexcept = default;
};

} // namespace rocks
