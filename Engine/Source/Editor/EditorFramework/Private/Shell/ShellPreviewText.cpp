#include "ShellPreviewText.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Localization/EditorCultureOptions.h>
#include <EditorBackend/Localization/PreviewCultureOptions.h>
#include <EditorBackend/Localization/RegionAndLanguageSettings.generated.h>
#include <EditorBackend/Localization/RegionAndLanguageSettings.h>
#include <Localization/TextContext.h>
#include <TextCatalog/StartupCulture.h>
#include <TextCatalog/TextService.h>

namespace rocks::editor {

namespace {

// 후보 출처를 걸지 못한 Warning의 목록 이름이다.
constexpr StringView EditorOptionsName = "editor language";
constexpr StringView PreviewOptionsName = "preview game language";

// 후보 출처를 걸지 못했다(그 후보는 원문 언어 하나다).
void WarnUnattached(StringView options, ErrorCode error) noexcept {
    Log::Warning(LogEditorFramework,
                 "The {Options} options could not attach ({Error}); only the source language is "
                 "offered",
                 options, ErrorCodeName(error));
}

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
                 "The localized languages could not be listed ({Error}); only the source "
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

Result<void> ListLocalizedCultures(void* state, Array<String>& out) noexcept {
    out.Clear();
    const auto* service = static_cast<const TextService*>(state);
    Array<CultureTag> cultures(out.GetAllocator());
    auto listed = service->LocalizedCultures(cultures);
    if (listed) {
        const auto copied = AppendCultureTags(cultures, out);
        return copied ? Result<void>::Success() : WarnUnlisted(copied, out);
    }

    return WarnUnlisted(listed, out);
}

ShellCultureOptionSources::ShellCultureOptionSources(TextService* ui,
                                                     TextService* preview) noexcept {
    if (ui != nullptr) {
        auto set = EditorCultureOptions::SetSource({.list = &ListLocalizedCultures, .state = ui});
        editorAttached_ = static_cast<bool>(set);
        if (!editorAttached_) {
            WarnUnattached(EditorOptionsName, set.Error());
        }
    }

    if (preview != nullptr) {
        auto set =
            PreviewCultureOptions::SetSource({.list = &ListLocalizedCultures, .state = preview});
        previewAttached_ = static_cast<bool>(set);
        if (!previewAttached_) {
            WarnUnattached(PreviewOptionsName, set.Error());
        }
    }
}

ShellCultureOptionSources::~ShellCultureOptionSources() noexcept {
    if (editorAttached_) {
        EditorCultureOptions::ClearSource();
    }

    if (previewAttached_) {
        PreviewCultureOptions::ClearSource();
    }
}

} // namespace rocks::editor
