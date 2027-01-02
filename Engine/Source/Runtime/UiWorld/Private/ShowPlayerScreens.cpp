#include <Core/Move.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/PlayerScreenDrawer.h>
#include <UiWorld/ShowDebugTexts.h>
#include <UiWorld/ShowPlayerScreens.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/World.h>

// 게임 화면에 바로 그리는 것을 모은다(Docs/Design/ScreenCanvas 3장).
namespace rocks::ui {

namespace {

// first번째부터 모든 플레이어의 자리를 비운다.
void ClearScreenDrawings(GameViewportUi& viewport, uint32 first) noexcept {
    for (uint32 player = first; player < viewport.PlayerLayerCount(); ++player) {
        // 비우는 것은 실패하지 않는다.
        (void)viewport.SetScreenDrawing(viewport.PlayerAt(player), {});
    }
}

// 플레이어 하나를 그려 자리에 건다.
Result<void> DrawScreen(PlayerScreenDrawer& drawer, const ScreenDrawContext& context) noexcept {
    auto drawn = drawer.DrawPlayerScreen(context);
    const bool present = context.viewport.PlayerAt(context.playerIndex) == context.player;
    if (!present) {
        // 그리는 동안 플레이어가 빠졌다. 부르는 쪽이 남은 화면을 비운다.
        return drawn ? Result<void>::Success() : Result<void>::Failure(drawn.Error());
    }

    if (!drawn) {
        (void)context.viewport.SetScreenDrawing(context.player, {});
        return Result<void>::Failure(drawn.Error());
    }

    return context.viewport.SetScreenDrawing(context.player, drawn.Value());
}

} // namespace

Result<void> ShowPlayerScreens(World* world, GameViewportUi& viewport, SharedPtr<TextShaper> shaper,
                               const FontStyle& debugFont) noexcept {
    Result<void> outcome = ShowDebugTexts(world, viewport, shaper, debugFont);
    const auto* const widgets =
        world != nullptr ? world->GetSubsystem<WorldWidgetSubsystem>() : nullptr;
    if (widgets == nullptr) {
        ClearScreenDrawings(viewport, 0);
        return outcome;
    }

    for (uint32 index = 0; index < viewport.PlayerLayerCount(); ++index) {
        const ObjectHandle player = viewport.PlayerAt(index);
        // 앞 플레이어를 그리는 동안 떼거나 바꿨을 수 있으므로 매번 다시 본다.
        PlayerScreenDrawer* const drawer = widgets->ScreenDrawer();
        const WorldWidgetPlayerView* const view = widgets->PlayerView(index);
        if (drawer == nullptr || view == nullptr || viewport.IsPlayerUiHidden(player)) {
            (void)viewport.SetScreenDrawing(player, {});
            if (drawer != nullptr) {
                drawer->HidePlayerScreen(player);
            }

            continue;
        }

        auto drawn = DrawScreen(*drawer, ScreenDrawContext{viewport, player, index, *view, shaper});
        if (!drawn && outcome) {
            outcome = Move(drawn);
        }

        if (viewport.PlayerAt(index) != player) {
            // 번호가 당겨져 정해 둔 시점이 남은 플레이어와 맞지 않는다. 호스트가 시점을 다시 줄
            // 때까지 비운다.
            ClearScreenDrawings(viewport, index);
            break;
        }
    }

    return outcome;
}

} // namespace rocks::ui
