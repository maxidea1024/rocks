#pragma once

#include <Gameplay/Components/GameFrameworkComponent.h>

namespace rocks {

// Pawn에 붙이는 기능의 기반이다(UE UPawnComponent — Docs/Design/ModularGameplay 2장). Pawn이 아닌
// Actor에 붙이면 등록이 InvalidArgument로 실패하고 Error 로그를 남긴다.
//
// 사용 예(파생):
//   void OnStart() noexcept override {
//       auto name = GetWorld().With<PlayerState>(PlayerStateHandle(), [](PlayerState& state) ...);
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_GAMEPLAY_API PawnComponent : public GameFrameworkComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit PawnComponent(Allocator& allocator) noexcept : GameFrameworkComponent(allocator) {
    }

    // 소유 Pawn이다.
    ObjectHandle PawnHandle() const noexcept {
        return GetOwner();
    }

    // 소유 Pawn을 조종하는 Controller의 PlayerState다. 조종하는 Controller가 없거나 그 Controller에
    // PlayerState가 없으면 null이다.
    ObjectHandle PlayerStateHandle() const noexcept;

    // 소유 Pawn을 조종하는 Controller다. 없으면 null이다.
    ObjectHandle ControllerHandle() const noexcept;

protected:
    // 소유 Actor가 Pawn인지 본다. 재정의하면 PawnComponent::OnRegister를 먼저 부르고 실패를 그대로
    // 돌려준다.
    Result<void> OnRegister() noexcept override;
};

} // namespace rocks
