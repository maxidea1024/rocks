#pragma once

#include <Ai/BehaviorTree/Script/BtScriptNode.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Pawn.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

namespace rocks {

// Sparks로 behavior tree service를 만드는 기반이다(UE UBTService_BlueprintBase —
// Docs/Design/AiRuntime 14.3절·14.8절). Sparks 클래스가 이것을 파생해 Receive* 함수를 재정의하고,
// 에셋 service 노드(BtServiceScriptNode)가 그 클래스를 고른다. AI 버전(…Ai)은 주인이 AiController일
// 때 일반 버전보다 먼저다.
//
// 사용 예(Sparks — 간격은 에셋 노드의 interval·randomDeviation이다):
//   class Scout : BtScriptService {
//       var Looks: int = 0;
//       override fn ReceiveTick(owner: Actor?, deltaSeconds: float32) { Looks = Looks + 1; }
//   }
//
// 스레드: World 게임 스레드 전용이다.
ROCKS_CLASS(ScriptType, ScriptExtensible, ScriptWorldAccess, Abstract)
class ROCKS_AI_API BtScriptService : public BtScriptNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtScriptService(Allocator& allocator) noexcept;

    // --- 재정의 가능(UE BlueprintImplementableEvent) ---

    // 에셋 노드 간격마다 부른다(UE ReceiveTick — deltaSeconds는 지난 tick 뒤 지난 시간).
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveTick(WeakObjectRef<Actor> owner, float deltaSeconds) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveTickAi(WeakObjectRef<AiController> controller, WeakObjectRef<Pawn> pawn,
                               float deltaSeconds) noexcept;

    // 탐색이 이 가지에 들어올 때다(UE ReceiveSearchStart — service가 켜지기 전이다). composite에
    // 붙은 service에만 온다. task에 붙은 service에는 오지 않고, 뿌리에 붙은 service에는 트리를
    // 시작할 때 두 번 온다(UE와 같다).
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveSearchStart(WeakObjectRef<Actor> owner) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveSearchStartAi(WeakObjectRef<AiController> controller,
                                      WeakObjectRef<Pawn> pawn) noexcept;

    // service가 켜졌다·꺼졌다(UE ReceiveActivation·ReceiveDeactivation). 꺼질 때 기다리던 비동기
    // 실행은 먼저 취소된다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveActivation(WeakObjectRef<Actor> owner) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveActivationAi(WeakObjectRef<AiController> controller,
                                     WeakObjectRef<Pawn> pawn) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveDeactivation(WeakObjectRef<Actor> owner) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveDeactivationAi(WeakObjectRef<AiController> controller,
                                       WeakObjectRef<Pawn> pawn) noexcept;

    // --- 스크립트가 부르는 함수 ---

    // 이 service가 자기 BT instance에서 켜져 있는지다(UE IsServiceActive).
    ROCKS_FUNCTION(ScriptCallable) bool IsServiceActive() const noexcept;
};

} // namespace rocks
