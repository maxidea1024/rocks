#pragma once

#include <Gameplay/Components/GameFrameworkComponent.h>

namespace rocks {

// PlayerState에 붙이는 기능의 기반이다(UE UPlayerStateComponent — Docs/Design/ModularGameplay 2장).
// Pawn이 바뀌거나 죽어도 남는다. PlayerState가 아닌 Actor에 붙이면 등록이 InvalidArgument로
// 실패하고 Error 로그를 남긴다.
//
// 사용 예(파생):
//   ROCKS_PROPERTY() int32 score = 0;   // Pawn이 죽어도 점수는 남는다
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_GAMEPLAY_API PlayerStateComponent : public GameFrameworkComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit PlayerStateComponent(Allocator& allocator) noexcept
        : GameFrameworkComponent(allocator) {
    }

    // 소유 PlayerState다.
    ObjectHandle PlayerStateHandle() const noexcept {
        return GetOwner();
    }

    // 그 플레이어가 조종하는 Pawn이다. 없으면 null이다.
    ObjectHandle PawnHandle() const noexcept;

protected:
    // 소유 Actor가 PlayerState인지 본다. 재정의하면 PlayerStateComponent::OnRegister를 먼저 부르고
    // 실패를 그대로 돌려준다.
    Result<void> OnRegister() noexcept override;
};

} // namespace rocks
