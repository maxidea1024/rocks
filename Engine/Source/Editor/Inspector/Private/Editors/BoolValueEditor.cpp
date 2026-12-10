#include "DefaultValueEditors.h"
#include "ValueEditorSupport.h"

#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Controls/CheckBox.h>

namespace rocks::editor {

Result<SharedPtr<ui::Element>> MakeBoolValue(const InspectorValueArgs& args) noexcept {
    auto check = SharedPtr<ui::CheckBox>::TryMake(args.allocator, args.allocator);
    if (!check) {
        return Result<SharedPtr<ui::Element>>::Failure(check.Error());
    }

    ui::CheckState state = ui::CheckState::Indeterminate;
    if (!args.item.undetermined) {
        FieldValue value(args.allocator);
        if (auto read = args.handle.Read(value); read) {
            state = value.boolean ? ui::CheckState::Checked : ui::CheckState::Unchecked;
        }
    }

    if (auto set = check.Value()->SetState(state); !set) {
        return Result<SharedPtr<ui::Element>>::Failure(set.Error());
    }

    // 미정에서 누르면 켬이다(UE SPropertyEditorBool — 체크 상자 미정 → Checked).
    const FieldHandle handle = args.handle;
    Allocator* allocator = &args.allocator;
    check.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
        [handle, allocator](ui::CheckState changed) noexcept {
            FieldValue value(*allocator);
            value.kind = ValueKind::Bool;
            value.boolean = changed != ui::CheckState::Unchecked;
            SubmitValue(handle, value);
        }));
    return Result<SharedPtr<ui::Element>>::Success(check.Value());
}

} // namespace rocks::editor
