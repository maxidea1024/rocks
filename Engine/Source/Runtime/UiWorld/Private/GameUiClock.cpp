#include <UiWorld/GameUiClock.h>

#include <UiWorld/GameViewportUiSubsystem.h>

#include <Core/Diagnostics/Log.h>
#include <Engine/Engine.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::GameUiClock)

namespace rocks {

namespace {

constexpr LogCategory LogGameUiClock{"UiWorld.Clock"};

} // namespace

Result<void> GameUiClock::Initialize(GameInstance& instance) noexcept {
    Engine& engine = instance.GetEngine();
    auto* viewports = engine.GetSubsystem<GameViewportUiSubsystem>();
    if (viewports == nullptr) {
        return Result<void>::Success();
    }

    if (viewports->ClockInstance() != nullptr) {
        Log::Warning(LogGameUiClock,
                     "Another game instance already drives the game UI clocks; this one does not");
        return Result<void>::Success();
    }

    engine_ = &engine;
    viewports->SetClockInstance(&instance);
    return Result<void>::Success();
}

void GameUiClock::Deinitialize(GameInstance& instance) noexcept {
    if (engine_ != nullptr) {
        auto* viewports = engine_->GetSubsystem<GameViewportUiSubsystem>();
        if (viewports != nullptr && viewports->ClockInstance() == &instance) {
            viewports->SetClockInstance(nullptr);
        }
    }

    engine_ = nullptr;
}

} // namespace rocks
