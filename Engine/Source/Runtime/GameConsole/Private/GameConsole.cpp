#include "GameConsoleLog.h"
#include "GameConsoleWindow.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GameConsole/GameConsole.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWorld/GameViewportUi.h>

namespace rocks {

GameConsole::GameConsole(Allocator& allocator) noexcept : allocator_(allocator) {
}

GameConsole::~GameConsole() noexcept = default;

Result<void> GameConsole::Attach(GameViewportUi& viewport, const GameConsoleDesc& desc) noexcept {
    if (window_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (desc.settings == nullptr || !desc.log) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!desc.settings->AcceptsConsoleInput()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!desc.shaper || !viewport.OverlayLayer()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto window =
        UniquePtr<detail::GameConsoleWindow>::TryMake(allocator_, allocator_, viewport, desc);
    if (!window) {
        return Result<void>::Failure(window.Error());
    }

    window_ = Move(window.Value());
    return Result<void>::Success();
}

bool GameConsole::HandleKey(const input::InputEvent& event) noexcept {
    if (!window_) {
        return false;
    }

    switch (event.type) {
    case input::InputEventType::KeyDown:
        if (event.key == heldKey_) {
            return true;
        }

        dropsText_ = false;
        if (event.repeat || !window_->IsToggleKey(event.key)) {
            return false;
        }

        heldKey_ = event.key;
        dropsText_ = true;
        if (window_->IsShown()) {
            window_->Hide();
        } else if (auto shown = window_->Show(); !shown) {
            Log::Error(LogGameConsole, "The console could not open: {Error}",
                       ErrorCodeName(shown.Error()));
        }

        return true;
    case input::InputEventType::KeyUp:
        if (heldKey_ == input::Key::None || event.key != heldKey_) {
            return false;
        }

        heldKey_ = input::Key::None;
        dropsText_ = false;
        return true;
    case input::InputEventType::Text:
        return dropsText_;
    case input::InputEventType::FocusLost:
        // 놓음이 오지 않는다.
        heldKey_ = input::Key::None;
        dropsText_ = false;
        return false;
    default:
        return false;
    }
}

void GameConsole::Update() noexcept {
    if (window_) {
        window_->Update();
    }
}

Result<void> GameConsole::Open() noexcept {
    return window_ ? window_->Show() : Result<void>::Failure(ErrorCode::NotReady);
}

void GameConsole::Close() noexcept {
    if (window_) {
        window_->Hide();
    }
}

bool GameConsole::IsOpen() const noexcept {
    return window_ && window_->IsShown();
}

} // namespace rocks
