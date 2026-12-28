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

// 목록은 "{이름} [{자기 이름}]", 머리는 이름 하나다(UE SCulturePickerCombo).
InspectorOptionLabels LanguageCellsLabels(Result<void> (*header)(StringView,
                                                                 String&) noexcept) noexcept {
    return {.item = InspectorOptionLabeler::CreateStatic(&LanguageOptionLabel),
            .header = InspectorOptionLabeler::CreateStatic(header)};
}

// 에디터 언어 칸이다. 빈 값(OS UI 언어, 그다음 원문 언어)은 고르는 항목이 아니다(UE도 이 콤보에
// CanSelectNone이 없다). 빈 값이면 머리에 지금 쓰는 언어를 보인다(UE도 지금 언어를 보인다).
Result<InspectorValueCell> LanguageCellsMakeEditor(const InspectorValueArgs& args) noexcept {
    return MakeLabeledOptionsCell(args, LanguageCellsLabels(&EditorLanguageHeader),
                                  InspectorEmptyOption::Hidden);
}

// 에디터 서식 언어 칸이다. 빈 값(OS 지역 서식)은 에디터 언어처럼 머리에 지금 쓰는 언어를 보인다.
Result<InspectorValueCell> LanguageCellsMakeFormat(const InspectorValueArgs& args) noexcept {
    return MakeLabeledOptionsCell(args, LanguageCellsLabels(&EditorFormatCultureHeader),
                                  InspectorEmptyOption::Hidden);
}

// 미리보기 게임 언어 칸이다. 빈 값(원문 언어)은 맨 앞 "None" 항목이다(UE CanSelectNone(true)).
Result<InspectorValueCell> LanguageCellsMakePreview(const InspectorValueArgs& args) noexcept {
    return MakeLabeledOptionsCell(args, LanguageCellsLabels(&LanguageHeaderLabel),
                                  InspectorEmptyOption::Offered);
}

// 언어 칸을 쓰는 RegionAndLanguageSettings 필드(실효 이름)와 그 공장이다.
struct LanguageCellsField {
    StringView name;
    InspectorValueFactory factory;
};

constexpr LanguageCellsField LanguageCellsFields[] = {
    {.name = "editorLanguage", .factory = &LanguageCellsMakeEditor},
    {.name = "editorFormatCulture", .factory = &LanguageCellsMakeFormat},
    {.name = "previewGameLanguage", .factory = &LanguageCellsMakePreview},
};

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

    auto name = CultureOptionName(culture.Value(), parsed.Value());
    return name ? out.TryAssign(name.Value().View()) : Result<void>::Failure(name.Error());
}

Result<void> LanguageHeaderLabelIn(StringView value, StringView uiCulture, String& out) noexcept {
    auto culture = CultureTag::Parse(value);
    if (!culture) {
        return Result<void>::Failure(culture.Error());
    }

    auto shown = CultureTag::Parse(uiCulture);
    if (shown && IsPseudoCulture(shown.Value())) {
        shown = CultureTag::Parse(SourceTextCulture);
    }

    if (!shown) {
        return Result<void>::Failure(shown.Error());
    }

    auto name = CultureDisplayName(culture.Value(), shown.Value());
    return name ? out.TryAssign(name.Value().View()) : Result<void>::Failure(name.Error());
}

Result<void> LanguageOptionLabel(StringView value, String& out) noexcept {
    return LanguageOptionLabelIn(value, CurrentTextContext().Culture(), out);
}

Result<void> LanguageHeaderLabel(StringView value, String& out) noexcept {
    return LanguageHeaderLabelIn(value, CurrentTextContext().Culture(), out);
}

Result<void> EditorLanguageHeader(StringView value, String& out) noexcept {
    if (!value.IsEmpty()) {
        return LanguageHeaderLabel(value, out);
    }

    const TextContextSnapshot context = CurrentTextContext();
    auto culture = CultureTag::Parse(context.Culture());
    if (!culture) {
        return Result<void>::Failure(culture.Error());
    }

    // pseudo 언어는 CLDR 이름이 없어 태그 그대로다(8.5절).
    return IsPseudoCulture(culture.Value())
               ? out.TryAssign(context.Culture())
               : LanguageHeaderLabelIn(context.Culture(), context.Culture(), out);
}

Result<void> EditorFormatCultureHeader(StringView value, String& out) noexcept {
    // 서식 언어는 pseudo일 수 없다(8.8절).
    const TextContextSnapshot context = CurrentTextContext();
    return LanguageHeaderLabelIn(value.IsEmpty() ? context.FormatCulture() : value,
                                 context.Culture(), out);
}

Result<void> RegisterLanguageCells(InspectorValueEditors& editors) noexcept {
    bool failed = false;
    ErrorCode lastError = ErrorCode::NotFound;
    for (const LanguageCellsField& cell : LanguageCellsFields) {
        const StringView name = cell.name;
        const Guid field = LanguageCellsFieldId(name);
        Result<void> registered =
            field == Guid{} ? Result<void>::Failure(ErrorCode::NotFound)
                            : editors.RegisterField(field, LanguageCellsOwner, cell.factory);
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
