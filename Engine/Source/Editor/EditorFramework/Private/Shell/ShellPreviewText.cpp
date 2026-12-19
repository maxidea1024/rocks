#include "ShellPreviewText.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Localization/PreviewCultureOptions.h>
#include <EditorBackend/Localization/RegionAndLanguageSettings.generated.h>
#include <EditorBackend/Localization/RegionAndLanguageSettings.h>
#include <Localization/TextContext.h>
#include <TextCatalog/StartupCulture.h>
#include <TextCatalog/TextService.h>

namespace rocks::editor {

namespace {

// cultures의 태그를 글자로 out 뒤에 더한다. 오류: 할당 실패.
Result<void> AppendCultureTags(const Array<CultureTag>& cultures, Array<String>& out) noexcept {
    for (const CultureTag& culture : cultures) {
        String tag(out.GetAllocator());
        if (auto assigned = tag.TryAssign(culture.View()); !assigned) {
            return assigned;
        }

        if (auto pushed = out.TryPushBack(Move(tag)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 목록 실패를 Warning으로 남기고 out을 비운 뒤 그 실패를 돌려준다.
Result<void> WarnUnlisted(const Result<void>& failed, Array<String>& out) noexcept {
    out.Clear();
    Log::Warning(LogEditorFramework,
                 "The preview game languages could not be listed ({Error}); only the source "
                 "language is offered",
                 ErrorCodeName(failed.Error()));
    return Result<void>::Failure(failed.Error());
}

} // namespace

Result<void> RegisterPreviewCultureSetting(config::ConfigContext& context) noexcept {
    if (auto region = context.RegisterConsoleRegion(CultureSettingRegion);
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.RegisterSettings<RegionAndLanguageSettings>();
}

StringView ReadPreviewCultureSetting(const config::ConfigContext& context) noexcept {
    const void* value = context.FindSettings(GeneratedType<RegionAndLanguageSettings>::Id());
    if (value == nullptr) {
        return StringView();
    }

    return static_cast<const RegionAndLanguageSettings*>(value)->previewGameLanguage.View();
}

Result<void> ApplyPreviewCulture(TextService& preview, StringView setting) noexcept {
    bool chosen = false;
    if (!setting.IsEmpty()) {
        auto changed = preview.SetCulture(setting);
        chosen = static_cast<bool>(changed);
        if (!changed) {
            Log::Warning(LogEditorFramework,
                         "The preview culture '{Culture}' could not be used ({Error}); the source "
                         "language is used",
                         setting, ErrorCodeName(changed.Error()));
        }
    }

    if (!chosen) {
        if (auto source = preview.SetCulture(SourceTextCulture); !source) {
            Log::Error(LogEditorFramework,
                       "The game preview text could not use the source language ({Error})",
                       ErrorCodeName(source.Error()));
            return source;
        }
    }

    Log::Info(LogEditorFramework, "Tryout previews the culture '{Culture}'", preview.Culture());
    return Result<void>::Success();
}

TextContextProvider* TryoutTextProvider(TextService* preview) noexcept {
    return preview != nullptr ? preview : DefaultTextContextProvider();
}

Result<void> ListPreviewCultures(void* state, Array<String>& out) noexcept {
    out.Clear();
    const auto* preview = static_cast<const TextService*>(state);
    Array<CultureTag> cultures(out.GetAllocator());
    auto listed = preview->LocalizedCultures(cultures);
    if (listed) {
        const auto copied = AppendCultureTags(cultures, out);
        return copied ? Result<void>::Success() : WarnUnlisted(copied, out);
    }

    return WarnUnlisted(listed, out);
}

ShellPreviewCultureSource::ShellPreviewCultureSource(TextService* preview) noexcept {
    if (preview == nullptr) {
        return;
    }

    auto set = PreviewCultureOptions::SetSource({.list = &ListPreviewCultures, .state = preview});
    attached_ = static_cast<bool>(set);
    if (!attached_) {
        Log::Warning(LogEditorFramework,
                     "The preview game language options could not attach ({Error}); only the "
                     "source language is offered",
                     ErrorCodeName(set.Error()));
    }
}

ShellPreviewCultureSource::~ShellPreviewCultureSource() noexcept {
    if (attached_) {
        PreviewCultureOptions::ClearSource();
    }
}

} // namespace rocks::editor
