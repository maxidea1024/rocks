#include "ShellPreviewText.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Localization/TextContext.h>
#include <TextCatalog/StartupCulture.h>
#include <TextCatalog/TextService.h>

namespace rocks::editor {

namespace {

constinit CVar<String> PreviewCultureSettingVar =
    cvar::Var(PreviewCultureSettingName, "")
        .Help("Culture tag the game text uses in Tryout, such as ko or pt-BR. Empty uses the "
              "source language. The editor UI language is internationalization.culture.")
        .UserSetting();

} // namespace

Result<void> RegisterPreviewCultureSetting(config::ConfigContext& context) noexcept {
    if (auto region = context.RegisterConsoleRegion(CultureSettingRegion);
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(PreviewCultureSettingVar);
}

StringView ReadPreviewCultureSetting() noexcept {
    return PreviewCultureSettingVar.Get();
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

} // namespace rocks::editor
