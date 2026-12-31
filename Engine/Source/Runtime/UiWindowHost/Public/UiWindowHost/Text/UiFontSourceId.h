#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// FontText에 붙인 글꼴 소스의 번호다(FontText::AddFontSource가 주고 다시 쓰지 않는다).
enum class UiFontSourceId : uint32 {
    // 소스가 없다. 글꼴 에셋을 고른 글자도 호스트 기본 글꼴로 보인다.
    None = 0,
};

} // namespace rocks::ui
