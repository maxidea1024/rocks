#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Gameplay/Components/GameFrameworkComponent.h>

namespace rocks {

// Controller에 붙이는 기능의 기반이다(UE UControllerComponent — Docs/Design/ModularGameplay 2장).
// PlayerController와 AiController에 모두 붙는다. Controller가 아닌 Actor에 붙이면 등록이
// InvalidArgument로 실패하고 Error 로그를 남긴다.
//
// 사용 예(파생):
//   void OnReceivedPlayer() noexcept override {
//       if (IsLocalController()) {
//           ShowHud();
//       }
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_GAMEPLAY_API ControllerComponent : public GameFrameworkComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit ControllerComponent(Allocator& allocator) noexcept
        : GameFrameworkComponent(allocator) {
    }

    // 소유 Controller다.
    ObjectHandle ControllerHandle() const noexcept {
        return GetOwner();
    }

    // 소유 Controller가 조종하는 Pawn이다. 없으면 null이다.
    ObjectHandle PawnHandle() const noexcept;

    // 소유 Controller의 PlayerState다. 없으면 null이다.
    ObjectHandle PlayerStateHandle() const noexcept;

    // 소유 Controller를 이 프로세스가 조종하는지다(Controller::IsLocalController).
    bool IsLocalController() const noexcept;

    // 소유 Controller가 보는 자리와 방향이다(Controller::PlayerViewPoint). 볼 자리가 없으면
    // 거짓이고 출력은 그대로다.
    bool PlayerViewPoint(Vec3d& location, Rotator<double>& rotation) const noexcept;

protected:
    // PlayerController가 로컬 플레이어나 접속한 사람과 이어졌다(UE ReceivedPlayer). OnAwake 뒤에
    // 오고, 꺼져 있어도 받는다. 이미 이어진 PlayerController에 나중에 붙은 컴포넌트는 자기 OnStart
    // 바로 앞에서 받는다. 새 사람과 다시 이어지면 또 받는다. AiController의 컴포넌트는 받지 않는다.
    virtual void OnReceivedPlayer() noexcept {
    }

    // PlayerController의 OnPlayerTick 바로 뒤다(UE PlayerTick): 이번 프레임 입력과 시점 회전이 이미
    // 반영됐다. 시작했고 켜져 있을 때만 받고, pause 중에는 받지 않는다. 붙은 순서로 부른다.
    virtual void OnPlayerTick(const TickContext&) noexcept {
    }

    // 소유 Actor를 확인하고 PlayerController면 그 목록에 들어간다. 재정의하면
    // ControllerComponent::OnRegister를 먼저 부르고 실패를 그대로 돌려준다.
    Result<void> OnRegister() noexcept override;
    // 목록에서 빠진다. 재정의하면 ControllerComponent::OnUnregister를 불러야 한다.
    void OnUnregister() noexcept override;
    void OnFrameworkStart() noexcept final;

private:
    friend class PlayerController;

    // OnAwake까지 끝났고 파괴 대기가 아니면 OnReceivedPlayer를 부른다.
    void DeliverReceivedPlayer() noexcept;
    // 시작했고 켜져 있으면 OnPlayerTick을 부른다.
    void DeliverPlayerTick(const TickContext& context) noexcept;

    // OnReceivedPlayer를 받은 적이 있다(OnStart 앞에서 한 번 더 부르지 않는다).
    ROCKS_NATIVE() bool playerReceived_ = false;
};

} // namespace rocks
