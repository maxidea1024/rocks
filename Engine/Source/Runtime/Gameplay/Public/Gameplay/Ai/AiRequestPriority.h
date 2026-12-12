#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// AI 요청·자원 잠금의 우선순위다(UE EAIRequestPriority — Docs/Design/AiRuntime 6.5절). 뒤가 높다.
//   SoftScript: 레벨 디자이너가 맵에 둔 힌트가 요청한 동작이다.
//   Logic: AI 자체 판단이 요청한 동작이다.
//   HardScript: 레벨 디자이너가 꼭 하게 하려는 동작이다.
//   Reaction: 피격 반응·죽음·낙하처럼 게임 규칙이 일으킨 동작이다.
//   Ultimate: 무엇보다 앞서는 동작이다(조심해서 쓴다).
ROCKS_ENUM()
enum class AiRequestPriority : uint8 {
    SoftScript,
    Logic,
    HardScript,
    Reaction,
    Ultimate
};

// 우선순위 개수다(UE EAIRequestPriority::MAX).
inline constexpr uint32 AiRequestPriorityCount = 5;

// AI 판단이 쓰는 가장 낮은 우선순위다(UE EAIRequestPriority::Lowest).
inline constexpr AiRequestPriority AiRequestPriorityLowest = AiRequestPriority::Logic;

} // namespace rocks
