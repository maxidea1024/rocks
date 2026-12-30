#pragma once

#include <Base/Types.h>

namespace rocks {

// perception 통지 종류다(UE AIPerceptionComponent의 delegate 넷 — Docs/Design/AiRuntime 9.11절).
enum class AiPerceptionNoticeKind : uint8 {
    // 자극 처리에서 갱신된 Actor 목록이다(UE OnPerceptionUpdated).
    PerceptionUpdated,
    // 대상 하나의 자극이 갱신됐다 — 대상이 살아 있을 때만(UE OnTargetPerceptionUpdated).
    TargetPerceptionUpdated,
    // 대상 하나의 자극이 갱신됐다 — 대상이 죽었어도(UE OnTargetPerceptionInfoUpdated).
    TargetPerceptionInfoUpdated,
    // 대상을 잊었다(UE OnTargetPerceptionForgotten).
    TargetPerceptionForgotten,
};

} // namespace rocks
