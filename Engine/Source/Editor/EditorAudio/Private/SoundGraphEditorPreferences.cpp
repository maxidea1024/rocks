#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphEditorPreferences.h"

#include "EditorAudioLog.h"

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Diagnostics/Log.h>
#include <EditorAudio/SoundGraphEditorUserSettings.generated.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Platform/File.h>

namespace rocks::editor {

namespace {

constexpr StringView AnimateWiresTarget = "Editor.SoundGraphEditor.animateWires";

const SoundGraphEditorUserSettings* FindValues(const ShellExtensions* extensions) noexcept {
    config::ConfigContext* config =
        extensions != nullptr ? extensions->EngineContext().settings : nullptr;
    return config != nullptr
               ? static_cast<const SoundGraphEditorUserSettings*>(
                     config->FindSettings(GeneratedType<SoundGraphEditorUserSettings>::Id()))
               : nullptr;
}

} // namespace

const SoundGraphEditorUserSettings& SoundGraphEditorPreferences::Values() const noexcept {
    const SoundGraphEditorUserSettings* values = FindValues(extensions_);
    return values != nullptr ? *values : own_;
}

void SoundGraphEditorPreferences::SetAnimatesWires(bool animates) noexcept {
    if (FindValues(extensions_) == nullptr) {
        own_.animateWires = animates;
        return;
    }

    config::ConfigContext& config = *extensions_->EngineContext().settings;
    Result<void> set =
        config::SetUserValue(config, AnimateWiresTarget, animates ? "true" : "false");
    if (set) {
        set = config.Sync();
    }

    if (!set) {
        Log::Error(LogEditorAudio, "The sound graph editor setting could not be changed ({Error})",
                   ErrorCodeName(set.Error()));
        return;
    }

    auto saved = config::SaveUserConfig(config, platform::PhysicalFileSystem());
    if (saved) {
        return;
    }

    if (saved.Error() != ErrorCode::Unsupported) {
        Log::Error(LogEditorAudio, "The sound graph editor setting could not be saved ({Error})",
                   ErrorCodeName(saved.Error()));
    } else if (!unsavedNoted_) {
        Log::Info(LogEditorAudio, "There is no user settings folder; sound graph editor settings "
                                  "are kept until Rocks Strata exits");
        unsavedNoted_ = true;
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
