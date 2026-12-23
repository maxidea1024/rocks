#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorPreferences.h"

#include "../EditorAudioUserSetting.h"

#include <Config/ConfigContext.h>
#include <EditorAudio/AudioInspectorUserSettings.generated.h>
#include <EditorAudio/SoundGraphEditorUserSettings.generated.h>
#include <EditorFramework/Shell/ShellExtensions.h>

namespace rocks::editor {

const AudioInspectorUserSettings* AudioInspectorPreferences::Shared() const noexcept {
    config::ConfigContext* config =
        extensions_ != nullptr ? extensions_->EngineContext().settings : nullptr;
    return config != nullptr ? static_cast<const AudioInspectorUserSettings*>(config->FindSettings(
                                   GeneratedType<AudioInspectorUserSettings>::Id()))
                             : nullptr;
}

const AudioInspectorUserSettings& AudioInspectorPreferences::Values() const noexcept {
    const AudioInspectorUserSettings* shared = Shared();
    return shared != nullptr ? *shared : own_;
}

SoundGraphEditorUserSettings AudioInspectorPreferences::OutputAnalyzers() const noexcept {
    config::ConfigContext* config =
        extensions_ != nullptr ? extensions_->EngineContext().settings : nullptr;
    const auto* shared =
        config != nullptr ? static_cast<const SoundGraphEditorUserSettings*>(config->FindSettings(
                                GeneratedType<SoundGraphEditorUserSettings>::Id()))
                          : nullptr;
    SoundGraphEditorUserSettings values;
    if (shared != nullptr) {
        values = *shared;
    }

    values.showMeter = true;
    values.showLoudness = true;
    values.showOscilloscope = false;
    values.showVectorscope = false;
    values.showSpectrum = true;
    values.showSpectrogram = false;
    return values;
}

void AudioInspectorPreferences::SetShowsDecibels(bool shows) noexcept {
    if (Shared() == nullptr) {
        own_.showDecibels = shows;
        return;
    }

    (void)SaveEditorAudioSetting(*extensions_, "Editor.AudioInspector.showDecibels",
                                 shows ? "true" : "false");
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
