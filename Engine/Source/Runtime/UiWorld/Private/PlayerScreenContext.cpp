#include "PlayerScreenContext.h"

#include <Engine/Engine.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/InputIconSubsystem.h>
#include <UiWorld/PlayerScreenUi.h>

namespace rocks {

Result<PlayerScreenContext> FindPlayerScreenContext(ObjectRegistry& objects,
                                                    ObjectHandle player) noexcept {
    if (player.IsNull()) {
        return Result<PlayerScreenContext>::Failure(ErrorCode::InvalidArgument);
    }

    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto local = objects.Resolve<LocalPlayer>(access, player);
    if (!local) {
        return Result<PlayerScreenContext>::Failure(local.Error());
    }

    const LocalPlayer& resolved = *local.Value().Get().Value();
    const PlayerScreenUi* screens = resolved.GetSubsystem<PlayerScreenUi>();
    SharedPtr<PlayerScreenInfo> info =
        screens != nullptr ? screens->Info() : SharedPtr<PlayerScreenInfo>{};
    if (!info) {
        return Result<PlayerScreenContext>::Failure(ErrorCode::NotFound);
    }

    PlayerScreenContext context;
    context.info = Move(info);
    context.icons = resolved.GetEngine().GetSubsystem<InputIconSubsystem>();
    context.viewports = resolved.GetEngine().GetSubsystem<GameViewportUiSubsystem>();
    return Result<PlayerScreenContext>::Success(Move(context));
}

} // namespace rocks
