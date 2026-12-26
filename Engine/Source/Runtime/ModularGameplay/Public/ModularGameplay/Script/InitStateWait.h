#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/Object.h>

namespace rocks {

namespace detail {
struct InitStateWaitRecord;
} // namespace detail

// Sparks가 시작한 초기화 상태 기다리기 하나다(UE RegisterAndCallForActorInitState의 Blueprint
// delegate — Docs/Design/ModularGameplay 4.7절). ActorExtensionSystem이 만들고 끝을 알린 다음
// 프레임까지 붙잡는다. 스크립트의 참조는 붙잡지 않으므로 그 뒤에는 null일 수 있다. 결과는
// Finished를 기다린 직후에 읽는다. 게임 코드는 만들지 않는다.
//
// 사용 예(Sparks):
//   let wait = extensions.WaitForInitState(Owner, "PawnData", ready) ?? return;
//   await wait.Finished;
//   if (!(wait?.HasReached() ?? false)) { return; }
ROCKS_CLASS(ScriptType)
class ROCKS_MODULARGAMEPLAY_API InitStateWait final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit InitStateWait(Allocator& allocator) noexcept;
    ~InitStateWait() noexcept;

    // 기다리기가 끝났다: 이르렀거나, 그만두었거나, Actor나 그 기록이 사라졌다. 다음
    // ActorExtensionSystem 프레임에 한 번 온다.
    ROCKS_PROPERTY(ScriptAssignable) Event<> finished;

    // finished를 보냈는지다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsFinished() const noexcept {
        return finished_;
    }

    // 기다리던 상태에 이르러 끝났는지다. 끝나기 전에는 거짓이다. 그 뒤에 되돌아갔을 수 있으므로
    // 지금 상태는 ActorExtensionSystem.HasReached로 묻는다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool HasReached() const noexcept {
        return reached_;
    }

    // 그만 기다린다. finished는 온다. 이미 끝났으면 아무 일도 없다.
    ROCKS_FUNCTION(ScriptCallable) void Cancel() const noexcept;

private:
    friend class ActorExtensionSystem;

    // 끝나면 비어 있다.
    ROCKS_NATIVE() WeakPtr<detail::InitStateWaitRecord> record_;
    ROCKS_NATIVE() bool finished_ = false;
    ROCKS_NATIVE() bool reached_ = false;
};

} // namespace rocks
