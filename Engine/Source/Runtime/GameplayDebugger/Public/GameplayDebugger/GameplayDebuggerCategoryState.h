#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <GameplayDebugger/GameplayDebuggerCategoryType.h>

namespace rocks {

// 플레이어 하나가 보는 항목 하나의 상태다(GameplayDebuggerSubsystem::Categories). 이름과 키는
// 항목을 내놓은 모듈의 정적 데이터다.
struct GameplayDebuggerCategoryState {
    StringView name{};
    // 받은 숫자 키 자리다. 열로 나눈 몫이 줄이고 나머지가 숫자다.
    usize slot = 0;
    bool isEnabled = false;
    Span<const GameplayDebuggerKey> keys{};
};

} // namespace rocks
