#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <GameplayDebugger/GameplayDebuggerCategory.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class PathFollowingComponent;
class World;

namespace detail {

// AI 항목이다(Docs/Design/AiRuntime 15.3절, UE FGameplayDebuggerCategory_AI). 대상 Pawn의 이동,
// 경로 추종, 판단, gameplay task, 애니메이션을 보인다. 대상이 없으면 머리 위 표시만 그린다.
class AiDebuggerCategory final : public GameplayDebuggerCategory {
public:
    explicit AiDebuggerCategory(Allocator& allocator) noexcept;

    void Collect(const GameplayDebuggerContext& context,
                 GameplayDebuggerReport& out) noexcept override;

private:
    void AddPawn(World& world, ObjectHandle pawn, GameplayDebuggerReport& out) noexcept;
    void AddBrain(World& world, ObjectHandle brain, GameplayDebuggerReport& out) noexcept;
    void AddTasks(World& world, ObjectHandle tasks, GameplayDebuggerReport& out) noexcept;
    void DrawPath(World& world, const PathFollowingComponent& following,
                  GameplayDebuggerReport& out) noexcept;

    // 매 프레임 다시 쓰는 자리다.
    String text_;
    Array<Vec3d> vertices_;
};

} // namespace detail
} // namespace rocks
