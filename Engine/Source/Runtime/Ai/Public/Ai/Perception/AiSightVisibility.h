#pragma once

#include <Base/Types.h>

namespace rocks {

// sight 대상 판정 결과다(UE UAISense_Sight::EVisibilityResult의 동기 몫 — Docs/Design/AiRuntime
// 9.14절, Pending은 AID55).
enum class AiSightVisibility : uint8 {
    Visible,
    NotVisible,
};

} // namespace rocks
