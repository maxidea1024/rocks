#pragma once

#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/PlayerController.h>

// 시험이 로그인을 거치지 않고 복제할 값을 정하는 모듈 내부 접근점이다(Docs/Design/GameNetworking
// 6.65절). 서버의 번호는 GameInstance만 매기고 계정은 로그인만 적으므로, Tests/ 소스만
// include한다(정책 검사 test-access-include).
namespace rocks::detail {

struct ReceivedPlayTestAccess {
    // GameInstance가 PlayerController를 이을 때 하는 일이다.
    static void SetSerial(PlayerController& controller, uint32 serial) noexcept {
        controller.SetPlayerSerial(serial);
    }

    // GameInstance가 받은 PlayerController를 Player와 이은 뒤 하는 일이다.
    static void Begin(PlayerController& controller) noexcept {
        controller.BeginReplicatedPlay();
    }

    static uint16 PossessCount(const Controller& controller) noexcept {
        return controller.possessCount_;
    }

    // 서버에서 지금까지의 횟수를 바꾼다. 다음 Possess가 알린다.
    static void SetPossessCount(Controller& controller, uint16 count) noexcept {
        controller.possessCount_ = count;
    }

    // 받는 쪽에서 서버가 이 Pawn을 보낸 것처럼 한다.
    static void ReceivePawn(Controller& controller, ObjectHandle pawn) noexcept {
        controller.pawn_ = WeakObjectRef<Pawn>(pawn);
        controller.OnPossessionReplicated();
    }

    static Result<void> SetAccountId(PlayerState& state, StringView account) noexcept {
        return state.SetAccountId(account);
    }

    static Result<void> Deactivate(PlayerState& state) noexcept {
        return state.Deactivate(0.0);
    }

    static Result<void> Reactivate(PlayerState& state, ObjectHandle controller) noexcept {
        return state.Reactivate(controller);
    }
};

} // namespace rocks::detail
