#pragma once

#include <Ai/BehaviorTree/Script/BtScriptCallState.h>
#include <Core/Text/StringView.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Pawn.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

namespace rocks {

// Sparks로 behavior tree task를 만드는 기반이다(UE UBTTask_BlueprintBase — Docs/Design/AiRuntime
// 14.3절). Sparks 클래스가 이것을 파생해 Receive* 함수를 재정의하고, 에셋 task
// 노드(BtTaskScriptNode)가 그 클래스를 고른다. 객체는 BT instance마다 World에 만든다(AID82 — 실행
// 노드가 만들고 파괴한다). 저장·복제하지 않는다.
//
// 재정의 가능 함수의 C++ 본문은 비어 있다(스크립트의 `base.` 호출도 여기로 온다). 실행 노드는
// 재정의 판정 뒤 생성 호출 helper로 스크립트 구현을 부르고, 부르지 못하면 구현 없음으로 본다(14.5절
// — AID98). AI 버전(…Ai)은 주인이 AiController일 때 일반 버전보다 먼저다(UE 순서).
//
// 사용 예(Sparks — tick에서 끝내는 task):
//   class Patrol : BtScriptTask {
//       var Left: float = 2.0;
//       override fn ReceiveTick(owner: Actor?, deltaSeconds: float32) {
//           Left = Left - float(deltaSeconds);
//           if (Left <= 0.0) { FinishExecute(true); }
//       }
//   }
//
// 스레드: World 게임 스레드 전용이다.
ROCKS_CLASS(ScriptType, ScriptExtensible, Abstract)
class ROCKS_AI_API BtScriptTask : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit BtScriptTask(Allocator& allocator) noexcept;

    // --- 재정의 가능(UE BlueprintImplementableEvent) ---

    // task가 시작한다(UE ReceiveExecute). 안에서 FinishExecute를 부르면 그 결과로 바로 끝나고,
    // 부르지 않으면 실행 중으로 남는다(나중 FinishExecute 또는 메시지가 끝낸다).
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveExecute(WeakObjectRef<Actor> owner) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveExecuteAi(WeakObjectRef<AiController> controller,
                                  WeakObjectRef<Pawn> pawn) noexcept;

    // 실행 중인 task를 멈춘다(UE ReceiveAbort). 구현하면 FinishAbort를 부를 때까지 중단 중이다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveAbort(WeakObjectRef<Actor> owner) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveAbortAi(WeakObjectRef<AiController> controller,
                                WeakObjectRef<Pawn> pawn) noexcept;

    // 실행 중 tick이다(UE ReceiveTick — 에셋 노드 tickInterval 간격, deltaSeconds는 지난 시간).
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveTick(WeakObjectRef<Actor> owner, float deltaSeconds) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveTickAi(WeakObjectRef<AiController> controller, WeakObjectRef<Pawn> pawn,
                               float deltaSeconds) noexcept;

    // --- 스크립트가 부르는 함수 ---

    // 실행을 끝낸다(UE FinishExecute). Receive* 안이면 그 호출의 결과(Succeeded·Failed)이고, 밖이면
    // 실행 중일 때 latent 끝이다. 밖에서 실행 중이 아니거나 중단 중이면 Warning 뒤 무시한다(AID84).
    ROCKS_FUNCTION(ScriptCallable) void FinishExecute(bool success) noexcept;

    // 중단을 끝낸다(UE FinishAbort). Receive* 안이면 결과 Aborted, 밖이면 중단 중일 때 latent 중단
    // 끝이다. 밖에서 중단 중이 아니면 Warning 뒤 무시한다.
    ROCKS_FUNCTION(ScriptCallable) void FinishAbort() noexcept;

    // brain이 message 이름의 메시지를 받으면 task를 끝낸다(UE SetFinishOnMessage — 성공 여부는
    // 메시지 값. 이름은 World 이름 pool에 넣는다 — Sparks에는 Name 타입이 없다). 이름 넣기·등록
    // 실패는 Error 로그다.
    ROCKS_FUNCTION(ScriptCallable) void SetFinishOnMessage(StringView message) noexcept;

    // requestId의 message만 받는다(UE SetFinishOnMessageWithId(FName, int32 RequestID = -1) — 값은
    // AiRequestId::FromValue(uint32 변환)라 −1은 AiRequestId::Invalid(), 아무 요청이다).
    ROCKS_FUNCTION(ScriptCallable)
    void SetFinishOnMessageWithId(StringView message, int32 requestId) noexcept;

    // 자기 BT instance에서 이 task가 실행 중인지다(UE IsTaskExecuting — task 상태 Active).
    ROCKS_FUNCTION(ScriptCallable) bool IsTaskExecuting() const noexcept;

    // 마지막 중단이 시작된 뒤 다음 실행 전인지다(UE IsTaskAborting — bIsAborting 그대로라 중단이
    // 끝난 뒤에도 다음 실행까지 참이다).
    ROCKS_FUNCTION(ScriptCallable) bool IsTaskAborting() const noexcept;

    // component 주인 Actor와, 그것이 AiController면 그것이다(UE ActorOwner·AIOwner — AID94).
    ROCKS_FUNCTION(ScriptCallable) WeakObjectRef<Actor> OwnerActor() const noexcept;
    ROCKS_FUNCTION(ScriptCallable) WeakObjectRef<AiController> OwnerController() const noexcept;

    // --- 실행 노드(C++) ---

    // 호출 상태다(실행 노드가 채우고 읽는다 — AID93).
    BtScriptCallState& CallState() noexcept {
        return call_;
    }

    const BtScriptCallState& CallState() const noexcept {
        return call_;
    }

private:
    ROCKS_NATIVE() BtScriptCallState call_;
};

} // namespace rocks
