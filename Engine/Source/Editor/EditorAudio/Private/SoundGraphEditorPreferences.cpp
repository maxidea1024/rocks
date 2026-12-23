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

// 분석기 하나를 보일지의 설정 필드와 이름이다.
struct AnalyzerFlag {
    bool SoundGraphEditorUserSettings::* flag;
    StringView target;
};

AnalyzerFlag FlagOf(SoundAnalyzerKind kind) noexcept {
    switch (kind) {
    case SoundAnalyzerKind::Meter:
        break;
    case SoundAnalyzerKind::Loudness:
        return {&SoundGraphEditorUserSettings::showLoudness,
                "Editor.SoundGraphEditor.showLoudness"};
    case SoundAnalyzerKind::Vectorscope:
        return {&SoundGraphEditorUserSettings::showVectorscope,
                "Editor.SoundGraphEditor.showVectorscope"};
    case SoundAnalyzerKind::Spectrogram:
        return {&SoundGraphEditorUserSettings::showSpectrogram,
                "Editor.SoundGraphEditor.showSpectrogram"};
    case SoundAnalyzerKind::Oscilloscope:
        return {&SoundGraphEditorUserSettings::showOscilloscope,
                "Editor.SoundGraphEditor.showOscilloscope"};
    case SoundAnalyzerKind::Spectrum:
        return {&SoundGraphEditorUserSettings::showSpectrum,
                "Editor.SoundGraphEditor.showSpectrum"};
    }

    return {&SoundGraphEditorUserSettings::showMeter, "Editor.SoundGraphEditor.showMeter"};
}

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
    SetFlag(&SoundGraphEditorUserSettings::animateWires, AnimateWiresTarget, animates);
}

bool SoundGraphEditorPreferences::ShowsAnalyzer(SoundAnalyzerKind kind) const noexcept {
    return Values().*FlagOf(kind).flag;
}

bool SoundGraphEditorPreferences::ShowsAnyAnalyzer() const noexcept {
    for (usize index = 0; index < SoundAnalyzerKindCount; ++index) {
        if (ShowsAnalyzer(static_cast<SoundAnalyzerKind>(index))) {
            return true;
        }
    }

    return false;
}

void SoundGraphEditorPreferences::SetShowsAnalyzer(SoundAnalyzerKind kind, bool shows) noexcept {
    const AnalyzerFlag flag = FlagOf(kind);
    SetFlag(flag.flag, flag.target, shows);
}

void SoundGraphEditorPreferences::SetFlag(Flag flag, StringView target, bool value) noexcept {
    if (FindValues(extensions_) == nullptr) {
        own_.*flag = value;
        return;
    }

    config::ConfigContext& config = *extensions_->EngineContext().settings;
    Result<void> set = config::SetUserValue(config, target, value ? "true" : "false");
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
