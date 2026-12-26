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

// 자기 이름을 감싸는 글자다(UE SCulturePicker "{0} [{1}]").
constexpr StringView LanguageCellsNativeOpen = " [";
constexpr StringView LanguageCellsNativeClose = "]";

// 에디터 언어 칸이다. 빈 값(OS UI 언어, 그다음 원문 언어)은 고르는 항목이 아니다(UE도 이 콤보에
// CanSelectNone이 없다). 빈 값이면 머리에 지금 쓰는 언어를 보인다(UE도 지금 언어를 보인다).
Result<InspectorValueCell> LanguageCellsMakeEditor(const InspectorValueArgs& args) noexcept {
    return MakeLabeledOptionsCell(args, InspectorOptionLabeler::CreateStatic(&EditorLanguageLabel),
                                  InspectorEmptyOption::Hidden);
}

// 에디터 서식 언어 칸이다. 빈 값(OS 지역 서식)은 에디터 언어처럼 머리에 지금 쓰는 언어를 보인다.
Result<InspectorValueCell> LanguageCellsMakeFormat(const InspectorValueArgs& args) noexcept {
    return MakeLabeledOptionsCell(args,
                                  InspectorOptionLabeler::CreateStatic(&EditorFormatCultureLabel),
                                  InspectorEmptyOption::Hidden);
}

// 미리보기 게임 언어 칸이다. 빈 값(원문 언어)은 맨 앞 "None" 항목이다(UE CanSelectNone(true)).
Result<InspectorValueCell> LanguageCellsMakePreview(const InspectorValueArgs& args) noexcept {
    return MakeLabeledOptionsCell(args, InspectorOptionLabeler::CreateStatic(&LanguageOptionLabel),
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

Result<void> EditorLanguageLabel(StringView value, String& out) noexcept {
    if (!value.IsEmpty()) {
        return LanguageOptionLabel(value, out);
    }

    const TextContextProvider* provider = DefaultTextContextProvider();
    if (provider == nullptr) {
        return LanguageOptionLabelIn(SourceTextCulture, SourceTextCulture, out);
    }

    const TextContextSnapshot context = provider->Acquire();
    auto culture = CultureTag::Parse(context.Culture());
    if (!culture) {
        return Result<void>::Failure(culture.Error());
    }

    // pseudo 언어는 CLDR 이름이 없어 태그 그대로다(8.5절).
    return IsPseudoCulture(culture.Value())
               ? out.TryAssign(context.Culture())
               : LanguageOptionLabelIn(context.Culture(), context.Culture(), out);
}

Result<void> EditorFormatCultureLabel(StringView value, String& out) noexcept {
    if (!value.IsEmpty()) {
        return LanguageOptionLabel(value, out);
    }

    // 서식 언어는 pseudo일 수 없다(8.8절).
    const TextContextProvider* provider = DefaultTextContextProvider();
    if (provider == nullptr) {
        return LanguageOptionLabel(SourceTextCulture, out);
    }

    const TextContextSnapshot context = provider->Acquire();
    return LanguageOptionLabelIn(context.FormatCulture(), context.Culture(), out);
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
