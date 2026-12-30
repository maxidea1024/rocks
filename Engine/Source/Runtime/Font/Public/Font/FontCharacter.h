#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 미리 구운 글꼴의 문자 하나가 페이지 어디에 있나다(UE FFontCharacter — Docs/Design/Font 4.3.2절).
// 단위는 화소다.
ROCKS_STRUCT()
struct FontCharacter {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Font Character") int32 startU = 0;
    ROCKS_PROPERTY(Edit, Category = "Font Character") int32 startV = 0;
    ROCKS_PROPERTY(Edit, Category = "Font Character") int32 sizeU = 0;
    ROCKS_PROPERTY(Edit, Category = "Font Character") int32 sizeV = 0;
    // PrebakedFontData::pages의 번호다.
    ROCKS_PROPERTY(Edit, Category = "Font Character") uint8 pageIndex = 0;
    // 줄 위쪽에서 글자 칸까지의 거리다(아래가 양수).
    ROCKS_PROPERTY(Edit, Category = "Font Character") int32 verticalOffset = 0;

    friend bool operator==(const FontCharacter&, const FontCharacter&) noexcept = default;
};

} // namespace rocks
