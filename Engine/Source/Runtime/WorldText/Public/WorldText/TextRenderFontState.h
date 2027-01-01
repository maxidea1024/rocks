#pragma once

#include <Base/Types.h>

namespace rocks {

// 월드 글자가 고른 글꼴의 상태다(Docs/Design/Font 18.6·18.9절). 편집기가 글꼴 칸에 까닭을 보이는 데
// 쓴다. 까닭의 자세한 글은 로그와 글꼴 편집기에 있다.
enum class TextRenderFontState : uint8 {
    // 글꼴이 없거나, 아직 읽는 중이거나, 읽지 못했다.
    Unread,
    Drawable,
    // 필요할 때 그리는(OnDemand) 글꼴이라 그리지 않는다. 미리 구운 글꼴을 골라야 한다.
    OnDemand,
    // 미리 구운 글꼴이지만 값이 잘못되어(ValidateFont) 그리지 않는다.
    Invalid
};

} // namespace rocks
