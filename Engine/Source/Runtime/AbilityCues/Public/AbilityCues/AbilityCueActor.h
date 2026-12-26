#pragma once

#include <Abilities/AbilityCueParameters.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

namespace rocks {

struct AbilityScriptCue;

namespace detail {
class CueActorSet;
} // namespace detail

// 움직임이나 코드가 있는 연출이다(UE AGameplayCueNotify_Actor — Docs/Design/Abilities 8.7절).
// 파생하고 연출 에셋의 actor에 적으면 AbilityCueSubsystem이 만들고, 신호를 건네고, 끝나면 모아
// 두었다가 다시 쓴다. 그래서 OnRecycle이나 OnDisable에서 처음 모습으로 돌려놓아야 한다. 이
// 컴퓨터에만 있고 저장하지 않는다. 게임 상태를 바꾸지 않는다.
//
// 만들 때는 OnCueStarted가 OnStart보다 먼저 온다. 준비는 OnAwake에서 한다. 그때는 꺼져 있고 대상도
// 자리도 모른다. OnAwake까지 정한 숨김과 충돌은 다시 쓸 때마다 되돌린다. OnEnable은 자리를 잡고
// 붙은 뒤에, OnDisable은 떼기 전에 온다.
//
// 사용 예(대상을 도는 방패):
//   ROCKS_CLASS()
//   class ShieldCue : public AbilityCueActor {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit ShieldCue(Allocator& allocator) noexcept : AbilityCueActor(allocator) {}
//       void OnTick(const TickContext& context) noexcept override { Turn(context.deltaSeconds); }
//   protected:
//       void OnCueActive(ObjectHandle, const AbilityCueParameters& parameters) noexcept override {
//           Grow(parameters.normalizedMagnitude);
//       }
//       void OnCueRemoved(ObjectHandle, const AbilityCueParameters&) noexcept override {
//           Shrink();   // 에셋의 finishDelayMs 안에 마친다
//       }
//       ROCKS_PROPERTY(Subobject) ObjectRef<StaticMeshComponent> shield;   // base에 붙는다
//   };
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract, NotPlaceable)
class ROCKS_ABILITYCUES_API AbilityCueActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityCueActor(Allocator& allocator) noexcept;
    ~AbilityCueActor() noexcept;

    // 이 연출을 끝낸다. 그 프레임의 연출을 내는 자리에서 끝내므로 불러도 바로 사라지지 않는다.
    // 켜진 채면 OnCueRemoved가 먼저 온다. 연출을 내는 중이 아니면 아무 일도 없다.
    ROCKS_FUNCTION(ScriptCallable) void FinishCue() noexcept;

    // --- Sparks가 재정의하는 함수(9.7절) ---

    // 아래 가상 함수의 기본 본문이 부른다. 뜻은 그 함수와 같다.
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveCueStarted(WeakObjectRef<Actor> target,
                                   const AbilityScriptCue& cue) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveCueActive(WeakObjectRef<Actor> target,
                                  const AbilityScriptCue& cue) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveCueExecuted(WeakObjectRef<Actor> target,
                                    const AbilityScriptCue& cue) noexcept;
    ROCKS_FUNCTION(ScriptOverridable)
    virtual void ReceiveCueRemoved(WeakObjectRef<Actor> target,
                                   const AbilityScriptCue& cue) noexcept;
    // 오류로 끝나면 되돌리지 못한 것으로 보고 Warning을 남긴 뒤 없앤다.
    ROCKS_FUNCTION(ScriptOverridable) virtual Result<bool> ReceiveRecycle() noexcept;

protected:
    // --- 재정의 ---

    // target은 신호를 받은 몸 Actor다. parameters는 부르는 동안만 유효하다. 기본 본문은 Sparks의
    // Receive 함수를 부른다. 이 클래스를 Sparks가 다시 파생하게 하려면 부모의 본문도 부른다.

    // 붙은 순간이다.
    virtual void OnCueStarted(ObjectHandle target, const AbilityCueParameters& parameters) noexcept;

    // 붙어 있는 것을 알게 됐다. 뒤늦게 본 사람에게는 OnCueStarted 없이 온다.
    virtual void OnCueActive(ObjectHandle target, const AbilityCueParameters& parameters) noexcept;

    // 즉시 효과나 주기 효과가 실행됐다.
    virtual void OnCueExecuted(ObjectHandle target,
                               const AbilityCueParameters& parameters) noexcept;

    // 떨어졌다. OnCueStarted나 OnCueActive가 왔으면 반드시 한 번 온다. 이 Actor가 먼저 없어졌거나
    // World가 끝날 때만 빠진다. OnCueExecuted만 온 Actor에는 오지 않는다. target은 켤 때의 몸
    // Actor다. 그것이 사라졌거나 FinishCue로 끝나면 target이 null이고 parameters가 비었다.
    virtual void OnCueRemoved(ObjectHandle target, const AbilityCueParameters& parameters) noexcept;

    // 모아 두기 직전이다. 다음에 다시 쓸 수 있게 되돌린다. 거짓을 돌려주면 모으지 않고 없앤다.
    virtual bool OnRecycle() noexcept;

    // 자리는 연출 에셋이 정한다. 파생이 보여 줄 것을 붙인다.
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> base;

private:
    friend class detail::CueActorSet;
};

} // namespace rocks
