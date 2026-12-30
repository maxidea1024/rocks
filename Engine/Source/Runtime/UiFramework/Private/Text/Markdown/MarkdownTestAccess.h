#pragma once

#include "Md4cFaults.h"

// md4c 할당 hook의 시험 통로다(Docs/Design/UiToolkit 28.1절). 제품 코드는 쓰지 않는다 — Tests/
// 소스만 include한다(정책 검사 test-access-include). 시험은
// <UiFramework/Private/Text/Markdown/MarkdownTestAccess.h>로 쓴다.
namespace rocks::ui::detail {

struct MarkdownTestAccess {
    // 이 스레드에서 지금부터 md4c 할당(malloc·realloc)을 allowed번 성공시킨 뒤 실패시킨다. 끄려면
    // ClearFaults를 부른다.
    static void FailAllocationsAfter(usize allowed) noexcept {
        ThisThreadMd4cAllocationsLeft() = allowed;
    }

    // 이 스레드의 주입을 끈다(시험 끝에 부른다 — 주입은 스레드에 남는다).
    static void ClearFaults() noexcept {
        ThisThreadMd4cAllocationsLeft() = MaxSize;
    }
};

} // namespace rocks::ui::detail
