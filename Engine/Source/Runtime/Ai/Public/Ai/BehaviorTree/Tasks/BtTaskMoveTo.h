#pragma once

#include <Ai/BehaviorTree/Tasks/BtTaskBlackboardBase.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyBool.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <World/Navigation/NavQueryFilter.h>

namespace rocks {

struct AiSettings;

// blackboard key(Actor 또는 위치)로 AI Pawn을 옮기는 task다(UE UBTTask_MoveTo —
// Docs/Design/AiRuntime 8.12절). AiTaskMoveTo를 만들어(behavior tree가 owner — 8.10절) 이동이
// 끝나면 성공·실패로 끝난다. observeBlackboardValue면 key 값이 바뀔 때 새 목표로 다시 움직인다.
//
// 클래스 기본값은 AiMoveDefaults 상수(UE ini 기본)다. 새 노드를 만드는 쪽은 ApplyAiSettings로
// 프로젝트 AI 설정을 채운다(AID41).
//
// 사용 예:
//   BtTaskMoveTo& move = *assets.Get<BtTaskMoveTo>(node);   // 트리 에셋의 노드
//   move.blackboardKey.selectedKeyName = targetName;
//   move.acceptableRadius.defaultValue = 50.0f;
ROCKS_CLASS()
class ROCKS_AI_API BtTaskMoveTo : public BtTaskBlackboardBase {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskMoveTo(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // AI 설정 값을 이 노드의 기본값 칸에 쓴다(UE 생성자의 GET_AI_CONFIG_VAR — 반경, 관찰 허용
    // 오차 = 반경 × 0.95, 옆걸음, 부분 경로, 도착 판정 둘). 값 칸만 바꾸고 key 묶음은 그대로다.
    void ApplyAiSettings(const AiSettings& settings) noexcept;

    // 도착 판정 거리에 더하는 반경(cm)이다(UE AcceptableRadius, 기본 AI 설정 5).
    ROCKS_PROPERTY(Edit, Category = "Node") ValueOrBlackboardKeyFloat acceptableRadius;
    // 참이면 filter를 쓰고, 거짓이면 controller 기본 filter다(UE FilterClass None — AID42).
    ROCKS_PROPERTY(Edit, Category = "Node") bool overrideFilter = false;
    // 이동 경로 filter다(UE FilterClass 자리).
    ROCKS_PROPERTY(Edit, Category = "Node") NavQueryFilter filter;
    // 관찰한 위치 key가 이만큼(cm) 넘게 바뀌어야 다시 움직인다(UE ObservedBlackboardValueTolerance,
    // 기본 반경 × 0.95).
    ROCKS_PROPERTY(Edit, Category = "Blackboard")
    ValueOrBlackboardKeyFloat observedBlackboardValueTolerance;
    // 옆걸음을 허용한다(UE bAllowStrafe, 기본 AI 설정 거짓).
    ROCKS_PROPERTY(Edit, Category = "Node") ValueOrBlackboardKeyBool allowStrafe;
    // 목표에 닿지 못하면 부분 경로를 쓴다(UE bAllowPartialPath, 기본 AI 설정 참).
    ROCKS_PROPERTY(Edit, Category = "Node") ValueOrBlackboardKeyBool allowPartialPath;
    // Actor 목표가 움직이면 경로가 따라간다(UE bTrackMovingGoal, 기본 참).
    ROCKS_PROPERTY(Edit, Category = "Node") ValueOrBlackboardKeyBool trackMovingGoal;
    // 목표 위치가 navigation 위여야 한다(UE bRequireNavigableEndLocation, 기본 참).
    ROCKS_PROPERTY(Edit, Category = "Node") ValueOrBlackboardKeyBool requireNavigableEndLocation;
    // 목표 위치를 navmesh에 투영한다(UE bProjectGoalLocation, 기본 참).
    ROCKS_PROPERTY(Edit, Category = "Node") ValueOrBlackboardKeyBool projectGoalLocation;
    // 도착 판정에 agent 반경을 넣는다(UE bReachTestIncludesAgentRadius, 기본 AI 설정 참).
    ROCKS_PROPERTY(Edit, Category = "Node") ValueOrBlackboardKeyBool reachTestIncludesAgentRadius;
    // 도착 판정에 목표 반경을 넣는다(UE bReachTestIncludesGoalRadius, 기본 AI 설정 참).
    ROCKS_PROPERTY(Edit, Category = "Node") ValueOrBlackboardKeyBool reachTestIncludesGoalRadius;
    // 앞 경로 끝에서 이어 찾는다(UE bStartFromPreviousPath, 기본 거짓).
    ROCKS_PROPERTY(Edit, Category = "Node") ValueOrBlackboardKeyBool startFromPreviousPath;
    // 참이면 실행 중 key 값이 바뀔 때 다시 움직인다(UE bObserveBlackboardValue, 기본 거짓).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") bool observeBlackboardValue = false;

protected:
    // 경로 찾기를 쓴다(UE bUsePathfinding — 파생 MoveDirectlyToward가 끈다, 저장하지 않는다).
    ROCKS_NATIVE() bool usePathfinding_ = true;
};

} // namespace rocks
