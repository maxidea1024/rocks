#include "../InspectorLog.h"
#include "DefaultValueEditors.h"
#include "InspectorColorEdit.h"

#include <Core/Diagnostics/Log.h>
#include <ToolElements/Colors/ColorPickerButton.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks::editor {

namespace {

// 색을 견본에 보이고 다르면 툴팁에 "Multiple Values"를 단다(같으면 뗀다).
Result<void> ShowColor(ui::ColorPickerButton& button, const FieldHandle& handle, ValueKind kind,
                       Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper) noexcept {
    auto read = ReadInspectorColor(handle, kind, allocator);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (auto set = button.SetColor(read.Value().color); !set) {
        return set;
    }

    return ui::SetTextToolTip(button, allocator, shaper,
                              read.Value().multiple ? Text(InspectorMultipleValuesText) : Text());
}

Result<void> SyncColor(ui::Element& element, const InspectorValueArgs& args) noexcept {
    auto* button = ui::ElementCast<ui::ColorPickerButton>(&element);
    if (button == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return ShowColor(*button, args.handle, InspectorColorChannelKind(args.handle), args.allocator,
                     args.ui.shaper);
}

} // namespace

Result<InspectorValueCell> MakeColorValue(const InspectorValueArgs& args) noexcept {
    const ValueKind kind = InspectorColorChannelKind(args.handle);
    if (kind == ValueKind::Opaque) {
        return Result<InspectorValueCell>::Failure(ErrorCode::NotFound);
    }

    if (!IsNumericValueKind(kind)) {
        return Result<InspectorValueCell>::Failure(ErrorCode::TypeMismatch);
    }

    auto edit = SharedPtr<InspectorColorEdit>::TryMake(args.allocator);
    if (!edit) {
        return Result<InspectorValueCell>::Failure(edit.Error());
    }

    edit.Value()->handle = args.handle;
    edit.Value()->kind = kind;
    edit.Value()->allocator = &args.allocator;
    auto made = SharedPtr<ui::ColorPickerButton>::TryMake(args.allocator, args.allocator,
                                                          args.ui.shaper, args.ui.platform);
    if (!made) {
        return Result<InspectorValueCell>::Failure(made.Error());
    }

    // UE FColorStructCustomization과 같다(견본 누름 → 선택기, 알파 사용).
    ui::ColorPickerButton& button = *made.Value();
    auto ready = button.Initialize(args.ui.fontSize);
    if (ready) {
        button.SetUseAlpha(true);
        // 보이지 못한 색(읽기 실패)은 기본 견본으로 행을 만들고 알린다(행은 읽기 전용이다).
        if (auto shown = ShowColor(button, args.handle, kind, args.allocator, args.ui.shaper);
            !shown) {
            if (shown.Error() == ErrorCode::OutOfMemory) {
                ready = Result<void>::Failure(shown.Error());
            } else {
                Log::Warning(LogInspector,
                             "The Inspector could not show the color of {Field} ({Error}); the "
                             "swatch shows the default color",
                             args.item.persistId, ErrorCodeName(shown.Error()));
            }
        }
    }

    if (!ready) {
        return Result<InspectorValueCell>::Failure(ready.Error());
    }

    const SharedPtr<InspectorColorEdit> state = edit.Value();
    button.SetOnColorCommitted(Delegate<void(LinearColor)>::CreateLambda(
        [state](LinearColor color) noexcept { state->Picked(color); }));
    button.SetOnCancelled(Delegate<void(LinearColor)>::CreateLambda(
        [state](LinearColor) noexcept { state->Cancelled(); }));
    button.SetOnClosed(Delegate<void()>::CreateLambda([state]() noexcept { state->Closed(); }));
    return Result<InspectorValueCell>::Success(InspectorValueCell{
        .element = made.Value(), .sync = InspectorValueSync::CreateStatic(&SyncColor)});
}

} // namespace rocks::editor
