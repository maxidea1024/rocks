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
Result<Text> ScalarText(const FieldSchema& field, const FieldValue& value,
                        Allocator& allocator) noexcept {
    PathKeyValue scalar;
    scalar.kind = value.kind;
    scalar.guid = value.guid;
    scalar.digest = value.digest;
    StringBuilder<> text(allocator);
    if (auto written = AppendScalarText(field.value, nullptr, scalar, text); !written) {
        return Result<Text>::Failure(written.Error());
    }

    return Result<Text>::Success(Text::FromValue(text.View()));
}

} // namespace

Result<SharedPtr<ui::Element>> MakeReadOnlyValue(const InspectorValueArgs& args) noexcept {
    const FieldSchema* field = args.handle.Field();
    if (field == nullptr) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotFound);
    }

    Text shown = Text::FromValue("");
    if (args.item.undetermined) {
        shown = Text(InspectorMultipleValuesText);
    } else {
        FieldValue value(args.allocator);
        if (auto read = args.handle.Read(value); read) {
            if (field->value.kind == ValueKind::Text) {
                shown = ui::BlankIfEmpty(value.text);
            } else {
                auto text = ScalarText(*field, value, args.allocator);
                if (!text) {
                    return Result<SharedPtr<ui::Element>>::Failure(text.Error());
                }

                shown = Move(text.Value());
            }
        }
    }

    auto label = ui::MakePlainLabel(args.allocator, args.ui.shaper, shown, args.ui.fontSize);
    if (!label) {
        return Result<SharedPtr<ui::Element>>::Failure(label.Error());
    }

    label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    return Result<SharedPtr<ui::Element>>::Success(label.Value());
}

} // namespace rocks::editor
