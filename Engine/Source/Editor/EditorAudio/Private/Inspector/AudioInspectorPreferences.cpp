#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioInspectorPreferences.h"

#include "../EditorAudioLog.h"
#include "../EditorAudioUserSetting.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorAudio/AudioInspectorUserSettings.generated.h>
#include <EditorAudio/SoundGraphEditorUserSettings.generated.h>
#include <EditorFramework/Shell/ShellExtensions.h>

namespace rocks::editor {

namespace {

constexpr StringView HiddenColumnsTarget = "Editor.AudioInspector.hiddenColumns";
constexpr StringView ShownColumnsTarget = "Editor.AudioInspector.shownColumns";

bool HasColumn(const Array<String>& list, StringView entry) noexcept {
    for (const String& kept : list) {
        if (kept.View() == entry) {
            return true;
        }
    }

    return false;
}

} // namespace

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

Optional<bool> AudioInspectorPreferences::StoredColumnVisibility(StringView table,
                                                                 StringView column) const noexcept {
    StringBuilder<64> entry(allocator_);
    if (!entry.TryAppendFormat("{}.{}", table, column)) {
        return {};
    }

    const AudioInspectorUserSettings& values = Values();
    if (HasColumn(values.hiddenColumns, entry.View())) {
        return Optional<bool>(false);
    }

    return HasColumn(values.shownColumns, entry.View()) ? Optional<bool>(true) : Optional<bool>();
}

void AudioInspectorPreferences::SetColumnVisible(StringView table, StringView column, bool visible,
                                                 bool visibleAtFirst) noexcept {
    StringBuilder<64> entry(allocator_);
    Result<void> written = entry.TryAppendFormat("{}.{}", table, column);
    if (written) {
        written = KeepColumn(&AudioInspectorUserSettings::hiddenColumns, HiddenColumnsTarget,
                             entry.View(), !visible && visibleAtFirst);
    }

    if (written) {
        written = KeepColumn(&AudioInspectorUserSettings::shownColumns, ShownColumnsTarget,
                             entry.View(), visible && !visibleAtFirst);
    }

    if (!written) {
        Log::Error(LogEditorAudio,
                   "Column {Column} of the Audio Inspector table {Table} could not be saved "
                   "({Error})",
                   column, table, ErrorCodeName(written.Error()));
    }
}

Result<void> AudioInspectorPreferences::KeepColumn(ColumnList list, StringView target,
                                                   StringView entry, bool kept) noexcept {
    const Array<String>& current = Values().*list;
    if (HasColumn(current, entry) == kept) {
        return Result<void>::Success();
    }

    Array<String> next(allocator_);
    const auto add = [&](StringView text) noexcept -> Result<void> {
        String name(allocator_);
        auto assigned = name.TryAssign(text);
        return assigned ? next.TryPushBack(Move(name)) : Move(assigned);
    };
    for (const String& name : current) {
        if (name.View() == entry) {
            continue;
        }

        if (auto added = add(name.View()); !added) {
            return added;
        }
    }

    if (kept) {
        if (auto added = add(entry); !added) {
            return added;
        }
    }

    if (Shared() == nullptr) {
        own_.*list = Move(next);
        return Result<void>::Success();
    }

    // 목록은 쉼표로 잇는다. 이름에는 쉼표가 없다.
    StringBuilder<> text(allocator_);
    for (const String& name : next) {
        auto joined = text.TryAppendFormat("{}{}", text.IsEmpty() ? "" : ",", name.View());
        if (!joined) {
            return joined;
        }
    }

    // 실패는 SaveEditorAudioSetting이 로그로 남긴다.
    (void)SaveEditorAudioSetting(*extensions_, target, text.View());
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
