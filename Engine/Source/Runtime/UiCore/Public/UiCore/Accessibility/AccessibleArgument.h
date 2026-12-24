#pragma once

#include <Core/Text/StringView.h>
#include <UiCore/Accessibility/AccessibleTextSpan.h>

namespace rocks::ui {

// 동작에 딸린 값이다. text는 부르는 동안만 유효하다.
struct AccessibleArgument {
    // SetText가 넣을 글자다.
    StringView text{};
    // SetNumber가 넣을 수다. 요소가 자기 범위로 맞춘다.
    double number = 0;
    // 동작을 부탁한 사용자다(초점을 받을 사용자).
    uint32 user = 0;
    // SelectText와 RevealText의 구간이다. 요소가 지금 글 안으로 맞춘다.
    AccessibleTextSpan span{};
};

} // namespace rocks::ui
