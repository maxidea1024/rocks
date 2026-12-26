#pragma once

#include <Meta/Annotations.h>
#include <ScriptWorld/ScriptWorldSystem.h>

namespace rocks {

class ScriptWorldSubsystem;

} // namespace rocks

namespace rocks::script_world_fixture {

// ScriptSystemFirst와 다른 클래스의 World 객체다. 놓일 때 ScriptSystemFirst를 다시 만들려 한다.
ROCKS_CLASS(ScriptType)
class ROCKS_SCRIPTWORLDTESTFIXTURES_API ScriptSystemSecond final : public ScriptWorldSystem {
    ROCKS_GENERATED_BODY()

public:
    explicit ScriptSystemSecond(Allocator& allocator) noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsBound() const noexcept;

protected:
    Result<void> OnBound() noexcept override;
    void OnReleased() noexcept override;
    void OnFrame() const noexcept override;

private:
    ROCKS_NATIVE() ScriptWorldSubsystem* host_ = nullptr;
};

} // namespace rocks::script_world_fixture
