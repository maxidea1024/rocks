#pragma once

#include <Core/Text/StringView.h>
#include <GameplayStateTree/Script/StateTreeScriptNodeBase.h>
#include <GameplayStateTree/Script/StateTreeScriptTransition.h>

namespace rocks {

// Sparks로 만드는 task의 기반이다(UE UStateTreeTaskBlueprintBase — Docs/Design/StateTree 13장).
// 에셋의 StateTreeScriptTaskNode가 파생 클래스를 고른다. 상태에 들어갈 때마다 새 객체다.
//
// 사용 예(Sparks — Seconds는 노드의 inputs가 준다):
//   class WaitABit : StateTreeScriptTask {
//       var Seconds: float32 = 1.0;
//
//       override fn ReceiveTick(deltaSeconds: float32) {
//           Seconds = Seconds - deltaSeconds;
//           if (Seconds <= 0.0) { FinishTask(true); }
//       }
//   }
ROCKS_CLASS(ScriptType, ScriptExtensible, Abstract)
class ROCKS_GAMEPLAYSTATETREE_API StateTreeScriptTask : public StateTreeScriptNodeBase {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeScriptTask(Allocator& allocator) noexcept;

    // --- 재정의 가능(UE BlueprintImplementableEvent) ---

    // 상태에 들어갈 때다(UE ReceiveLatentEnterState). 여기서 FinishTask를 부르면 바로 끝나고,
    // 부르지 않으면 계속 돈다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveEnterState(const StateTreeScriptTransition& transition) noexcept;

    // 상태에서 나갈 때다. 돌아온 뒤 이 객체가 기다리던 비동기는 취소된다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveExitState(const StateTreeScriptTransition& transition) noexcept;

    // 상태가 끝나고 다음 상태를 고르기 전이다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveStateCompleted(StateTreeRunStatus completionStatus) noexcept;

    // tick이다(UE ReceiveLatentTick). 노드의 shouldCallTick이 켜져 있을 때만 부른다.
    ROCKS_FUNCTION(ScriptOverridable) virtual void ReceiveTick(float deltaSeconds) noexcept;

    // 노드 listeners에 이은 delegate를 다른 노드가 알렸다(UE BindDelegate로 묶은 event). name은 그
    // listener의 이름이다. task가 도는 동안만 온다. 여기서 FinishTask를 부르면 바로 끝난다.
    ROCKS_FUNCTION(ScriptOverridable) virtual void ReceiveDelegate(StringView name) noexcept;

    // --- 스크립트가 부르는 함수 ---

    // task를 끝낸다(UE FinishTask). 비동기를 기다린 뒤에 불러도 된다. 상태를 나간 뒤면 Warning을
    // 남기고 무시한다.
    ROCKS_FUNCTION(ScriptCallable) void FinishTask(bool success) noexcept;

    // 노드 dispatchers에서 이름이 name인 delegate를 듣는 쪽에 알린다(UE BroadcastDelegate). 콜백은
    // 돌아오기 전에 불린다. 없는 이름은 Warning 뒤 무시한다.
    ROCKS_FUNCTION(ScriptCallable) void BroadcastDelegate(StringView name) noexcept;
};

} // namespace rocks
