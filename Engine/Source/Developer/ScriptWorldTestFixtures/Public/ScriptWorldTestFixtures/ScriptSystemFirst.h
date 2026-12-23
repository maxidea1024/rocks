#pragma once

#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/ObjectRefs.h>
#include <ScriptWorld/ScriptWorldSystem.h>
#include <ScriptWorldTestFixtures/ScriptSystemAsker.h>

namespace rocks::script_world_fixture {

// Sparks 시험이 `World.System<ScriptSystemFirst>()`로 얻는 객체다.
ROCKS_CLASS(ScriptType)
class ROCKS_SCRIPTWORLDTESTFIXTURES_API ScriptSystemFirst final : public ScriptWorldSystem {
    ROCKS_GENERATED_BODY()

public:
    explicit ScriptSystemFirst(Allocator& allocator) noexcept;

    // 부른 횟수를 하나 올리고 돌려준다.
    ROCKS_FUNCTION(ScriptCallable) int32 Bump() const noexcept;
    // asker의 재정의를 부른 답에 지금 횟수를 더한다. 없으면 -1이다.
    ROCKS_FUNCTION(ScriptCallable)
    int32 Ask(WeakObjectRef<ScriptSystemAsker> asker) const noexcept;
    // 다음 OnFrame이 framed를 한 번 발행한다.
    ROCKS_FUNCTION(ScriptCallable) void RequestFrame() const noexcept;

    ROCKS_PROPERTY(ScriptAssignable) Event<> framed;

protected:
    Result<void> OnBound() noexcept override;
    void OnReleased() noexcept override;
    void OnFrame() const noexcept override;

private:
    ROCKS_NATIVE() mutable int32 bumps_ = 0;
    ROCKS_NATIVE() mutable bool frameRequested_ = false;
};

} // namespace rocks::script_world_fixture
