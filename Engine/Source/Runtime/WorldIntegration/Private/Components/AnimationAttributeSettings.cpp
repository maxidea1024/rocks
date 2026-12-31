#include <WorldIntegration/Components/AnimationAttributeSettings.generated.h>
#include <WorldIntegration/Components/AnimationAttributeSettings.h>

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringView.h>
#include <World/World.h>

namespace rocks {

namespace animation_attribute_settings {

constexpr LogCategory LogAnimationAttributeSettings{"WorldIntegration.AnimationAttributeSettings"};

} // namespace animation_attribute_settings

Result<void>
AnimationAttributeSettings::Validate(const AnimationAttributeSettings& settings) noexcept {
    using animation_attribute_settings::LogAnimationAttributeSettings;
    const Array<AnimationAttributeBlendModeSetup>& modes = settings.blendModes;
    for (usize index = 0; index < modes.Size(); ++index) {
        const StringView name = modes[index].name.View();
        // "None"은 빈 이름과 같다(Name).
        if (name.IsEmpty() || EqualsIgnoringAsciiCase(name, "None")) {
            Log::Warning(LogAnimationAttributeSettings,
                         "Animation attribute settings rejected: blend mode {Index} has no name",
                         index);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize other = 0; other < index; ++other) {
            if (EqualsIgnoringAsciiCase(modes[other].name.View(), name)) {
                Log::Warning(LogAnimationAttributeSettings,
                             "Animation attribute settings rejected: attribute {Name} is listed "
                             "twice",
                             name);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return Result<void>::Success();
}

const AnimationAttributeSettings* AnimationAttributeSettings::Find(const World& world) noexcept {
    const config::ConfigContext* const context = world.Settings();
    if (context == nullptr) {
        return nullptr;
    }

    return static_cast<const AnimationAttributeSettings*>(
        context->FindSettings(GeneratedType<AnimationAttributeSettings>::Id()));
}

} // namespace rocks
