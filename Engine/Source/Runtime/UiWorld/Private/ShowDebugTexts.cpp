#include <UiWorld/DebugTextLayer.h>
#include <UiWorld/DebugTextView.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/ShowDebugTexts.h>
#include <UiWorld/WorldWidgetPlayerView.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/Debug/DebugDrawView.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/World.h>

namespace rocks::ui {

namespace {

void ClearDebugTexts(GameViewportUi& viewport, uint32 player) noexcept {
    if (auto layer = viewport.DebugTextLayerAt(player)) {
        layer->Clear();
    }
}

// first번째부터 모든 플레이어의 화면을 비운다.
void ClearDebugTextsFrom(GameViewportUi& viewport, uint32 first) noexcept {
    for (uint32 player = first; player < viewport.PlayerLayerCount(); ++player) {
        ClearDebugTexts(viewport, player);
    }
}

// 플레이어 하나에 보인다.
Result<void> ShowPlayerDebugTexts(const DebugTextSubsystem& texts, const DebugTextView& view,
                                  GameViewportUi& viewport, uint32 player,
                                  const SharedPtr<TextShaper>& shaper,
                                  const FontStyle& font) noexcept {
    if (!shaper) {
        ClearDebugTexts(viewport, player);
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto layer = viewport.EnsureDebugTextLayer(player);
    if (!layer) {
        return Result<void>::Failure(layer.Error());
    }

    layer.Value()->SetTextShaper(shaper);
    layer.Value()->SetFont(font);
    return layer.Value()->Show(view, texts.Texts(), texts.SourceBatch());
}

} // namespace

Result<void> ShowDebugTexts(World* world, GameViewportUi& viewport, SharedPtr<TextShaper> shaper,
                            const FontStyle& font) noexcept {
    auto* const texts = world != nullptr ? world->GetSubsystem<DebugTextSubsystem>() : nullptr;
    const auto* const widgets =
        world != nullptr ? world->GetSubsystem<WorldWidgetSubsystem>() : nullptr;
    if (texts == nullptr || widgets == nullptr) {
        ClearDebugTextsFrom(viewport, 0);
        const bool lost =
            texts != nullptr && !texts->Texts().IsEmpty() && viewport.PlayerLayerCount() != 0;
        return lost ? Result<void>::Failure(ErrorCode::NotReady) : Result<void>::Success();
    }

    Result<void> outcome = Result<void>::Success();
    bool shown = false;
    bool outOfMemory = false;
    bool pending = false;
    for (uint32 player = 0; player < viewport.PlayerLayerCount(); ++player) {
        const WorldWidgetPlayerView* const camera = widgets->PlayerView(player);
        if (camera == nullptr) {
            ClearDebugTexts(viewport, player);
            continue;
        }

        DebugTextView view;
        view.viewProjection = camera->viewProjection;
        view.rectMin = camera->rectMin;
        view.rectSize = camera->rectSize;
        view.uiScale = viewport.Scale();
        const DebugDrawView drawView{camera->origin, player};
        const auto screen = viewport.PlayerLayerAt(player);
        texts->DrawSources(&drawView);
        if (viewport.PlayerLayerAt(player).Get() != screen.Get()) {
            // 공급자가 플레이어를 빼서 번호가 바뀌었다. 정해 둔 시점이 남은 플레이어와 맞지
            // 않으므로, 호스트가 시점을 다시 줄 때까지 비운다.
            ClearDebugTextsFrom(viewport, player);
            break;
        }

        if (texts->Texts().IsEmpty() && texts->SourceBatch().IsEmpty()) {
            ClearDebugTexts(viewport, player);
            continue;
        }

        auto drawn = ShowPlayerDebugTexts(*texts, view, viewport, player, shaper, font);
        const ErrorCode error = drawn ? ErrorCode::None : drawn.Error();
        outOfMemory = outOfMemory || error == ErrorCode::OutOfMemory;
        const auto layer = viewport.DebugTextLayerAt(player);
        pending = pending || (layer && layer->HasPendingText());
        // 셰이핑하지 못한 글자는 다시 해도 같으므로 보인 것으로 친다.
        shown = shown || (error != ErrorCode::OutOfMemory && error != ErrorCode::NotReady);
        if (!drawn && outcome) {
            outcome = Move(drawn);
        }
    }

    // 시간은 모든 화면에 보인 뒤에 한 번 잰다. 메모리가 모자라 비운 화면이나 글꼴을 기다리는 글자가
    // 있으면 다음 프레임에 다시 보인다.
    if (shown && !outOfMemory && !pending) {
        texts->NoteShown();
    }

    return outcome;
}

} // namespace rocks::ui
