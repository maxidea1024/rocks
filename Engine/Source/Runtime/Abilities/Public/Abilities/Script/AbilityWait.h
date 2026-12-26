#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/Object.h>

namespace rocks {

class GameplayTask;
class World;

namespace detail {
struct AbilityInstance;
struct AbilityScriptWaits;
struct AbilityWaitRecord;
} // namespace detail

// Sparks 능력이 기다리는 일 하나다(UE UAbilityTask의 Blueprint 노드 — Docs/Design/Abilities 9.5절).
// Ability의 Wait… 함수가 준다. 결과가 있는 것은 파생 클래스다. C++는 Abilities/Tasks의 task를 바로
// 쓴다.
//
// 끝나지 않은 것은 능력이 끝날 때까지, 끝난 것은 다음 스크립트 단계까지 산다.
//
// 사용 예(Sparks):
//   async fn Charge() {
//       await WaitDelay(0.5).Finished;
//       Fire();
//       End();
//   }
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityWait : public Object {
    ROCKS_GENERATED_BODY()

public:
    // 꺼내지 않은 결과를 이만큼까지 갖는다. 넘으면 오래된 것부터 버린다.
    static constexpr usize MaxResults = 256;

    explicit AbilityWait(Allocator& allocator) noexcept;
    ~AbilityWait() noexcept;

    // 새 결과가 있거나 끝난 프레임에 한 번 온다. World가 멈춘 동안에는 오지 않는다.
    ROCKS_PROPERTY(ScriptAssignable) Event<> next;

    // 끝났다. 어떻게 끝나든 next 뒤에 한 번 온다. 시작하지 못한 것도 그렇다.
    ROCKS_PROPERTY(ScriptAssignable) Event<> finished;

    // 끝났는지다. finished가 오기 전에도 참일 수 있다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsFinished() const noexcept {
        return finished_;
    }

    // 기다리던 것을 얻지 못하고 끝났는지다. 그만두었거나, 능력이 먼저 끝났거나, 시작하지 못한
    // 것이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool WasCancelled() const noexcept {
        return cancelled_;
    }

    // 그만 기다린다. 이미 끝났으면 아무 일도 없다.
    ROCKS_FUNCTION(ScriptCallable) void Cancel() noexcept;

    // 지난번에 부른 뒤에 기다리던 것이 이루어진 수다.
    ROCKS_FUNCTION(ScriptCallable) int32 TakeCount() noexcept;

protected:
    // 파생이 결과를 스크립트의 값으로 바꿀 때 쓴다. 결과가 있으면 null이 아니다.
    World* UsedWorld() const noexcept {
        return world_;
    }

    // 이 기다리기의 task다. 시작하는 가운데거나 끝났으면 null이다.
    SharedPtr<GameplayTask> RunningTask() const noexcept;

    // 결과로 만든 객체를 붙잡을 능력이다. 계속 듣는 기다리기거나 이것을 시작한 능력의 시작이 이미
    // 끝났으면 null이다.
    SharedPtr<detail::AbilityInstance> ResultOwner() const noexcept;

private:
    friend struct detail::AbilityScriptWaits;
    friend struct detail::AbilityWaitRecord;

    ROCKS_NATIVE() WeakPtr<detail::AbilityWaitRecord> record_;
    ROCKS_NATIVE() WeakPtr<detail::AbilityInstance> owner_;
    // owner_의 몇 번째 시작인지다.
    ROCKS_NATIVE() uint64 run_ = 0;
    ROCKS_NATIVE() World* world_ = nullptr;
    // 아직 꺼내지 않은 수다.
    ROCKS_NATIVE() uint32 count_ = 0;
    ROCKS_NATIVE() bool finished_ = false;
    ROCKS_NATIVE() bool cancelled_ = false;
};

} // namespace rocks
