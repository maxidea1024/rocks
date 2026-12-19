#include "LanguageOptionCells.h"

#include "SettingsEditorLog.h"

#include <Core/Diagnostics/Log.h>

#include <EditorBackend/Localization/RegionAndLanguageSettings.generated.h>
#include <EditorBackend/Localization/RegionAndLanguageSettings.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/CultureTag.h>
#include <Localization/TextContext.h>
#include <Meta/TypeSchema.h>
#include <TextCatalog/CultureNames.h>

namespace rocks::editor {

namespace {

// 언어 칸을 쓰는 RegionAndLanguageSettings 필드다(실효 이름).
constexpr StringView LanguageCellsFields[] = {"editorLanguage", "previewGameLanguage"};
// 자기 이름을 감싸는 글자다(UE SCulturePicker "{0} [{1}]").
constexpr StringView LanguageCellsNativeOpen = " [";
constexpr StringView LanguageCellsNativeClose = "]";

Result<InspectorValueCell> LanguageCellsMake(const InspectorValueArgs& args) noexcept {
    return MakeLabeledOptionsCell(args, InspectorOptionLabeler::CreateStatic(&LanguageOptionLabel));
}

// RegionAndLanguageSettings 필드의 ID다(실효 이름으로 찾는다, 없으면 빈 ID).
Guid LanguageCellsFieldId(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<RegionAndLanguageSettings>::Schema().fields) {
        const Span<const char> effective = EffectiveToolName(field);
        if (StringView(effective.Data(), effective.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

} // namespace

Result<void> LanguageOptionLabelIn(StringView value, StringView uiCulture, String& out) noexcept {
    auto culture = CultureTag::Parse(value);
    if (!culture) {
        return Result<void>::Failure(culture.Error());
    }

    auto parsed = CultureTag::Parse(uiCulture);
    if (!parsed) {
        return Result<void>::Failure(parsed.Error());
    }

    // pseudo UI 언어는 CLDR 언어가 아니라 원문 언어로 짓는다(8.5절).
    CultureTag display = parsed.Value();
    if (IsPseudoCulture(display)) {
        auto source = CultureTag::Parse(SourceTextCulture);
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        display = source.Value();
    }

    auto name = CultureDisplayName(culture.Value(), display);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    auto native = CultureNativeName(culture.Value());
    if (!native) {
        return Result<void>::Failure(native.Error());
    }

    out.Clear();
    if (auto assigned = out.TryAssign(name.Value().View()); !assigned) {
        return assigned;
    }

    if (native.Value().View() == name.Value().View()) {
        return Result<void>::Success();
    }

    const StringView pieces[] = {LanguageCellsNativeOpen, native.Value().View(),
                                 LanguageCellsNativeClose};
    for (const StringView piece : pieces) {
        if (auto appended = out.TryAppend(piece); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<void> LanguageOptionLabel(StringView value, String& out) noexcept {
    const TextContextProvider* provider = DefaultTextContextProvider();
    if (provider == nullptr) {
        return LanguageOptionLabelIn(value, SourceTextCulture, out);
    }

    const TextContextSnapshot context = provider->Acquire();
    return LanguageOptionLabelIn(value, context.Culture(), out);
}

Result<void> RegisterLanguageCells(InspectorValueEditors& editors) noexcept {
    bool failed = false;
    ErrorCode lastError = ErrorCode::NotFound;
    for (const StringView name : LanguageCellsFields) {
        const Guid field = LanguageCellsFieldId(name);
        Result<void> registered =
            field == Guid{} ? Result<void>::Failure(ErrorCode::NotFound)
                            : editors.RegisterField(field, LanguageCellsOwner, &LanguageCellsMake);
        if (!registered) {
            Log::Warning(LogSettingsEditor,
                         "The language cell of {Field} could not be registered ({Error}); the row "
                         "shows language tags",
                         name, ErrorCodeName(registered.Error()));
            failed = true;
            lastError = registered.Error();
        }
    }

    if (failed) {
        return Result<void>::Failure(lastError);
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
