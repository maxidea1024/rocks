#pragma once

#include <Base/Types.h>

namespace rocks {

// 함수 한 쌍(일반 버전·AI 버전) 가운데 부를 것이다(Docs/Design/AiRuntime 14.5절).
enum class BtScriptPick : uint8 {
    // 둘 다 구현 없음.
    None,
    Ai,
    Generic,
    // AI 버전만 구현했고 주인이 AiController가 아니다(아무것도 부르지 않는다 — AID92).
    AiOnly
};

} // namespace rocks
