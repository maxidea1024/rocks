#pragma once

#include <Base/Types.h>
#include <Core/Memory/UniquePtr.h>
#include <GameplayDebugger/GameplayDebuggerCategory.h>
#include <GameplayDebugger/GameplayDebuggerCategoryType.h>
#include <GameplayDebugger/GameplayDebuggerReport.h>

namespace rocks::detail {

// 플레이어 하나가 보는 항목 하나다.
struct DebuggerCategory {
    GameplayDebuggerCategoryType type;
    UniquePtr<GameplayDebuggerCategory> object;
    UniquePtr<GameplayDebuggerReport> report;
    usize slot = 0;
    bool isEnabled = false;
    // 간격과 관계없이 다시 모은다.
    bool isStale = true;
    // 마지막으로 모은 실제 시간(초)이다.
    double collectedAt = 0.0;
};

} // namespace rocks::detail
