#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/Script/BtScriptNode.h>
#include <Core/Result.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Pawn.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

namespace rocks {

// Sparks로 behavior tree decorator를 만드는 기반이다(UE UBTDecorator_BlueprintBase —
// Docs/Design/AiRuntime 14.3절·14.7절). Sparks 클래스가 이것을 파생해 조건과 통지를 재정의하고,
// 에셋 decorator 노드(BtDecoratorScriptNode)가 그 클래스를 고른다. AI 버전(…Ai)은 주인이
// AiController일 때 일반 버전보다 먼저다.
//
// 조건을 재정의하지 않으면 조건은 거짓이다(UE). 통지만 쓰는 decorator는 에셋 노드에서 조건을
// 반전해 가지를 연다.
//
// 사용 예(Sparks — 조건이 바뀌면 에셋 노드의 중단 모드대로 가지를 떠나거나 들어간다):
//   class IsAwake : BtScriptDecorator {
//       var Energy: float = 1.0;
//       override fn PerformConditionCheck(owner: Actor?): Result<bool> { return Energy > 0.0; }
//       override fn ReceiveTick(owner: Actor?, deltaSeconds: float32) {
//           Energy = Energy - float(deltaSeconds);
//       }
//   }
//
// 스레드: World 게임 스레드 전용이다.
ROCKS_CLASS(ScriptType, ScriptExtensible, ScriptWorldAccess, Abstract)
class ROCKS_AI_API BtScriptDecorator : public BtScriptNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtScriptDecorator(Allocator& allocator) noexcept;

    // --- 재정의 가능(UE BlueprintImplementableEvent) ---

    // 가지에 들어가도 되는지다(UE PerformConditionCheck — 에셋 노드의 반전은 이 결과에 적용한다).
    // 중단 모드가 있고 decorator가 관찰 중이면 tick마다도 부른다. 실패를 돌려주면 Error 로그 뒤
    // 거짓이다(다음 성공까지 한 번 — AID83).
    ROCKS_FUNCTION(ScriptOverridable)
    virtual Result<bool> PerformConditionCheck(WeakObjectRef<Actor> owner) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual Result<bool> PerformConditionCheckAi(WeakObjectRef<AiController> controller,
                                                 WeakObjectRef<Pawn> pawn) noexcept;

    // 가지가 실행되기 시작한다·끝났다(UE ReceiveExecutionStart·ReceiveExecutionFinish). 관찰하던
    // 조건이 거짓이 되어 떠나면(Self·Both) result는 Failed고, 우선순위가 더 높은 가지로 옮겨 가면
    // Aborted다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveExecutionStart(WeakObjectRef<Actor> owner) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveExecutionStartAi(WeakObjectRef<AiController> controller,
                                         WeakObjectRef<Pawn> pawn) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveExecutionFinish(WeakObjectRef<Actor> owner, BtNodeResult result) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveExecutionFinishAi(WeakObjectRef<AiController> controller,
                                          WeakObjectRef<Pawn> pawn, BtNodeResult result) noexcept;

    // 관찰이 켜졌다·꺼졌다(UE ReceiveObserverActivated·ReceiveObserverDeactivated). 중단 모드가
    // 없는 decorator는 관찰하지 않는다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveObserverActivated(WeakObjectRef<Actor> owner) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveObserverActivatedAi(WeakObjectRef<AiController> controller,
                                            WeakObjectRef<Pawn> pawn) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveObserverDeactivated(WeakObjectRef<Actor> owner) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveObserverDeactivatedAi(WeakObjectRef<AiController> controller,
                                              WeakObjectRef<Pawn> pawn) noexcept;

    // 관찰 중 tick이다(UE ReceiveTick). 이 뒤에 조건을 다시 본다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveTick(WeakObjectRef<Actor> owner, float deltaSeconds) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveTickAi(WeakObjectRef<AiController> controller, WeakObjectRef<Pawn> pawn,
                               float deltaSeconds) noexcept;

    // --- 스크립트가 부르는 함수 ---

    // 이 decorator의 가지가 실행 중인지다(UE IsDecoratorExecutionActive). 관찰이 켜진 뒤 첫
    // ReceiveTick에서는 아직 거짓이다(가지의 task를 시작하기 전에 부른다).
    ROCKS_FUNCTION(ScriptCallable) bool IsDecoratorExecutionActive() const noexcept;

    // 이 decorator가 자기 BT instance에서 관찰 중인지다(UE IsDecoratorObserverActive).
    ROCKS_FUNCTION(ScriptCallable) bool IsDecoratorObserverActive() const noexcept;
};

} // namespace rocks
