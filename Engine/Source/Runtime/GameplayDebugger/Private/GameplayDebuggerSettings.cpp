#include "DebuggerKeys.h"
#include "GameplayDebuggerLog.h"

#include <Config/ConfigContext.h>
#include <Core/Math/MathUtility.h>
#include <GameplayDebugger/GameplayDebuggerSettings.generated.h>
#include <GameplayDebugger/GameplayDebuggerSettings.h>
#include <InputActions/InputKey.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr float MaxAngle = 180.0f;

bool IsKnownKey(const String& name) noexcept {
    const bool known =
        detail::ParseDebuggerKey(name.View(), input::Key::Apostrophe) != input::Key::None;
    if (!known) {
        Log::Warning(LogGameplayDebugger, "GameplayDebugger: \"{Key}\" is not a keyboard key",
                     name.View());
    }

    return known;
}

} // namespace

Result<void> GameplayDebuggerSettings::Validate(const GameplayDebuggerSettings& settings) noexcept {
    bool isValid = IsKnownKey(settings.activationKey) && IsKnownKey(settings.nextRowKey) &&
                   IsKnownKey(settings.previousRowKey) && IsKnownKey(settings.cameraKey) &&
                   IsKnownKey(settings.gameUiKey);
    for (const String& key : settings.categoryKeys) {
        isValid = isValid && IsKnownKey(key);
    }

    if (settings.categoryKeys.Size() > detail::DebuggerSlotsPerRow) {
        Log::Warning(LogGameplayDebugger, "GameplayDebugger: categoryKeys holds at most {Limit}",
                     static_cast<uint64>(detail::DebuggerSlotsPerRow));
        isValid = false;
    }

    const input::Key repeated = detail::DebuggerKeys::From(&settings).FindRepeated();
    if (repeated != input::Key::None) {
        Log::Warning(LogGameplayDebugger, "GameplayDebugger: the key {Key} is used twice",
                     input::InputKeyName(input::InputKey::FromKey(repeated)));
        isValid = false;
    }

    if (settings.holdMilliseconds == 0) {
        Log::Warning(LogGameplayDebugger,
                     "GameplayDebugger: holdMilliseconds must be above 0, or the debugger could "
                     "not be closed");
        isValid = false;
    }

    const bool canSelect = math::IsFinite(settings.maxSelectDistance) &&
                           settings.maxSelectDistance > 0.0 &&
                           math::IsFinite(settings.maxSelectAngle) &&
                           settings.maxSelectAngle > 0.0f && settings.maxSelectAngle <= MaxAngle;
    if (!canSelect) {
        Log::Warning(LogGameplayDebugger,
                     "GameplayDebugger: maxSelectDistance must be positive and maxSelectAngle "
                     "must be above 0 and at most 180");
    }

    return isValid && canSelect ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
}

const GameplayDebuggerSettings* GameplayDebuggerSettings::Find(const World& world) noexcept {
    const config::ConfigContext* const context = world.Settings();
    return context != nullptr ? static_cast<const GameplayDebuggerSettings*>(context->FindSettings(
                                    GeneratedType<GameplayDebuggerSettings>::Id()))
                              : nullptr;
}

} // namespace rocks
