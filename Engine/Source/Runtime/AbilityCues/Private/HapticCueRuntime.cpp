#include "HapticCueRuntime.h"

#include "FindLocalPlayer.h"

#include <AbilityCues/CuePlayContext.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <InputActions/Haptics/HapticEffect.h>
#include <InputActions/Haptics/HapticParams.h>
#include <InputActions/InputAssetAccess.h>
#include <World/World.h>

namespace rocks::detail {

Result<void> HapticCueRuntime::Play(CuePlayContext& context) const noexcept {
    World& world = context.GetWorld();
    const ObjectHandle player = FindLocalPlayer(world, context.Target());
    if (player.IsNull()) {
        return Result<void>::Success();
    }

    auto lease = context.LoadedAsset(effect_);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    // 재생할 사본이다. 끌 때 쓸 번호(실효 id)도 여기서 읽는다.
    input::HapticEffect effect(*allocator_);
    if (auto copied = input::CopyHapticEffect(context.Assets(), lease.Value(), effect); !copied) {
        return copied;
    }

    auto tag = playbackTag_.TryClone(*allocator_);
    if (!tag) {
        return Result<void>::Failure(tag.Error());
    }

    auto played = world.With<PlayerController>(player, [&](PlayerController& found) noexcept {
        return found.Haptics().PlayHapticEffect(effect,
                                                {.tag = playbackTag_.View(), .looping = looping_});
    });
    if (!played || !context.IsLoop()) {
        return played;
    }

    return context.StopWith([player, id = effect.id, tag = Move(tag.Value())](World& at) noexcept {
        (void)at.With<PlayerController>(player, [&](PlayerController& found) noexcept {
            found.Haptics().StopHapticEffect(id, tag.View());
        });
    });
}

} // namespace rocks::detail
