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

// entry("<테이블>.<열>")가 table의 것이면 열 이름이다(아니면 빈 글).
StringView ColumnOf(StringView entry, StringView table) noexcept {
    const bool mine = entry.ByteCount() > table.ByteCount() + 1 &&
                      entry.SliceBytes(0, table.ByteCount()) == table &&
                      entry.Data()[table.ByteCount()] == '.';
    return mine ? entry.SliceBytes(table.ByteCount() + 1, entry.ByteCount() - table.ByteCount() - 1)
                : StringView();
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

bool AudioInspectorPreferences::IsColumnToggled(StringView table,
                                                StringView column) const noexcept {
    for (const String& entry : Values().toggledColumns) {
        if (!column.IsEmpty() && ColumnOf(entry.View(), table) == column) {
            return true;
        }
    }

    return false;
}

void AudioInspectorPreferences::SetToggledColumns(StringView table,
                                                  Span<const StringView> columns) noexcept {
    usize stored = 0;
    for (const String& entry : Values().toggledColumns) {
        stored += ColumnOf(entry.View(), table).IsEmpty() ? 0 : 1;
    }

    bool same = stored == columns.Size();
    for (const StringView column : columns) {
        same = same && IsColumnToggled(table, column);
    }

    if (same) {
        return;
    }

    if (auto written = WriteToggledColumns(table, columns); !written) {
        Log::Error(LogEditorAudio,
                   "The columns of the Audio Inspector could not be saved ({Error})",
                   ErrorCodeName(written.Error()));
    }
}

Result<void>
AudioInspectorPreferences::WriteToggledColumns(StringView table,
                                               Span<const StringView> columns) noexcept {
    Array<String> next(allocator_);
    const auto add = [&](StringView text) noexcept -> Result<void> {
        String entry(allocator_);
        auto assigned = entry.TryAssign(text);
        return assigned ? next.TryPushBack(Move(entry)) : Move(assigned);
    };
    for (const String& entry : Values().toggledColumns) {
        if (!ColumnOf(entry.View(), table).IsEmpty()) {
            continue;
        }

        if (auto kept = add(entry.View()); !kept) {
            return kept;
        }
    }

    for (const StringView column : columns) {
        StringBuilder<64> name(allocator_);
        auto made = name.TryAppendFormat("{}.{}", table, column);
        if (made) {
            made = add(name.View());
        }

        if (!made) {
            return made;
        }
    }

    if (Shared() == nullptr) {
        own_.toggledColumns = Move(next);
        return Result<void>::Success();
    }

    // 목록은 쉼표로 잇는다. 이름에는 쉼표가 없다.
    StringBuilder<> text(allocator_);
    for (const String& entry : next) {
        auto joined = text.TryAppendFormat("{}{}", text.IsEmpty() ? "" : ",", entry.View());
        if (!joined) {
            return joined;
        }
    }

    (void)SaveEditorAudioSetting(*extensions_, "Editor.AudioInspector.toggledColumns", text.View());
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
