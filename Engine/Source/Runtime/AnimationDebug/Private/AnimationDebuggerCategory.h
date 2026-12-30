#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringBuilder.h>
#include <GameplayDebugger/GameplayDebuggerCategory.h>
#include <GameplayDebugger/GameplayDebuggerCategoryType.h>
#include <Object/ObjectHandle.h>
#include <WorldIntegration/Components/SkeletalMeshAnimationLine.h>

namespace rocks {

class GameplayDebuggerReport;
class World;

namespace animation_debug {

// 대상의 SkeletalMeshComponent가 재생하는 것을 보인다(Docs/Design/AnimationGraph 20.5절, UE의
// ShowDebug Animation). 글의 부분 다섯을 키로 켜고 끈다.
class AnimationDebuggerCategory final : public GameplayDebuggerCategory {
public:
    explicit AnimationDebuggerCategory(Allocator& allocator) noexcept;

    // Keys의 차례가 부분의 번호다.
    static Span<const GameplayDebuggerKey> Keys() noexcept;

    void Collect(const GameplayDebuggerContext& context,
                 GameplayDebuggerReport& out) noexcept override;
    void OnKey(const GameplayDebuggerContext& context, usize key) noexcept override;

private:
    enum class Part : uint8 {
        Nodes,
        Playbacks,
        Compositions,
        States,
        Curves
    };
    static constexpr usize PartCount = 5;

    bool Shows(Part part) const noexcept {
        return shown_[static_cast<usize>(part)];
    }

    void AddParts(GameplayDebuggerReport& out) const noexcept;
    // actor의 SkeletalMeshComponent를 meshes_에 담는다. 메모리가 모자라면 거짓이다.
    bool FindMeshes(World& world, ObjectHandle actor) noexcept;
    void AddMesh(World& world, ObjectHandle mesh, GameplayDebuggerReport& out) noexcept;

    // 커브는 수가 많아 처음에는 끈다.
    bool shown_[PartCount] = {true, true, true, true, false};
    // 아래는 모으는 동안만 쓴다. 메모리를 다시 쓰려고 갖고 있다.
    Array<ObjectHandle> meshes_;
    StringBuilder<> text_;
    Array<SkeletalMeshAnimationLine> lines_;
};

} // namespace animation_debug
} // namespace rocks
