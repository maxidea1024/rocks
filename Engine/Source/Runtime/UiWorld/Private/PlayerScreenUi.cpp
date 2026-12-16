#include <UiWorld/PlayerScreenUi.h>

#include <Core/Diagnostics/Log.h>
#include <Engine/Engine.h>
#include <UiWorld/GameViewportUiSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::PlayerScreenUi)

namespace rocks {

namespace {

constexpr LogCategory LogPlayerScreenUi{"UiWorld"};

} // namespace

Result<void> PlayerScreenUi::Initialize(LocalPlayer& player) noexcept {
    auto* viewports = player.GetEngine().GetSubsystem<GameViewportUiSubsystem>();
    if (viewports == nullptr) {
        Log::Error(LogPlayerScreenUi,
                   "PlayerScreenUi needs GameViewportUiSubsystem in EngineConfig::subsystems");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto added = viewports->AddPlayer(player.Handle()); !added) {
        return added;
    }

    viewports_ = viewports;
    player_ = player.Handle();
    return Result<void>::Success();
}

void PlayerScreenUi::Deinitialize(LocalPlayer&) noexcept {
    if (viewports_ != nullptr) {
        viewports_->RemovePlayer(player_);
    }

    viewports_ = nullptr;
    player_ = {};
}

Result<void> PlayerScreenUi::SetInputMode(const InputModeUiOnly& mode) noexcept {
    GameViewportUi* viewport = viewports_ != nullptr ? viewports_->Viewport() : nullptr;
    if (viewport == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // UE FInputModeUIOnly::ApplyInputMode: focus·잠금 → capture 풀기 → 입력 무시·capture 없음.
    ViewportInputState state = viewport->InputState();
    state.ignoreInput = true;
    state.captureMode = MouseCaptureMode::NoCapture;
    state.lockMode = mode.lockMode;
    state.relativeMovement = false;
    viewport->ReleaseCapture();
    viewport->SetInputState(state);
    return mode.focus.IsNull() ? Result<void>::Success() : FocusWidget(mode.focus);
}

Result<void> PlayerScreenUi::SetInputMode(const InputModeGameAndUi& mode) noexcept {
    GameViewportUi* viewport = viewports_ != nullptr ? viewports_->Viewport() : nullptr;
    if (viewport == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // UE FInputModeGameAndUI::ApplyInputMode: 누르는 동안 capture, capture 중 커서 숨김.
    ViewportInputState state = viewport->InputState();
    state.ignoreInput = false;
    state.captureMode = MouseCaptureMode::CaptureDuringMouseDown;
    state.lockMode = mode.lockMode;
    state.hideCursorDuringCapture = mode.hideCursorDuringCapture;
    state.relativeMovement = false;
    viewport->ReleaseCapture();
    viewport->SetInputState(state);
    return mode.focus.IsNull() ? Result<void>::Success() : FocusWidget(mode.focus);
}

Result<void> PlayerScreenUi::SetInputMode(const InputModeGameOnly& mode) noexcept {
    GameViewportUi* viewport = viewports_ != nullptr ? viewports_->Viewport() : nullptr;
    if (viewport == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // UE FInputModeGameOnly::ApplyInputMode: viewport focus·high precision·capture 때 잠금·영구
    // capture(첫 누름 소비 여부).
    if (auto cleared = viewport->ClearUserFocus(player_); !cleared) {
        return cleared;
    }

    ViewportInputState state = viewport->InputState();
    state.ignoreInput = false;
    state.captureMode = mode.consumeCaptureMouseDown
                            ? MouseCaptureMode::CapturePermanently
                            : MouseCaptureMode::CapturePermanentlyIncludingInitialMouseDown;
    state.lockMode = MouseLockMode::LockOnCapture;
    state.relativeMovement = true;
    viewport->SetInputState(state);
    viewport->CaptureNow();
    return Result<void>::Success();
}

ObjectHandle PlayerScreenUi::Player() const noexcept {
    return player_;
}

Result<void> PlayerScreenUi::FocusWidget(ObjectHandle widget) noexcept {
    return viewports_->FocusWidget(player_, widget);
}

} // namespace rocks
