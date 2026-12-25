#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <GameplayDebugger/GameplayDebuggerCategory.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AiPerceptionComponent;
class AiPerceptionSystem;
class World;

namespace detail {

// Perception 항목이다(Docs/Design/AiRuntime 15.5절, UE FGameplayDebuggerCategory_Perception).
// 대상이 아는 자극과 감각 설정을 보인다.
class PerceptionDebuggerCategory final : public GameplayDebuggerCategory {
public:
    explicit PerceptionDebuggerCategory(Allocator& allocator) noexcept;

    void Collect(const GameplayDebuggerContext& context,
                 GameplayDebuggerReport& out) noexcept override;

private:
    void DrawStimuli(World& world, const AiPerceptionSystem& system,
                     const AiPerceptionComponent& perception, GameplayDebuggerReport& out) noexcept;

    // 매 프레임 다시 쓰는 자리다.
    Array<ObjectHandle> actors_;
};

} // namespace detail
} // namespace rocks
