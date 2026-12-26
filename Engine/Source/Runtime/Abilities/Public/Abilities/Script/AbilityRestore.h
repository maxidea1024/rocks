#pragma once

#include <Abilities/Save/AbilityRestoreReport.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/Object.h>

namespace rocks {

namespace detail {
class AbilityRestoreBoard;
} // namespace detail

// Sparks가 부른 복구 하나다(Docs/Design/Abilities 10.3절). AbilitySystemComponent의 RestoreState가
// 준다. finished를 보낸 다음 프레임까지 산다. C++는 PreloadState와 RestoreState를 쓴다.
//
// 사용 예(Sparks):
//   let restore = system.RestoreState(save.Powers) ?? return;
//   await restore.Finished;
//   if (restore?.HasSucceeded() ?? false) { ShowPowers(); }
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityRestore final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityRestore(Allocator& allocator) noexcept;
    ~AbilityRestore() noexcept;

    // 복구가 끝났다. 실패하거나 취소된 것도 끝난 것이다. 한 번 온다. RestoreState를 부른 프레임의
    // 스크립트가 돌아온 뒤에 온다.
    ROCKS_PROPERTY(ScriptAssignable) Event<> finished;

    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsFinished() const noexcept {
        return finished_;
    }

    // 상태를 바꾸었는지다. 상태가 비었거나 깨졌거나, 그 사이 다시 불렀거나, 컴포넌트가 사라졌으면
    // 거짓이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool HasSucceeded() const noexcept {
        return succeeded_;
    }

    // 저장한 그대로 바꾸었는지다. 게임을 고친 뒤에 옛 저장을 읽으면 거짓일 수 있다. 무엇이
    // 달라졌는지는 Report가 말한다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsClean() const noexcept {
        return succeeded_ && report_.IsClean();
    }

    ROCKS_FUNCTION(ScriptCallable, Pure) AbilityRestoreReport Report() const noexcept {
        return report_;
    }

private:
    friend class detail::AbilityRestoreBoard;

    ROCKS_NATIVE() bool finished_ = false;
    ROCKS_NATIVE() bool succeeded_ = false;
    ROCKS_NATIVE() AbilityRestoreReport report_;
};

} // namespace rocks
