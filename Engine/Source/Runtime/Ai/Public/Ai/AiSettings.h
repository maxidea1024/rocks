#pragma once

#include <Ai/AiMoveDefaults.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks {

class World;

// AI 설정이다(설정 branch Engine, 섹션 Ai — UE UAISystem globalconfig의 이동 값,
// Docs/Design/AiRuntime 8.11절). 기본값은 AiMoveDefaults 상수다(UE 생성자 기본과 같다).
//
// UE에서 이 값이 실제로 닿는 곳은 behavior tree MoveTo 노드의 기본값뿐이다(AITask_MoveTo는
// SetUp이 요청을 덮는다). Rocks 클래스 기본값은 설정을 읽지 않으므로 새 노드를 만드는 쪽(편집기)이
// BtTaskMoveTo::ApplyAiSettings로 채운다(AID41). 실행 중에는 다시 읽지 않는다.
//
// 사용 예:
//   if (const AiSettings* settings = AiSettings::Find(world)) {
//       node.ApplyAiSettings(*settings);
//   }
ROCKS_STRUCT(Settings(Branch = "Engine", Section = "Ai"))
struct AiSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다: acceptanceRadius가 비유한이거나 음수면 Warning 뒤 InvalidArgument
    // (그 층을 얹지 않는다).
    ROCKS_AI_API static Result<void> Validate(const AiSettings& settings) noexcept;

    // world 설정 문맥에 등록된 값이다. 설정 문맥이 없거나(시험·도구 World — 정상이라 로그하지
    // 않는다) 등록되지 않았으면 null이다. 포인터는 설정 문맥이 층을 다시 게시할 때까지 유효하다.
    ROCKS_AI_API static const AiSettings* Find(const World& world) noexcept;

    // 이동 도착 반경(cm)이다(UE AcceptanceRadius).
    ROCKS_PROPERTY(Edit, Category = "Movement", Units = "Centimeters",
                   Help = "Default acceptance radius in cm for new behavior tree Move To nodes.")
    double acceptanceRadius = AiMoveDefaults::AcceptanceRadius;
    // 도착 판정에 agent·목표 반경을 넣는지다(UE bFinishMoveOnGoalOverlap).
    ROCKS_PROPERTY(Edit, Category = "Movement",
                   Help = "New Move To nodes finish when the agent overlaps the goal.")
    bool finishMoveOnGoalOverlap = AiMoveDefaults::FinishMoveOnGoalOverlap;
    // 부분 경로를 받는지다(UE bAcceptPartialPaths).
    ROCKS_PROPERTY(Edit, Category = "Movement", Help = "New Move To nodes accept partial paths.")
    bool acceptPartialPaths = AiMoveDefaults::AcceptPartialPaths;
    // 옆걸음을 허용하는지다(UE bAllowStrafing).
    ROCKS_PROPERTY(Edit, Category = "Movement", Help = "New Move To nodes allow strafing.")
    bool allowStrafing = AiMoveDefaults::AllowStrafing;
};

} // namespace rocks
