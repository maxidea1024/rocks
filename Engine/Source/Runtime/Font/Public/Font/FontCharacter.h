#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 미리 구운 글꼴의 문자 하나가 페이지 어디에 있고 줄의 어디에 놓이나다(UE FFontCharacter —
// Docs/Design/Font 16.3절). 단위는 화소다. UE는 칸의 폭을 글자의 폭으로 쓴다. 여기서는 둘을 따로
// 적으므로 칸이 글자의 폭보다 넓거나 왼쪽으로 넘쳐도 된다.
//
// 사용 예(배율 1로 한 글자를 그린다):
//   const float left = penX + static_cast<float>(character.horizontalOffset);
//   const float top = lineTop + static_cast<float>(character.verticalOffset);
//   // 페이지의 (startU, startV)를 (left, top)에 그린다. sizeU가 0이면 그리지 않는다.
//   penX += character.advance;
ROCKS_STRUCT()
struct FontCharacter {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Font Character") int32 startU = 0;
    ROCKS_PROPERTY(Edit, Category = "Font Character") int32 startV = 0;
    ROCKS_PROPERTY(Edit, Category = "Font Character") int32 sizeU = 0;
    ROCKS_PROPERTY(Edit, Category = "Font Character") int32 sizeV = 0;
    // PrebakedFontData::pages의 번호다.
    ROCKS_PROPERTY(Edit, Category = "Font Character") uint8 pageIndex = 0;
    // 펜 자리에서 글자 칸 왼쪽까지의 거리다(오른쪽이 양수).
    ROCKS_PROPERTY(Edit, Category = "Font Character") int32 horizontalOffset = 0;
    // 줄 위쪽에서 글자 칸까지의 거리다(아래가 양수).
    ROCKS_PROPERTY(Edit, Category = "Font Character") int32 verticalOffset = 0;
    // 다음 글자까지 펜이 나아가는 거리다(PrebakedFontData::kerning을 더하기 전).
    ROCKS_PROPERTY(Edit, Category = "Font Character") float advance = 0.0f;

    friend bool operator==(const FontCharacter&, const FontCharacter&) noexcept = default;
};

} // namespace rocks
