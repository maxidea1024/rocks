#include "DefaultValueEditors.h"
#include "ValueEditorSupport.h"

#include <Core/Text/StringBuilder.h>
#include <Object/PathKey.h>
#include <Object/ValueText.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiCore/ColorRef.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 값의 정규 글자다(Guid·AssetId·Digest256 — ValueText 규칙).
Result<Text> ScalarText(ValueType type, const FieldValue& value, Allocator& allocator) noexcept {
    PathKeyValue scalar;
    scalar.kind = value.kind;
    scalar.guid = value.guid;
    scalar.digest = value.digest;
    StringBuilder<> text(allocator);
    if (auto written = AppendScalarText(type, nullptr, scalar, text); !written) {
        return Result<Text>::Failure(written.Error());
    }

    return Result<Text>::Success(Text::FromValue(text.View()));
}

// 행 값의 글자다(다르면 "Multiple Values", 읽지 못하면 빈 글자).
Result<Text> ReadShown(const InspectorValueArgs& args) noexcept {
    const FieldSchema* field = args.handle.Field();
    if (field == nullptr) {
        return Result<Text>::Failure(ErrorCode::NotFound);
    }

    if (args.item.undetermined) {
        return Result<Text>::Success(Text(InspectorMultipleValuesText));
    }

    FieldValue value(args.allocator);
    if (auto read = args.handle.Read(value); !read) {
        return Result<Text>::Success(Text::FromValue(StringView()));
    }

    return ScalarText(args.handle.Type(), value, args.allocator);
}

Result<void> SyncReadOnly(ui::Element& element, const InspectorValueArgs& args) noexcept {
    auto* label = ui::ElementCast<ui::TextLabel>(&element);
    if (label == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto shown = ReadShown(args);
    if (!shown) {
        return Result<void>::Failure(shown.Error());
    }

    return ui::BindPlainLabel(*label, args.ui.shaper, shown.Value(), args.ui.fontSize);
}

} // namespace

Result<InspectorValueCell> MakeReadOnlyValue(const InspectorValueArgs& args) noexcept {
    auto shown = ReadShown(args);
    if (!shown) {
        return Result<InspectorValueCell>::Failure(shown.Error());
    }

    auto label =
        ui::MakePlainLabel(args.allocator, args.ui.shaper, shown.Value(), args.ui.fontSize);
    if (!label) {
        return Result<InspectorValueCell>::Failure(label.Error());
    }

    label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    // Guid·해시는 칸보다 길다 — 끝을 줄이고 전체 글은 툴팁이다.
    if (auto shortened =
            ui::EnableEllipsis(*label.Value(), args.allocator, args.ui.shaper, args.ui.fontSize);
        !shortened) {
        return Result<InspectorValueCell>::Failure(shortened.Error());
    }

    return Result<InspectorValueCell>::Success(InspectorValueCell{
        .element = label.Value(), .sync = InspectorValueSync::CreateStatic(&SyncReadOnly)});
}

} // namespace rocks::editor
