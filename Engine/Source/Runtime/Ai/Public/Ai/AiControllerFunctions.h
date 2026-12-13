#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTemplateSet.h>
#include <Ai/Blackboard/BlackboardLayout.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

// AiController의 blackboard·behavior tree 함수다(UE AAIController::InitializeBlackboard·
// UseBlackboard·RunBehaviorTree — Docs/Design/AiRuntime 6.7절, AID29). Gameplay AiController는 Ai
// 모듈을 모르므로(ERD122) UE 멤버 함수를 controller handle을 받는 Ai 함수로 둔다.
//
// 사용 예:
//   auto ran = RunBehaviorTree(world, controller, guardTemplates);   // brain·blackboard를 만든다
//   auto board = UseBlackboard(world, controller, guardLayout);
//
// 스레드: World의 게임 스레드 전용이다. World::With 범위 안에서 같은 controller·blackboard·brain을
// 빌린 채로 부르지 않는다.
namespace rocks {

class World;

// blackboard를 layout으로 초기화하고(같은 에셋이면 값 유지 — 2.5절) SelfActor key에 controller의
// Pawn을 넣은 뒤 controller OnUsingBlackboard를 부른다(UE InitializeBlackboard). 오류: controller가
// AiController가 아니거나 blackboard가 그 controller의 BlackboardComponent가 아니면 Error 로그 뒤
// InvalidArgument(UE check), 초기화 오류는 그 오류(OnUsingBlackboard를 부르지 않는다).
ROCKS_AI_API Result<void> InitializeBlackboard(World& world, ObjectHandle controller,
                                               ObjectHandle blackboard,
                                               SharedPtr<const BlackboardLayout> layout) noexcept;

// controller가 layout blackboard를 쓰게 한다(UE UseBlackboard): controller의 BlackboardComponent를
// 찾고 없으면 더한다. 사본이 없거나 다른 에셋이면(Info 로그) InitializeBlackboard, 같은 에셋이면
// 그대로 둔다. controller blackboard로 지정하고 handle을 돌려준다. 오류: null layout은 Info 로그 뒤
// InvalidArgument, AiController가 아니면 InvalidArgument, 더하기·초기화 오류는 그 오류(초기화
// 실패도 blackboard 지정은 한다 — UE).
ROCKS_AI_API Result<ObjectHandle> UseBlackboard(World& world, ObjectHandle controller,
                                                SharedPtr<const BlackboardLayout> layout) noexcept;

// controller가 templates의 0번 트리를 반복 실행하게 한다(UE RunBehaviorTree): 트리 blackboard가
// 있고 controller blackboard가 없거나 호환이 아니면 UseBlackboard. brain이 BehaviorTreeComponent가
// 아니면 더하고(Info 로그) brain으로 지정한 뒤, blackboard를 서로 알리고 StartTree(Looped)다.
// 오류: null·빈 묶음은 Warning 뒤 InvalidArgument, AiController가 아니면 InvalidArgument,
// UseBlackboard·더하기·StartTree 오류는 그 오류.
ROCKS_AI_API Result<void>
RunBehaviorTree(World& world, ObjectHandle controller,
                SharedPtr<const BehaviorTreeTemplateSet> templates) noexcept;

} // namespace rocks
