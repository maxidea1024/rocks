#include "DefaultValueEditors.h"
#include "ValueEditorSupport.h"

#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiCore/ColorRef.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 묶음 행의 요약 글자다(다르면 "Multiple Values", 읽지 못하면 빈 글자).
Result<Text> BagSummary(const InspectorValueArgs& args) noexcept {
    if (args.item.undetermined) {
        return Result<Text>::Success(Text(InspectorMultipleValuesText));
    }

    // 읽지 못한 행은 빈 글자다(다른 읽기 전용 칸과 같다 — 실패는 원본이 한 번 알린다).
    auto count = args.handle.PropertyBagCount();
    if (!count) {
        return Result<Text>::Success(Text::FromValue(StringView()));
    }

    return Result<Text>::Success(Text::Format(Text(InspectorPropertyBagSummaryText),
                                              {{"Count", static_cast<int64>(count.Value())}}));
}

Result<void> SyncPropertyBag(ui::Element& element, const InspectorValueArgs& args) noexcept {
    auto* label = ui::ElementCast<ui::TextLabel>(&element);
    if (label == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto shown = BagSummary(args);
    if (!shown) {
        return Result<void>::Failure(shown.Error());
    }

    return ui::BindPlainLabel(*label, args.ui.shaper, shown.Value(), args.ui.fontSize);
}

} // namespace

Result<InspectorValueCell> MakePropertyBagValue(const InspectorValueArgs& args) noexcept {
    auto shown = BagSummary(args);
    if (!shown) {
        return Result<InspectorValueCell>::Failure(shown.Error());
    }

    auto label =
        ui::MakePlainLabel(args.allocator, args.ui.shaper, shown.Value(), args.ui.fontSize);
    if (!label) {
        return Result<InspectorValueCell>::Failure(label.Error());
    }

    // 읽기 전용 행이라 흐린 색이 아니라 전경색이다(다른 읽기 전용 글자 칸과 같다).
    label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    return Result<InspectorValueCell>::Success(InspectorValueCell{
        .element = label.Value(), .sync = InspectorValueSync::CreateStatic(&SyncPropertyBag)});
}

} // namespace rocks::editor
