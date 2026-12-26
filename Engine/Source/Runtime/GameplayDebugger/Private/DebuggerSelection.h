#pragma once

#include <Base/Types.h>

namespace rocks::detail {

// 디버거를 켤 때 고를 대상이다(Docs/Design/GameplayDebugger 3.3절).
enum class DebuggerSelection : uint8 {
    // 보고 있는 Pawn이다. 없으면 자기 Pawn이다.
    ViewedPawn,
    // 자기 Pawn이다.
    OwnPawn,
    // 바꾸지 않는다. 켠 뒤에 바로 고르는 쪽이 쓴다.
    Keep
};

} // namespace rocks::detail
