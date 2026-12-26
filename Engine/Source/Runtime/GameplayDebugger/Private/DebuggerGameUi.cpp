#include "DebuggerGameUi.h"

#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <World/World.h>

namespace rocks::detail {

void DebuggerGameUi::SetHidden(World& world, ObjectHandle controller, bool isHidden) noexcept {
    Leave(world, controller);
    isChosen_ = true;
    isHidden_ = isHidden;
    Apply(world, controller);
}

void DebuggerGameUi::Leave(World& world, ObjectHandle controller) noexcept {
    if (isChosen_) {
        (void)world.With<PlayerController>(controller, [this](PlayerController& value) noexcept {
            // 그 사이 게임이 바꾼 값이면 게임의 것이다.
            if (value.IsGameUiHidden() == isHidden_) {
                value.SetGameUiHidden(wasHidden_);
            }
        });
    }
}

void DebuggerGameUi::Apply(World& world, ObjectHandle controller) noexcept {
    if (isChosen_) {
        (void)world.With<PlayerController>(controller, [this](PlayerController& value) noexcept {
            wasHidden_ = value.IsGameUiHidden();
            value.SetGameUiHidden(isHidden_);
        });
    }
}

void DebuggerGameUi::Reset(World& world, ObjectHandle controller) noexcept {
    Leave(world, controller);
    isChosen_ = false;
}

} // namespace rocks::detail
