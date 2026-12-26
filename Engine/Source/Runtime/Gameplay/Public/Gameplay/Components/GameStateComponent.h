#pragma once

#include <Gameplay/Components/GameFrameworkComponent.h>

namespace rocks {

// GameState에 붙이는 기능의 기반이다(UE UGameStateComponent — Docs/Design/ModularGameplay 2장).
// GameState가 아닌 Actor에 붙이면 등록이 InvalidArgument로 실패하고 Error 로그를 남긴다.
//
// 사용 예(파생):
//   void OnGameStarted() noexcept override {
//       if (HasAuthority()) {
//           StartFirstRound();
//       }
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_GAMEPLAY_API GameStateComponent : public GameFrameworkComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit GameStateComponent(Allocator& allocator) noexcept : GameFrameworkComponent(allocator) {
    }

    // 소유 GameState다.
    ObjectHandle GameStateHandle() const noexcept {
        return GetOwner();
    }

    // 이 World의 GameDirector다(UE GetGameMode). 권한이 없는 World에는 없으므로 null이다.
    ObjectHandle DirectorHandle() const noexcept;

protected:
    // GameState::HandleBeginPlay가 성공했다(UE HandleMatchHasStarted — GameState::HasMatchStarted가
    // 참이 된 직후). OnAwake 뒤에 오고, 꺼져 있어도 받는다. 이미 시작한 GameState에 나중에 붙은
    // 컴포넌트는 자기 OnStart 바로 앞에서 받는다. 한 번만 받는다.
    virtual void OnGameStarted() noexcept {
    }

    // 소유 Actor가 GameState인지 본다. 재정의하면 GameStateComponent::OnRegister를 먼저 부르고
    // 실패를 그대로 돌려준다.
    Result<void> OnRegister() noexcept override;
    void OnFrameworkStart() noexcept final;

private:
    friend class GameState;

    // OnAwake까지 끝났고 파괴 대기가 아니고 받은 적이 없으면 OnGameStarted를 부른다.
    void DeliverGameStarted() noexcept;

    ROCKS_NATIVE() bool gameStarted_ = false;
};

} // namespace rocks
