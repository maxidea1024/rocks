#include "DefaultValueEditors.h"
#include "ValueEditorSupport.h"

#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Controls/TextComboBox.h>

namespace rocks::editor {

namespace {

// enum 행의 상태다(콜백이 함께 쥔다 — 선택지 번호 → 열거자 값).
struct EnumEdit {
    explicit EnumEdit(Allocator& allocator) noexcept : options(allocator) {
    }

    FieldHandle handle;
    TypeId type{};
    InspectorEnumOptions options;
    Allocator* allocator = nullptr;

    void Selected(int32 index, ui::SelectionCause cause) noexcept {
        // 코드가 고른 것(Direct)은 사용자 편집이 아니다.
        if (index < 0 || static_cast<usize>(index) >= options.values.Size() ||
            cause == ui::SelectionCause::Direct) {
            return;
        }

        FieldValue value(*allocator);
        value.kind = ValueKind::Enum;
        value.type = type;
        value.signedInteger = options.values[static_cast<usize>(index)];
        SubmitValue(handle, value);
    }
};

} // namespace

Result<SharedPtr<ui::Element>> MakeEnumValue(const InspectorValueArgs& args) noexcept {
    auto lease = args.handle.AcquireEnum();
    if (!lease) {
        return Result<SharedPtr<ui::Element>>::Failure(lease.Error());
    }

    auto edit = SharedPtr<EnumEdit>::TryMake(args.allocator, args.allocator);
    if (!edit) {
        return Result<SharedPtr<ui::Element>>::Failure(edit.Error());
    }

    EnumEdit& state = *edit.Value();
    state.handle = args.handle;
    state.type = lease.Value().Id();
    state.allocator = &args.allocator;
    if (auto built = BuildEnumOptions(lease.Value().Enum(), state.options); !built) {
        return Result<SharedPtr<ui::Element>>::Failure(built.Error());
    }

    // 다르면·숨김 열거자 값이면 고름 없음이다.
    int32 selected = -1;
    if (!args.item.undetermined) {
        FieldValue value(args.allocator);
        if (auto read = args.handle.Read(value); read) {
            selected = state.options.IndexOf(value.signedInteger);
        }
    }

    auto combo =
        SharedPtr<ui::TextComboBox>::TryMake(args.allocator, args.allocator, args.ui.shaper);
    if (!combo) {
        return Result<SharedPtr<ui::Element>>::Failure(combo.Error());
    }

    const SharedPtr<EnumEdit> shared = edit.Value();
    auto made = combo.Value()->Initialize(
        {.options = state.options.views.View(),
         .selected = selected,
         .fontSize = args.ui.fontSize,
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [shared](int32 index, StringView, ui::SelectionCause cause) noexcept {
                 shared->Selected(index, cause);
             })});
    if (!made) {
        return Result<SharedPtr<ui::Element>>::Failure(made.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(combo.Value());
}

} // namespace rocks::editor
